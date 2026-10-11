// d3d9_null.cpp - the shared Direct3D 9 device core (d3d9_state.h) and the headless device.
//
// It sits under the D3D8-on-D3D9 layer (port/compat/d3d8_compat.cpp). The headless device lets the
// whole engine run without a GPU: resources are plain memory, state is recorded, draws do nothing.
// It is the Linux test build's device and, with MA_PORT_D3D_CENSUS, the specification of what the
// OpenGL device (port/gl/d3d9_gl.cpp) has to implement.
#include "windows.h"
#include "d3d9_state.h"
#include "d3d9_null.h"

#include <algorithm>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace d3d9core;

// ---------------------------------------------------------------------------
// Formats and resources
// ---------------------------------------------------------------------------
FormatInfo d3d9core::Format( D3DFORMAT f )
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

UINT d3d9core::LevelCount( UINT w, UINT h, UINT nLevels )
{
	UINT nMax = 1;
	while( ( w >> nMax ) || ( h >> nMax ) ) nMax++;
	return ( nLevels == 0 || nLevels > nMax ) ? nMax : nLevels;
}

MemSurface::MemSurface( StateDevice *pDev, UINT w, UINT h, D3DFORMAT f, D3DPOOL pool, DWORD usage, D3DRESOURCETYPE type )
	: pDevice( pDev )
{
	memset( &desc, 0, sizeof(desc) );
	desc.Format = f; desc.Type = type; desc.Usage = usage; desc.Pool = pool; desc.Width = w; desc.Height = h;
	nPitch = Pitch( f, w ? w : 1 );
	mem.assign( (size_t)nPitch * Rows( f, h ? h : 1 ), 0 );
	bGpuOwned = ( usage & ( D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL ) ) != 0;
}
HRESULT MemSurface::GetDevice( IDirect3DDevice9 **pp ) { *pp = pDevice; pDevice->AddRef(); return D3D_OK; }
HRESULT MemSurface::LockRect( D3DLOCKED_RECT *p, const RECT *pRect, DWORD )
{
	if( bGpuOwned ) pDevice->ReadbackSurface( this );
	size_t nOff = 0;
	if( pRect )
	{
		FormatInfo i = Format( desc.Format );
		nOff = (size_t)( pRect->top / i.nBlockH ) * nPitch + (size_t)( pRect->left / i.nBlockW ) * i.nBlockBytes;
	}
	p->Pitch = (INT)nPitch;
	p->pBits = mem.data() + nOff;
	return D3D_OK;
}
HRESULT MemSurface::UnlockRect() { nVersion++; return D3D_OK; }

template<class Base> HRESULT MemBuffer<Base>::GetDevice( IDirect3DDevice9 **pp ) { *pp = pDevice; pDevice->AddRef(); return D3D_OK; }
template class d3d9core::MemBuffer<Null_IDirect3DVertexBuffer9>;
template class d3d9core::MemBuffer<Null_IDirect3DIndexBuffer9>;

MemTexture::MemTexture( StateDevice *pDev, UINT w, UINT h, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool ) : pDevice( pDev )
{
	n = LevelCount( w, h, n );
	for( UINT i = 0; i < n; i++ )
	{
		MemSurface *s = new MemSurface( pDev, w >> i ? w >> i : 1, h >> i ? h >> i : 1, f, pool, usage );
		s->pContainer = this; s->nLevel = i;
		levels.push_back( s );
	}
}
MemTexture::~MemTexture() { delete pGpu; for( auto *s : levels ) { s->pContainer = nullptr; s->Release(); } }
HRESULT MemTexture::GetDevice( IDirect3DDevice9 **pp ) { *pp = pDevice; pDevice->AddRef(); return D3D_OK; }

MemCube::MemCube( StateDevice *pDev, UINT edge, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool ) : pDevice( pDev )
{
	n = LevelCount( edge, edge, n );
	for( int face = 0; face < 6; face++ )
		for( UINT i = 0; i < n; i++ )
		{
			MemSurface *s = new MemSurface( pDev, edge >> i ? edge >> i : 1, edge >> i ? edge >> i : 1, f, pool, usage );
			s->pContainer = this; s->nLevel = i; s->nFace = (UINT)face;
			faces[face].push_back( s );
		}
}
MemCube::~MemCube() { delete pGpu; for( auto &v : faces ) for( auto *s : v ) { s->pContainer = nullptr; s->Release(); } }
HRESULT MemCube::GetDevice( IDirect3DDevice9 **pp ) { *pp = pDevice; pDevice->AddRef(); return D3D_OK; }

// ---------------------------------------------------------------------------
// Census
// ---------------------------------------------------------------------------
namespace {

struct Census
{
	int nDumpFrame = -1;
	std::map<std::pair<int,DWORD>, unsigned> rs, ss, tss;
	std::map<std::string, unsigned> draws, formats, misc;
	void Count( std::map<std::string, unsigned> &m, const char *fmt, ... ) __attribute__(( format( printf, 3, 4 ) ))
	{
		char sz[512];
		va_list a; va_start( a, fmt ); vsnprintf( sz, sizeof(sz), fmt, a ); va_end( a );
		m[sz]++;
	}
};
Census g_Census;
bool _CensusOn()
{
	if( g_Census.nDumpFrame < 0 ) { const char *p = getenv( "MA_PORT_D3D_CENSUS" ); g_Census.nDumpFrame = p ? atoi( p ) : 0; }
	return g_Census.nDumpFrame > 0;
}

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

template<class T> void _Swap( T *&pSlot, T *p ) { if( p ) p->AddRef(); if( pSlot ) pSlot->Release(); pSlot = p; }
inline DWORD _F( float f ) { DWORD d; memcpy( &d, &f, 4 ); return d; }

PortPresentHookFn g_pfnPresent;
void *g_pPresentUser;
bool (*g_pfnWantPixels)( UINT );

} // namespace

// ---------------------------------------------------------------------------
// StateDevice
// ---------------------------------------------------------------------------
StateDevice::StateDevice( IDirect3D9 *p, const D3DPRESENT_PARAMETERS *pPP ) : pD3D( p )
{
	pD3D->AddRef();
	bCensus = _CensusOn();
	memset( afVSConst, 0, sizeof(afVSConst) );
	memset( afPSConst, 0, sizeof(afPSConst) );
	memset( &material, 0, sizeof(material) );
	memset( aLights, 0, sizeof(aLights) );
	CreateBuffers( pPP );
	SetDefaultStates();
}

StateDevice::~StateDevice()
{
	for( auto &t : apTex ) _Swap( t, (IDirect3DBaseTexture9 *)nullptr );
	for( auto &s : aStreams ) _Swap( s.pVB, (IDirect3DVertexBuffer9 *)nullptr );
	_Swap( pIndices, (IDirect3DIndexBuffer9 *)nullptr );
	_Swap( pDecl, (MemDecl *)nullptr );
	_Swap( pVS, (MemVS *)nullptr );
	_Swap( pPS, (MemPS *)nullptr );
	DropBuffers();
	pD3D->Release();
}

void StateDevice::SetDefaultStates()
{
	// Direct3D 9's documented defaults.
	memset( aTransforms, 0, sizeof(aTransforms) );
	for( auto &m : aTransforms ) m._11 = m._22 = m._33 = m._44 = 1.0f;
	memset( aRenderStates, 0, sizeof(aRenderStates) );
	DWORD *rs = aRenderStates;
	rs[D3DRS_ZENABLE] = pp.EnableAutoDepthStencil ? D3DZB_TRUE : D3DZB_FALSE;
	rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
	rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
	rs[D3DRS_ZWRITEENABLE] = TRUE;
	rs[D3DRS_LASTPIXEL] = TRUE;
	rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
	rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
	rs[D3DRS_CULLMODE] = D3DCULL_CCW;
	rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
	rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
	rs[D3DRS_FOGCOLOR] = 0;
	rs[D3DRS_FOGSTART] = _F( 0.0f );
	rs[D3DRS_FOGEND] = _F( 1.0f );
	rs[D3DRS_FOGDENSITY] = _F( 1.0f );
	rs[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
	rs[D3DRS_STENCILFAIL] = rs[D3DRS_STENCILZFAIL] = rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
	rs[D3DRS_STENCILMASK] = rs[D3DRS_STENCILWRITEMASK] = 0xFFFFFFFF;
	rs[D3DRS_TEXTUREFACTOR] = 0xFFFFFFFF;
	rs[D3DRS_CLIPPING] = TRUE;
	rs[D3DRS_LIGHTING] = TRUE;
	rs[D3DRS_COLORVERTEX] = TRUE;
	rs[D3DRS_LOCALVIEWER] = TRUE;
	rs[D3DRS_DIFFUSEMATERIALSOURCE] = D3DMCS_COLOR1;
	rs[D3DRS_SPECULARMATERIALSOURCE] = D3DMCS_COLOR2;
	rs[D3DRS_AMBIENTMATERIALSOURCE] = D3DMCS_MATERIAL;
	rs[D3DRS_EMISSIVEMATERIALSOURCE] = D3DMCS_MATERIAL;
	rs[D3DRS_POINTSIZE] = _F( 1.0f );
	rs[D3DRS_POINTSIZE_MIN] = _F( 1.0f );
	rs[D3DRS_POINTSCALE_A] = _F( 1.0f );
	rs[D3DRS_MULTISAMPLEANTIALIAS] = TRUE;
	rs[D3DRS_MULTISAMPLEMASK] = 0xFFFFFFFF;
	rs[D3DRS_POINTSIZE_MAX] = _F( 64.0f );
	rs[D3DRS_COLORWRITEENABLE] = 0xF;
	rs[D3DRS_TWEENFACTOR] = _F( 0.0f );
	rs[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
	rs[D3DRS_CCW_STENCILFUNC] = D3DCMP_ALWAYS;
	rs[D3DRS_CCW_STENCILFAIL] = rs[D3DRS_CCW_STENCILZFAIL] = rs[D3DRS_CCW_STENCILPASS] = D3DSTENCILOP_KEEP;
	rs[D3DRS_COLORWRITEENABLE1] = rs[D3DRS_COLORWRITEENABLE2] = rs[D3DRS_COLORWRITEENABLE3] = 0xF;
	rs[D3DRS_BLENDFACTOR] = 0xFFFFFFFF;
	rs[D3DRS_SRCBLENDALPHA] = D3DBLEND_ONE;
	rs[D3DRS_DESTBLENDALPHA] = D3DBLEND_ZERO;
	rs[D3DRS_BLENDOPALPHA] = D3DBLENDOP_ADD;
	memset( aTss, 0, sizeof(aTss) );
	for( int i = 0; i < 8; i++ )
	{
		aTss[i][D3DTSS_COLOROP] = i ? D3DTOP_DISABLE : D3DTOP_MODULATE;
		aTss[i][D3DTSS_ALPHAOP] = i ? D3DTOP_DISABLE : D3DTOP_SELECTARG1;
		aTss[i][D3DTSS_COLORARG1] = aTss[i][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
		aTss[i][D3DTSS_COLORARG2] = aTss[i][D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
		aTss[i][D3DTSS_COLORARG0] = aTss[i][D3DTSS_ALPHAARG0] = aTss[i][D3DTSS_RESULTARG] = D3DTA_CURRENT;
		aTss[i][D3DTSS_TEXCOORDINDEX] = (DWORD)i;
	}
	memset( aSamp, 0, sizeof(aSamp) );
	for( int i = 0; i < 8; i++ )
	{
		aSamp[i][D3DSAMP_ADDRESSU] = aSamp[i][D3DSAMP_ADDRESSV] = aSamp[i][D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
		aSamp[i][D3DSAMP_MAGFILTER] = aSamp[i][D3DSAMP_MINFILTER] = D3DTEXF_POINT;
		aSamp[i][D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
		aSamp[i][D3DSAMP_MAXANISOTROPY] = 1;
	}
}

void StateDevice::CreateBuffers( const D3DPRESENT_PARAMETERS *pPP )
{
	pp = *pPP;
	if( !pp.BackBufferWidth ) pp.BackBufferWidth = 640;
	if( !pp.BackBufferHeight ) pp.BackBufferHeight = 480;
	if( pp.BackBufferFormat == D3DFMT_UNKNOWN ) pp.BackBufferFormat = D3DFMT_X8R8G8B8;
	pBack = new MemSurface( this, pp.BackBufferWidth, pp.BackBufferHeight, pp.BackBufferFormat, D3DPOOL_DEFAULT, D3DUSAGE_RENDERTARGET );
	if( pp.EnableAutoDepthStencil )
		pDepth = new MemSurface( this, pp.BackBufferWidth, pp.BackBufferHeight, pp.AutoDepthStencilFormat, D3DPOOL_DEFAULT, D3DUSAGE_DEPTHSTENCIL );
	pCurRT = pBack; pBack->AddRef();
	pCurDepth = pDepth; if( pDepth ) pDepth->AddRef();
	viewport = { 0, 0, pp.BackBufferWidth, pp.BackBufferHeight, 0.0f, 1.0f };
	rcScissor = { 0, 0, (LONG)pp.BackBufferWidth, (LONG)pp.BackBufferHeight };
}

void StateDevice::DropBuffers()
{
	if( pCurRT ) pCurRT->Release();
	if( pCurDepth ) pCurDepth->Release();
	if( pBack ) pBack->Release();
	if( pDepth ) pDepth->Release();
	pCurRT = pCurDepth = nullptr; pBack = pDepth = nullptr;
}

HRESULT StateDevice::GetDeviceCaps( D3DCAPS9 *p ) { _FillCaps( p ); return D3D_OK; }

HRESULT StateDevice::Present( const RECT *, const RECT *, HWND, const RGNDATA * )
{
	nFrame++;
	if( bCensus && nFrame % (UINT)g_Census.nDumpFrame == 0 ) CensusDump();
	OnPresent();
	if( g_pfnPresent )
	{
		if( g_pfnWantPixels && g_pfnWantPixels( nFrame ) ) ReadbackSurface( pBack );
		g_pfnPresent( g_pPresentUser, pBack->mem.data(), pBack->desc.Width, pBack->desc.Height, pBack->nPitch, nFrame );
	}
	return D3D_OK;
}

HRESULT StateDevice::SetRenderTarget( DWORD n, IDirect3DSurface9 *p )
{
	if( n ) return D3D_OK;
	_Swap( pCurRT, p );
	if( p )
	{
		// Direct3D 9 resets the viewport (and scissor) to the new target.
		D3DSURFACE_DESC d; p->GetDesc( &d );
		viewport = { 0, 0, d.Width, d.Height, 0.0f, 1.0f };
		rcScissor = { 0, 0, (LONG)d.Width, (LONG)d.Height };
	}
	return D3D_OK;
}
HRESULT StateDevice::SetDepthStencilSurface( IDirect3DSurface9 *p ) { _Swap( pCurDepth, p ); return D3D_OK; }

HRESULT StateDevice::CreateTexture( UINT w, UINT h, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DTexture9 **ppT, HANDLE * )
{
	if( !w || !h ) return D3DERR_INVALIDCALL;
	if( bCensus ) g_Census.Count( g_Census.formats, "texture fmt %u usage %lx pool %u", (unsigned)f, (unsigned long)usage, (unsigned)pool );
	*ppT = new MemTexture( this, w, h, n, usage, f, pool );
	return D3D_OK;
}
HRESULT StateDevice::CreateCubeTexture( UINT edge, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DCubeTexture9 **ppT, HANDLE * )
{
	if( !edge ) return D3DERR_INVALIDCALL;
	if( bCensus ) g_Census.Count( g_Census.formats, "cube fmt %u usage %lx size %u", (unsigned)f, (unsigned long)usage, edge );
	*ppT = new MemCube( this, edge, n, usage, f, pool );
	return D3D_OK;
}
HRESULT StateDevice::CreateRenderTarget( UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9 **ppS, HANDLE * )
{
	*ppS = new MemSurface( this, w, h, f, D3DPOOL_DEFAULT, D3DUSAGE_RENDERTARGET );
	return D3D_OK;
}
HRESULT StateDevice::CreateDepthStencilSurface( UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9 **ppS, HANDLE * )
{
	*ppS = new MemSurface( this, w, h, f, D3DPOOL_DEFAULT, D3DUSAGE_DEPTHSTENCIL );
	return D3D_OK;
}

HRESULT StateDevice::StretchRect( IDirect3DSurface9 *pSrc, const RECT *pSrcRect, IDirect3DSurface9 *pDst, const RECT *pDstRect, D3DTEXTUREFILTERTYPE )
{
	if( !pSrcRect && !pDstRect ) return CopySurface( pSrc, pDst );
	return D3D_OK;		// partial copies are presentation-only here
}
HRESULT StateDevice::UpdateSurface( IDirect3DSurface9 *pSrc, const RECT *pSrcRect, IDirect3DSurface9 *pDst, const POINT * )
{
	if( !pSrcRect ) return CopySurface( pSrc, pDst );
	return D3D_OK;
}
HRESULT StateDevice::UpdateTexture( IDirect3DBaseTexture9 *pSrc, IDirect3DBaseTexture9 *pDst )
{
	if( !pSrc || !pDst || pSrc->GetType() != pDst->GetType() ) return D3DERR_INVALIDCALL;
	if( pSrc->GetType() == D3DRTYPE_TEXTURE )
	{
		MemTexture *s = (MemTexture *)pSrc, *d = (MemTexture *)pDst;
		for( size_t i = 0; i < s->levels.size() && i < d->levels.size(); i++ ) CopySurface( s->levels[i], d->levels[i] );
	}
	else if( pSrc->GetType() == D3DRTYPE_CUBETEXTURE )
	{
		MemCube *s = (MemCube *)pSrc, *d = (MemCube *)pDst;
		for( int f = 0; f < 6; f++ )
			for( size_t i = 0; i < s->faces[f].size() && i < d->faces[f].size(); i++ ) CopySurface( s->faces[f][i], d->faces[f][i] );
	}
	return D3D_OK;
}
HRESULT StateDevice::CopySurface( IDirect3DSurface9 *pSrc, IDirect3DSurface9 *pDst )
{
	MemSurface *s = (MemSurface *)pSrc, *d = (MemSurface *)pDst;
	if( !s || !d ) return D3DERR_INVALIDCALL;
	if( s->bGpuOwned ) ReadbackSurface( s );
	if( s->desc.Format == d->desc.Format && s->desc.Width == d->desc.Width && s->desc.Height == d->desc.Height )
	{
		memcpy( d->mem.data(), s->mem.data(), std::min( s->mem.size(), d->mem.size() ) );
		d->nVersion++;
	}
	return D3D_OK;
}

HRESULT StateDevice::CreateVertexDeclaration( const D3DVERTEXELEMENT9 *pElems, IDirect3DVertexDeclaration9 **ppD )
{
	MemDecl *d = new MemDecl;
	for( const D3DVERTEXELEMENT9 *e = pElems; e && e->Stream != 0xFF; e++ ) d->elems.push_back( *e );
	*ppD = d;
	return D3D_OK;
}

static std::vector<DWORD> _ShaderCode( const DWORD *pCode )
{
	// Shader model 1 token streams carry no instruction lengths: scan for the END token, skipping
	// comment blocks (the only place 0x0000FFFF could appear as data in this game's shaders).
	std::vector<DWORD> v;
	if( !pCode ) return v;
	size_t n = 1;
	while( n < 65536 )
	{
		const DWORD t = pCode[n];
		if( ( t & 0xFFFF ) == 0xFFFE ) { n += 1 + ( ( t >> 16 ) & 0x7FFF ); continue; }
		n++;
		if( t == 0x0000FFFF ) break;
	}
	v.assign( pCode, pCode + n );
	return v;
}

HRESULT StateDevice::CreateVertexShader( const DWORD *pCode, IDirect3DVertexShader9 **ppS )
{
	MemVS *s = new MemVS; s->nId = ++nShaders; s->code = _ShaderCode( pCode );
	if( bCensus ) g_Census.Count( g_Census.misc, "shader vs%d version %lx", s->nId, (unsigned long)( pCode ? pCode[0] : 0 ) );
	*ppS = s; return D3D_OK;
}
HRESULT StateDevice::CreatePixelShader( const DWORD *pCode, IDirect3DPixelShader9 **ppS )
{
	MemPS *s = new MemPS; s->nId = ++nShaders; s->code = _ShaderCode( pCode );
	if( bCensus ) g_Census.Count( g_Census.misc, "shader ps%d version %lx", s->nId, (unsigned long)( pCode ? pCode[0] : 0 ) );
	*ppS = s; return D3D_OK;
}

HRESULT StateDevice::SetTransform( D3DTRANSFORMSTATETYPE n, const D3DMATRIX *p )
{
	if( (UINT)n < 512 ) aTransforms[n] = *p;
	if( bCensus ) g_Census.Count( g_Census.misc, "transform %d", (int)n );
	return D3D_OK;
}
HRESULT StateDevice::MultiplyTransform( D3DTRANSFORMSTATETYPE n, const D3DMATRIX *p )
{
	if( (UINT)n >= 512 ) return D3D_OK;
	D3DMATRIX a = aTransforms[n], r;
	for( int i = 0; i < 4; i++ )
		for( int j = 0; j < 4; j++ )
		{
			float f = 0;
			for( int k = 0; k < 4; k++ ) f += p->m[i][k] * a.m[k][j];
			r.m[i][j] = f;
		}
	aTransforms[n] = r;
	return D3D_OK;
}
HRESULT StateDevice::SetRenderState( D3DRENDERSTATETYPE n, DWORD v )
{
	if( (UINT)n < 256 ) aRenderStates[n] = v;
	if( bCensus ) g_Census.rs[{ (int)n, v }]++;
	return D3D_OK;
}
HRESULT StateDevice::SetScissorRect( const RECT *p )
{
	if( p ) rcScissor = *p;
	if( bCensus ) g_Census.Count( g_Census.misc, "scissor" );
	return D3D_OK;
}
HRESULT StateDevice::SetLight( DWORD n, const D3DLIGHT9 *p )
{
	if( n < 8 && p ) aLights[n] = *p;
	if( bCensus && p ) g_Census.Count( g_Census.misc, "light type %d", (int)p->Type );
	return D3D_OK;
}
HRESULT StateDevice::SetClipPlane( DWORD n, const float * )
{
	if( bCensus ) g_Census.Count( g_Census.misc, "clipplane %lu", (unsigned long)n );
	return D3D_OK;
}
HRESULT StateDevice::SetTexture( DWORD n, IDirect3DBaseTexture9 *p ) { if( n < 8 ) _Swap( apTex[n], p ); return D3D_OK; }
HRESULT StateDevice::SetTextureStageState( DWORD n, D3DTEXTURESTAGESTATETYPE t, DWORD v )
{
	if( n < 8 && (UINT)t < 33 ) aTss[n][t] = v;
	if( bCensus ) g_Census.tss[{ (int)( n * 100 + t ), v }]++;
	return D3D_OK;
}
HRESULT StateDevice::SetSamplerState( DWORD n, D3DSAMPLERSTATETYPE t, DWORD v )
{
	if( n < 8 && (UINT)t < 14 ) aSamp[n][t] = v;
	if( bCensus ) g_Census.ss[{ (int)( n * 100 + t ), v }]++;
	return D3D_OK;
}
HRESULT StateDevice::SetVertexDeclaration( IDirect3DVertexDeclaration9 *p )
{
	_Swap( pDecl, (MemDecl *)p );
	if( bCensus && pDecl )
	{
		std::string s = "decl";
		char sz[64];
		for( auto &e : pDecl->elems ) { snprintf( sz, sizeof(sz), " s%u+%u:t%u:u%u.%u", e.Stream, e.Offset, e.Type, e.Usage, e.UsageIndex ); s += sz; }
		g_Census.misc[s]++;
	}
	return D3D_OK;
}
HRESULT StateDevice::SetVertexShaderConstantF( UINT n, const float *p, UINT nCount )
{
	if( n >= 96 ) return D3D_OK;
	if( n + nCount > 96 ) nCount = 96 - n;
	memcpy( afVSConst[n], p, nCount * 16 );
	nVSConstVersion++;
	return D3D_OK;
}
HRESULT StateDevice::GetVertexShaderConstantF( UINT n, float *p, UINT nCount )
{
	if( n >= 96 ) return D3D_OK;
	if( n + nCount > 96 ) nCount = 96 - n;
	memcpy( p, afVSConst[n], nCount * 16 );
	return D3D_OK;
}
HRESULT StateDevice::SetPixelShaderConstantF( UINT n, const float *p, UINT nCount )
{
	if( n >= 8 ) return D3D_OK;
	if( n + nCount > 8 ) nCount = 8 - n;
	memcpy( afPSConst[n], p, nCount * 16 );
	nPSConstVersion++;
	return D3D_OK;
}
HRESULT StateDevice::GetPixelShaderConstantF( UINT n, float *p, UINT nCount )
{
	if( n >= 8 ) return D3D_OK;
	if( n + nCount > 8 ) nCount = 8 - n;
	memcpy( p, afPSConst[n], nCount * 16 );
	return D3D_OK;
}
HRESULT StateDevice::SetStreamSource( UINT n, IDirect3DVertexBuffer9 *p, UINT nOffset, UINT nStride )
{
	if( n >= 16 ) return D3DERR_INVALIDCALL;
	_Swap( aStreams[n].pVB, p );
	aStreams[n].nOffset = nOffset; aStreams[n].nStride = nStride;
	return D3D_OK;
}
HRESULT StateDevice::GetStreamSource( UINT n, IDirect3DVertexBuffer9 **pp, UINT *pOffset, UINT *pStride )
{
	if( n >= 16 ) return D3DERR_INVALIDCALL;
	*pp = aStreams[n].pVB; if( *pp ) (*pp)->AddRef();
	*pOffset = aStreams[n].nOffset; *pStride = aStreams[n].nStride;
	return D3D_OK;
}
HRESULT StateDevice::SetIndices( IDirect3DIndexBuffer9 *p ) { _Swap( pIndices, p ); return D3D_OK; }
HRESULT StateDevice::Clear( DWORD nRects, const D3DRECT *, DWORD flags, D3DCOLOR, float, DWORD )
{
	if( bCensus ) g_Census.Count( g_Census.misc, "clear flags %lx rects %lu", (unsigned long)flags, (unsigned long)nRects );
	return D3D_OK;
}
HRESULT StateDevice::DrawPrimitive( D3DPRIMITIVETYPE t, UINT, UINT ) { CensusDraw( t, "dp" ); return D3D_OK; }
HRESULT StateDevice::DrawIndexedPrimitive( D3DPRIMITIVETYPE t, INT, UINT, UINT, UINT, UINT ) { CensusDraw( t, "dip" ); return D3D_OK; }
HRESULT StateDevice::DrawPrimitiveUP( D3DPRIMITIVETYPE t, UINT, const void *, UINT ) { CensusDraw( t, "dpup" ); return D3D_OK; }
HRESULT StateDevice::DrawIndexedPrimitiveUP( D3DPRIMITIVETYPE t, UINT, UINT, UINT, const void *, D3DFORMAT, const void *, UINT ) { CensusDraw( t, "dipup" ); return D3D_OK; }

// ---------------------------------------------------------------------------
// Census output
// ---------------------------------------------------------------------------
std::string StateDevice::CensusTexDesc( int i )
{
	if( !apTex[i] ) return "-";
	char sz[64];
	D3DRESOURCETYPE t = apTex[i]->GetType();
	D3DSURFACE_DESC d = {};
	if( t == D3DRTYPE_TEXTURE ) ((MemTexture *)apTex[i])->GetLevelDesc( 0, &d );
	else if( t == D3DRTYPE_CUBETEXTURE ) ((MemCube *)apTex[i])->GetLevelDesc( 0, &d );
	snprintf( sz, sizeof(sz), "%s:fmt%u%s", t == D3DRTYPE_CUBETEXTURE ? "cube" : "2d", (unsigned)d.Format, ( d.Usage & D3DUSAGE_RENDERTARGET ) ? "rt" : "" );
	return sz;
}

void StateDevice::CensusDraw( D3DPRIMITIVETYPE prim, const char *pszKind )
{
	if( !bCensus ) return;
	static const char *s_apszPrim[] = { "?", "points", "lines", "linestrip", "tris", "tristrip", "trifan" };
	const DWORD *rs = aRenderStates;
	std::string s;
	char sz[256];
	snprintf( sz, sizeof(sz), "%s %s | ", pszKind, (UINT)prim < 7 ? s_apszPrim[prim] : "?" ); s += sz;
	if( pVS ) { snprintf( sz, sizeof(sz), "vs%d ", pVS->nId ); s += sz; }
	else
	{
		snprintf( sz, sizeof(sz), "ff fvf=%lx light=%lu", (unsigned long)nFvf, (unsigned long)rs[D3DRS_LIGHTING] ); s += sz;
		if( rs[D3DRS_LIGHTING] )
		{
			int n = 0; for( bool b : abLight ) n += b;
			snprintf( sz, sizeof(sz), "(%d lights, spec=%lu, colorvertex=%lu, src d%lu a%lu s%lu e%lu)", n, (unsigned long)rs[D3DRS_SPECULARENABLE], (unsigned long)rs[D3DRS_COLORVERTEX],
				(unsigned long)rs[D3DRS_DIFFUSEMATERIALSOURCE], (unsigned long)rs[D3DRS_AMBIENTMATERIALSOURCE], (unsigned long)rs[D3DRS_SPECULARMATERIALSOURCE], (unsigned long)rs[D3DRS_EMISSIVEMATERIALSOURCE] );
			s += sz;
		}
		s += " ";
	}
	if( pPS ) { snprintf( sz, sizeof(sz), "ps%d", pPS->nId ); s += sz; }
	else
	{
		for( int i = 0; i < 8; i++ )
		{
			DWORD co = aTss[i][D3DTSS_COLOROP];
			if( co == D3DTOP_DISABLE || co == 0 ) break;
			snprintf( sz, sizeof(sz), "[s%d c%lu(%lx,%lx,%lx) a%lu(%lx,%lx,%lx) tci%lx ttf%lx res%lx %s]", i, (unsigned long)co,
				(unsigned long)aTss[i][D3DTSS_COLORARG1], (unsigned long)aTss[i][D3DTSS_COLORARG2], (unsigned long)aTss[i][D3DTSS_COLORARG0],
				(unsigned long)aTss[i][D3DTSS_ALPHAOP], (unsigned long)aTss[i][D3DTSS_ALPHAARG1], (unsigned long)aTss[i][D3DTSS_ALPHAARG2], (unsigned long)aTss[i][D3DTSS_ALPHAARG0],
				(unsigned long)aTss[i][D3DTSS_TEXCOORDINDEX], (unsigned long)aTss[i][D3DTSS_TEXTURETRANSFORMFLAGS], (unsigned long)aTss[i][D3DTSS_RESULTARG], CensusTexDesc( i ).c_str() );
			s += sz;
		}
	}
	if( pPS ) { for( int i = 0; i < 4; i++ ) { s += " t"; s += CensusTexDesc( i ); } }
	snprintf( sz, sizeof(sz), " | fog%lu tf%lu at%lu(%lu) ab%lu(%lu,%lu,op%lu) z%lu/%lu(%lu) cull%lu sten%lu cw%lx",
		(unsigned long)rs[D3DRS_FOGENABLE], (unsigned long)( rs[D3DRS_FOGTABLEMODE] * 10 + rs[D3DRS_FOGVERTEXMODE] ),
		(unsigned long)rs[D3DRS_ALPHATESTENABLE], (unsigned long)rs[D3DRS_ALPHAFUNC],
		(unsigned long)rs[D3DRS_ALPHABLENDENABLE], (unsigned long)rs[D3DRS_SRCBLEND], (unsigned long)rs[D3DRS_DESTBLEND], (unsigned long)rs[D3DRS_BLENDOP],
		(unsigned long)rs[D3DRS_ZENABLE], (unsigned long)rs[D3DRS_ZWRITEENABLE], (unsigned long)rs[D3DRS_ZFUNC],
		(unsigned long)rs[D3DRS_CULLMODE], (unsigned long)rs[D3DRS_STENCILENABLE], (unsigned long)rs[D3DRS_COLORWRITEENABLE] );
	s += sz;
	g_Census.draws[s]++;
}

void StateDevice::CensusDump()
{
	FILE *f = fopen( "d3d_census.txt", "w" );
	if( !f ) return;
	fprintf( f, "== render states (state value count)\n" );
	for( auto &e : g_Census.rs ) fprintf( f, "rs %d %lx %u\n", e.first.first, (unsigned long)e.first.second, e.second );
	fprintf( f, "== texture stage states (stage type value count)\n" );
	for( auto &e : g_Census.tss ) fprintf( f, "tss %d %d %lx %u\n", e.first.first / 100, e.first.first % 100, (unsigned long)e.first.second, e.second );
	fprintf( f, "== sampler states\n" );
	for( auto &e : g_Census.ss ) fprintf( f, "ss %d %d %lx %u\n", e.first.first / 100, e.first.first % 100, (unsigned long)e.first.second, e.second );
	fprintf( f, "== resources and misc\n" );
	for( auto &e : g_Census.formats ) fprintf( f, "%s  x%u\n", e.first.c_str(), e.second );
	for( auto &e : g_Census.misc ) fprintf( f, "%s  x%u\n", e.first.c_str(), e.second );
	fprintf( f, "== draw configurations (%zu)\n", g_Census.draws.size() );
	for( auto &e : g_Census.draws ) fprintf( f, "%8u  %s\n", e.second, e.first.c_str() );
	fclose( f );
	fprintf( stderr, "d3d census written (%zu draw configurations)\n", g_Census.draws.size() );
}

// ---------------------------------------------------------------------------
// IDirect3D9
// ---------------------------------------------------------------------------
namespace {

const struct { UINT w, h; } g_aModes[] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 960 }, { 1280, 1024 }, { 1600, 1200 }, { 1920, 1080 } };
const UINT g_nFixedModes = sizeof(g_aModes) / sizeof(g_aModes[0]);
// The fixed list plus the display's own size when it is not in it (the Vita's 960x544), so the game
// can render at the screen's native resolution.
bool _ExtraMode( UINT *pw, UINT *ph )
{
	const int w = GetSystemMetrics( SM_CXSCREEN ), h = GetSystemMetrics( SM_CYSCREEN );
	if( w <= 0 || h <= 0 ) return false;
	for( UINT i = 0; i < g_nFixedModes; i++ ) if( g_aModes[i].w == (UINT)w && g_aModes[i].h == (UINT)h ) return false;
	*pw = (UINT)w; *ph = (UINT)h;
	return true;
}
UINT _ModeCount( void ) { UINT w, h; return g_nFixedModes + ( _ExtraMode( &w, &h ) ? 1 : 0 ); }
PortCreateDeviceFn g_pfnCreateDevice;
const char *g_pszDeviceDesc = "POSIX headless Direct3D 9";

class PortD3D : public Null_IDirect3D9 {
public:
	UINT GetAdapterCount() override { return 1; }
	HRESULT GetAdapterIdentifier( UINT, DWORD, D3DADAPTER_IDENTIFIER9 *p ) override
	{
		memset( p, 0, sizeof(*p) );
		snprintf( p->Driver, sizeof(p->Driver), "port_posix" );
		snprintf( p->Description, sizeof(p->Description), "%s", g_pszDeviceDesc );
		snprintf( p->DeviceName, sizeof(p->DeviceName), "port" );
		return D3D_OK;
	}
	UINT GetAdapterModeCount( UINT, D3DFORMAT f ) override { return ( f == D3DFMT_X8R8G8B8 || f == D3DFMT_A8R8G8B8 || f == D3DFMT_R5G6B5 ) ? _ModeCount() : 0; }
	HRESULT EnumAdapterModes( UINT, D3DFORMAT f, UINT n, D3DDISPLAYMODE *p ) override
	{
		if( n < g_nFixedModes ) { *p = { g_aModes[n].w, g_aModes[n].h, 60, f }; return D3D_OK; }
		UINT w, h;
		if( n == g_nFixedModes && _ExtraMode( &w, &h ) ) { *p = { w, h, 60, f }; return D3D_OK; }
		return D3DERR_INVALIDCALL;
	}
	HRESULT GetAdapterDisplayMode( UINT, D3DDISPLAYMODE *p ) override { *p = { 1280, 960, 60, D3DFMT_X8R8G8B8 }; return D3D_OK; }
	HRESULT GetDeviceCaps( UINT, D3DDEVTYPE, D3DCAPS9 *p ) override { _FillCaps( p ); return D3D_OK; }
	HMONITOR GetAdapterMonitor( UINT ) override { return (HMONITOR)(uintptr_t)1; }
	HRESULT CreateDevice( UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *pPP, IDirect3DDevice9 **ppDev ) override
	{
		*ppDev = g_pfnCreateDevice ? g_pfnCreateDevice( this, pPP ) : new StateDevice( this, pPP );
		return *ppDev ? D3D_OK : D3DERR_NOTAVAILABLE;
	}
};

} // namespace

void port_PosixSetDeviceFactory( PortCreateDeviceFn pfn, const char *pszDescription )
{
	g_pfnCreateDevice = pfn;
	if( pszDescription ) g_pszDeviceDesc = pszDescription;
}

void port_PosixSetPresentHook( PortPresentHookFn pfn, void *pUser ) { g_pfnPresent = pfn; g_pPresentUser = pUser; }
void port_PosixSetPresentReadback( bool (*pfnWantPixels)( UINT nFrame ) ) { g_pfnWantPixels = pfnWantPixels; }

IDirect3D9 *WINAPI Direct3DCreate9( UINT ) { return new PortD3D; }
