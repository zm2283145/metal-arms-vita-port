// d3d9_null.cpp - a headless Direct3D 9 device for the POSIX builds.
//
// It sits under the D3D8-on-D3D9 layer (port/compat/d3d8_compat.cpp) and lets the whole engine run
// without a GPU: resources are plain memory (textures, surfaces and buffers lock and keep their
// contents), state is recorded, and draws do nothing. It is the test vehicle for the Linux build and
// the reference point for the OpenGL device that replaces it on the consoles.
#include "windows.h"
#include "d3d9_null_base.h"
#include "d3d9_null.h"

#include <mutex>
#include <vector>
#include <string.h>
#include <stdio.h>

namespace {

struct FormatInfo { UINT nBlockBytes, nBlockW, nBlockH; };

FormatInfo _Format( D3DFORMAT f )
{
	switch( (DWORD)f )
	{
	case D3DFMT_DXT1: return { 8, 4, 4 };
	case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: return { 16, 4, 4 };
	case D3DFMT_R8G8B8: return { 3, 1, 1 };
	case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
	case D3DFMT_A8L8: case D3DFMT_V8U8: case D3DFMT_L6V5U5: case D3DFMT_D16: case D3DFMT_D15S1: case D3DFMT_L16:
	case D3DFMT_A8P8: case D3DFMT_R16F: case D3DFMT_D16_LOCKABLE: case D3DFMT_INDEX16:
		return { 2, 1, 1 };
	case D3DFMT_A8: case D3DFMT_L8: case D3DFMT_P8: case D3DFMT_A4L4: case D3DFMT_R3G3B2: return { 1, 1, 1 };
	case D3DFMT_A16B16G16R16: case D3DFMT_A16B16G16R16F: case D3DFMT_G32R32F: return { 8, 1, 1 };
	case D3DFMT_A32B32G32R32F: return { 16, 1, 1 };
	default: return { 4, 1, 1 };
	}
}

UINT _Pitch( D3DFORMAT f, UINT w ) { FormatInfo i = _Format( f ); return ( ( w + i.nBlockW - 1 ) / i.nBlockW ) * i.nBlockBytes; }
UINT _Rows( D3DFORMAT f, UINT h ) { FormatInfo i = _Format( f ); return ( h + i.nBlockH - 1 ) / i.nBlockH; }
UINT _LevelCount( UINT w, UINT h, UINT nLevels )
{
	UINT nMax = 1;
	while( ( w >> nMax ) || ( h >> nMax ) ) nMax++;
	return ( nLevels == 0 || nLevels > nMax ) ? nMax : nLevels;
}

class NullDevice;

class NullSurface : public Null_IDirect3DSurface9 {
public:
	D3DSURFACE_DESC desc;
	std::vector<BYTE> mem;
	UINT nPitch;
	IDirect3DDevice9 *pDevice;
	NullSurface( IDirect3DDevice9 *pDev, UINT w, UINT h, D3DFORMAT f, D3DPOOL pool, DWORD usage, D3DRESOURCETYPE type = D3DRTYPE_SURFACE )
		: pDevice( pDev )
	{
		memset( &desc, 0, sizeof(desc) );
		desc.Format = f; desc.Type = type; desc.Usage = usage; desc.Pool = pool; desc.Width = w; desc.Height = h;
		nPitch = _Pitch( f, w ? w : 1 );
		mem.assign( (size_t)nPitch * _Rows( f, h ? h : 1 ), 0 );
	}
	HRESULT GetDevice( IDirect3DDevice9 **pp ) override { *pp = pDevice; pDevice->AddRef(); return D3D_OK; }
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_SURFACE; }
	HRESULT GetDesc( D3DSURFACE_DESC *p ) override { *p = desc; return D3D_OK; }
	HRESULT LockRect( D3DLOCKED_RECT *p, const RECT *pRect, DWORD ) override
	{
		size_t nOff = 0;
		if( pRect )
		{
			FormatInfo i = _Format( desc.Format );
			nOff = (size_t)( pRect->top / i.nBlockH ) * nPitch + (size_t)( pRect->left / i.nBlockW ) * i.nBlockBytes;
		}
		p->Pitch = (INT)nPitch;
		p->pBits = mem.data() + nOff;
		return D3D_OK;
	}
	HRESULT UnlockRect() override { return D3D_OK; }
};

template<class Base>
class NullBuffer : public Base {
public:
	std::vector<BYTE> mem;
	IDirect3DDevice9 *pDevice;
	NullBuffer( IDirect3DDevice9 *pDev, UINT n ) : mem( n ? n : 1 ), pDevice( pDev ) {}
	HRESULT GetDevice( IDirect3DDevice9 **pp ) override { *pp = pDevice; pDevice->AddRef(); return D3D_OK; }
	HRESULT Lock( UINT nOffset, UINT, void **pp, DWORD ) override
	{
		if( nOffset >= mem.size() ) nOffset = 0;
		*pp = mem.data() + nOffset;
		return D3D_OK;
	}
	HRESULT Unlock() override { return D3D_OK; }
};

class NullVB : public NullBuffer<Null_IDirect3DVertexBuffer9> {
public:
	D3DVERTEXBUFFER_DESC desc;
	NullVB( IDirect3DDevice9 *pDev, UINT n, DWORD usage, DWORD fvf, D3DPOOL pool ) : NullBuffer( pDev, n )
	{
		memset( &desc, 0, sizeof(desc) );
		desc.Format = D3DFMT_VERTEXDATA; desc.Type = D3DRTYPE_VERTEXBUFFER; desc.Usage = usage; desc.Pool = pool; desc.Size = n; desc.FVF = fvf;
	}
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_VERTEXBUFFER; }
	HRESULT GetDesc( D3DVERTEXBUFFER_DESC *p ) override { *p = desc; return D3D_OK; }
};

class NullIB : public NullBuffer<Null_IDirect3DIndexBuffer9> {
public:
	D3DINDEXBUFFER_DESC desc;
	NullIB( IDirect3DDevice9 *pDev, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool ) : NullBuffer( pDev, n )
	{
		memset( &desc, 0, sizeof(desc) );
		desc.Format = f; desc.Type = D3DRTYPE_INDEXBUFFER; desc.Usage = usage; desc.Pool = pool; desc.Size = n;
	}
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_INDEXBUFFER; }
	HRESULT GetDesc( D3DINDEXBUFFER_DESC *p ) override { *p = desc; return D3D_OK; }
};

class NullTexture : public Null_IDirect3DTexture9 {
public:
	std::vector<NullSurface *> levels;
	IDirect3DDevice9 *pDevice;
	NullTexture( IDirect3DDevice9 *pDev, UINT w, UINT h, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool ) : pDevice( pDev )
	{
		n = _LevelCount( w, h, n );
		for( UINT i = 0; i < n; i++ )
			levels.push_back( new NullSurface( pDev, w >> i ? w >> i : 1, h >> i ? h >> i : 1, f, pool, usage ) );
	}
	~NullTexture() { for( auto *s : levels ) s->Release(); }
	HRESULT GetDevice( IDirect3DDevice9 **pp ) override { *pp = pDevice; pDevice->AddRef(); return D3D_OK; }
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_TEXTURE; }
	DWORD GetLevelCount() override { return (DWORD)levels.size(); }
	HRESULT GetLevelDesc( UINT n, D3DSURFACE_DESC *p ) override { if( n >= levels.size() ) return D3DERR_INVALIDCALL; *p = levels[n]->desc; p->Type = D3DRTYPE_TEXTURE; return D3D_OK; }
	HRESULT GetSurfaceLevel( UINT n, IDirect3DSurface9 **pp ) override { if( n >= levels.size() ) return D3DERR_INVALIDCALL; levels[n]->AddRef(); *pp = levels[n]; return D3D_OK; }
	HRESULT LockRect( UINT n, D3DLOCKED_RECT *p, const RECT *r, DWORD f ) override { if( n >= levels.size() ) return D3DERR_INVALIDCALL; return levels[n]->LockRect( p, r, f ); }
	HRESULT UnlockRect( UINT ) override { return D3D_OK; }
};

class NullCube : public Null_IDirect3DCubeTexture9 {
public:
	std::vector<NullSurface *> faces[6];
	IDirect3DDevice9 *pDevice;
	NullCube( IDirect3DDevice9 *pDev, UINT edge, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool ) : pDevice( pDev )
	{
		n = _LevelCount( edge, edge, n );
		for( int face = 0; face < 6; face++ )
			for( UINT i = 0; i < n; i++ ) faces[face].push_back( new NullSurface( pDev, edge >> i ? edge >> i : 1, edge >> i ? edge >> i : 1, f, pool, usage ) );
	}
	~NullCube() { for( auto &v : faces ) for( auto *s : v ) s->Release(); }
	HRESULT GetDevice( IDirect3DDevice9 **pp ) override { *pp = pDevice; pDevice->AddRef(); return D3D_OK; }
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_CUBETEXTURE; }
	DWORD GetLevelCount() override { return (DWORD)faces[0].size(); }
	HRESULT GetLevelDesc( UINT n, D3DSURFACE_DESC *p ) override { if( n >= faces[0].size() ) return D3DERR_INVALIDCALL; *p = faces[0][n]->desc; p->Type = D3DRTYPE_CUBETEXTURE; return D3D_OK; }
	HRESULT GetCubeMapSurface( D3DCUBEMAP_FACES face, UINT n, IDirect3DSurface9 **pp ) override
	{
		if( (UINT)face >= 6 || n >= faces[0].size() ) return D3DERR_INVALIDCALL;
		faces[face][n]->AddRef(); *pp = faces[face][n]; return D3D_OK;
	}
	HRESULT LockRect( D3DCUBEMAP_FACES face, UINT n, D3DLOCKED_RECT *p, const RECT *r, DWORD f ) override
	{
		if( (UINT)face >= 6 || n >= faces[0].size() ) return D3DERR_INVALIDCALL;
		return faces[face][n]->LockRect( p, r, f );
	}
	HRESULT UnlockRect( D3DCUBEMAP_FACES, UINT ) override { return D3D_OK; }
};

class NullDecl : public Null_IDirect3DVertexDeclaration9 {
public:
	std::vector<D3DVERTEXELEMENT9> elems;
};
class NullVS : public Null_IDirect3DVertexShader9 {};
class NullPS : public Null_IDirect3DPixelShader9 {};

void _FillCaps( D3DCAPS9 *p )
{
	memset( p, 0xFF, sizeof(*p) );		// every capability bit set...
	p->DeviceType = D3DDEVTYPE_HAL;
	p->AdapterOrdinal = 0;
	p->MaxTextureWidth = p->MaxTextureHeight = 4096;
	p->MaxVolumeExtent = 256;
	p->MaxTextureRepeat = 8192;
	p->MaxTextureAspectRatio = 4096;
	p->MaxAnisotropy = 16;
	p->MaxVertexW = 1e10f;
	p->GuardBandLeft = p->GuardBandTop = -16384.0f;
	p->GuardBandRight = p->GuardBandBottom = 16384.0f;
	p->ExtentsAdjust = 0.0f;
	p->MaxTextureBlendStages = 8;
	p->MaxSimultaneousTextures = 8;
	p->MaxActiveLights = 8;
	p->MaxUserClipPlanes = 6;
	p->MaxVertexBlendMatrices = 4;
	p->MaxVertexBlendMatrixIndex = 0;
	p->MaxPointSize = 64.0f;
	p->MaxPrimitiveCount = 0xFFFFF;
	p->MaxVertexIndex = 0xFFFFFF;
	p->MaxStreams = 16;
	p->MaxStreamStride = 255;
	p->VertexShaderVersion = D3DVS_VERSION( 1, 1 );
	p->MaxVertexShaderConst = 96;
	p->PixelShaderVersion = D3DPS_VERSION( 1, 4 );
	p->PixelShader1xMaxValue = 8.0f;
	p->MaxNpatchTessellationLevel = 0.0f;
	p->MasterAdapterOrdinal = 0;
	p->AdapterOrdinalInGroup = 0;
	p->NumberOfAdaptersInGroup = 1;
	p->NumSimultaneousRTs = 1;
	p->VS20Caps.Caps = 0; p->VS20Caps.DynamicFlowControlDepth = 0; p->VS20Caps.NumTemps = 12; p->VS20Caps.StaticFlowControlDepth = 0;
	p->PS20Caps.Caps = 0; p->PS20Caps.DynamicFlowControlDepth = 0; p->PS20Caps.NumTemps = 12; p->PS20Caps.StaticFlowControlDepth = 0; p->PS20Caps.NumInstructionSlots = 96;
	p->MaxVShaderInstructionsExecuted = 65535;
	p->MaxPShaderInstructionsExecuted = 65535;
	p->MaxVertexShader30InstructionSlots = 0;
	p->MaxPixelShader30InstructionSlots = 0;
	p->DevCaps2 = 0;
	p->Caps = 0;
	p->Caps3 = 0;
	p->PresentationIntervals = D3DPRESENT_INTERVAL_IMMEDIATE | D3DPRESENT_INTERVAL_ONE;
}

const struct { UINT w, h; } g_aModes[] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 960 }, { 1280, 1024 }, { 1600, 1200 }, { 1920, 1080 } };
const UINT g_nModes = sizeof(g_aModes) / sizeof(g_aModes[0]);

PortPresentHookFn g_pfnPresent;
void *g_pPresentUser;

class NullDevice : public Null_IDirect3DDevice9 {
public:
	IDirect3D9 *pD3D;
	D3DPRESENT_PARAMETERS pp;
	NullSurface *pBack = nullptr, *pDepth = nullptr;
	IDirect3DSurface9 *pCurRT = nullptr, *pCurDepth = nullptr;
	D3DMATRIX aTransforms[512];
	DWORD aRenderStates[256];
	D3DVIEWPORT9 viewport;
	UINT nFrame = 0;

	NullDevice( IDirect3D9 *p, const D3DPRESENT_PARAMETERS *pPP ) : pD3D( p )
	{
		pD3D->AddRef();
		memset( aTransforms, 0, sizeof(aTransforms) );
		for( auto &m : aTransforms ) m._11 = m._22 = m._33 = m._44 = 1.0f;
		memset( aRenderStates, 0, sizeof(aRenderStates) );
		CreateBuffers( pPP );
	}
	~NullDevice() { DropBuffers(); pD3D->Release(); }

	void CreateBuffers( const D3DPRESENT_PARAMETERS *pPP )
	{
		pp = *pPP;
		if( !pp.BackBufferWidth ) pp.BackBufferWidth = 640;
		if( !pp.BackBufferHeight ) pp.BackBufferHeight = 480;
		if( pp.BackBufferFormat == D3DFMT_UNKNOWN ) pp.BackBufferFormat = D3DFMT_X8R8G8B8;
		pBack = new NullSurface( this, pp.BackBufferWidth, pp.BackBufferHeight, pp.BackBufferFormat, D3DPOOL_DEFAULT, D3DUSAGE_RENDERTARGET );
		if( pp.EnableAutoDepthStencil )
			pDepth = new NullSurface( this, pp.BackBufferWidth, pp.BackBufferHeight, pp.AutoDepthStencilFormat, D3DPOOL_DEFAULT, D3DUSAGE_DEPTHSTENCIL );
		pCurRT = pBack; pBack->AddRef();
		pCurDepth = pDepth; if( pDepth ) pDepth->AddRef();
		viewport = { 0, 0, pp.BackBufferWidth, pp.BackBufferHeight, 0.0f, 1.0f };
	}
	void DropBuffers()
	{
		if( pCurRT ) pCurRT->Release();
		if( pCurDepth ) pCurDepth->Release();
		if( pBack ) pBack->Release();
		if( pDepth ) pDepth->Release();
		pCurRT = pCurDepth = nullptr; pBack = pDepth = nullptr;
	}

	HRESULT GetDirect3D( IDirect3D9 **pp9 ) override { *pp9 = pD3D; pD3D->AddRef(); return D3D_OK; }
	HRESULT GetDeviceCaps( D3DCAPS9 *p ) override { _FillCaps( p ); return D3D_OK; }
	HRESULT GetDisplayMode( UINT, D3DDISPLAYMODE *p ) override { *p = { pp.BackBufferWidth, pp.BackBufferHeight, 60, D3DFMT_X8R8G8B8 }; return D3D_OK; }
	UINT GetAvailableTextureMem() override { return 512u << 20; }
	HRESULT TestCooperativeLevel() override { return D3D_OK; }
	HRESULT Reset( D3DPRESENT_PARAMETERS *pPP ) override { DropBuffers(); CreateBuffers( pPP ); return D3D_OK; }
	HRESULT Present( const RECT *, const RECT *, HWND, const RGNDATA * ) override
	{
		nFrame++;
		if( g_pfnPresent ) g_pfnPresent( g_pPresentUser, pBack->mem.data(), pBack->desc.Width, pBack->desc.Height, pBack->nPitch, nFrame );
		return D3D_OK;
	}
	HRESULT GetBackBuffer( UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9 **ppS ) override { pBack->AddRef(); *ppS = pBack; return D3D_OK; }
	HRESULT GetRenderTarget( DWORD, IDirect3DSurface9 **ppS ) override { if( !pCurRT ) return D3DERR_NOTFOUND; pCurRT->AddRef(); *ppS = pCurRT; return D3D_OK; }
	HRESULT SetRenderTarget( DWORD, IDirect3DSurface9 *p ) override
	{
		if( p ) p->AddRef();
		if( pCurRT ) pCurRT->Release();
		pCurRT = p;
		return D3D_OK;
	}
	HRESULT GetDepthStencilSurface( IDirect3DSurface9 **ppS ) override { if( !pCurDepth ) { *ppS = nullptr; return D3DERR_NOTFOUND; } pCurDepth->AddRef(); *ppS = pCurDepth; return D3D_OK; }
	HRESULT SetDepthStencilSurface( IDirect3DSurface9 *p ) override
	{
		if( p ) p->AddRef();
		if( pCurDepth ) pCurDepth->Release();
		pCurDepth = p;
		return D3D_OK;
	}

	HRESULT CreateTexture( UINT w, UINT h, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DTexture9 **ppT, HANDLE * ) override
	{
		if( !w || !h ) return D3DERR_INVALIDCALL;
		*ppT = new NullTexture( this, w, h, n, usage, f, pool );
		return D3D_OK;
	}
	HRESULT CreateCubeTexture( UINT edge, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DCubeTexture9 **ppT, HANDLE * ) override
	{
		if( !edge ) return D3DERR_INVALIDCALL;
		*ppT = new NullCube( this, edge, n, usage, f, pool );
		return D3D_OK;
	}
	HRESULT CreateVertexBuffer( UINT n, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9 **ppB, HANDLE * ) override { *ppB = new NullVB( this, n, usage, fvf, pool ); return D3D_OK; }
	HRESULT CreateIndexBuffer( UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DIndexBuffer9 **ppB, HANDLE * ) override { *ppB = new NullIB( this, n, usage, f, pool ); return D3D_OK; }
	HRESULT CreateRenderTarget( UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9 **ppS, HANDLE * ) override { *ppS = new NullSurface( this, w, h, f, D3DPOOL_DEFAULT, D3DUSAGE_RENDERTARGET ); return D3D_OK; }
	HRESULT CreateDepthStencilSurface( UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9 **ppS, HANDLE * ) override { *ppS = new NullSurface( this, w, h, f, D3DPOOL_DEFAULT, D3DUSAGE_DEPTHSTENCIL ); return D3D_OK; }
	HRESULT CreateOffscreenPlainSurface( UINT w, UINT h, D3DFORMAT f, D3DPOOL pool, IDirect3DSurface9 **ppS, HANDLE * ) override { *ppS = new NullSurface( this, w, h, f, pool, 0 ); return D3D_OK; }
	HRESULT GetRenderTargetData( IDirect3DSurface9 *pSrc, IDirect3DSurface9 *pDst ) override { return CopySurface( pSrc, pDst ); }
	HRESULT GetFrontBufferData( UINT, IDirect3DSurface9 *pDst ) override { return CopySurface( pBack, pDst ); }
	HRESULT StretchRect( IDirect3DSurface9 *pSrc, const RECT *pSrcRect, IDirect3DSurface9 *pDst, const RECT *pDstRect, D3DTEXTUREFILTERTYPE ) override
	{
		if( !pSrcRect && !pDstRect ) return CopySurface( pSrc, pDst );
		return D3D_OK;		// partial copies are presentation-only here
	}
	HRESULT UpdateSurface( IDirect3DSurface9 *pSrc, const RECT *pSrcRect, IDirect3DSurface9 *pDst, const POINT * ) override
	{
		if( !pSrcRect ) return CopySurface( pSrc, pDst );
		return D3D_OK;
	}
	HRESULT CopySurface( IDirect3DSurface9 *pSrc, IDirect3DSurface9 *pDst )
	{
		NullSurface *s = (NullSurface *)pSrc, *d = (NullSurface *)pDst;
		if( !s || !d ) return D3DERR_INVALIDCALL;
		if( s->desc.Format == d->desc.Format && s->desc.Width == d->desc.Width && s->desc.Height == d->desc.Height )
			memcpy( d->mem.data(), s->mem.data(), std::min( s->mem.size(), d->mem.size() ) );
		return D3D_OK;
	}
	HRESULT CreateVertexDeclaration( const D3DVERTEXELEMENT9 *pElems, IDirect3DVertexDeclaration9 **ppD ) override
	{
		NullDecl *d = new NullDecl;
		for( const D3DVERTEXELEMENT9 *e = pElems; e && e->Stream != 0xFF; e++ ) d->elems.push_back( *e );
		*ppD = d;
		return D3D_OK;
	}
	HRESULT CreateVertexShader( const DWORD *, IDirect3DVertexShader9 **ppS ) override { *ppS = new NullVS; return D3D_OK; }
	HRESULT CreatePixelShader( const DWORD *, IDirect3DPixelShader9 **ppS ) override { *ppS = new NullPS; return D3D_OK; }

	HRESULT SetTransform( D3DTRANSFORMSTATETYPE n, const D3DMATRIX *p ) override { if( (UINT)n < 512 ) aTransforms[n] = *p; return D3D_OK; }
	HRESULT GetTransform( D3DTRANSFORMSTATETYPE n, D3DMATRIX *p ) override { if( (UINT)n < 512 ) *p = aTransforms[n]; return D3D_OK; }
	HRESULT SetRenderState( D3DRENDERSTATETYPE n, DWORD v ) override { if( (UINT)n < 256 ) aRenderStates[n] = v; return D3D_OK; }
	HRESULT GetRenderState( D3DRENDERSTATETYPE n, DWORD *p ) override { *p = (UINT)n < 256 ? aRenderStates[n] : 0; return D3D_OK; }
	HRESULT SetViewport( const D3DVIEWPORT9 *p ) override { viewport = *p; return D3D_OK; }
	HRESULT GetViewport( D3DVIEWPORT9 *p ) override { *p = viewport; return D3D_OK; }
};

class NullD3D : public Null_IDirect3D9 {
public:
	UINT GetAdapterCount() override { return 1; }
	HRESULT GetAdapterIdentifier( UINT, DWORD, D3DADAPTER_IDENTIFIER9 *p ) override
	{
		memset( p, 0, sizeof(*p) );
		snprintf( p->Driver, sizeof(p->Driver), "port_posix" );
		snprintf( p->Description, sizeof(p->Description), "POSIX headless Direct3D 9" );
		snprintf( p->DeviceName, sizeof(p->DeviceName), "headless" );
		return D3D_OK;
	}
	UINT GetAdapterModeCount( UINT, D3DFORMAT f ) override { return ( f == D3DFMT_X8R8G8B8 || f == D3DFMT_A8R8G8B8 || f == D3DFMT_R5G6B5 ) ? g_nModes : 0; }
	HRESULT EnumAdapterModes( UINT, D3DFORMAT f, UINT n, D3DDISPLAYMODE *p ) override
	{
		if( n >= g_nModes ) return D3DERR_INVALIDCALL;
		*p = { g_aModes[n].w, g_aModes[n].h, 60, f };
		return D3D_OK;
	}
	HRESULT GetAdapterDisplayMode( UINT, D3DDISPLAYMODE *p ) override { *p = { 1280, 960, 60, D3DFMT_X8R8G8B8 }; return D3D_OK; }
	HRESULT GetDeviceCaps( UINT, D3DDEVTYPE, D3DCAPS9 *p ) override { _FillCaps( p ); return D3D_OK; }
	HMONITOR GetAdapterMonitor( UINT ) override { return (HMONITOR)(uintptr_t)1; }
	HRESULT CreateDevice( UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *pPP, IDirect3DDevice9 **ppDev ) override
	{
		*ppDev = new NullDevice( this, pPP );
		return D3D_OK;
	}
};

} // namespace

void port_PosixSetPresentHook( PortPresentHookFn pfn, void *pUser ) { g_pfnPresent = pfn; g_pPresentUser = pUser; }

IDirect3D9 *WINAPI Direct3DCreate9( UINT ) { return new NullD3D; }
