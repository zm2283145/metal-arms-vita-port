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

#include <vector>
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
bool g_bTrace = false;
// Activity counters a platform watchdog can report (port/vita/platform_vita.cpp): draws, shader
// stages compiled, programs linked, presents, texture levels uploaded, ms spent compiling/linking.
extern "C" { volatile unsigned g_anGLCount[8]; }			// MA_PORT_GL_TRACE: log GL errors after each draw

void _Log( const char *fmt, ... ) __attribute__(( format( printf, 1, 2 ) ));
extern "C" void port_ConsoleLogHook( const char *psz ) __attribute__(( weak ));
void _Log( const char *fmt, ... )
{
	char sz[4096];
	va_list a; va_start( a, fmt );
	snprintf( sz, sizeof(sz), "[gl] " );
	vsnprintf( sz + 5, sizeof(sz) - 5, fmt, a );
	va_end( a );
	if( port_ConsoleLogHook ) port_ConsoleLogHook( sz );
	else fputs( sz, stderr );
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
	bool bDynamic = false;			// rewritten after its first use: drawn from the streaming ring
	uint32_t nSeenVersion = 0;
	~GLBuf() override { if( id ) glDeleteBuffers_( 1, &id ); }
};

struct Program
{
	GLuint id = 0;
	GLint locVSC = -1, locPSC = -1, locBgra = -1, locInCount = -1, locPosfix = -1, locAlpha = -1, locBump = -1, locTFactor = -1;
	GLint locWvp = -1, locWv = -1, locVp = -1, locTexm = -1, locPointScale = -1, locStageConst = -1, locPointInfo = -1;
	uint32_t nVSConstVer = 0, nPSConstVer = 0;
	int nVSConstCount = 96;			// size of the translated shader's vc[] array
	bool bVSWritesPsize = false;
	bool bSkip = false;				// MA_PORT_GL_SKIP diagnostics
	// Last values sent per uniform (see SetU): an unchanged uniform is not sent again. vitaGL copies a
	// program's whole uniform block on every draw after any glUniform call, so this matters there.
	enum { U_BGRA, U_INCOUNT, U_POSFIX, U_POINTINFO, U_ALPHA, U_BUMP, U_TFACTOR, U_STAGECONST, U_WVP, U_WV, U_TEXM, U_VP, U_POINTSCALE, U_COUNT };
	std::vector<float> aUCache[U_COUNT];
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
	// Streaming rings (desktop OpenGL): dynamic vertex / index data and user-pointer draws are
	// appended here, so no draw ever rewrites a buffer the GPU may still be reading (which stalls
	// or copies in the driver). The ring is orphaned when it wraps.
	struct Ring { GLuint id = 0; size_t cap = 0, off = 0; };
	Ring ringV, ringI;
	bool bRing = false;
	// The vertices the current draw reads (D3D's start / min index and count), for the ring.
	bool bRangeValid = false;
	UINT nRangeFirst = 0, nRangeCount = 0;
	size_t nUPBase = 0;
	GLuint nBlitProgram = 0; GLint nBlitLocTex = -1, nBlitLocGamma = -1, nBlitLocUseGamma = -1;
	// The game's brightness setting is a D3D gamma ramp: applied in the present blit via a lookup texture.
	GLuint nGammaTex = 0;
	bool bGammaDirty = false, bGammaIdentity = true;
	BYTE abGamma[256 * 4];
	void SetGammaRamp( UINT, DWORD, const D3DGAMMARAMP *p ) override
	{
		if( !p ) return;
		bGammaIdentity = true;
		for( int i = 0; i < 256; i++ )
		{
			abGamma[i * 4 + 0] = (BYTE)( p->red[i] >> 8 ); abGamma[i * 4 + 1] = (BYTE)( p->green[i] >> 8 );
			abGamma[i * 4 + 2] = (BYTE)( p->blue[i] >> 8 ); abGamma[i * 4 + 3] = 255;
			if( abGamma[i * 4] != i || abGamma[i * 4 + 1] != i || abGamma[i * 4 + 2] != i ) bGammaIdentity = false;
		}
		bGammaDirty = true;
	}
	// Components each vertex input really has (1-4). Shaders fill the rest with 0, 0, 1 themselves:
	// vitaGL leaves a short attribute's missing components undefined instead of (0, 0, 1).
	float afInCount[16] = {};
	std::string vsPrelude, fsPrelude;	// #version and the GLSL 1.x -> 3.30 core mapping
	bool bES, bCore;
	int nDrawableW = 0, nDrawableH = 0;
	uint32_t nCurAttribMask = 0;
	GLuint nCurProgram = ~0u, nCurFbo = ~0u, nCurArrayBuffer = ~0u, nCurElementBuffer = ~0u;
	// render state cache (invalidated by Clear and Present)
	struct Cache
	{
		int blend = -1, depthTest = -1, depthMask = -1, cull = -1, scissor = -1, polyOffset = -1, stencil = -1;
		DWORD stencilFunc = ~0u, stencilRef = ~0u, stencilMask = ~0u, stencilWriteMask = ~0u, stencilFail = ~0u, stencilZFail = ~0u, stencilPass = ~0u;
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
		bRing = !bES && !getenv( "MA_PORT_GL_NORING" );
		if( bRing )
		{
			glGenBuffers_( 1, &ringV.id ); ringV.cap = 16u << 20;
			glGenBuffers_( 1, &ringI.id ); ringI.cap = 4u << 20;
			BindArrayBuffer( ringV.id ); glBufferData_( GL_ARRAY_BUFFER, (GLsizeiptr)ringV.cap, nullptr, GL_STREAM_DRAW );
			BindElementBuffer( ringI.id ); glBufferData_( GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)ringI.cap, nullptr, GL_STREAM_DRAW );
		}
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
					if( bES && glGenerateMipmap_ && g->target == GL_TEXTURE_2D && g->nLevels > 1 )
					{
						// vitaGL ignores the data of levels above 0 (it rebuilds the chain from level 0 on
						// every such call, and the result samples wrong): level 0 plus a generated chain.
						if( lvl == 0 ) { Upload( s, tgt, 0, false ); glGenerateMipmap_( GL_TEXTURE_2D ); }
					}
					else Upload( s, tgt, lvl, lvl + 1 == g->nLevels );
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
		g_anGLCount[4]++;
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
		// Border addressing (the projected shadow and flashlight passes: outside the projection the
		// border colour, not the edge texels smeared across the world) needs desktop OpenGL.
		const bool bBorderOk = !bES && glTexParameterfv_;
		auto Addr = [bBorderOk]( DWORD a ) -> GLint
		{
			switch( a ) { case D3DTADDRESS_MIRROR: return GL_MIRRORED_REPEAT; case D3DTADDRESS_CLAMP: case D3DTADDRESS_MIRRORONCE: return GL_CLAMP_TO_EDGE; case D3DTADDRESS_BORDER: return bBorderOk ? GL_CLAMP_TO_BORDER : GL_CLAMP_TO_EDGE; default: return GL_REPEAT; }
		};
		if( bBorderOk && ( bInit || o[D3DSAMP_BORDERCOLOR] != s[D3DSAMP_BORDERCOLOR] ) )
		{
			float c[4]; ColorToVec( s[D3DSAMP_BORDERCOLOR], c );
			glTexParameterfv_( g->target, GL_TEXTURE_BORDER_COLOR, c );
		}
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
		g_anGLCount[1]++;
		auto it = shaders.find( key );
		if( it != shaders.end() ) return it->second;
		if( const char *pszDump = getenv( "MA_PORT_GL_DUMP" ) )
		{
			// Test aid: every program stage as a file (glslangValidator can check them).
			char sz[512];
			std::string kk = key.substr( 0, 60 ); for( char &c : kk ) if( !isalnum( (unsigned char)c ) ) c = '_';
			snprintf( sz, sizeof(sz), "%s/%03zu_%s.%s", pszDump, shaders.size(), kk.c_str(), type == GL_VERTEX_SHADER ? "vert" : "frag" );
			if( FILE *f = fopen( sz, "w" ) ) { fprintf( f, "%s", src.c_str() ); fclose( f ); }
		}
		GLuint s = glCreateShader_( type );
		const char *p = src.c_str();
		const unsigned nPhase = type == GL_VERTEX_SHADER ? 10 : 20;
		g_anGLCount[6] = nPhase + 1;
		glShaderSource_( s, 1, &p, nullptr );
		g_anGLCount[6] = nPhase + 2;
		glCompileShader_( s );
		g_anGLCount[6] = nPhase + 3;
		GLint ok = 0;
		glGetShaderiv_( s, GL_COMPILE_STATUS, &ok );
		g_anGLCount[6] = nPhase + 4;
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
	// One declaration per line: vitaGL's GLSL translator binds a varying by reading "type name;".
	static const char *VaryingDecls() { return "varying vec4 vd0;\nvarying vec4 vd1;\nvarying vec4 vt0;\nvarying vec4 vt1;\nvarying vec4 vt2;\nvarying vec4 vt3;\n"; }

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
			"\tbool d3d_pass = f > 7.5 || ( f > 6.5 ? a >= r : f > 5.5 ? a != r : f > 4.5 ? a > r : f > 3.5 ? a <= r : f > 2.5 ? a == r : f > 1.5 ? a < r : false );\n"
			"\tif( !d3d_pass ) discard;\n\tgl_FragColor = c;\n}\n";
	}

	// Which texture coordinates a vertex shader writes as projective (Sm1Info::nTexQMask), cached.
	std::unordered_map<int, uint32_t> mapVSTexQ;
	uint32_t VSTexQMask( const MemVS *pVS )
	{
		auto it = mapVSTexQ.find( pVS->nId );
		if( it != mapVSTexQ.end() ) return it->second;
		std::string src, err;
		Sm1Info info;
		const uint32_t m = sm1_Translate( (const uint32_t *)pVS->code.data(), 0, 0, &src, &info, &err ) ? info.nTexQMask : 0;
		mapVSTexQ[pVS->nId] = m;
		return m;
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
		std::string s = "uniform mat4 u_wvp, u_wv;\nuniform mat4 u_texm[8];\nuniform vec4 u_vp;\nuniform vec4 u_bgra[4];\nuniform vec4 u_incount[4];\nuniform vec4 u_pointscale;\n";
		s += "vec4 d3d_fill( vec4 v, float n ) { return vec4( v.x, n > 1.5 ? v.y : 0.0, n > 2.5 ? v.z : 0.0, n > 3.5 ? v.w : 1.0 ); }\n";
		s += "vec4 d3d_tcpad( vec4 v, float n ) { return n < 1.5 ? vec4( v.x, 1.0, 0.0, 0.0 ) : n < 2.5 ? vec4( v.xy, 1.0, 0.0 ) : n < 3.5 ? vec4( v.xyz, 1.0 ) : v; }\n";
		s += VaryingDecls();
		for( int i = 0; i < 16; i++ ) if( present & ( 1u << i ) ) s += "attribute vec4 d3d_in" + std::to_string( i ) + ";\n";
		s += "void d3d_vs( out vec4 d3d_pos, out float d3d_psize ) {\n";
		auto In = [&]( int r ) -> std::string
		{
			char sz[128];
			snprintf( sz, sizeof(sz), "d3d_fill(mix(d3d_in%d, d3d_in%d.zyxw, u_bgra[%d].%c), u_incount[%d].%c)", r, r, r / 4, "xyzw"[r % 4], r / 4, "xyzw"[r % 4] );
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
			const DWORD ttf = aTss[i][D3DTSS_TEXTURETRANSFORMFLAGS];
			if( !tc.empty() ) {}
			else if( !( present & ( 1u << ( 7 + idx ) ) ) ) tc = "vec4( 0.0, 0.0, 0.0, 1.0 )";
			else
			{
				// D3D pads an n-component coordinate with 1.0 in component n+1 before the texture
				// transform (a 2D transform's translation is its third row); untransformed, as d3d_fill.
				const int r = 7 + (int)idx;
				char sz[160];
				snprintf( sz, sizeof(sz), "%s(d3d_in%d, u_incount[%d].%c)", ( ttf & 0xFF ) != D3DTTFF_DISABLE ? "d3d_tcpad" : "d3d_fill", r, r / 4, "xyzw"[r % 4] );
				tc = sz;
			}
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
					const DWORD ttf = aTss[i][D3DTSS_TEXTURETRANSFORMFLAGS];
					if( ( ttf & D3DTTFF_PROJECTED ) && apTex[i]->GetType() == D3DRTYPE_TEXTURE )
					{
						const DWORD n = ttf & 0xFF;
						nSigned |= 1u << ( ( n == 2 ? 16 : n == 3 ? 12 : 8 ) + i );
					}
				}
			if( pVS )
			{
				// Projective oTn: divide by w in the pixel stage (lights' projected textures). Not for
				// border-addressed stages: the shadow-casting pass (fdx8shadow.cpp) - its divided
				// result smears across the scene, and the PC game never showed those shadows.
				uint32_t q = VSTexQMask( pVS ) & 0xF;
				for( int i = 0; i < 4; i++ ) if( aSamp[i][D3DSAMP_ADDRESSU] == D3DTADDRESS_BORDER ) q &= ~( 1u << i );
				nSigned |= q << 8;
			}
			psKey = "p" + std::to_string( pPS->nId ) + ":" + std::to_string( nCube ) + ":" + std::to_string( nSigned );
		}
		else psKey = FFPixelKey( nFFStages, bSprite );
		if( pVS ) vsKey = "v" + std::to_string( pVS->nId );
		else vsKey = FFVertexKey( elems, bRhw, pPS ? 8 : std::max( nFFStages, 1 ), &bWritesPsize );
		// MA_PORT_GL_DEBUGCOLOR=1 (diagnostics): every pixel shows which shader kinds drew it -
		// red = fixed-function pixel stage, green = translated pixel shader, blue added = translated vertex shader.
		static const bool s_bDebugColor = getenv( "MA_PORT_GL_DEBUGCOLOR" ) != nullptr;
		std::string psDebug;
		if( s_bDebugColor )
		{
			psKey += pVS ? "#dv" : "#df";
			char sz[160];
			snprintf( sz, sizeof(sz), "\tgl_FragColor = vec4( %s, %s, %s, 1.0 );\n}\n", pPS ? "0.0" : "1.0", pPS ? "1.0" : "0.0", pVS ? "1.0" : "0.0" );
			psDebug = sz;
		}
		// MA_PORT_GL_DEBUGTC=1 (diagnostics): red/green = the first texture coordinate (fractional part),
		// blue = the diffuse colour's blue - shows whether the vertex stage delivers coordinates.
		// MA_PORT_GL_DEBUGID=1 (diagnostics): each program in its own flat colour, logged with its keys.
		static const bool s_bDebugId = getenv( "MA_PORT_GL_DEBUGID" ) != nullptr;
		if( s_bDebugId && psDebug.empty() )
		{
			const std::string k = vsKey + "|" + psKey;
			uint32_t hsh = 2166136261u;
			for( char c : k ) hsh = ( hsh ^ (uint8_t)c ) * 16777619u;
			const int r = 40 + ( hsh & 0xFF ) * 215 / 255, g = 40 + ( ( hsh >> 8 ) & 0xFF ) * 215 / 255, b = 40 + ( ( hsh >> 16 ) & 0xFF ) * 215 / 255;
			psKey += "#did";
			char sz[160];
			snprintf( sz, sizeof(sz), "\tgl_FragColor = vec4( %.4f, %.4f, %.4f, 1.0 );\n}\n", r / 255.0, g / 255.0, b / 255.0 );
			psDebug = sz;
			_Log( "debug id colour %d,%d,%d = %s\n", r, g, b, k.c_str() );
		}
		static const bool s_bDebugTc = getenv( "MA_PORT_GL_DEBUGTC" ) != nullptr;
		if( s_bDebugTc && psDebug.empty() )
		{
			psKey += "#dtc";
			psDebug = "\tgl_FragColor = vec4( fract( vt0.x ), fract( vt0.y ), vd0.z, 1.0 );\n}\n";
		}

		const std::string key = vsKey + "|" + psKey;
		auto it = programs.find( key );
		if( it != programs.end() ) return it->second.id ? &it->second : nullptr;

		Program &pr = programs[key];
		if( const char *pszSkip = getenv( "MA_PORT_GL_SKIP" ) )
		{
			std::string sk( pszSkip ), tok; size_t a = 0;
			while( a <= sk.size() ) { size_t b = sk.find( ';', a ); if( b == std::string::npos ) b = sk.size(); tok = sk.substr( a, b - a ); if( !tok.empty() && ( "|" + key + "|" ).find( tok ) != std::string::npos ) pr.bSkip = true; a = b + 1; }
			_Log( "program key %s%s\n", key.c_str(), pr.bSkip ? " (skipped)" : "" );
		}
		Sm1Info info;
		std::string err;
		if( pVS )
		{
			if( !sm1_Translate( (const uint32_t *)pVS->code.data(), 0, 0, &vsSrc, &info, &err ) ) { _Log( "vertex shader %d: %s\n", pVS->nId, err.c_str() ); return nullptr; }
			bWritesPsize = info.bWritesPointSize;
			pr.nVSConstCount = std::max( info.nMaxConst + 1, 1 );
		}
		else vsSrc = FFVertexSource( elems, bRhw, pPS ? 8 : std::max( nFFStages, 1 ) );
		if( pPS )
		{
			if( !sm1_Translate( (const uint32_t *)pPS->code.data(), nCube, nSigned, &psSrc, &info, &err ) ) { _Log( "pixel shader %d: %s\n", pPS->nId, err.c_str() ); return nullptr; }
		}
		else psSrc = FFPixelSource( nFFStages, bSprite );

		const GLuint vs = CompileStage( GL_VERTEX_SHADER, vsKey, vsPrelude + vsSrc + VSEpilogue( bWritesPsize ) );
		std::string psMain = PSEpilogue();
		if( !psDebug.empty() ) psMain = psMain.substr( 0, psMain.rfind( "\tgl_FragColor" ) ) + psDebug;
		const GLuint ps = CompileStage( GL_FRAGMENT_SHADER, psKey, fsPrelude + psSrc + psMain );
		if( !vs || !ps ) return nullptr;
		g_anGLCount[6] = 31;
		const GLuint prog = glCreateProgram_();
		glAttachShader_( prog, vs );
		glAttachShader_( prog, ps );
		g_anGLCount[6] = 32;
		for( int i = 0; i < 16; i++ ) { char sz[16]; snprintf( sz, sizeof(sz), "d3d_in%d", i ); glBindAttribLocation_( prog, (GLuint)i, sz ); }
		g_anGLCount[6] = 33;
		{ const DWORD t0 = GetTickCount(); glLinkProgram_( prog ); g_anGLCount[2]++; g_anGLCount[5] += GetTickCount() - t0; }
		g_anGLCount[6] = 34;
		GLint ok = 0;
		glGetProgramiv_( prog, GL_LINK_STATUS, &ok );
		g_anGLCount[6] = 35;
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
		pr.locInCount = glGetUniformLocation_( prog, "u_incount" );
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
			g_anGLCount[7] += (unsigned)( b->mem.size() >> 10 );
			g->nSize = b->mem.size();
			b->nDirtyLo = b->nDirtyHi = 0;
		}
		else if( b->nDirtyHi > b->nDirtyLo )
		{
			glBufferSubData_( target, (GLintptr)b->nDirtyLo, (GLsizeiptr)( b->nDirtyHi - b->nDirtyLo ), b->mem.data() + b->nDirtyLo );
			g_anGLCount[7] += ( b->nDirtyHi - b->nDirtyLo ) >> 10;
			b->nDirtyLo = b->nDirtyHi = 0;
		}
		return g->id;
	}

	// Appends n bytes to a ring at an offset of at least nMinOff; returns the offset.
	size_t RingPut( Ring &r, GLenum target, const void *p, size_t n, size_t nMinOff = 0 )
	{
		const size_t kAlign = 64;
		if( target == GL_ARRAY_BUFFER ) BindArrayBuffer( r.id ); else BindElementBuffer( r.id );
		size_t start = ( std::max( r.off, nMinOff ) + kAlign - 1 ) & ~( kAlign - 1 );
		if( start + n > r.cap )
		{
			const size_t need = nMinOff + n + kAlign;
			if( need > r.cap ) r.cap = std::max( need * 2, r.cap * 2 );
			glBufferData_( target, (GLsizeiptr)r.cap, nullptr, GL_STREAM_DRAW );		// orphan: the GPU keeps the old storage
			start = ( nMinOff + kAlign - 1 ) & ~( kAlign - 1 );
		}
		if( n ) glBufferSubData_( target, (GLintptr)start, (GLsizeiptr)n, p );
		r.off = start + n;
		g_anGLCount[7] += (unsigned)( n >> 10 );
		return start;
	}

	// True for a buffer the game keeps rewriting (D3DUSAGE_DYNAMIC, or changed after it was drawn).
	template<class B> bool IsDynamic( B *b )
	{
		GLBuf *g = (GLBuf *)b->pGpu;
		if( !g ) { g = new GLBuf; glGenBuffers_( 1, &g->id ); b->pGpu = g; }
		if( !g->bDynamic )
		{
			if( b->desc.Usage & D3DUSAGE_DYNAMIC ) g->bDynamic = true;
			else if( g->nSeenVersion && g->nSeenVersion != b->nVersion ) g->bDynamic = true;
			g->nSeenVersion = b->nVersion;
		}
		return g->bDynamic;
	}

	// Points the attributes at the streams (pUP: a user-pointer draw's data, already in nStreamVB).
	bool SetupAttribs( const std::vector<VertexElem> &elems, UINT nFvfStride, INT nBaseVertex, bool bUP, UINT nUPStride, float afBgra[16] )
	{
		uint32_t mask = 0;
		uint32_t nRingDone = 0;
		size_t anRingBase[16];
		memset( afBgra, 0, 16 * sizeof(float) );
		for( float &f : afInCount ) f = 4.0f;
		for( auto &e : elems )
		{
			GLint n; GLenum type; GLboolean norm; bool bBgra;
			TypeInfo( e.nType, &n, &type, &norm, &bBgra );
			GLsizei stride;
			size_t base;
			if( bUP )
			{
				if( e.nStream != 0 ) continue;
				BindArrayBuffer( bRing ? ringV.id : nStreamVB );
				stride = (GLsizei)nUPStride;
				base = bRing ? nUPBase : 0;
			}
			else
			{
				const int si = e.nStream & 15;
				const Stream &st = aStreams[si];
				if( !st.pVB ) continue;
				MemVB *vb = (MemVB *)st.pVB;
				stride = (GLsizei)( st.nStride ? st.nStride : nFvfStride );
				if( bRing && bRangeValid && IsDynamic( vb ) )
				{
					// Only the vertices this draw reads, appended to the ring; the pointer is set back by
					// the first vertex's offset so the draw's own indices / start still apply.
					const size_t lead = (size_t)nRangeFirst * stride;
					if( !( nRingDone & ( 1u << si ) ) )
					{
						const size_t s0 = st.nOffset + ( (size_t)nBaseVertex + nRangeFirst ) * stride;
						size_t len = (size_t)nRangeCount * stride;
						if( s0 >= vb->mem.size() ) len = 0;
						else if( s0 + len > vb->mem.size() ) len = vb->mem.size() - s0;
						anRingBase[si] = RingPut( ringV, GL_ARRAY_BUFFER, vb->mem.data() + ( len ? s0 : 0 ), len, lead ) - lead;
						nRingDone |= 1u << si;
					}
					else BindArrayBuffer( ringV.id );
					base = anRingBase[si];
				}
				else
				{
					SyncBuffer( vb, GL_ARRAY_BUFFER );
					base = st.nOffset + (size_t)( (long)nBaseVertex * stride );
				}
			}
			glVertexAttribPointer_( (GLuint)e.nReg, n, type, norm, stride, (const void *)( base + e.nOffset ) );
			mask |= 1u << e.nReg;
			if( bBgra ) afBgra[e.nReg] = 1.0f;
			afInCount[e.nReg] = (float)n;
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

	static GLenum StencilOp( DWORD o )
	{
		switch( o ) { case D3DSTENCILOP_ZERO: return GL_ZERO; case D3DSTENCILOP_REPLACE: return GL_REPLACE; case D3DSTENCILOP_INCRSAT: return GL_INCR; case D3DSTENCILOP_DECRSAT: return GL_DECR;
		case D3DSTENCILOP_INVERT: return GL_INVERT; case D3DSTENCILOP_INCR: return GL_INCR_WRAP; case D3DSTENCILOP_DECR: return GL_DECR_WRAP; default: return GL_KEEP; }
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
		// Stencil (one-sided; the engine uses it to confine extra light passes to cutouts' drawn pixels).
		const int st = ( rs[D3DRS_STENCILENABLE] && pCurDepth ) ? 1 : 0;
		Toggle( cache.stencil, st, GL_STENCIL_TEST );
		if( st )
		{
			if( rs[D3DRS_STENCILFUNC] != cache.stencilFunc || rs[D3DRS_STENCILREF] != cache.stencilRef || rs[D3DRS_STENCILMASK] != cache.stencilMask )
			{
				glStencilFunc_( CmpFunc( rs[D3DRS_STENCILFUNC] ), (GLint)rs[D3DRS_STENCILREF], (GLuint)rs[D3DRS_STENCILMASK] );
				cache.stencilFunc = rs[D3DRS_STENCILFUNC]; cache.stencilRef = rs[D3DRS_STENCILREF]; cache.stencilMask = rs[D3DRS_STENCILMASK];
			}
			if( rs[D3DRS_STENCILFAIL] != cache.stencilFail || rs[D3DRS_STENCILZFAIL] != cache.stencilZFail || rs[D3DRS_STENCILPASS] != cache.stencilPass )
			{
				glStencilOp_( StencilOp( rs[D3DRS_STENCILFAIL] ), StencilOp( rs[D3DRS_STENCILZFAIL] ), StencilOp( rs[D3DRS_STENCILPASS] ) );
				cache.stencilFail = rs[D3DRS_STENCILFAIL]; cache.stencilZFail = rs[D3DRS_STENCILZFAIL]; cache.stencilPass = rs[D3DRS_STENCILPASS];
			}
			if( rs[D3DRS_STENCILWRITEMASK] != cache.stencilWriteMask )
			{
				glStencilMask_( (GLuint)rs[D3DRS_STENCILWRITEMASK] );
				cache.stencilWriteMask = rs[D3DRS_STENCILWRITEMASK];
			}
		}
	}

	static void ColorToVec( DWORD c, float f[4] ) { f[0] = ( ( c >> 16 ) & 255 ) / 255.0f; f[1] = ( ( c >> 8 ) & 255 ) / 255.0f; f[2] = ( c & 255 ) / 255.0f; f[3] = ( c >> 24 ) / 255.0f; }

	static void MatMul( const D3DMATRIX &a, const D3DMATRIX &b, D3DMATRIX &r )
	{
		for( int i = 0; i < 4; i++ )
			for( int j = 0; j < 4; j++ ) { float f = 0; for( int k = 0; k < 4; k++ ) f += a.m[i][k] * b.m[k][j]; r.m[i][j] = f; }
	}

	// glUniform4fv / glUniformMatrix4fv, skipped when the program already holds these values.
	static void SetU( Program *pr, int nSlot, GLint loc, int nVec4, const float *pf, bool bMatrix = false )
	{
		if( loc < 0 ) return;
		static const bool s_bNoCache = getenv( "MA_PORT_GL_NOUCACHE" ) != nullptr;
		std::vector<float> &c = pr->aUCache[nSlot];
		if( s_bNoCache ) c.clear();
		const size_t n = (size_t)nVec4 * 4;
		if( c.size() == n && !memcmp( c.data(), pf, n * sizeof(float) ) ) return;
		c.assign( pf, pf + n );
		if( bMatrix ) glUniformMatrix4fv_( loc, nVec4 / 4, GL_FALSE, pf );
		else glUniform4fv_( loc, nVec4, pf );
	}

	void SetUniforms( Program *pr, const float afBgra[16], bool bRhw )
	{
		(void)bRhw;
		if( pr->locVSC >= 0 && pr->nVSConstVer != nVSConstVersion ) { glUniform4fv_( pr->locVSC, pr->nVSConstCount, &afVSConst[0][0] ); pr->nVSConstVer = nVSConstVersion; }
		if( pPS && pr->nPSConstVer != nPSConstVersion )
		{
			if( pr->locPSC >= 0 ) glUniform4fv_( pr->locPSC, 8, &afPSConst[0][0] );
			pr->nPSConstVer = nPSConstVersion;
		}
		SetU( pr, Program::U_BGRA, pr->locBgra, 4, afBgra );
		SetU( pr, Program::U_INCOUNT, pr->locInCount, 4, afInCount );
		if( pr->locPosfix >= 0 )
		{
			// Half-pixel offset (D3D9 samples pixel centres at integer coordinates) and point size limits.
			const float f[4] = { 1.0f / (float)( viewport.Width ? viewport.Width : 1 ), 1.0f / (float)( viewport.Height ? viewport.Height : 1 ), 0.0f, 0.0f };
			SetU( pr, Program::U_POSFIX, pr->locPosfix, 1, f );
		}
		if( pr->locPointInfo >= 0 )
		{
			const float f[4] = { _DwordToFloat( aRenderStates[D3DRS_POINTSIZE] ), _DwordToFloat( aRenderStates[D3DRS_POINTSIZE_MIN] ), _DwordToFloat( aRenderStates[D3DRS_POINTSIZE_MAX] ), 0.0f };
			SetU( pr, Program::U_POINTINFO, pr->locPointInfo, 1, f );
		}
		if( pr->locAlpha >= 0 )
		{
			const float f[4] = { aRenderStates[D3DRS_ALPHATESTENABLE] ? (float)aRenderStates[D3DRS_ALPHAFUNC] : 8.0f, (float)( aRenderStates[D3DRS_ALPHAREF] & 255 ), 0, 0 };
			SetU( pr, Program::U_ALPHA, pr->locAlpha, 1, f );
		}
		if( pr->locBump >= 0 )
		{
			float f[16];
			for( int i = 0; i < 4; i++ )
			{
				f[i * 4 + 0] = _DwordToFloat( aTss[i][D3DTSS_BUMPENVMAT00] ); f[i * 4 + 1] = _DwordToFloat( aTss[i][D3DTSS_BUMPENVMAT01] );
				f[i * 4 + 2] = _DwordToFloat( aTss[i][D3DTSS_BUMPENVMAT10] ); f[i * 4 + 3] = _DwordToFloat( aTss[i][D3DTSS_BUMPENVMAT11] );
			}
			SetU( pr, Program::U_BUMP, pr->locBump, 4, f );
		}
		if( pr->locTFactor >= 0 ) { float f[4]; ColorToVec( aRenderStates[D3DRS_TEXTUREFACTOR], f ); SetU( pr, Program::U_TFACTOR, pr->locTFactor, 1, f ); }
		if( pr->locStageConst >= 0 ) { float f[32]; for( int i = 0; i < 8; i++ ) ColorToVec( aTss[i][D3DTSS_CONSTANT], f + i * 4 ); SetU( pr, Program::U_STAGECONST, pr->locStageConst, 8, f ); }
		if( pr->locWvp >= 0 || pr->locWv >= 0 )
		{
			D3DMATRIX wv, wvp;
			MatMul( aTransforms[D3DTS_WORLD], aTransforms[D3DTS_VIEW], wv );
			MatMul( wv, aTransforms[D3DTS_PROJECTION], wvp );
			// D3D row vectors times row-major matrices = GL column-major matrices times column vectors.
			SetU( pr, Program::U_WVP, pr->locWvp, 4, &wvp.m[0][0], true );
			SetU( pr, Program::U_WV, pr->locWv, 4, &wv.m[0][0], true );
		}
		if( pr->locTexm >= 0 )
		{
			float f[8 * 16];
			for( int i = 0; i < 8; i++ ) memcpy( f + i * 16, &aTransforms[D3DTS_TEXTURE0 + i].m[0][0], 64 );
			SetU( pr, Program::U_TEXM, pr->locTexm, 32, f, true );
		}
		if( pr->locVp >= 0 ) { const float f[4] = { (float)viewport.X, (float)viewport.Y, (float)viewport.Width, (float)viewport.Height }; SetU( pr, Program::U_VP, pr->locVp, 1, f ); }
		if( pr->locPointScale >= 0 )
		{
			const float f[4] = { _DwordToFloat( aRenderStates[D3DRS_POINTSIZE] ), _DwordToFloat( aRenderStates[D3DRS_POINTSCALE_A] ), _DwordToFloat( aRenderStates[D3DRS_POINTSCALE_B] ), _DwordToFloat( aRenderStates[D3DRS_POINTSCALE_C] ) };
			SetU( pr, Program::U_POINTSCALE, pr->locPointScale, 1, f );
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
		if( !pr || pr->bSkip ) return false;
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
		g_anGLCount[0]++;
		StateDevice::DrawPrimitive( t, nStart, nPrims );
		GLsizei n; const GLenum mode = PrimMode( t, nPrims, &n );
		bRangeValid = true; nRangeFirst = nStart; nRangeCount = (UINT)n;
		const bool bOk = n && Prepare( 0, false, 0, t );
		bRangeValid = false;
		if( !bOk ) return D3D_OK;
		glDrawArrays_( mode, (GLint)nStart, n );
		CheckErrors( "DrawPrimitive" );
		return D3D_OK;
	}
	HRESULT DrawIndexedPrimitive( D3DPRIMITIVETYPE t, INT nBase, UINT nMin, UINT nVerts, UINT nStartIndex, UINT nPrims ) override
	{
		g_anGLCount[0]++;
		StateDevice::DrawIndexedPrimitive( t, nBase, nMin, nVerts, nStartIndex, nPrims );
		GLsizei n; const GLenum mode = PrimMode( t, nPrims, &n );
		if( !n || !pIndices ) return D3D_OK;
		if( nBase < 0 ) { _Once( "negative BaseVertexIndex is not supported" ); return D3D_OK; }
		bRangeValid = nVerts > 0; nRangeFirst = nMin; nRangeCount = nVerts;
		const bool bOk = Prepare( nBase, false, 0, t );
		bRangeValid = false;
		if( !bOk ) return D3D_OK;
		MemIB *ib = (MemIB *)pIndices;
		const bool b32 = ib->desc.Format == D3DFMT_INDEX32;
		const size_t isz = b32 ? 4 : 2;
		size_t nIdxOff = nStartIndex * isz;
		if( bRing && IsDynamic( ib ) )
		{
			size_t len = (size_t)n * isz;
			if( nIdxOff + len > ib->mem.size() ) len = nIdxOff < ib->mem.size() ? ib->mem.size() - nIdxOff : 0;
			nIdxOff = RingPut( ringI, GL_ELEMENT_ARRAY_BUFFER, ib->mem.data() + ( len ? nStartIndex * isz : 0 ), len );
		}
		else SyncBuffer( ib, GL_ELEMENT_ARRAY_BUFFER );
		glDrawElements_( mode, n, b32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, (const void *)nIdxOff );
		CheckErrors( "DrawIndexedPrimitive" );
		return D3D_OK;
	}
	HRESULT DrawPrimitiveUP( D3DPRIMITIVETYPE t, UINT nPrims, const void *pData, UINT nStride ) override
	{
		g_anGLCount[0]++;
		StateDevice::DrawPrimitiveUP( t, nPrims, pData, nStride );
		GLsizei n; const GLenum mode = PrimMode( t, nPrims, &n );
		if( !n ) return D3D_OK;
		if( bRing ) nUPBase = RingPut( ringV, GL_ARRAY_BUFFER, pData, (size_t)n * nStride );
		else { BindArrayBuffer( nStreamVB ); glBufferData_( GL_ARRAY_BUFFER, (GLsizeiptr)( (size_t)n * nStride ), pData, GL_STREAM_DRAW ); }
		if( !Prepare( 0, true, nStride, t ) ) return D3D_OK;
		glDrawArrays_( mode, 0, n );
		CheckErrors( "DrawPrimitiveUP" );
		return D3D_OK;
	}
	HRESULT DrawIndexedPrimitiveUP( D3DPRIMITIVETYPE t, UINT nMin, UINT nVerts, UINT nPrims, const void *pIdx, D3DFORMAT idxFmt, const void *pData, UINT nStride ) override
	{
		g_anGLCount[0]++;
		StateDevice::DrawIndexedPrimitiveUP( t, nMin, nVerts, nPrims, pIdx, idxFmt, pData, nStride );
		GLsizei n; const GLenum mode = PrimMode( t, nPrims, &n );
		if( !n ) return D3D_OK;
		const bool b32 = idxFmt == D3DFMT_INDEX32;
		if( bRing )
		{
			nUPBase = RingPut( ringV, GL_ARRAY_BUFFER, pData, (size_t)( nMin + nVerts ) * nStride );
			if( !Prepare( 0, true, nStride, t ) ) return D3D_OK;
			const size_t nIdxOff = RingPut( ringI, GL_ELEMENT_ARRAY_BUFFER, pIdx, (size_t)n * ( b32 ? 4 : 2 ) );
			glDrawElements_( mode, n, b32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, (const void *)nIdxOff );
			CheckErrors( "DrawIndexedPrimitiveUP" );
			return D3D_OK;
		}
		BindArrayBuffer( nStreamVB );
		glBufferData_( GL_ARRAY_BUFFER, (GLsizeiptr)( (size_t)( nMin + nVerts ) * nStride ), pData, GL_STREAM_DRAW );
		if( !Prepare( 0, true, nStride, t ) ) return D3D_OK;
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
		if( ( flags & D3DCLEAR_STENCIL ) && pCurDepth ) { glClearStencil_( (GLint)stencil ); mask |= GL_STENCIL_BUFFER_BIT; glStencilMask_( 0xFF ); cache.stencilWriteMask = 0xFF; }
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
	void BlitTexture( GLuint tex, GLenum target, float u0, float v0, float u1, float v1, GLuint dstFbo, int x, int y, int w, int h, bool bFlip, bool bLinear, bool bGamma = false )
	{
		if( !nBlitProgram )
		{
			const std::string vs = vsPrelude + "attribute vec4 d3d_in0;\nvarying vec2 uv;\nvoid main() { uv = d3d_in0.zw; gl_Position = vec4( d3d_in0.xy, 0.0, 1.0 ); }\n";
			const std::string fs = fsPrelude + "uniform sampler2D t;\nuniform sampler2D g;\nuniform float useg;\nvarying vec2 uv;\n"
				"vec2 lut_uv( float c ) { return vec2( c * ( 255.0 / 256.0 ) + 0.5 / 256.0, 0.5 ); }\n"
				"void main() { vec4 c = texture2D( t, uv );\n"
				"\tif( useg > 0.5 ) c.rgb = vec3( texture2D( g, lut_uv( c.r ) ).r, texture2D( g, lut_uv( c.g ) ).g, texture2D( g, lut_uv( c.b ) ).b );\n"
				"\tgl_FragColor = c; }\n";
			const GLuint a = CompileStage( GL_VERTEX_SHADER, "blit-v", vs ), b = CompileStage( GL_FRAGMENT_SHADER, "blit-f", fs );
			nBlitProgram = glCreateProgram_();
			glAttachShader_( nBlitProgram, a ); glAttachShader_( nBlitProgram, b );
			glBindAttribLocation_( nBlitProgram, 0, "d3d_in0" );
			glLinkProgram_( nBlitProgram );
			nBlitLocTex = glGetUniformLocation_( nBlitProgram, "t" );
			nBlitLocGamma = glGetUniformLocation_( nBlitProgram, "g" );
			nBlitLocUseGamma = glGetUniformLocation_( nBlitProgram, "useg" );
			glGenBuffers_( 1, &nQuadVB );
		}
		if( target != GL_TEXTURE_2D ) { _Once( "blit from a cube face is not supported" ); return; }
		glBindFramebuffer_( GL_FRAMEBUFFER, dstFbo ); nCurFbo = dstFbo;
		glViewport_( x, y, w, h ); cache.vp.Width = ~0u;
		glUseProgram_( nBlitProgram ); nCurProgram = nBlitProgram;
		glUniform1i_( nBlitLocTex, 0 );
		const bool bUseGamma = bGamma && !bGammaIdentity;
		if( bUseGamma )
		{
			if( !nGammaTex ) glGenTextures_( 1, &nGammaTex );
			BindUnit( 1, GL_TEXTURE_2D, nGammaTex );
			if( bGammaDirty )
			{
				glTexImage2D_( GL_TEXTURE_2D, 0, GL_RGBA, 256, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, abGamma );
				glTexParameteri_( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
				glTexParameteri_( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
				glTexParameteri_( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
				glTexParameteri_( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
				bGammaDirty = false;
			}
			glUniform1i_( nBlitLocGamma, 1 );
		}
		glUniform1f_( nBlitLocUseGamma, bUseGamma ? 1.0f : 0.0f );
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
		g_anGLCount[3]++;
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
		BlitTexture( tex, target, 0, 0, 1, 1, 0, ( w - dw ) / 2, ( h - dh ) / 2, dw, dh, true, dw != (int)pBack->desc.Width || dh != (int)pBack->desc.Height, true );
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
