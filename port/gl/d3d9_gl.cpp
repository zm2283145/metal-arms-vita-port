// d3d9_gl.cpp - an OpenGL device under the port's Direct3D 9 interface (POSIX builds: Linux, PS5,
// later the Vita).
//
// It extends the shared device core (port/posix/d3d9_state.h): state and resources stay in memory
// exactly as in the headless device, and this file mirrors them into GL objects when a draw needs
// them, translates the shaders (sm1_glsl.cpp) and generates fixed-function programs.
//
// Conventions:
//   - Every render target, the back buffer included, is a GL texture drawn into through a
//     framebuffer object with D3D's memory layout (row 0 = top). The vertex epilogue flips y, maps
//     D3D's 0..1 depth to GL's -1..1 and applies D3D9's half-pixel offset; Present draws the back
//     buffer to the window the right way up. Render targets read back with glReadPixels unflipped.
//   - CPU copies are the real data for ordinary textures and buffers (uploaded when their version
//     changes); for render targets the GL copy is, and locks read it back.
//   - D3DCOLOR vertex data stays BGRA in the buffers; shaders swizzle it (u_bgra).
//   - Textures are uploaded as RGBA8 (RGB565 as is); bump formats get a +128 bias in their first two
//     channels and shaders decode them (sm1_glsl.cpp d3d_signed); DXT is decompressed on upload.
#include "windows.h"
#include "posix/d3d9_state.h"
#include "posix/d3d9_null.h"
#include "gl_api.h"
#include "gl_platform.h"
#include "sm1_glsl.h"

#include <algorithm>
#include <unordered_map>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace d3d9core;

namespace {

const PortGLPlatform *g_pPlat;
class GLDevice;
GLDevice *g_pDevice;
bool g_bTrace = false;			// MA_PORT_GL_TRACE: log GL errors after each draw

void _Log( const char *fmt, ... ) __attribute__(( format( printf, 1, 2 ) ));
void _Log( const char *fmt, ... )
{
	va_list a; va_start( a, fmt );
	fprintf( stderr, "[gl] " ); vfprintf( stderr, fmt, a );
	va_end( a );
}

// Logs a message once per distinct text.
void _Once( const std::string &s )
{
	static std::set<std::string> s_Seen;
	if( s_Seen.insert( s ).second ) _Log( "%s\n", s.c_str() );
}

inline float _DwordToFloat( DWORD d ) { float f; memcpy( &f, &d, 4 ); return f; }

// ---------------------------------------------------------------------------
// Texture formats
// ---------------------------------------------------------------------------
const DWORD FOURCC_DXT1 = 0x31545844, FOURCC_DXT2 = 0x32545844, FOURCC_DXT3 = 0x33545844, FOURCC_DXT4 = 0x34545844, FOURCC_DXT5 = 0x35545844;

bool _IsSignedFormat( D3DFORMAT f ) { return f == D3DFMT_V8U8 || f == D3DFMT_L6V5U5 || f == D3DFMT_X8L8V8U8 || f == D3DFMT_Q8W8V8U8; }
bool _IsDepthFormat( D3DFORMAT f )
{
	return f == D3DFMT_D16 || f == D3DFMT_D24S8 || f == D3DFMT_D24X8 || f == D3DFMT_D32 || f == D3DFMT_D15S1 || f == D3DFMT_D24X4S4 ||
		f == D3DFMT_D16_LOCKABLE || f == D3DFMT_D32F_LOCKABLE || f == D3DFMT_D24FS8;
}

inline uint32_t _Rgba( uint32_t r, uint32_t g, uint32_t b, uint32_t a ) { return r | ( g << 8 ) | ( b << 16 ) | ( a << 24 ); }
inline uint32_t _Expand( uint32_t v, int nBits ) { return nBits == 0 ? 255 : ( v * 255 + ( ( 1u << nBits ) - 1 ) / 2 ) / ( ( 1u << nBits ) - 1 ); }

void _DecodeDxtColorBlock( const BYTE *p, uint32_t aOut[16], bool bDxt1 )
{
	const uint16_t c0 = (uint16_t)( p[0] | ( p[1] << 8 ) ), c1 = (uint16_t)( p[2] | ( p[3] << 8 ) );
	uint32_t r[4], g[4], b[4], a[4] = { 255, 255, 255, 255 };
	r[0] = _Expand( c0 >> 11, 5 ); g[0] = _Expand( ( c0 >> 5 ) & 63, 6 ); b[0] = _Expand( c0 & 31, 5 );
	r[1] = _Expand( c1 >> 11, 5 ); g[1] = _Expand( ( c1 >> 5 ) & 63, 6 ); b[1] = _Expand( c1 & 31, 5 );
	if( c0 > c1 || !bDxt1 )
	{
		r[2] = ( 2 * r[0] + r[1] ) / 3; g[2] = ( 2 * g[0] + g[1] ) / 3; b[2] = ( 2 * b[0] + b[1] ) / 3;
		r[3] = ( r[0] + 2 * r[1] ) / 3; g[3] = ( g[0] + 2 * g[1] ) / 3; b[3] = ( b[0] + 2 * b[1] ) / 3;
	}
	else
	{
		r[2] = ( r[0] + r[1] ) / 2; g[2] = ( g[0] + g[1] ) / 2; b[2] = ( b[0] + b[1] ) / 2;
		r[3] = g[3] = b[3] = 0; a[3] = 0;
	}
	const uint32_t bits = (uint32_t)p[4] | ( (uint32_t)p[5] << 8 ) | ( (uint32_t)p[6] << 16 ) | ( (uint32_t)p[7] << 24 );
	for( int i = 0; i < 16; i++ ) { const int n = ( bits >> ( i * 2 ) ) & 3; aOut[i] = _Rgba( r[n], g[n], b[n], a[n] ); }
}

// Converts one level of a D3D format to what GL gets. Output rows are tightly packed.
void _ConvertLevel( D3DFORMAT f, const BYTE *src, UINT nPitch, UINT w, UINT h, std::vector<BYTE> &out, GLenum *pFmt, GLenum *pType )
{
	*pFmt = GL_RGBA; *pType = GL_UNSIGNED_BYTE;
	if( f == D3DFMT_R5G6B5 )
	{
		*pFmt = GL_RGB; *pType = GL_UNSIGNED_SHORT_5_6_5;
		out.resize( (size_t)w * h * 2 );
		for( UINT y = 0; y < h; y++ ) memcpy( &out[(size_t)y * w * 2], src + (size_t)y * nPitch, (size_t)w * 2 );
		return;
	}
	out.resize( (size_t)w * h * 4 );
	uint32_t *d = (uint32_t *)out.data();
	if( (DWORD)f == FOURCC_DXT1 || (DWORD)f == FOURCC_DXT2 || (DWORD)f == FOURCC_DXT3 || (DWORD)f == FOURCC_DXT4 || (DWORD)f == FOURCC_DXT5 )
	{
		const bool bDxt1 = (DWORD)f == FOURCC_DXT1;
		const bool bDxt3 = (DWORD)f == FOURCC_DXT2 || (DWORD)f == FOURCC_DXT3;
		for( UINT by = 0; by < ( h + 3 ) / 4; by++ )
			for( UINT bx = 0; bx < ( w + 3 ) / 4; bx++ )
			{
				const BYTE *blk = src + (size_t)by * nPitch + (size_t)bx * ( bDxt1 ? 8 : 16 );
				uint32_t px[16];
				_DecodeDxtColorBlock( bDxt1 ? blk : blk + 8, px, bDxt1 );
				if( bDxt3 )
					for( int i = 0; i < 16; i++ ) { const uint32_t a = ( blk[i / 2] >> ( ( i & 1 ) * 4 ) ) & 15; px[i] = ( px[i] & 0x00FFFFFF ) | ( ( a * 17 ) << 24 ); }
				else if( !bDxt1 )
				{
					uint32_t a[8]; a[0] = blk[0]; a[1] = blk[1];
					if( a[0] > a[1] ) for( int i = 1; i < 7; i++ ) a[i + 1] = ( ( 7 - i ) * a[0] + i * a[1] ) / 7;
					else { for( int i = 1; i < 5; i++ ) a[i + 1] = ( ( 5 - i ) * a[0] + i * a[1] ) / 5; a[6] = 0; a[7] = 255; }
					uint64_t bits = 0; for( int i = 0; i < 6; i++ ) bits |= (uint64_t)blk[2 + i] << ( 8 * i );
					for( int i = 0; i < 16; i++ ) px[i] = ( px[i] & 0x00FFFFFF ) | ( a[( bits >> ( 3 * i ) ) & 7] << 24 );
				}
				for( int i = 0; i < 16; i++ )
				{
					const UINT x = bx * 4 + ( i & 3 ), y = by * 4 + ( i >> 2 );
					if( x < w && y < h ) d[(size_t)y * w + x] = px[i];
				}
			}
		return;
	}
	for( UINT y = 0; y < h; y++ )
	{
		const BYTE *s = src + (size_t)y * nPitch;
		uint32_t *o = d + (size_t)y * w;
		for( UINT x = 0; x < w; x++ )
		{
			switch( (DWORD)f )
			{
			case D3DFMT_A8R8G8B8: o[x] = _Rgba( s[x * 4 + 2], s[x * 4 + 1], s[x * 4 + 0], s[x * 4 + 3] ); break;
			case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5:
			{
				const uint32_t v = (uint32_t)( s[x * 2] | ( s[x * 2 + 1] << 8 ) );
				o[x] = _Rgba( _Expand( ( v >> 10 ) & 31, 5 ), _Expand( ( v >> 5 ) & 31, 5 ), _Expand( v & 31, 5 ), f == D3DFMT_X1R5G5B5 ? 255 : ( v & 0x8000 ) ? 255 : 0 );
				break;
			}
			case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
			{
				const uint32_t v = (uint32_t)( s[x * 2] | ( s[x * 2 + 1] << 8 ) );
				o[x] = _Rgba( ( ( v >> 8 ) & 15 ) * 17, ( ( v >> 4 ) & 15 ) * 17, ( v & 15 ) * 17, f == D3DFMT_X4R4G4B4 ? 255 : ( v >> 12 ) * 17 );
				break;
			}
			case D3DFMT_A8: o[x] = _Rgba( 0, 0, 0, s[x] ); break;
			case D3DFMT_L8: o[x] = _Rgba( s[x], s[x], s[x], 255 ); break;
			case D3DFMT_A8L8: o[x] = _Rgba( s[x * 2], s[x * 2], s[x * 2], s[x * 2 + 1] ); break;
			case D3DFMT_A4L4: { const uint32_t l = ( s[x] & 15 ) * 17; o[x] = _Rgba( l, l, l, ( s[x] >> 4 ) * 17 ); break; }
			case D3DFMT_V8U8: o[x] = _Rgba( s[x * 2] ^ 0x80, s[x * 2 + 1] ^ 0x80, 255, 255 ); break;
			case D3DFMT_X8L8V8U8: o[x] = _Rgba( s[x * 4] ^ 0x80, s[x * 4 + 1] ^ 0x80, s[x * 4 + 2], 255 ); break;
			case D3DFMT_Q8W8V8U8: o[x] = _Rgba( s[x * 4] ^ 0x80, s[x * 4 + 1] ^ 0x80, s[x * 4 + 2] ^ 0x80, s[x * 4 + 3] ^ 0x80 ); break;
			case D3DFMT_L6V5U5:
			{
				const uint32_t v = (uint32_t)( s[x * 2] | ( s[x * 2 + 1] << 8 ) );
				const int u5 = (int)( ( v & 31 ) ^ 16 ), v5 = (int)( ( ( v >> 5 ) & 31 ) ^ 16 );		// biased 5-bit
				o[x] = _Rgba( (uint32_t)( u5 * 255 / 31 ), (uint32_t)( v5 * 255 / 31 ), _Expand( v >> 10, 6 ), 255 );
				break;
			}
			case D3DFMT_X8R8G8B8: default: o[x] = _Rgba( s[x * 4 + 2], s[x * 4 + 1], s[x * 4 + 0], 255 ); break;
			}
		}
	}
}

// ---------------------------------------------------------------------------
// GL objects hung off the core's resources
// ---------------------------------------------------------------------------
void _ForgetTexture( GLuint id );
void _ForgetRenderbuffer( GLuint id );

struct GLTex;
std::map<GLuint, GLTex *> g_Textures;		// every live GL texture (sampler cache invalidation)

struct GLTex : GpuObject
{
	GLuint id = 0;
	GLenum target = GL_TEXTURE_2D;
	UINT nLevels = 1;
	std::vector<uint32_t> aVersions;	// per face * level: the CPU version last uploaded
	DWORD aSamp[14];
	bool bSampInit = false;
	bool bAllocated = false;
	~GLTex() override { if( id ) { g_Textures.erase( id ); _ForgetTexture( id ); glDeleteTextures_( 1, &id ); } }
};

struct GLRb : GpuObject
{
	GLuint id = 0;
	~GLRb() override { if( id ) { _ForgetRenderbuffer( id ); glDeleteRenderbuffers_( 1, &id ); } }
};

struct GLBuf : GpuObject
{
	GLuint id = 0;
	size_t nSize = 0;
	~GLBuf() override { if( id ) glDeleteBuffers_( 1, &id ); }
};

struct Program
{
	GLuint id = 0;
	GLint locVSC = -1, locPSC = -1, locBgra = -1, locPosfix = -1, locAlpha = -1, locBump = -1, locTFactor = -1;
	GLint locWvp = -1, locWv = -1, locVp = -1, locTexm = -1, locPointScale = -1, locStageConst = -1, locPointInfo = -1;
	uint32_t nVSConstVer = 0, nPSConstVer = 0;
	bool bVSWritesPsize = false;
};

// One attribute source for a draw.
struct VertexElem { int nReg; int nStream; UINT nOffset; BYTE nType; };

// ---------------------------------------------------------------------------
// The device
// ---------------------------------------------------------------------------
class GLDevice : public StateDevice {
public:
	std::map<std::string, Program> programs;
	std::unordered_map<uint64_t, Program *> fastPrograms;	// translated VS + PS: (vs id, ps id, cube, signed)
	std::map<std::string, GLuint> shaders;				// compiled stage objects by key
	std::map<std::string, std::string> shaderErrors;
	std::map<uint64_t, GLuint> fbos;					// (texture id, target, level) x renderbuffer -> FBO
	GLuint nStreamVB = 0, nStreamIB = 0, nQuadVB = 0;
	GLuint nBlitProgram = 0; GLint nBlitLocTex = -1;
	std::string vsPrelude, fsPrelude;	// #version and the GLSL 1.x -> 3.30 core mapping
	bool bES, bCore;
	int nDrawableW = 0, nDrawableH = 0;
	uint32_t nCurAttribMask = 0;
	GLuint nCurProgram = ~0u, nCurFbo = ~0u, nCurArrayBuffer = ~0u, nCurElementBuffer = ~0u;
	// render state cache (invalidated by Clear and Present)
	struct Cache
	{
		int blend = -1, depthTest = -1, depthMask = -1, cull = -1, scissor = -1, polyOffset = -1;
		GLenum srcBlend = 0, dstBlend = 0, blendOp = 0, depthFunc = 0, cullFace = 0;
		DWORD colorMask = ~0u;
		float offsetFactor = -1e30f, offsetUnits = -1e30f;
		D3DVIEWPORT9 vp = { ~0u, ~0u, ~0u, ~0u, -1.0f, -1.0f };
		RECT scissorRect = { -1, -1, -1, -1 };
	} cache;
	GLuint anBoundTex[8] = {};
	GLenum anBoundTarget[8] = {};
	int nActiveUnit = -1;

	GLDevice( IDirect3D9 *p, const D3DPRESENT_PARAMETERS *pPP ) : StateDevice( p, pPP )
	{
		bES = g_pPlat->bGLES;
		// A core profile context (the PS5's ps5-opengl) has no attribute/varying/texture2D/gl_FragColor:
		// the shaders keep their GLSL 1.x spelling and the prelude maps it onto GLSL 3.30.
		GLint nProfile = 0;
		if( !bES ) { glGetIntegerv_( GL_CONTEXT_PROFILE_MASK, &nProfile ); while( glGetError_() != GL_NO_ERROR ) {} }
		bCore = ( nProfile & GL_CONTEXT_CORE_PROFILE_BIT ) != 0;
		if( bES ) vsPrelude = fsPrelude = "#version 100\nprecision highp float;\nprecision highp int;\n";
		else if( bCore )
		{
			vsPrelude = "#version 330 core\n#define attribute in\n#define varying out\n";
			fsPrelude = "#version 330 core\n#define varying in\n#define texture2D texture\n#define textureCube texture\n"
						"out vec4 d3d_fragOut;\n#define gl_FragColor d3d_fragOut\n";
		}
		else vsPrelude = fsPrelude = "#version 120\n";
		glGenBuffers_( 1, &nStreamVB );
		glGenBuffers_( 1, &nStreamIB );
		if( glGenVertexArrays_ && glBindVertexArray_ ) { GLuint vao; glGenVertexArrays_( 1, &vao ); glBindVertexArray_( vao ); }
		if( !bES )
		{
			glEnable_( GL_VERTEX_PROGRAM_POINT_SIZE );
			if( !bCore ) glEnable_( GL_POINT_SPRITE );		// always on in a core profile
			while( glGetError_() != GL_NO_ERROR ) {}
		}
		glDisable_( GL_DITHER );
		glPixelStorei_( GL_UNPACK_ALIGNMENT, 1 );
		glPixelStorei_( GL_PACK_ALIGNMENT, 1 );
		g_pDevice = this;
		EnsureSurface( pBack );
		if( pDepth ) EnsureSurface( pDepth );
	}
	~GLDevice() override { if( g_pDevice == this ) g_pDevice = nullptr; }

	void CreateBuffers( const D3DPRESENT_PARAMETERS *pPP ) override
	{
		D3DPRESENT_PARAMETERS p = *pPP;
		if( !p.BackBufferWidth ) p.BackBufferWidth = 640;
		if( !p.BackBufferHeight ) p.BackBufferHeight = 480;
		g_pPlat->pfnMakeContext( (int)p.BackBufferWidth, (int)p.BackBufferHeight, p.Windowed != FALSE );
		StateDevice::CreateBuffers( pPP );
		if( g_pDevice == this ) { EnsureSurface( pBack ); if( pDepth ) EnsureSurface( pDepth ); }
		InvalidateCache();
	}

	void InvalidateCache()
	{
		cache = Cache();
		nCurProgram = nCurFbo = nCurArrayBuffer = nCurElementBuffer = ~0u;
		for( auto &t : anBoundTex ) t = ~0u;
		nActiveUnit = -1;
	}

	void ForgetTexture( GLuint id )
	{
		for( auto it = fbos.begin(); it != fbos.end(); )
			if( (GLuint)( it->first >> 32 ) == id ) { if( nCurFbo == it->second ) nCurFbo = ~0u; glDeleteFramebuffers_( 1, &it->second ); it = fbos.erase( it ); }
			else ++it;
		for( int i = 0; i < 8; i++ ) if( anBoundTex[i] == id ) anBoundTex[i] = ~0u;
	}
	void ForgetRenderbuffer( GLuint id )
	{
		for( auto it = fbos.begin(); it != fbos.end(); )
			if( ( it->first & 0xFFFFF ) == id ) { if( nCurFbo == it->second ) nCurFbo = ~0u; glDeleteFramebuffers_( 1, &it->second ); it = fbos.erase( it ); }
			else ++it;
	}

	// ---- textures ----------------------------------------------------------
	void BindUnit( int nUnit, GLenum target, GLuint id )
	{
		if( anBoundTex[nUnit] == id && anBoundTarget[nUnit] == target ) return;
		if( nActiveUnit != nUnit ) { glActiveTexture_( GL_TEXTURE0 + nUnit ); nActiveUnit = nUnit; }
		glBindTexture_( target, id );
		anBoundTex[nUnit] = id; anBoundTarget[nUnit] = target;
	}

	// Creates / updates the GL texture of a texture, cube texture or standalone render-target surface.
	GLTex *SyncTexture( IUnknown *pRes, int nUnitForUpload = 7 )
	{
		std::vector<MemSurface *> *pFaces = nullptr;
		int nFaces = 1;
		GpuObject **ppGpu = nullptr;
		MemSurface *pSolo = nullptr;
		std::vector<MemSurface *> solo;
		IDirect3DResource9 *r = (IDirect3DResource9 *)pRes;
		const D3DRESOURCETYPE type = r->GetType();
		if( type == D3DRTYPE_TEXTURE ) { MemTexture *t = (MemTexture *)pRes; pFaces = &t->levels; ppGpu = &t->pGpu; }
		else if( type == D3DRTYPE_CUBETEXTURE ) { MemCube *c = (MemCube *)pRes; pFaces = c->faces; nFaces = 6; ppGpu = &c->pGpu; }
		else if( type == D3DRTYPE_SURFACE ) { pSolo = (MemSurface *)pRes; solo.push_back( pSolo ); pFaces = &solo; ppGpu = &pSolo->pGpu; }
		else return nullptr;

		GLTex *g = (GLTex *)*ppGpu;
		MemSurface *s0 = pFaces[0][0];
		if( !g )
		{
			g = new GLTex;
			*ppGpu = g;
			glGenTextures_( 1, &g->id );
			g_Textures[g->id] = g;
			g->target = nFaces == 6 ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
			g->nLevels = (UINT)pFaces[0].size();
			g->aVersions.assign( (size_t)nFaces * g->nLevels, 0 );
		}
		bool bTouched = false;
		for( int face = 0; face < nFaces; face++ )
			for( UINT lvl = 0; lvl < g->nLevels; lvl++ )
			{
				MemSurface *s = pFaces[face][lvl];
				uint32_t &ver = g->aVersions[(size_t)face * g->nLevels + lvl];
				const GLenum tgt = nFaces == 6 ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + face : GL_TEXTURE_2D;
				if( s->bGpuOwned )
				{
					// Render target: allocate once; CPU writes (rare) are uploaded too.
					if( !g->bAllocated || ver != s->nVersion )
					{
						if( !bTouched ) { BindUnit( nUnitForUpload, g->target, g->id ); bTouched = true; }
						const bool b565 = s->desc.Format == D3DFMT_R5G6B5;
						if( !g->bAllocated && ver == 0 && s->nVersion == 1 )
							glTexImage2D_( tgt, (GLint)lvl, b565 ? GL_RGB : GL_RGBA, (GLsizei)s->desc.Width, (GLsizei)s->desc.Height, 0, b565 ? GL_RGB : GL_RGBA, b565 ? GL_UNSIGNED_SHORT_5_6_5 : GL_UNSIGNED_BYTE, nullptr );
						else
							Upload( s, tgt, lvl );
						ver = s->nVersion;
					}
					continue;
				}
				if( ver != s->nVersion )
				{
					if( !bTouched ) { BindUnit( nUnitForUpload, g->target, g->id ); bTouched = true; }
					Upload( s, tgt, lvl, lvl + 1 == g->nLevels );
					ver = s->nVersion;
				}
			}
		if( !g->bAllocated && bTouched && !bES ) glTexParameteri_( g->target, GL_TEXTURE_MAX_LEVEL, (GLint)g->nLevels - 1 );
		if( bTouched ) g->bAllocated = true;
		(void)s0;
		return g;
	}

	// bLast: the texture's smallest level. OpenGL ES 2.0 has no GL_TEXTURE_MAX_LEVEL, so a mip chain
	// that stops before 1x1 would be incomplete (it samples black with a mip filter): below the last
	// D3D level, ES gets the rest of the chain box-filtered here.
	void Upload( MemSurface *s, GLenum tgt, UINT lvl, bool bLast = false )
	{
		static std::vector<BYTE> buf, half;
		GLenum fmt, type;
		_ConvertLevel( s->desc.Format, s->mem.data(), s->nPitch, s->desc.Width, s->desc.Height, buf, &fmt, &type );
		glTexImage2D_( tgt, (GLint)lvl, fmt, (GLsizei)s->desc.Width, (GLsizei)s->desc.Height, 0, fmt, type, buf.data() );
		if( !bES || !bLast || type != GL_UNSIGNED_BYTE ) return;
		UINT w = s->desc.Width, h = s->desc.Height;
		while( w > 1 || h > 1 )
		{
			const UINT nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
			half.resize( (size_t)nw * nh * 4 );
			for( UINT y = 0; y < nh; y++ )
				for( UINT x = 0; x < nw; x++ )
					for( int c = 0; c < 4; c++ )
					{
						const UINT x0 = x * 2 < w ? x * 2 : w - 1, x1 = x * 2 + 1 < w ? x * 2 + 1 : w - 1;
						const UINT y0 = y * 2 < h ? y * 2 : h - 1, y1 = y * 2 + 1 < h ? y * 2 + 1 : h - 1;
						const unsigned sum = buf[( (size_t)y0 * w + x0 ) * 4 + c] + buf[( (size_t)y0 * w + x1 ) * 4 + c] +
							buf[( (size_t)y1 * w + x0 ) * 4 + c] + buf[( (size_t)y1 * w + x1 ) * 4 + c];
						half[( (size_t)y * nw + x ) * 4 + c] = (BYTE)( ( sum + 2 ) / 4 );
					}
			buf.swap( half );
			w = nw; h = nh;
			glTexImage2D_( tgt, (GLint)++lvl, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf.data() );
		}
	}

	void ApplySampler( GLTex *g, int nStage )
	{
		const DWORD *s = aSamp[nStage];
		if( g->bSampInit && !memcmp( g->aSamp, s, sizeof(g->aSamp) ) ) return;
		const DWORD *o = g->aSamp;
		const bool bInit = !g->bSampInit;
		auto Addr = []( DWORD a ) -> GLint
		{
			switch( a ) { case D3DTADDRESS_MIRROR: return GL_MIRRORED_REPEAT; case D3DTADDRESS_CLAMP: case D3DTADDRESS_MIRRORONCE: return GL_CLAMP_TO_EDGE; case D3DTADDRESS_BORDER: return GL_CLAMP_TO_EDGE; default: return GL_REPEAT; }
		};
		if( bInit || o[D3DSAMP_ADDRESSU] != s[D3DSAMP_ADDRESSU] ) glTexParameteri_( g->target, GL_TEXTURE_WRAP_S, Addr( s[D3DSAMP_ADDRESSU] ) );
		if( bInit || o[D3DSAMP_ADDRESSV] != s[D3DSAMP_ADDRESSV] ) glTexParameteri_( g->target, GL_TEXTURE_WRAP_T, Addr( s[D3DSAMP_ADDRESSV] ) );
		if( bInit || o[D3DSAMP_MAGFILTER] != s[D3DSAMP_MAGFILTER] ) glTexParameteri_( g->target, GL_TEXTURE_MAG_FILTER, s[D3DSAMP_MAGFILTER] == D3DTEXF_POINT ? GL_NEAREST : GL_LINEAR );
		if( bInit || o[D3DSAMP_MINFILTER] != s[D3DSAMP_MINFILTER] || o[D3DSAMP_MIPFILTER] != s[D3DSAMP_MIPFILTER] )
		{
			const bool bLin = s[D3DSAMP_MINFILTER] != D3DTEXF_POINT;
			GLint f;
			DWORD mip = s[D3DSAMP_MIPFILTER];
			if( g->nLevels <= 1 ) mip = D3DTEXF_NONE;
			if( mip == D3DTEXF_NONE ) f = bLin ? GL_LINEAR : GL_NEAREST;
			else if( mip == D3DTEXF_POINT ) f = bLin ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST;
			else f = bLin ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR;
			glTexParameteri_( g->target, GL_TEXTURE_MIN_FILTER, f );
		}
		memcpy( g->aSamp, s, sizeof(g->aSamp) );
		g->bSampInit = true;
	}

	// ---- render targets ----------------------------------------------------
	// Makes sure a render-target or depth surface has its GL object.
	void EnsureSurface( MemSurface *s )
	{
		if( !s ) return;
		if( _IsDepthFormat( s->desc.Format ) || ( s->desc.Usage & D3DUSAGE_DEPTHSTENCIL ) )
		{
			if( s->pGpu ) return;
			GLRb *rb = new GLRb;
			glGenRenderbuffers_( 1, &rb->id );
			glBindRenderbuffer_( GL_RENDERBUFFER, rb->id );
			glRenderbufferStorage_( GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (GLsizei)s->desc.Width, (GLsizei)s->desc.Height );
			if( glGetError_() != GL_NO_ERROR )
				glRenderbufferStorage_( GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, (GLsizei)s->desc.Width, (GLsizei)s->desc.Height );
			s->pGpu = rb;
			return;
		}
		if( s->pContainer ) SyncTexture( s->pContainer );
		else SyncTexture( s );
	}

	// GL texture id, target and level of a color surface.
	bool SurfaceTexture( MemSurface *s, GLuint *pId, GLenum *pTarget, GLint *pLevel )
	{
		GLTex *g;
		if( s->pContainer )
		{
			g = SyncTexture( s->pContainer );
			*pTarget = s->pContainer && ((IDirect3DResource9 *)s->pContainer)->GetType() == D3DRTYPE_CUBETEXTURE ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + s->nFace : GL_TEXTURE_2D;
		}
		else
		{
			g = SyncTexture( s );
			*pTarget = GL_TEXTURE_2D;
		}
		if( !g ) return false;
		*pId = g->id; *pLevel = (GLint)s->nLevel;
		return true;
	}

	GLuint FboFor( MemSurface *pColor, MemSurface *pDepthSurf )
	{
		GLuint tex = 0; GLenum target = GL_TEXTURE_2D; GLint level = 0;
		if( pColor && !SurfaceTexture( pColor, &tex, &target, &level ) ) return 0;
		GLuint rb = 0;
		if( pDepthSurf )
		{
			EnsureSurface( pDepthSurf );
			// A depth buffer smaller than the color target cannot be attached (GL requires matching sizes).
			if( pColor && ( pDepthSurf->desc.Width < pColor->desc.Width || pDepthSurf->desc.Height < pColor->desc.Height ) ) rb = 0;
			else rb = ((GLRb *)pDepthSurf->pGpu)->id;
		}
		const uint64_t key = ( (uint64_t)tex << 32 ) | ( (uint64_t)( target - GL_TEXTURE_2D ) << 24 ) | ( (uint64_t)level << 20 ) | rb;
		auto it = fbos.find( key );
		if( it != fbos.end() ) return it->second;
		GLuint fbo;
		glGenFramebuffers_( 1, &fbo );
		glBindFramebuffer_( GL_FRAMEBUFFER, fbo );
		nCurFbo = fbo;
		if( tex ) glFramebufferTexture2D_( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, tex, level );
		if( rb )
		{
			glFramebufferRenderbuffer_( GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb );
			glFramebufferRenderbuffer_( GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb );
			while( glGetError_() != GL_NO_ERROR ) {}		// a depth-only renderbuffer has no stencil
		}
		const GLenum st = glCheckFramebufferStatus_( GL_FRAMEBUFFER );
		if( st != GL_FRAMEBUFFER_COMPLETE )
		{
			char sz[160];
			snprintf( sz, sizeof(sz), "framebuffer incomplete (0x%x): color format %u %ux%u", st, pColor ? (unsigned)pColor->desc.Format : 0u, pColor ? pColor->desc.Width : 0u, pColor ? pColor->desc.Height : 0u );
			_Once( sz );
		}
		fbos[key] = fbo;
		return fbo;
	}

	void BindTarget()
	{
		const GLuint fbo = FboFor( (MemSurface *)pCurRT, (MemSurface *)pCurDepth );
		if( fbo != nCurFbo ) { glBindFramebuffer_( GL_FRAMEBUFFER, fbo ); nCurFbo = fbo; }
		const D3DVIEWPORT9 &v = viewport;
		if( memcmp( &v, &cache.vp, sizeof(v) ) )
		{
			glViewport_( (GLint)v.X, (GLint)v.Y, (GLsizei)v.Width, (GLsizei)v.Height );
			if( glDepthRangef_ ) glDepthRangef_( v.MinZ, v.MaxZ ); else if( glDepthRange_ ) glDepthRange_( v.MinZ, v.MaxZ );
			cache.vp = v;
		}
	}

	void ReadbackSurface( MemSurface *s ) override
	{
		if( !s || _IsDepthFormat( s->desc.Format ) || ( s->desc.Usage & D3DUSAGE_DEPTHSTENCIL ) ) return;
		const GLuint fbo = FboFor( s, nullptr );
		glBindFramebuffer_( GL_FRAMEBUFFER, fbo );
		nCurFbo = fbo;
		const UINT w = s->desc.Width, h = s->desc.Height;
		static std::vector<BYTE> px;
		px.resize( (size_t)w * h * 4 );
		glReadPixels_( 0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, px.data() );
		for( UINT y = 0; y < h; y++ )
		{
			BYTE *d = s->mem.data() + (size_t)y * s->nPitch;
			const BYTE *p = px.data() + (size_t)y * w * 4;
			if( s->desc.Format == D3DFMT_R5G6B5 )
				for( UINT x = 0; x < w; x++ ) { const uint16_t v = (uint16_t)( ( ( p[x * 4] >> 3 ) << 11 ) | ( ( p[x * 4 + 1] >> 2 ) << 5 ) | ( p[x * 4 + 2] >> 3 ) ); d[x * 2] = (BYTE)v; d[x * 2 + 1] = (BYTE)( v >> 8 ); }
			else
				for( UINT x = 0; x < w; x++ ) { d[x * 4] = p[x * 4 + 2]; d[x * 4 + 1] = p[x * 4 + 1]; d[x * 4 + 2] = p[x * 4]; d[x * 4 + 3] = s->desc.Format == D3DFMT_X8R8G8B8 ? 255 : p[x * 4 + 3]; }
		}
		// The CPU copy now matches the GPU: keep the upload logic from sending it back.
		if( GLTex *g = (GLTex *)( s->pContainer ? ( ((IDirect3DResource9 *)s->pContainer)->GetType() == D3DRTYPE_TEXTURE ? ((MemTexture *)s->pContainer)->pGpu : ((MemCube *)s->pContainer)->pGpu ) : s->pGpu ) )
		{
			s->nVersion++;
			const size_t n = (size_t)s->nFace * g->nLevels + s->nLevel;
			if( n < g->aVersions.size() ) g->aVersions[n] = s->nVersion;
		}
	}

	// ---- shaders and programs ---------------------------------------------
	GLuint CompileStage( GLenum type, const std::string &key, const std::string &src )
	{
		auto it = shaders.find( key );
		if( it != shaders.end() ) return it->second;
		if( const char *pszDump = getenv( "MA_PORT_GL_DUMP" ) )
		{
			// Test aid: every program stage as a file (glslangValidator can check them).
			char sz[512];
			snprintf( sz, sizeof(sz), "%s/%03zu.%s", pszDump, shaders.size(), type == GL_VERTEX_SHADER ? "vert" : "frag" );
			if( FILE *f = fopen( sz, "w" ) ) { fprintf( f, "%s", src.c_str() ); fclose( f ); }
		}
		GLuint s = glCreateShader_( type );
		const char *p = src.c_str();
		glShaderSource_( s, 1, &p, nullptr );
		glCompileShader_( s );
		GLint ok = 0;
		glGetShaderiv_( s, GL_COMPILE_STATUS, &ok );
		if( !ok )
		{
			char log[4096] = {};
			glGetShaderInfoLog_( s, sizeof(log), nullptr, log );
			_Log( "shader compile failed (%s):\n%s\n---\n%s\n", key.c_str(), log, src.c_str() );
			glDeleteShader_( s );
			s = 0;
		}
		shaders[key] = s;
		return s;
	}

	// The stage interface (sm1_glsl.h): two colours and four texture coordinates.
	static const char *VaryingDecls() { return "varying vec4 vd0, vd1, vt0, vt1, vt2, vt3;\n"; }

	std::string VSEpilogue( bool bWritesPsize )
	{
		// u_posfix.xy: half-pixel offset; u_pointinfo: point size, minimum, maximum.
		std::string s = "uniform vec4 u_posfix, u_pointinfo;\nvoid main() {\n\tvec4 p; float ps;\n\td3d_vs( p, ps );\n"
			"\tgl_Position = vec4( p.x + u_posfix.x * p.w, -p.y + u_posfix.y * p.w, p.z * 2.0 - p.w, p.w );\n";
		s += bWritesPsize ? "\tgl_PointSize = clamp( ps, u_pointinfo.y, u_pointinfo.z );\n" : "\tgl_PointSize = clamp( u_pointinfo.x, u_pointinfo.y, u_pointinfo.z );\n";
		return s + "}\n";
	}
	static const char *PSEpilogue()
	{
		return "uniform vec4 u_alphatest;\nvoid main() {\n\tvec4 c = clamp( d3d_ps(), 0.0, 1.0 );\n"
			"\tfloat a = floor( c.a * 255.0 + 0.5 ), r = u_alphatest.y, f = u_alphatest.x;\n"
			"\tbool pass = f > 7.5 || ( f > 6.5 ? a >= r : f > 5.5 ? a != r : f > 4.5 ? a > r : f > 3.5 ? a <= r : f > 2.5 ? a == r : f > 1.5 ? a < r : false );\n"
			"\tif( !pass ) discard;\n\tgl_FragColor = c;\n}\n";
	}

	// Fixed-function vertex program for the current FVF / declaration and texture stage state.
	std::string FFVertexKey( const std::vector<VertexElem> &elems, bool bRhw, int nStages, bool *pbPsize )
	{
		uint32_t present = 0;
		for( auto &e : elems ) present |= 1u << e.nReg;
		std::string k = "fv" + std::to_string( present ) + ( bRhw ? "r" : "" );
		for( int i = 0; i < nStages; i++ )
			k += ":" + std::to_string( aTss[i][D3DTSS_TEXCOORDINDEX] ) + "," + std::to_string( aTss[i][D3DTSS_TEXTURETRANSFORMFLAGS] );
		if( aRenderStates[D3DRS_POINTSCALEENABLE] ) k += "ps";
		*pbPsize = true;
		return k;
	}
	std::string FFVertexSource( const std::vector<VertexElem> &elems, bool bRhw, int nStages )
	{
		uint32_t present = 0;
		for( auto &e : elems ) present |= 1u << e.nReg;
		std::string s = "uniform mat4 u_wvp, u_wv;\nuniform mat4 u_texm[8];\nuniform vec4 u_vp;\nuniform vec4 u_bgra[4];\nuniform vec4 u_pointscale;\n";
		s += VaryingDecls();
		for( int i = 0; i < 16; i++ ) if( present & ( 1u << i ) ) s += "attribute vec4 d3d_in" + std::to_string( i ) + ";\n";
		s += "void d3d_vs( out vec4 d3d_pos, out float d3d_psize ) {\n";
		auto In = [&]( int r ) -> std::string
		{
			char sz[128];
			snprintf( sz, sizeof(sz), "mix(d3d_in%d, d3d_in%d.zyxw, u_bgra[%d].%c)", r, r, r / 4, "xyzw"[r % 4] );
			return sz;
		};
		s += "\tvec4 pos = " + std::string( ( present & 1 ) ? "d3d_in0" : "vec4(0.0, 0.0, 0.0, 1.0)" ) + ";\n";
		if( bRhw )
			s += "\tfloat w = pos.w == 0.0 ? 1.0 : 1.0 / pos.w;\n"
				 "\td3d_pos = vec4( ( pos.x - u_vp.x ) / u_vp.z * 2.0 - 1.0, 1.0 - ( pos.y - u_vp.y ) / u_vp.w * 2.0, pos.z, 1.0 ) * w;\n";
		else
			s += "\tpos = vec4( pos.xyz, 1.0 );\n\td3d_pos = u_wvp * pos;\n";
		s += "\tvec3 nrm = " + std::string( ( present & 8 ) ? "normalize( ( u_wv * vec4( d3d_in3.xyz, 0.0 ) ).xyz )" : "vec3( 0.0, 0.0, 1.0 )" ) + ";\n";
		s += "\tvd0 = " + std::string( ( present & 32 ) ? In( 5 ) : "vec4( 1.0 )" ) + ";\n";
		s += "\tvd1 = " + std::string( ( present & 64 ) ? In( 6 ) : "vec4( 0.0 )" ) + ";\n";
		s += "\tvt0 = vec4( 0.0 ); vt1 = vec4( 0.0 ); vt2 = vec4( 0.0 ); vt3 = vec4( 0.0 );\n";
		if( nStages > 4 ) nStages = 4;		// four texture coordinates in the interface
		for( int i = 0; i < nStages; i++ )
		{
			const DWORD tci = aTss[i][D3DTSS_TEXCOORDINDEX];
			const DWORD gen = tci & 0xFFFF0000, idx = tci & 7;
			std::string tc;
			if( gen == D3DTSS_TCI_CAMERASPACEPOSITION ) tc = "( u_wv * pos )";
			else if( gen == D3DTSS_TCI_CAMERASPACENORMAL ) tc = "vec4( nrm, 1.0 )";
			else if( gen == D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR ) tc = "vec4( reflect( normalize( ( u_wv * pos ).xyz ), nrm ), 1.0 )";
			else tc = ( present & ( 1u << ( 7 + idx ) ) ) ? "d3d_in" + std::to_string( 7 + idx ) : "vec4( 0.0, 0.0, 0.0, 1.0 )";
			const DWORD ttf = aTss[i][D3DTSS_TEXTURETRANSFORMFLAGS];
			if( ( ttf & 0xFF ) != D3DTTFF_DISABLE ) tc = "( u_texm[" + std::to_string( i ) + "] * " + tc + " )";
			s += "\tvt" + std::to_string( i ) + " = " + tc + ";\n";
		}
		if( aRenderStates[D3DRS_POINTSCALEENABLE] )
			s += "\tfloat d = length( ( u_wv * pos ).xyz );\n"
				 "\td3d_psize = u_vp.w * u_pointscale.x * sqrt( 1.0 / ( u_pointscale.y + u_pointscale.z * d + u_pointscale.w * d * d ) );\n";
		else
			s += "\td3d_psize = u_pointscale.x;\n";
		s += "}\n";
		return s;
	}

	// Fixed-function pixel program for the texture stage state.
	int FFStageCount()
	{
		int n = 0;
		while( n < 8 && aTss[n][D3DTSS_COLOROP] != D3DTOP_DISABLE ) n++;
		return n;
	}
	std::string FFPixelKey( int nStages, bool bSprite )
	{
		std::string k = "fp";
		for( int i = 0; i < nStages; i++ )
		{
			const DWORD *t = aTss[i];
			char sz[160];
			const IDirect3DBaseTexture9 *tex = apTex[i];
			const int kind = !tex ? 0 : ((IDirect3DBaseTexture9 *)tex)->GetType() == D3DRTYPE_CUBETEXTURE ? 2 : 1;
			snprintf( sz, sizeof(sz), "|%lx,%lx,%lx,%lx,%lx,%lx,%lx,%lx,%lx,%d,%lx", (unsigned long)t[D3DTSS_COLOROP], (unsigned long)t[D3DTSS_COLORARG1], (unsigned long)t[D3DTSS_COLORARG2], (unsigned long)t[D3DTSS_COLORARG0],
				(unsigned long)t[D3DTSS_ALPHAOP], (unsigned long)t[D3DTSS_ALPHAARG1], (unsigned long)t[D3DTSS_ALPHAARG2], (unsigned long)t[D3DTSS_ALPHAARG0], (unsigned long)t[D3DTSS_RESULTARG], kind,
				(unsigned long)t[D3DTSS_TEXTURETRANSFORMFLAGS] );
			k += sz;
		}
		if( aRenderStates[D3DRS_SPECULARENABLE] ) k += "s";
		if( bSprite ) k += "p";
		return k;
	}
	std::string FFPixelSource( int nStages, bool bSprite )
	{
		std::string s = "uniform vec4 u_tfactor;\nuniform vec4 u_stageconst[8];\n";
		for( int i = 0; i < nStages; i++ )
		{
			const bool bCube = apTex[i] && apTex[i]->GetType() == D3DRTYPE_CUBETEXTURE;
			s += std::string( "uniform " ) + ( bCube ? "samplerCube" : "sampler2D" ) + " s" + std::to_string( i ) + ";\n";
		}
		s += VaryingDecls();
		s += "vec4 d3d_ps() {\n\tvec4 cur = vd0, tmp = vec4( 0.0 ), tex = vec4( 1.0 );\n";
		auto Arg = [&]( DWORD a, int i ) -> std::string
		{
			std::string b;
			switch( a & D3DTA_SELECTMASK )
			{
			case D3DTA_DIFFUSE: b = "vd0"; break;
			case D3DTA_CURRENT: b = "cur"; break;
			case D3DTA_TEXTURE: b = "tex"; break;
			case D3DTA_TFACTOR: b = "u_tfactor"; break;
			case D3DTA_SPECULAR: b = "vd1"; break;
			case D3DTA_TEMP: b = "tmp"; break;
			case D3DTA_CONSTANT: b = "u_stageconst[" + std::to_string( i ) + "]"; break;
			default: b = "cur"; break;
			}
			if( a & D3DTA_ALPHAREPLICATE ) b = "vec4( " + b + ".a )";
			if( a & D3DTA_COMPLEMENT ) b = "( 1.0 - " + b + " )";
			return b;
		};
		auto Op = [&]( DWORD op, const std::string &a1, const std::string &a2, const std::string &a0 ) -> std::string
		{
			switch( op )
			{
			case D3DTOP_SELECTARG1: return a1;
			case D3DTOP_SELECTARG2: return a2;
			case D3DTOP_MODULATE: return a1 + " * " + a2;
			case D3DTOP_MODULATE2X: return "( " + a1 + " * " + a2 + " ) * 2.0";
			case D3DTOP_MODULATE4X: return "( " + a1 + " * " + a2 + " ) * 4.0";
			case D3DTOP_ADD: return a1 + " + " + a2;
			case D3DTOP_ADDSIGNED: return a1 + " + " + a2 + " - 0.5";
			case D3DTOP_ADDSIGNED2X: return "( " + a1 + " + " + a2 + " - 0.5 ) * 2.0";
			case D3DTOP_SUBTRACT: return a1 + " - " + a2;
			case D3DTOP_ADDSMOOTH: return a1 + " + " + a2 + " - " + a1 + " * " + a2;
			case D3DTOP_BLENDDIFFUSEALPHA: return "mix( " + a2 + ", " + a1 + ", vd0.a )";
			case D3DTOP_BLENDTEXTUREALPHA: return "mix( " + a2 + ", " + a1 + ", tex.a )";
			case D3DTOP_BLENDFACTORALPHA: return "mix( " + a2 + ", " + a1 + ", u_tfactor.a )";
			case D3DTOP_BLENDTEXTUREALPHAPM: return a1 + " + " + a2 + " * ( 1.0 - tex.a )";
			case D3DTOP_BLENDCURRENTALPHA: return "mix( " + a2 + ", " + a1 + ", cur.a )";
			case D3DTOP_MODULATEALPHA_ADDCOLOR: return a1 + " + vec4( " + a1 + ".a ) * " + a2;
			case D3DTOP_MODULATECOLOR_ADDALPHA: return a1 + " * " + a2 + " + vec4( " + a1 + ".a )";
			case D3DTOP_MODULATEINVALPHA_ADDCOLOR: return "vec4( 1.0 - " + a1 + ".a ) * " + a2 + " + " + a1;
			case D3DTOP_MODULATEINVCOLOR_ADDALPHA: return "( 1.0 - " + a1 + " ) * " + a2 + " + vec4( " + a1 + ".a )";
			case D3DTOP_DOTPRODUCT3: return "vec4( dot( ( " + a1 + ".rgb - 0.5 ) * 2.0, ( " + a2 + ".rgb - 0.5 ) * 2.0 ) )";
			case D3DTOP_MULTIPLYADD: return a0 + " + " + a1 + " * " + a2;
			case D3DTOP_LERP: return "mix( " + a2 + ", " + a1 + ", " + a0 + " )";
			default:
				_Once( "fixed-function texture op " + std::to_string( op ) + " is not implemented" );
				return a1;
			}
		};
		for( int i = 0; i < nStages; i++ )
		{
			const DWORD *t = aTss[i];
			const std::string si = std::to_string( i );
			if( apTex[i] )
			{
				const bool bCube = apTex[i]->GetType() == D3DRTYPE_CUBETEXTURE;
				const DWORD ttf = t[D3DTSS_TEXTURETRANSFORMFLAGS];
				std::string coord = bSprite ? "vec4( gl_PointCoord.x, 1.0 - gl_PointCoord.y, 0.0, 1.0 )" : i < 4 ? "vt" + si : "vec4( 0.0 )";
				if( i >= 4 ) _Once( "fixed-function stage 5+ has no texture coordinates" );
				if( bCube ) s += "\ttex = textureCube( s" + si + ", " + coord + ".xyz );\n";
				else if( ttf & D3DTTFF_PROJECTED )
				{
					const DWORD n = ttf & 0xFF;
					const char *q = n == 2 ? "y" : n == 3 ? "z" : "w";
					s += "\ttex = texture2D( s" + si + ", " + coord + ".xy / " + coord + "." + q + " );\n";
				}
				else s += "\ttex = texture2D( s" + si + ", " + coord + ".xy );\n";
			}
			else s += "\ttex = vec4( 1.0 );\n";
			const std::string c = Op( t[D3DTSS_COLOROP], Arg( t[D3DTSS_COLORARG1], i ), Arg( t[D3DTSS_COLORARG2], i ), Arg( t[D3DTSS_COLORARG0], i ) );
			const DWORD aop = t[D3DTSS_ALPHAOP] == D3DTOP_DISABLE ? D3DTOP_SELECTARG2 : t[D3DTSS_ALPHAOP];
			const std::string a = aop == D3DTOP_DISABLE ? "cur" : Op( aop, Arg( t[D3DTSS_ALPHAARG1], i ), Arg( t[D3DTSS_ALPHAARG2], i ), Arg( t[D3DTSS_ALPHAARG0], i ) );
			const std::string dst = ( t[D3DTSS_RESULTARG] & D3DTA_SELECTMASK ) == D3DTA_TEMP ? "tmp" : "cur";
			s += "\t{ vec4 c = clamp( " + c + ", 0.0, 1.0 ); vec4 a = clamp( " + a + ", 0.0, 1.0 ); " + dst + " = vec4( c.rgb, a.a ); }\n";
		}
		if( aRenderStates[D3DRS_SPECULARENABLE] ) s += "\tcur.rgb += vd1.rgb;\n";
		s += "\treturn cur;\n}\n";
		return s;
	}

	Program *GetProgram( const std::vector<VertexElem> &elems, bool bRhw, bool bSprite )
	{
		uint64_t nFastKey = 0;
		if( pVS && pPS )
		{
			// Most draws: both stages translated; the program depends only on the shaders and the
			// kind (2D / cube, signed) of the textures bound to stages 0-3.
			uint32_t nKinds = 0;
			for( int i = 0; i < 4; i++ )
				if( apTex[i] )
				{
					const bool bCube = apTex[i]->GetType() == D3DRTYPE_CUBETEXTURE;
					D3DSURFACE_DESC d = {};
					if( bCube ) ((MemCube *)apTex[i])->GetLevelDesc( 0, &d ); else if( apTex[i]->GetType() == D3DRTYPE_TEXTURE ) ((MemTexture *)apTex[i])->GetLevelDesc( 0, &d );
					nKinds |= ( bCube ? 1u : 0u ) << i;
					nKinds |= ( _IsSignedFormat( d.Format ) ? 1u : 0u ) << ( i + 4 );
				}
			nFastKey = ( (uint64_t)(uint32_t)pVS->nId << 40 ) | ( (uint64_t)(uint32_t)pPS->nId << 8 ) | nKinds;
			auto it = fastPrograms.find( nFastKey );
			if( it != fastPrograms.end() ) return it->second;
		}
		Program *pr = GetProgramSlow( elems, bRhw, bSprite );
		if( nFastKey ) fastPrograms[nFastKey] = pr;
		return pr;
	}

	Program *GetProgramSlow( const std::vector<VertexElem> &elems, bool bRhw, bool bSprite )
	{
		std::string vsKey, psKey, vsSrc, psSrc;
		bool bWritesPsize = false;
		const int nFFStages = pPS ? 0 : FFStageCount();
		uint32_t nCube = 0, nSigned = 0;
		if( pPS )
		{
			for( int i = 0; i < 4; i++ )
				if( apTex[i] )
				{
					if( apTex[i]->GetType() == D3DRTYPE_CUBETEXTURE ) nCube |= 1u << i;
					D3DSURFACE_DESC d = {};
					if( apTex[i]->GetType() == D3DRTYPE_TEXTURE ) ((MemTexture *)apTex[i])->GetLevelDesc( 0, &d );
					else if( apTex[i]->GetType() == D3DRTYPE_CUBETEXTURE ) ((MemCube *)apTex[i])->GetLevelDesc( 0, &d );
					if( _IsSignedFormat( d.Format ) ) nSigned |= 1u << i;
				}
			psKey = "p" + std::to_string( pPS->nId ) + ":" + std::to_string( nCube ) + ":" + std::to_string( nSigned );
		}
		else psKey = FFPixelKey( nFFStages, bSprite );
		if( pVS ) vsKey = "v" + std::to_string( pVS->nId );
		else vsKey = FFVertexKey( elems, bRhw, pPS ? 8 : std::max( nFFStages, 1 ), &bWritesPsize );

		const std::string key = vsKey + "|" + psKey;
		auto it = programs.find( key );
		if( it != programs.end() ) return it->second.id ? &it->second : nullptr;

		Program &pr = programs[key];
		Sm1Info info;
		std::string err;
		if( pVS )
		{
			if( !sm1_Translate( (const uint32_t *)pVS->code.data(), 0, 0, &vsSrc, &info, &err ) ) { _Log( "vertex shader %d: %s\n", pVS->nId, err.c_str() ); return nullptr; }
			bWritesPsize = info.bWritesPointSize;
		}
		else vsSrc = FFVertexSource( elems, bRhw, pPS ? 8 : std::max( nFFStages, 1 ) );
		if( pPS )
		{
			if( !sm1_Translate( (const uint32_t *)pPS->code.data(), nCube, nSigned, &psSrc, &info, &err ) ) { _Log( "pixel shader %d: %s\n", pPS->nId, err.c_str() ); return nullptr; }
		}
		else psSrc = FFPixelSource( nFFStages, bSprite );

		const GLuint vs = CompileStage( GL_VERTEX_SHADER, vsKey, vsPrelude + vsSrc + VSEpilogue( bWritesPsize ) );
		const GLuint ps = CompileStage( GL_FRAGMENT_SHADER, psKey, fsPrelude + psSrc + PSEpilogue() );
		if( !vs || !ps ) return nullptr;
		const GLuint prog = glCreateProgram_();
		glAttachShader_( prog, vs );
		glAttachShader_( prog, ps );
		for( int i = 0; i < 16; i++ ) { char sz[16]; snprintf( sz, sizeof(sz), "d3d_in%d", i ); glBindAttribLocation_( prog, (GLuint)i, sz ); }
		glLinkProgram_( prog );
		GLint ok = 0;
		glGetProgramiv_( prog, GL_LINK_STATUS, &ok );
		if( !ok )
		{
			char log[4096] = {};
			glGetProgramInfoLog_( prog, sizeof(log), nullptr, log );
			_Log( "program link failed (%s): %s\n", key.c_str(), log );
			glDeleteProgram_( prog );
			return nullptr;
		}
		pr.id = prog;
		pr.bVSWritesPsize = bWritesPsize;
		glUseProgram_( prog );
		nCurProgram = prog;
		pr.locVSC = glGetUniformLocation_( prog, "vc" );
		pr.locPSC = glGetUniformLocation_( prog, "pc" );
		pr.locPointInfo = glGetUniformLocation_( prog, "u_pointinfo" );
		pr.locBgra = glGetUniformLocation_( prog, "u_bgra" );
		pr.locPosfix = glGetUniformLocation_( prog, "u_posfix" );
		pr.locAlpha = glGetUniformLocation_( prog, "u_alphatest" );
		pr.locBump = glGetUniformLocation_( prog, "u_bumpmat" );
		pr.locTFactor = glGetUniformLocation_( prog, "u_tfactor" );
		pr.locStageConst = glGetUniformLocation_( prog, "u_stageconst" );
		pr.locWvp = glGetUniformLocation_( prog, "u_wvp" );
		pr.locWv = glGetUniformLocation_( prog, "u_wv" );
		pr.locVp = glGetUniformLocation_( prog, "u_vp" );
		pr.locTexm = glGetUniformLocation_( prog, "u_texm" );
		pr.locPointScale = glGetUniformLocation_( prog, "u_pointscale" );
		for( int i = 0; i < 8; i++ ) { char sz[8]; snprintf( sz, sizeof(sz), "s%d", i ); const GLint l = glGetUniformLocation_( prog, sz ); if( l >= 0 ) glUniform1i_( l, i ); }
		return &pr;
	}

	// ---- vertex input -------------------------------------------------------
	static int UsageToReg( BYTE usage, BYTE index )
	{
		switch( usage )
		{
		case D3DDECLUSAGE_POSITION: return index == 0 ? 0 : index == 1 ? 15 : -1;
		case D3DDECLUSAGE_POSITIONT: return 0;
		case D3DDECLUSAGE_BLENDWEIGHT: return 1;
		case D3DDECLUSAGE_BLENDINDICES: return 2;
		case D3DDECLUSAGE_NORMAL: return 3;
		case D3DDECLUSAGE_PSIZE: return 4;
		case D3DDECLUSAGE_COLOR: return index < 2 ? 5 + index : -1;
		case D3DDECLUSAGE_TEXCOORD: return index < 8 ? 7 + index : -1;
		default: return -1;
		}
	}

	// Elements of an FVF (stream 0). Returns the stride.
	static UINT FvfElems( DWORD fvf, std::vector<VertexElem> &out, bool *pbRhw )
	{
		UINT off = 0;
		*pbRhw = false;
		switch( fvf & D3DFVF_POSITION_MASK )
		{
		case D3DFVF_XYZ: out.push_back( { 0, 0, off, D3DDECLTYPE_FLOAT3 } ); off += 12; break;
		case D3DFVF_XYZRHW: out.push_back( { 0, 0, off, D3DDECLTYPE_FLOAT4 } ); off += 16; *pbRhw = true; break;
		case D3DFVF_XYZW: out.push_back( { 0, 0, off, D3DDECLTYPE_FLOAT4 } ); off += 16; break;
		case D3DFVF_XYZB1: case D3DFVF_XYZB2: case D3DFVF_XYZB3: case D3DFVF_XYZB4: case D3DFVF_XYZB5:
		{
			out.push_back( { 0, 0, off, D3DDECLTYPE_FLOAT3 } ); off += 12;
			const int nB = (int)( ( ( fvf & D3DFVF_POSITION_MASK ) - D3DFVF_XYZB1 ) / 2 ) + 1;
			int nWeights = nB;
			if( fvf & ( D3DFVF_LASTBETA_UBYTE4 | D3DFVF_LASTBETA_D3DCOLOR ) ) nWeights--;
			if( nWeights > 0 ) out.push_back( { 1, 0, off, (BYTE)( D3DDECLTYPE_FLOAT1 + nWeights - 1 ) } );
			off += (UINT)nWeights * 4;
			if( fvf & ( D3DFVF_LASTBETA_UBYTE4 | D3DFVF_LASTBETA_D3DCOLOR ) ) { out.push_back( { 2, 0, off, (BYTE)( ( fvf & D3DFVF_LASTBETA_UBYTE4 ) ? D3DDECLTYPE_UBYTE4 : D3DDECLTYPE_D3DCOLOR ) } ); off += 4; }
			break;
		}
		default: break;
		}
		if( fvf & D3DFVF_NORMAL ) { out.push_back( { 3, 0, off, D3DDECLTYPE_FLOAT3 } ); off += 12; }
		if( fvf & D3DFVF_PSIZE ) { out.push_back( { 4, 0, off, D3DDECLTYPE_FLOAT1 } ); off += 4; }
		if( fvf & D3DFVF_DIFFUSE ) { out.push_back( { 5, 0, off, D3DDECLTYPE_D3DCOLOR } ); off += 4; }
		if( fvf & D3DFVF_SPECULAR ) { out.push_back( { 6, 0, off, D3DDECLTYPE_D3DCOLOR } ); off += 4; }
		const UINT nTex = ( fvf & D3DFVF_TEXCOUNT_MASK ) >> D3DFVF_TEXCOUNT_SHIFT;
		for( UINT i = 0; i < nTex && i < 8; i++ )
		{
			const DWORD sz = ( fvf >> ( 16 + i * 2 ) ) & 3;
			const int n = sz == D3DFVF_TEXTUREFORMAT1 ? 1 : sz == D3DFVF_TEXTUREFORMAT3 ? 3 : sz == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
			out.push_back( { (int)( 7 + i ), 0, off, (BYTE)( D3DDECLTYPE_FLOAT1 + n - 1 ) } );
			off += (UINT)n * 4;
		}
		return off;
	}

	void GetElems( std::vector<VertexElem> &elems, bool *pbRhw, UINT *pnFvfStride )
	{
		*pbRhw = false;
		*pnFvfStride = 0;
		if( pDecl )
		{
			for( auto &e : pDecl->elems )
			{
				const int r = UsageToReg( e.Usage, e.UsageIndex );
				if( r < 0 ) { _Once( "vertex element usage " + std::to_string( e.Usage ) + "." + std::to_string( e.UsageIndex ) + " has no input register" ); continue; }
				if( e.Usage == D3DDECLUSAGE_POSITIONT ) *pbRhw = true;
				elems.push_back( { r, e.Stream, e.Offset, e.Type } );
			}
		}
		else *pnFvfStride = FvfElems( nFvf, elems, pbRhw );
	}

	static void TypeInfo( BYTE t, GLint *pn, GLenum *pType, GLboolean *pNorm, bool *pbBgra )
	{
		*pbBgra = false; *pNorm = GL_FALSE;
		switch( t )
		{
		case D3DDECLTYPE_FLOAT1: *pn = 1; *pType = GL_FLOAT; break;
		case D3DDECLTYPE_FLOAT2: *pn = 2; *pType = GL_FLOAT; break;
		case D3DDECLTYPE_FLOAT3: *pn = 3; *pType = GL_FLOAT; break;
		case D3DDECLTYPE_FLOAT4: *pn = 4; *pType = GL_FLOAT; break;
		case D3DDECLTYPE_D3DCOLOR: *pn = 4; *pType = GL_UNSIGNED_BYTE; *pNorm = GL_TRUE; *pbBgra = true; break;
		case D3DDECLTYPE_UBYTE4: *pn = 4; *pType = GL_UNSIGNED_BYTE; break;
		case D3DDECLTYPE_UBYTE4N: *pn = 4; *pType = GL_UNSIGNED_BYTE; *pNorm = GL_TRUE; break;
		case D3DDECLTYPE_SHORT2: *pn = 2; *pType = GL_SHORT; break;
		case D3DDECLTYPE_SHORT4: *pn = 4; *pType = GL_SHORT; break;
		case D3DDECLTYPE_SHORT2N: *pn = 2; *pType = GL_SHORT; *pNorm = GL_TRUE; break;
		case D3DDECLTYPE_SHORT4N: *pn = 4; *pType = GL_SHORT; *pNorm = GL_TRUE; break;
		case D3DDECLTYPE_USHORT2N: *pn = 2; *pType = GL_UNSIGNED_SHORT; *pNorm = GL_TRUE; break;
		case D3DDECLTYPE_USHORT4N: *pn = 4; *pType = GL_UNSIGNED_SHORT; *pNorm = GL_TRUE; break;
		default: *pn = 4; *pType = GL_FLOAT; _Once( "vertex element type " + std::to_string( t ) + " is not supported" ); break;
		}
	}

	void BindArrayBuffer( GLuint id ) { if( nCurArrayBuffer != id ) { glBindBuffer_( GL_ARRAY_BUFFER, id ); nCurArrayBuffer = id; } }
	void BindElementBuffer( GLuint id ) { if( nCurElementBuffer != id ) { glBindBuffer_( GL_ELEMENT_ARRAY_BUFFER, id ); nCurElementBuffer = id; } }

	template<class B> GLuint SyncBuffer( B *b, GLenum target )
	{
		GLBuf *g = (GLBuf *)b->pGpu;
		if( !g ) { g = new GLBuf; glGenBuffers_( 1, &g->id ); b->pGpu = g; }
		if( target == GL_ARRAY_BUFFER ) BindArrayBuffer( g->id ); else BindElementBuffer( g->id );
		if( g->nSize != b->mem.size() )
		{
			glBufferData_( target, (GLsizeiptr)b->mem.size(), b->mem.data(), GL_DYNAMIC_DRAW );
			g->nSize = b->mem.size();
			b->nDirtyLo = b->nDirtyHi = 0;
		}
		else if( b->nDirtyHi > b->nDirtyLo )
		{
			glBufferSubData_( target, (GLintptr)b->nDirtyLo, (GLsizeiptr)( b->nDirtyHi - b->nDirtyLo ), b->mem.data() + b->nDirtyLo );
			b->nDirtyLo = b->nDirtyHi = 0;
		}
		return g->id;
	}

	// Points the attributes at the streams (pUP: a user-pointer draw's data, already in nStreamVB).
	bool SetupAttribs( const std::vector<VertexElem> &elems, UINT nFvfStride, INT nBaseVertex, bool bUP, UINT nUPStride, float afBgra[16] )
	{
		uint32_t mask = 0;
		memset( afBgra, 0, 16 * sizeof(float) );
		for( auto &e : elems )
		{
			GLint n; GLenum type; GLboolean norm; bool bBgra;
			TypeInfo( e.nType, &n, &type, &norm, &bBgra );
			GLsizei stride;
			size_t base;
			if( bUP )
			{
				if( e.nStream != 0 ) continue;
				BindArrayBuffer( nStreamVB );
				stride = (GLsizei)nUPStride;
				base = 0;
			}
			else
			{
				const Stream &st = aStreams[e.nStream & 15];
				if( !st.pVB ) continue;
				SyncBuffer( (MemVB *)st.pVB, GL_ARRAY_BUFFER );
				stride = (GLsizei)( st.nStride ? st.nStride : nFvfStride );
				base = st.nOffset + (size_t)( (long)nBaseVertex * stride );
			}
			glVertexAttribPointer_( (GLuint)e.nReg, n, type, norm, stride, (const void *)( base + e.nOffset ) );
			mask |= 1u << e.nReg;
			if( bBgra ) afBgra[e.nReg] = 1.0f;
		}
		const uint32_t changed = mask ^ nCurAttribMask;
		for( int i = 0; i < 16; i++ )
			if( changed & ( 1u << i ) )
			{
				if( mask & ( 1u << i ) ) glEnableVertexAttribArray_( (GLuint)i );
				else { glDisableVertexAttribArray_( (GLuint)i ); glVertexAttrib4f_( (GLuint)i, 0.0f, 0.0f, 0.0f, 1.0f ); }
			}
		nCurAttribMask = mask;
		return true;
	}

	// ---- render state -------------------------------------------------------
	static GLenum BlendFactor( DWORD b, bool bSrc )
	{
		switch( b )
		{
		case D3DBLEND_ZERO: return GL_ZERO;
		case D3DBLEND_ONE: return GL_ONE;
		case D3DBLEND_SRCCOLOR: return GL_SRC_COLOR;
		case D3DBLEND_INVSRCCOLOR: return GL_ONE_MINUS_SRC_COLOR;
		case D3DBLEND_SRCALPHA: return GL_SRC_ALPHA;
		case D3DBLEND_INVSRCALPHA: return GL_ONE_MINUS_SRC_ALPHA;
		case D3DBLEND_DESTALPHA: return GL_DST_ALPHA;
		case D3DBLEND_INVDESTALPHA: return GL_ONE_MINUS_DST_ALPHA;
		case D3DBLEND_DESTCOLOR: return GL_DST_COLOR;
		case D3DBLEND_INVDESTCOLOR: return GL_ONE_MINUS_DST_COLOR;
		case D3DBLEND_SRCALPHASAT: return GL_SRC_ALPHA_SATURATE;
		case D3DBLEND_BOTHSRCALPHA: return bSrc ? GL_SRC_ALPHA : GL_ONE_MINUS_SRC_ALPHA;
		case D3DBLEND_BOTHINVSRCALPHA: return bSrc ? GL_ONE_MINUS_SRC_ALPHA : GL_SRC_ALPHA;
		case D3DBLEND_BLENDFACTOR: return GL_CONSTANT_COLOR;
		case D3DBLEND_INVBLENDFACTOR: return GL_ONE_MINUS_CONSTANT_COLOR;
		default: return GL_ONE;
		}
	}
	static GLenum CmpFunc( DWORD f )
	{
		switch( f ) { case D3DCMP_NEVER: return GL_NEVER; case D3DCMP_LESS: return GL_LESS; case D3DCMP_EQUAL: return GL_EQUAL; case D3DCMP_LESSEQUAL: return GL_LEQUAL;
		case D3DCMP_GREATER: return GL_GREATER; case D3DCMP_NOTEQUAL: return GL_NOTEQUAL; case D3DCMP_GREATEREQUAL: return GL_GEQUAL; default: return GL_ALWAYS; }
	}

	void Toggle( int &c, int v, GLenum cap ) { if( c != v ) { if( v ) glEnable_( cap ); else glDisable_( cap ); c = v; } }

	void ApplyRenderStates()
	{
		const DWORD *rs = aRenderStates;
		Toggle( cache.blend, rs[D3DRS_ALPHABLENDENABLE] ? 1 : 0, GL_BLEND );
		if( rs[D3DRS_ALPHABLENDENABLE] )
		{
			const GLenum s = BlendFactor( rs[D3DRS_SRCBLEND], true ), d = BlendFactor( rs[D3DRS_DESTBLEND], false );
			if( s != cache.srcBlend || d != cache.dstBlend ) { glBlendFunc_( s, d ); cache.srcBlend = s; cache.dstBlend = d; }
			GLenum op;
			switch( rs[D3DRS_BLENDOP] ) { case D3DBLENDOP_SUBTRACT: op = GL_FUNC_SUBTRACT; break; case D3DBLENDOP_REVSUBTRACT: op = GL_FUNC_REVERSE_SUBTRACT; break; case D3DBLENDOP_MIN: op = GL_MIN; break; case D3DBLENDOP_MAX: op = GL_MAX; break; default: op = GL_FUNC_ADD; break; }
			if( op != cache.blendOp ) { glBlendEquation_( op ); cache.blendOp = op; }
		}
		const bool bDepth = rs[D3DRS_ZENABLE] != D3DZB_FALSE && pCurDepth;
		Toggle( cache.depthTest, bDepth ? 1 : 0, GL_DEPTH_TEST );
		if( bDepth )
		{
			const GLenum f = CmpFunc( rs[D3DRS_ZFUNC] );
			if( f != cache.depthFunc ) { glDepthFunc_( f ); cache.depthFunc = f; }
		}
		const int dm = rs[D3DRS_ZWRITEENABLE] ? 1 : 0;
		if( dm != cache.depthMask ) { glDepthMask_( (GLboolean)dm ); cache.depthMask = dm; }
		// Culling: the y flip turns D3D's clockwise into GL's counter-clockwise (front face = GL_CCW).
		const DWORD cm = rs[D3DRS_CULLMODE];
		Toggle( cache.cull, cm == D3DCULL_NONE ? 0 : 1, GL_CULL_FACE );
		if( cm != D3DCULL_NONE )
		{
			const GLenum face = cm == D3DCULL_CW ? GL_FRONT : GL_BACK;
			if( face != cache.cullFace ) { glCullFace_( face ); cache.cullFace = face; }
		}
		const DWORD cw = rs[D3DRS_COLORWRITEENABLE] & 0xF;
		if( cw != cache.colorMask ) { glColorMask_( ( cw & 1 ) != 0, ( cw & 2 ) != 0, ( cw & 4 ) != 0, ( cw & 8 ) != 0 ); cache.colorMask = cw; }
		const float bias = _DwordToFloat( rs[D3DRS_DEPTHBIAS] ), slope = _DwordToFloat( rs[D3DRS_SLOPESCALEDEPTHBIAS] );
		const int po = ( bias != 0.0f || slope != 0.0f ) ? 1 : 0;
		Toggle( cache.polyOffset, po, GL_POLYGON_OFFSET_FILL );
		if( po )
		{
			const float units = bias * 16777215.0f;		// D3D's bias is in depth units; GL's in resolvable steps
			if( units != cache.offsetUnits || slope != cache.offsetFactor ) { glPolygonOffset_( slope, units ); cache.offsetUnits = units; cache.offsetFactor = slope; }
		}
		const int sc = rs[D3DRS_SCISSORTESTENABLE] ? 1 : 0;
		Toggle( cache.scissor, sc, GL_SCISSOR_TEST );
		if( sc && memcmp( &rcScissor, &cache.scissorRect, sizeof(RECT) ) )
		{
			glScissor_( rcScissor.left, rcScissor.top, rcScissor.right - rcScissor.left, rcScissor.bottom - rcScissor.top );
			cache.scissorRect = rcScissor;
		}
		if( rs[D3DRS_FOGENABLE] ) _Once( "fog is enabled but not implemented" );
		if( rs[D3DRS_STENCILENABLE] ) _Once( "stencil is enabled but not implemented" );
	}

	static void ColorToVec( DWORD c, float f[4] ) { f[0] = ( ( c >> 16 ) & 255 ) / 255.0f; f[1] = ( ( c >> 8 ) & 255 ) / 255.0f; f[2] = ( c & 255 ) / 255.0f; f[3] = ( c >> 24 ) / 255.0f; }

	static void MatMul( const D3DMATRIX &a, const D3DMATRIX &b, D3DMATRIX &r )
	{
		for( int i = 0; i < 4; i++ )
			for( int j = 0; j < 4; j++ ) { float f = 0; for( int k = 0; k < 4; k++ ) f += a.m[i][k] * b.m[k][j]; r.m[i][j] = f; }
	}

	void SetUniforms( Program *pr, const float afBgra[16], bool bRhw )
	{
		(void)bRhw;
		if( pr->locVSC >= 0 && pr->nVSConstVer != nVSConstVersion ) { glUniform4fv_( pr->locVSC, 96, &afVSConst[0][0] ); pr->nVSConstVer = nVSConstVersion; }
		if( pPS && pr->nPSConstVer != nPSConstVersion )
		{
			if( pr->locPSC >= 0 ) glUniform4fv_( pr->locPSC, 8, &afPSConst[0][0] );
			pr->nPSConstVer = nPSConstVersion;
		}
		if( pr->locBgra >= 0 ) glUniform4fv_( pr->locBgra, 4, afBgra );
		if( pr->locPosfix >= 0 )
		{
			// Half-pixel offset (D3D9 samples pixel centres at integer coordinates) and point size limits.
			const float f[4] = { 1.0f / (float)( viewport.Width ? viewport.Width : 1 ), 1.0f / (float)( viewport.Height ? viewport.Height : 1 ), 0.0f, 0.0f };
			glUniform4fv_( pr->locPosfix, 1, f );
		}
		if( pr->locPointInfo >= 0 )
		{
			const float f[4] = { _DwordToFloat( aRenderStates[D3DRS_POINTSIZE] ), _DwordToFloat( aRenderStates[D3DRS_POINTSIZE_MIN] ), _DwordToFloat( aRenderStates[D3DRS_POINTSIZE_MAX] ), 0.0f };
			glUniform4fv_( pr->locPointInfo, 1, f );
		}
		if( pr->locAlpha >= 0 )
		{
			const float f[4] = { aRenderStates[D3DRS_ALPHATESTENABLE] ? (float)aRenderStates[D3DRS_ALPHAFUNC] : 8.0f, (float)( aRenderStates[D3DRS_ALPHAREF] & 255 ), 0, 0 };
			glUniform4fv_( pr->locAlpha, 1, f );
		}
		if( pr->locBump >= 0 )
		{
			float f[16];
			for( int i = 0; i < 4; i++ )
			{
				f[i * 4 + 0] = _DwordToFloat( aTss[i][D3DTSS_BUMPENVMAT00] ); f[i * 4 + 1] = _DwordToFloat( aTss[i][D3DTSS_BUMPENVMAT01] );
				f[i * 4 + 2] = _DwordToFloat( aTss[i][D3DTSS_BUMPENVMAT10] ); f[i * 4 + 3] = _DwordToFloat( aTss[i][D3DTSS_BUMPENVMAT11] );
			}
			glUniform4fv_( pr->locBump, 4, f );
		}
		if( pr->locTFactor >= 0 ) { float f[4]; ColorToVec( aRenderStates[D3DRS_TEXTUREFACTOR], f ); glUniform4fv_( pr->locTFactor, 1, f ); }
		if( pr->locStageConst >= 0 ) { float f[32]; for( int i = 0; i < 8; i++ ) ColorToVec( aTss[i][D3DTSS_CONSTANT], f + i * 4 ); glUniform4fv_( pr->locStageConst, 8, f ); }
		if( pr->locWvp >= 0 || pr->locWv >= 0 )
		{
			D3DMATRIX wv, wvp;
			MatMul( aTransforms[D3DTS_WORLD], aTransforms[D3DTS_VIEW], wv );
			MatMul( wv, aTransforms[D3DTS_PROJECTION], wvp );
			// D3D row vectors times row-major matrices = GL column-major matrices times column vectors.
			if( pr->locWvp >= 0 ) glUniformMatrix4fv_( pr->locWvp, 1, GL_FALSE, &wvp.m[0][0] );
			if( pr->locWv >= 0 ) glUniformMatrix4fv_( pr->locWv, 1, GL_FALSE, &wv.m[0][0] );
		}
		if( pr->locTexm >= 0 )
		{
			float f[8 * 16];
			for( int i = 0; i < 8; i++ ) memcpy( f + i * 16, &aTransforms[D3DTS_TEXTURE0 + i].m[0][0], 64 );
			glUniformMatrix4fv_( pr->locTexm, 8, GL_FALSE, f );
		}
		if( pr->locVp >= 0 ) { const float f[4] = { (float)viewport.X, (float)viewport.Y, (float)viewport.Width, (float)viewport.Height }; glUniform4fv_( pr->locVp, 1, f ); }
		if( pr->locPointScale >= 0 )
		{
			const float f[4] = { _DwordToFloat( aRenderStates[D3DRS_POINTSIZE] ), _DwordToFloat( aRenderStates[D3DRS_POINTSCALE_A] ), _DwordToFloat( aRenderStates[D3DRS_POINTSCALE_B] ), _DwordToFloat( aRenderStates[D3DRS_POINTSCALE_C] ) };
			glUniform4fv_( pr->locPointScale, 1, f );
		}
	}

	void BindTextures( Program *pr )
	{
		(void)pr;
		const int nStages = pPS ? 4 : FFStageCount();
		for( int i = 0; i < nStages && i < 8; i++ )
		{
			if( !apTex[i] ) continue;
			GLTex *g = SyncTexture( apTex[i], i );
			if( !g ) continue;
			BindUnit( i, g->target, g->id );
			ApplySampler( g, i );
		}
	}

	static GLenum PrimMode( D3DPRIMITIVETYPE t, UINT nPrims, GLsizei *pnVerts )
	{
		switch( t )
		{
		case D3DPT_POINTLIST: *pnVerts = (GLsizei)nPrims; return GL_POINTS;
		case D3DPT_LINELIST: *pnVerts = (GLsizei)( nPrims * 2 ); return GL_LINES;
		case D3DPT_LINESTRIP: *pnVerts = (GLsizei)( nPrims + 1 ); return GL_LINE_STRIP;
		case D3DPT_TRIANGLELIST: *pnVerts = (GLsizei)( nPrims * 3 ); return GL_TRIANGLES;
		case D3DPT_TRIANGLESTRIP: *pnVerts = (GLsizei)( nPrims + 2 ); return GL_TRIANGLE_STRIP;
		case D3DPT_TRIANGLEFAN: *pnVerts = (GLsizei)( nPrims + 2 ); return GL_TRIANGLE_FAN;
		default: *pnVerts = 0; return GL_POINTS;
		}
	}

	// Common draw setup; false = skip the draw.
	bool Prepare( INT nBaseVertex, bool bUP, UINT nUPStride, D3DPRIMITIVETYPE prim )
	{
		std::vector<VertexElem> elems;
		bool bRhw;
		UINT nFvfStride;
		GetElems( elems, &bRhw, &nFvfStride );
		const bool bSprite = prim == D3DPT_POINTLIST && aRenderStates[D3DRS_POINTSPRITEENABLE];
		Program *pr = GetProgram( elems, bRhw, bSprite );
		if( !pr ) return false;
		BindTarget();
		if( nCurProgram != pr->id ) { glUseProgram_( pr->id ); nCurProgram = pr->id; }
		float afBgra[16];
		SetupAttribs( elems, nFvfStride, nBaseVertex, bUP, nUPStride, afBgra );
		SetUniforms( pr, afBgra, bRhw );
		BindTextures( pr );
		ApplyRenderStates();
		return true;
	}

	void CheckErrors( const char *pszWhere )
	{
		if( !g_bTrace ) return;
		for( GLenum e; ( e = glGetError_() ) != GL_NO_ERROR; ) { char sz[96]; snprintf( sz, sizeof(sz), "GL error 0x%x after %s", e, pszWhere ); _Once( sz ); }
	}

	// ---- IDirect3DDevice9 draws ---------------------------------------------
	HRESULT DrawPrimitive( D3DPRIMITIVETYPE t, UINT nStart, UINT nPrims ) override
	{
		StateDevice::DrawPrimitive( t, nStart, nPrims );
		GLsizei n; const GLenum mode = PrimMode( t, nPrims, &n );
		if( !n || !Prepare( 0, false, 0, t ) ) return D3D_OK;
		glDrawArrays_( mode, (GLint)nStart, n );
		CheckErrors( "DrawPrimitive" );
		return D3D_OK;
	}
	HRESULT DrawIndexedPrimitive( D3DPRIMITIVETYPE t, INT nBase, UINT nMin, UINT nVerts, UINT nStartIndex, UINT nPrims ) override
	{
		StateDevice::DrawIndexedPrimitive( t, nBase, nMin, nVerts, nStartIndex, nPrims );
		GLsizei n; const GLenum mode = PrimMode( t, nPrims, &n );
		if( !n || !pIndices ) return D3D_OK;
		if( nBase < 0 ) { _Once( "negative BaseVertexIndex is not supported" ); return D3D_OK; }
		if( !Prepare( nBase, false, 0, t ) ) return D3D_OK;
		MemIB *ib = (MemIB *)pIndices;
		SyncBuffer( ib, GL_ELEMENT_ARRAY_BUFFER );
		const bool b32 = ib->desc.Format == D3DFMT_INDEX32;
		glDrawElements_( mode, n, b32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, (const void *)(size_t)( nStartIndex * ( b32 ? 4 : 2 ) ) );
		CheckErrors( "DrawIndexedPrimitive" );
		return D3D_OK;
	}
	HRESULT DrawPrimitiveUP( D3DPRIMITIVETYPE t, UINT nPrims, const void *pData, UINT nStride ) override
	{
		StateDevice::DrawPrimitiveUP( t, nPrims, pData, nStride );
		GLsizei n; const GLenum mode = PrimMode( t, nPrims, &n );
		if( !n ) return D3D_OK;
		BindArrayBuffer( nStreamVB );
		glBufferData_( GL_ARRAY_BUFFER, (GLsizeiptr)( (size_t)n * nStride ), pData, GL_STREAM_DRAW );
		if( !Prepare( 0, true, nStride, t ) ) return D3D_OK;
		glDrawArrays_( mode, 0, n );
		CheckErrors( "DrawPrimitiveUP" );
		return D3D_OK;
	}
	HRESULT DrawIndexedPrimitiveUP( D3DPRIMITIVETYPE t, UINT nMin, UINT nVerts, UINT nPrims, const void *pIdx, D3DFORMAT idxFmt, const void *pData, UINT nStride ) override
	{
		StateDevice::DrawIndexedPrimitiveUP( t, nMin, nVerts, nPrims, pIdx, idxFmt, pData, nStride );
		GLsizei n; const GLenum mode = PrimMode( t, nPrims, &n );
		if( !n ) return D3D_OK;
		BindArrayBuffer( nStreamVB );
		glBufferData_( GL_ARRAY_BUFFER, (GLsizeiptr)( (size_t)( nMin + nVerts ) * nStride ), pData, GL_STREAM_DRAW );
		if( !Prepare( 0, true, nStride, t ) ) return D3D_OK;
		const bool b32 = idxFmt == D3DFMT_INDEX32;
		BindElementBuffer( nStreamIB );
		glBufferData_( GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)( (size_t)n * ( b32 ? 4 : 2 ) ), pIdx, GL_STREAM_DRAW );
		glDrawElements_( mode, n, b32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, nullptr );
		CheckErrors( "DrawIndexedPrimitiveUP" );
		return D3D_OK;
	}

	HRESULT Clear( DWORD nRects, const D3DRECT *pRects, DWORD flags, D3DCOLOR color, float z, DWORD stencil ) override
	{
		StateDevice::Clear( nRects, pRects, flags, color, z, stencil );
		BindTarget();
		GLbitfield mask = 0;
		if( flags & D3DCLEAR_TARGET ) { float f[4]; ColorToVec( color, f ); glClearColor_( f[0], f[1], f[2], f[3] ); mask |= GL_COLOR_BUFFER_BIT; glColorMask_( 1, 1, 1, 1 ); cache.colorMask = 0xF; }
		if( ( flags & D3DCLEAR_ZBUFFER ) && pCurDepth ) { if( glClearDepthf_ ) glClearDepthf_( z ); else glClearDepth_( z ); mask |= GL_DEPTH_BUFFER_BIT; glDepthMask_( 1 ); cache.depthMask = 1; }
		if( ( flags & D3DCLEAR_STENCIL ) && pCurDepth ) { glClearStencil_( (GLint)stencil ); mask |= GL_STENCIL_BUFFER_BIT; }
		if( !mask ) return D3D_OK;
		// Direct3D clears the viewport (or the given rectangles inside it).
		glEnable_( GL_SCISSOR_TEST );
		cache.scissor = 1;
		cache.scissorRect = { -1, -1, -1, -1 };
		const LONG vx0 = (LONG)viewport.X, vy0 = (LONG)viewport.Y, vx1 = vx0 + (LONG)viewport.Width, vy1 = vy0 + (LONG)viewport.Height;
		if( !nRects || !pRects )
		{
			glScissor_( vx0, vy0, vx1 - vx0, vy1 - vy0 );
			glClear_( mask );
		}
		else
			for( DWORD i = 0; i < nRects; i++ )
			{
				const LONG x0 = std::max( pRects[i].x1, vx0 ), y0 = std::max( pRects[i].y1, vy0 ), x1 = std::min( pRects[i].x2, vx1 ), y1 = std::min( pRects[i].y2, vy1 );
				if( x1 <= x0 || y1 <= y0 ) continue;
				glScissor_( x0, y0, x1 - x0, y1 - y0 );
				glClear_( mask );
			}
		CheckErrors( "Clear" );
		return D3D_OK;
	}

	// Copies between render targets / textures by drawing a quad (scaling allowed).
	void BlitTexture( GLuint tex, GLenum target, float u0, float v0, float u1, float v1, GLuint dstFbo, int x, int y, int w, int h, bool bFlip, bool bLinear )
	{
		if( !nBlitProgram )
		{
			const std::string vs = vsPrelude + "attribute vec4 d3d_in0;\nvarying vec2 uv;\nvoid main() { uv = d3d_in0.zw; gl_Position = vec4( d3d_in0.xy, 0.0, 1.0 ); }\n";
			const std::string fs = fsPrelude + "uniform sampler2D t;\nvarying vec2 uv;\nvoid main() { gl_FragColor = texture2D( t, uv ); }\n";
			const GLuint a = CompileStage( GL_VERTEX_SHADER, "blit-v", vs ), b = CompileStage( GL_FRAGMENT_SHADER, "blit-f", fs );
			nBlitProgram = glCreateProgram_();
			glAttachShader_( nBlitProgram, a ); glAttachShader_( nBlitProgram, b );
			glBindAttribLocation_( nBlitProgram, 0, "d3d_in0" );
			glLinkProgram_( nBlitProgram );
			nBlitLocTex = glGetUniformLocation_( nBlitProgram, "t" );
			glGenBuffers_( 1, &nQuadVB );
		}
		if( target != GL_TEXTURE_2D ) { _Once( "blit from a cube face is not supported" ); return; }
		glBindFramebuffer_( GL_FRAMEBUFFER, dstFbo ); nCurFbo = dstFbo;
		glViewport_( x, y, w, h ); cache.vp.Width = ~0u;
		glUseProgram_( nBlitProgram ); nCurProgram = nBlitProgram;
		glUniform1i_( nBlitLocTex, 0 );
		BindUnit( 0, GL_TEXTURE_2D, tex );
		glTexParameteri_( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, bLinear ? GL_LINEAR : GL_NEAREST );
		glTexParameteri_( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, bLinear ? GL_LINEAR : GL_NEAREST );
		glTexParameteri_( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
		glTexParameteri_( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
		// the texture's cached sampler state no longer matches: force a re-apply
		auto itT = g_Textures.find( tex );
		if( itT != g_Textures.end() ) itT->second->bSampInit = false;
		const float vt = bFlip ? v1 : v0, vb = bFlip ? v0 : v1;
		const float q[16] = { -1, -1, u0, vt, 1, -1, u1, vt, -1, 1, u0, vb, 1, 1, u1, vb };
		BindArrayBuffer( nQuadVB );
		glBufferData_( GL_ARRAY_BUFFER, sizeof(q), q, GL_STREAM_DRAW );
		for( int i = 0; i < 16; i++ ) if( nCurAttribMask & ( 1u << i ) ) glDisableVertexAttribArray_( (GLuint)i );
		glEnableVertexAttribArray_( 0 );
		nCurAttribMask = 1;
		glVertexAttribPointer_( 0, 4, GL_FLOAT, GL_FALSE, 16, nullptr );
		Toggle( cache.blend, 0, GL_BLEND ); Toggle( cache.depthTest, 0, GL_DEPTH_TEST ); Toggle( cache.cull, 0, GL_CULL_FACE );
		Toggle( cache.scissor, 0, GL_SCISSOR_TEST ); Toggle( cache.polyOffset, 0, GL_POLYGON_OFFSET_FILL );
		if( cache.colorMask != 0xF ) { glColorMask_( 1, 1, 1, 1 ); cache.colorMask = 0xF; }
		glDrawArrays_( GL_TRIANGLE_STRIP, 0, 4 );
	}

	HRESULT StretchRect( IDirect3DSurface9 *pSrc, const RECT *pSrcRect, IDirect3DSurface9 *pDst, const RECT *pDstRect, D3DTEXTUREFILTERTYPE filter ) override
	{
		MemSurface *s = (MemSurface *)pSrc, *d = (MemSurface *)pDst;
		if( !s || !d ) return D3DERR_INVALIDCALL;
		if( !d->bGpuOwned ) return StateDevice::StretchRect( pSrc, pSrcRect, pDst, pDstRect, filter );
		GLuint stex; GLenum starget; GLint slevel;
		if( !SurfaceTexture( s, &stex, &starget, &slevel ) ) return D3DERR_INVALIDCALL;
		const RECT sr = pSrcRect ? *pSrcRect : RECT{ 0, 0, (LONG)s->desc.Width, (LONG)s->desc.Height };
		const RECT dr = pDstRect ? *pDstRect : RECT{ 0, 0, (LONG)d->desc.Width, (LONG)d->desc.Height };
		const float sw = (float)s->desc.Width, sh = (float)s->desc.Height;
		BlitTexture( stex, starget, sr.left / sw, sr.top / sh, sr.right / sw, sr.bottom / sh, FboFor( d, nullptr ), dr.left, dr.top, dr.right - dr.left, dr.bottom - dr.top, false, filter != D3DTEXF_POINT );
		return D3D_OK;
	}

	// Present: draw the back buffer to the window (letterboxed, right way up) and swap.
	void OnPresent() override
	{
		int w = 0, h = 0;
		g_pPlat->pfnGetDrawableSize( &w, &h );
		if( w <= 0 || h <= 0 ) { w = (int)pBack->desc.Width; h = (int)pBack->desc.Height; }
		GLuint tex; GLenum target; GLint level;
		if( !SurfaceTexture( pBack, &tex, &target, &level ) ) return;
		// Fit the back buffer's aspect ratio inside the window.
		const float fb = (float)pBack->desc.Width / (float)pBack->desc.Height, fw = (float)w / (float)h;
		int dw = w, dh = h;
		if( fw > fb ) dw = (int)( h * fb + 0.5f ); else dh = (int)( w / fb + 0.5f );
		glBindFramebuffer_( GL_FRAMEBUFFER, 0 ); nCurFbo = 0;
		glDisable_( GL_SCISSOR_TEST ); cache.scissor = 0;
		glViewport_( 0, 0, w, h );
		glClearColor_( 0, 0, 0, 1 );
		if( cache.colorMask != 0xF ) { glColorMask_( 1, 1, 1, 1 ); cache.colorMask = 0xF; }
		glClear_( GL_COLOR_BUFFER_BIT );
		BlitTexture( tex, target, 0, 0, 1, 1, 0, ( w - dw ) / 2, ( h - dh ) / 2, dw, dh, true, dw != (int)pBack->desc.Width || dh != (int)pBack->desc.Height );
		g_pPlat->pfnSwap();
		InvalidateCache();
		CheckErrors( "Present" );
	}
};

void _ForgetTexture( GLuint id ) { if( g_pDevice ) g_pDevice->ForgetTexture( id ); }
void _ForgetRenderbuffer( GLuint id ) { if( g_pDevice ) g_pDevice->ForgetRenderbuffer( id ); }

IDirect3DDevice9 *_CreateGLDevice( IDirect3D9 *pD3D, const D3DPRESENT_PARAMETERS *pPP )
{
	D3DPRESENT_PARAMETERS p = *pPP;
	if( !p.BackBufferWidth ) p.BackBufferWidth = 640;
	if( !p.BackBufferHeight ) p.BackBufferHeight = 480;
	if( !g_pPlat->pfnMakeContext( (int)p.BackBufferWidth, (int)p.BackBufferHeight, p.Windowed != FALSE ) )
	{
		_Log( "could not create the OpenGL context\n" );
		return nullptr;
	}
	static bool s_bLoaded = false;
	if( !s_bLoaded )
	{
		const char *pszMissing = nullptr;
		if( !glapi_Load( g_pPlat->pfnGetProc, &pszMissing ) ) { _Log( "OpenGL entry point %s is missing\n", pszMissing ? pszMissing : "?" ); return nullptr; }
		s_bLoaded = true;
		_Log( "%s / %s / GLSL %s\n", (const char *)glGetString_( GL_VERSION ), (const char *)glGetString_( GL_RENDERER ), (const char *)glGetString_( GL_SHADING_LANGUAGE_VERSION ) );
	}
	g_bTrace = getenv( "MA_PORT_GL_TRACE" ) != nullptr;
	return new GLDevice( pD3D, pPP );
}

} // namespace

void port_GLInstall( const PortGLPlatform *pPlatform )
{
	g_pPlat = pPlatform;
	port_PosixSetDeviceFactory( _CreateGLDevice, pPlatform->pszName );
}
