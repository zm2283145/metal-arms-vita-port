// d3d9_state.h - the shared core of the port's Direct3D 9 devices (POSIX builds).
//
// Resources live in memory (textures, surfaces and buffers lock and keep their contents) and the
// device records all state with Direct3D 9's defaults. Two devices build on it:
//   - the headless device (d3d9_null.cpp): draws do nothing; the Linux test build and the census;
//   - the OpenGL device (port/gl/d3d9_gl.cpp): mirrors resources into GL objects (each resource has
//     a version that changes on every write and a GPU link the GL device owns) and draws.
#pragma once
#include <stdlib.h>
#include "windows.h"
#include "d3d9_null_base.h"

#include <map>
#include <string>
#include <vector>
#include <string.h>

namespace d3d9core {

struct FormatInfo { UINT nBlockBytes, nBlockW, nBlockH; };
FormatInfo Format( D3DFORMAT f );
inline UINT Pitch( D3DFORMAT f, UINT w ) { FormatInfo i = Format( f ); return ( ( w + i.nBlockW - 1 ) / i.nBlockW ) * i.nBlockBytes; }
inline UINT Rows( D3DFORMAT f, UINT h ) { FormatInfo i = Format( f ); return ( h + i.nBlockH - 1 ) / i.nBlockH; }
UINT LevelCount( UINT w, UINT h, UINT nLevels );

// What a GPU-backed device hangs off a resource (deleted with the resource).
struct GpuObject { virtual ~GpuObject() {} };

class StateDevice;

class MemSurface : public Null_IDirect3DSurface9 {
public:
	D3DSURFACE_DESC desc;
	std::vector<BYTE> mem;
	UINT nPitch;
	StateDevice *pDevice;
	IUnknown *pContainer = nullptr;		// texture or cube texture holding this level (not referenced)
	UINT nLevel = 0, nFace = 0;
	uint32_t nVersion = 1;				// changes whenever the CPU copy is written
	GpuObject *pGpu = nullptr;			// standalone surfaces (render targets, depth buffers)
	bool bGpuOwned = false;				// render target / depth: the GPU copy is the real one
	MemSurface( StateDevice *pDev, UINT w, UINT h, D3DFORMAT f, D3DPOOL pool, DWORD usage, D3DRESOURCETYPE type = D3DRTYPE_SURFACE );
	~MemSurface() override { delete pGpu; }
	HRESULT GetDevice( IDirect3DDevice9 **pp ) override;
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_SURFACE; }
	HRESULT GetDesc( D3DSURFACE_DESC *p ) override { *p = desc; return D3D_OK; }
	HRESULT GetContainer( REFIID riid, void **pp ) override
	{
		if( !pContainer ) { *pp = nullptr; return E_NOINTERFACE; }
		return pContainer->QueryInterface( riid, pp );
	}
	HRESULT LockRect( D3DLOCKED_RECT *p, const RECT *pRect, DWORD nFlags ) override;
	HRESULT UnlockRect() override;
};

template<class Base>
class MemBuffer : public Base {
public:
	std::vector<BYTE> mem;
	StateDevice *pDevice;
	uint32_t nVersion = 1;
	UINT nDirtyLo = 0, nDirtyHi = 0;	// byte range written since the GPU copy was last updated
	UINT nLockLo = 0, nLockHi = 0;
	GpuObject *pGpu = nullptr;
	MemBuffer( StateDevice *pDev, UINT n ) : mem( n ? n : 1 ), pDevice( pDev ) { nDirtyHi = (UINT)mem.size(); }
	~MemBuffer() override { delete pGpu; }
	HRESULT GetDevice( IDirect3DDevice9 **pp ) override;
	HRESULT Lock( UINT nOffset, UINT nSize, void **pp, DWORD ) override
	{
		if( nOffset >= mem.size() ) nOffset = 0;
		if( !nSize || nOffset + nSize > mem.size() ) nSize = (UINT)mem.size() - nOffset;
		nLockLo = nOffset; nLockHi = nOffset + nSize;
		*pp = mem.data() + nOffset;
		return D3D_OK;
	}
	HRESULT Unlock() override
	{
		// The engine writes past the range it locks (its HUD and draw-utility buffers; real D3D maps
		// the whole buffer, so that works there): everything from the lock offset on is dirty.
		nLockHi = (UINT)mem.size();
		if( nDirtyLo == nDirtyHi ) { nDirtyLo = nLockLo; nDirtyHi = nLockHi; }
		else { if( nLockLo < nDirtyLo ) nDirtyLo = nLockLo; if( nLockHi > nDirtyHi ) nDirtyHi = nLockHi; }
		nVersion++;
		return D3D_OK;
	}
};

class MemVB : public MemBuffer<Null_IDirect3DVertexBuffer9> {
public:
	D3DVERTEXBUFFER_DESC desc;
	MemVB( StateDevice *pDev, UINT n, DWORD usage, DWORD fvf, D3DPOOL pool ) : MemBuffer( pDev, n )
	{
		memset( &desc, 0, sizeof(desc) );
		desc.Format = D3DFMT_VERTEXDATA; desc.Type = D3DRTYPE_VERTEXBUFFER; desc.Usage = usage; desc.Pool = pool; desc.Size = n; desc.FVF = fvf;
	}
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_VERTEXBUFFER; }
	HRESULT GetDesc( D3DVERTEXBUFFER_DESC *p ) override { *p = desc; return D3D_OK; }
};

class MemIB : public MemBuffer<Null_IDirect3DIndexBuffer9> {
public:
	D3DINDEXBUFFER_DESC desc;
	MemIB( StateDevice *pDev, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool ) : MemBuffer( pDev, n )
	{
		memset( &desc, 0, sizeof(desc) );
		desc.Format = f; desc.Type = D3DRTYPE_INDEXBUFFER; desc.Usage = usage; desc.Pool = pool; desc.Size = n;
	}
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_INDEXBUFFER; }
	HRESULT GetDesc( D3DINDEXBUFFER_DESC *p ) override { *p = desc; return D3D_OK; }
};

class MemTexture : public Null_IDirect3DTexture9 {
public:
	std::vector<MemSurface *> levels;
	StateDevice *pDevice;
	GpuObject *pGpu = nullptr;
	MemTexture( StateDevice *pDev, UINT w, UINT h, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool );
	~MemTexture() override;
	HRESULT GetDevice( IDirect3DDevice9 **pp ) override;
	D3DRESOURCETYPE GetType() override { return D3DRTYPE_TEXTURE; }
	DWORD GetLevelCount() override { return (DWORD)levels.size(); }
	HRESULT GetLevelDesc( UINT n, D3DSURFACE_DESC *p ) override { if( n >= levels.size() ) return D3DERR_INVALIDCALL; *p = levels[n]->desc; p->Type = D3DRTYPE_TEXTURE; return D3D_OK; }
	HRESULT GetSurfaceLevel( UINT n, IDirect3DSurface9 **pp ) override { if( n >= levels.size() ) return D3DERR_INVALIDCALL; levels[n]->AddRef(); *pp = levels[n]; return D3D_OK; }
	HRESULT LockRect( UINT n, D3DLOCKED_RECT *p, const RECT *r, DWORD f ) override { if( n >= levels.size() ) return D3DERR_INVALIDCALL; return levels[n]->LockRect( p, r, f ); }
	HRESULT UnlockRect( UINT n ) override { if( n >= levels.size() ) return D3DERR_INVALIDCALL; return levels[n]->UnlockRect(); }
};

class MemCube : public Null_IDirect3DCubeTexture9 {
public:
	std::vector<MemSurface *> faces[6];
	StateDevice *pDevice;
	GpuObject *pGpu = nullptr;
	MemCube( StateDevice *pDev, UINT edge, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool );
	~MemCube() override;
	HRESULT GetDevice( IDirect3DDevice9 **pp ) override;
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
	HRESULT UnlockRect( D3DCUBEMAP_FACES face, UINT n ) override
	{
		if( (UINT)face >= 6 || n >= faces[0].size() ) return D3DERR_INVALIDCALL;
		return faces[face][n]->UnlockRect();
	}
};

class MemDecl : public Null_IDirect3DVertexDeclaration9 {
public:
	std::vector<D3DVERTEXELEMENT9> elems;
	HRESULT GetDeclaration( D3DVERTEXELEMENT9 *p, UINT *pn ) override
	{
		if( p ) { memcpy( p, elems.data(), elems.size() * sizeof(D3DVERTEXELEMENT9) ); p[elems.size()] = D3DDECL_END(); }
		*pn = (UINT)elems.size() + 1;
		return D3D_OK;
	}
};
class MemVS : public Null_IDirect3DVertexShader9 { public: int nId = 0; std::vector<DWORD> code; GpuObject *pGpu = nullptr; ~MemVS() override { delete pGpu; } };
class MemPS : public Null_IDirect3DPixelShader9 { public: int nId = 0; std::vector<DWORD> code; GpuObject *pGpu = nullptr; ~MemPS() override { delete pGpu; } };

struct Stream { IDirect3DVertexBuffer9 *pVB = nullptr; UINT nOffset = 0, nStride = 0; };

// The device: all state, Direct3D 9 defaults. Draw calls, Clear and Present are no-ops here; the
// OpenGL device overrides them (and the hooks below).
class StateDevice : public Null_IDirect3DDevice9 {
public:
	IDirect3D9 *pD3D;
	D3DPRESENT_PARAMETERS pp;
	MemSurface *pBack = nullptr, *pDepth = nullptr;
	IDirect3DSurface9 *pCurRT = nullptr, *pCurDepth = nullptr;
	D3DMATRIX aTransforms[512];
	DWORD aRenderStates[256];
	DWORD aTss[8][33];
	DWORD aSamp[8][14];
	IDirect3DBaseTexture9 *apTex[8] = {};
	float afVSConst[96][4];
	float afPSConst[8][4];
	uint32_t nVSConstVersion = 1, nPSConstVersion = 1;
	Stream aStreams[16];
	IDirect3DIndexBuffer9 *pIndices = nullptr;
	DWORD nFvf = 0;
	MemDecl *pDecl = nullptr;
	MemVS *pVS = nullptr;
	MemPS *pPS = nullptr;
	D3DVIEWPORT9 viewport;
	RECT rcScissor = { 0, 0, 0, 0 };
	D3DMATERIAL9 material;
	D3DLIGHT9 aLights[8];
	bool abLight[8] = {};
	UINT nFrame = 0;
	int nShaders = 0;
	bool bCensus;

	StateDevice( IDirect3D9 *p, const D3DPRESENT_PARAMETERS *pPP );
	~StateDevice() override;
	void SetDefaultStates();
	virtual void CreateBuffers( const D3DPRESENT_PARAMETERS *pPP );
	virtual void DropBuffers();

	// Hooks for a GPU-backed device.
	virtual void ReadbackSurface( MemSurface * ) {}			// before the CPU reads a render target
	virtual void OnPresent() {}

	// IDirect3DDevice9 (state)
	HRESULT GetDirect3D( IDirect3D9 **pp9 ) override { *pp9 = pD3D; pD3D->AddRef(); return D3D_OK; }
	HRESULT GetDeviceCaps( D3DCAPS9 *p ) override;
	HRESULT GetDisplayMode( UINT, D3DDISPLAYMODE *p ) override { *p = { pp.BackBufferWidth, pp.BackBufferHeight, 60, D3DFMT_X8R8G8B8 }; return D3D_OK; }
	UINT GetAvailableTextureMem() override { return 512u << 20; }
	HRESULT TestCooperativeLevel() override { return D3D_OK; }
	HRESULT Reset( D3DPRESENT_PARAMETERS *pPP ) override { DropBuffers(); CreateBuffers( pPP ); return D3D_OK; }
	HRESULT Present( const RECT *, const RECT *, HWND, const RGNDATA * ) override;
	HRESULT GetBackBuffer( UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9 **ppS ) override { pBack->AddRef(); *ppS = pBack; return D3D_OK; }
	HRESULT GetRenderTarget( DWORD, IDirect3DSurface9 **ppS ) override { if( !pCurRT ) return D3DERR_NOTFOUND; pCurRT->AddRef(); *ppS = pCurRT; return D3D_OK; }
	HRESULT SetRenderTarget( DWORD, IDirect3DSurface9 *p ) override;
	HRESULT GetDepthStencilSurface( IDirect3DSurface9 **ppS ) override { if( !pCurDepth ) { *ppS = nullptr; return D3DERR_NOTFOUND; } pCurDepth->AddRef(); *ppS = pCurDepth; return D3D_OK; }
	HRESULT SetDepthStencilSurface( IDirect3DSurface9 *p ) override;

	HRESULT CreateTexture( UINT w, UINT h, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DTexture9 **ppT, HANDLE * ) override;
	HRESULT CreateCubeTexture( UINT edge, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DCubeTexture9 **ppT, HANDLE * ) override;
	HRESULT CreateVertexBuffer( UINT n, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9 **ppB, HANDLE * ) override { *ppB = new MemVB( this, n, usage, fvf, pool ); return D3D_OK; }
	HRESULT CreateIndexBuffer( UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DIndexBuffer9 **ppB, HANDLE * ) override { *ppB = new MemIB( this, n, usage, f, pool ); return D3D_OK; }
	HRESULT CreateRenderTarget( UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9 **ppS, HANDLE * ) override;
	HRESULT CreateDepthStencilSurface( UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9 **ppS, HANDLE * ) override;
	HRESULT CreateOffscreenPlainSurface( UINT w, UINT h, D3DFORMAT f, D3DPOOL pool, IDirect3DSurface9 **ppS, HANDLE * ) override { *ppS = new MemSurface( this, w, h, f, pool, 0 ); return D3D_OK; }
	HRESULT GetRenderTargetData( IDirect3DSurface9 *pSrc, IDirect3DSurface9 *pDst ) override { return CopySurface( pSrc, pDst ); }
	HRESULT GetFrontBufferData( UINT, IDirect3DSurface9 *pDst ) override { return CopySurface( pBack, pDst ); }
	HRESULT StretchRect( IDirect3DSurface9 *pSrc, const RECT *pSrcRect, IDirect3DSurface9 *pDst, const RECT *pDstRect, D3DTEXTUREFILTERTYPE ) override;
	HRESULT UpdateSurface( IDirect3DSurface9 *pSrc, const RECT *pSrcRect, IDirect3DSurface9 *pDst, const POINT * ) override;
	HRESULT UpdateTexture( IDirect3DBaseTexture9 *pSrc, IDirect3DBaseTexture9 *pDst ) override;
	HRESULT CopySurface( IDirect3DSurface9 *pSrc, IDirect3DSurface9 *pDst );
	HRESULT CreateVertexDeclaration( const D3DVERTEXELEMENT9 *pElems, IDirect3DVertexDeclaration9 **ppD ) override;
	HRESULT CreateVertexShader( const DWORD *pCode, IDirect3DVertexShader9 **ppS ) override;
	HRESULT CreatePixelShader( const DWORD *pCode, IDirect3DPixelShader9 **ppS ) override;

	HRESULT SetTransform( D3DTRANSFORMSTATETYPE n, const D3DMATRIX *p ) override;
	HRESULT GetTransform( D3DTRANSFORMSTATETYPE n, D3DMATRIX *p ) override { if( (UINT)n < 512 ) *p = aTransforms[n]; return D3D_OK; }
	HRESULT MultiplyTransform( D3DTRANSFORMSTATETYPE n, const D3DMATRIX *p ) override;
	HRESULT SetRenderState( D3DRENDERSTATETYPE n, DWORD v ) override;
	HRESULT GetRenderState( D3DRENDERSTATETYPE n, DWORD *p ) override { *p = (UINT)n < 256 ? aRenderStates[n] : 0; return D3D_OK; }
	HRESULT SetViewport( const D3DVIEWPORT9 *p ) override { viewport = *p; return D3D_OK; }
	HRESULT GetViewport( D3DVIEWPORT9 *p ) override { *p = viewport; return D3D_OK; }
	HRESULT SetScissorRect( const RECT *p ) override;
	HRESULT GetScissorRect( RECT *p ) override { *p = rcScissor; return D3D_OK; }
	HRESULT SetMaterial( const D3DMATERIAL9 *p ) override { material = *p; return D3D_OK; }
	HRESULT GetMaterial( D3DMATERIAL9 *p ) override { *p = material; return D3D_OK; }
	HRESULT SetLight( DWORD n, const D3DLIGHT9 *p ) override;
	HRESULT GetLight( DWORD n, D3DLIGHT9 *p ) override { if( n < 8 ) *p = aLights[n]; return D3D_OK; }
	HRESULT LightEnable( DWORD n, WINBOOL b ) override { if( n < 8 ) abLight[n] = b != 0; return D3D_OK; }
	HRESULT GetLightEnable( DWORD n, WINBOOL *p ) override { *p = n < 8 && abLight[n]; return D3D_OK; }
	HRESULT SetClipPlane( DWORD n, const float * ) override;
	HRESULT SetTexture( DWORD n, IDirect3DBaseTexture9 *p ) override;
	HRESULT GetTexture( DWORD n, IDirect3DBaseTexture9 **pp ) override { *pp = n < 8 ? apTex[n] : nullptr; if( *pp ) (*pp)->AddRef(); return D3D_OK; }
	HRESULT SetTextureStageState( DWORD n, D3DTEXTURESTAGESTATETYPE t, DWORD v ) override;
	HRESULT GetTextureStageState( DWORD n, D3DTEXTURESTAGESTATETYPE t, DWORD *p ) override { *p = ( n < 8 && (UINT)t < 33 ) ? aTss[n][t] : 0; return D3D_OK; }
	HRESULT SetSamplerState( DWORD n, D3DSAMPLERSTATETYPE t, DWORD v ) override;
	HRESULT GetSamplerState( DWORD n, D3DSAMPLERSTATETYPE t, DWORD *p ) override { *p = ( n < 8 && (UINT)t < 14 ) ? aSamp[n][t] : 0; return D3D_OK; }
	HRESULT SetFVF( DWORD v ) override { nFvf = v; pDecl = nullptr; return D3D_OK; }
	HRESULT GetFVF( DWORD *p ) override { *p = nFvf; return D3D_OK; }
	HRESULT SetVertexDeclaration( IDirect3DVertexDeclaration9 *p ) override;
	HRESULT SetVertexShader( IDirect3DVertexShader9 *p ) override { pVS = (MemVS *)p; return D3D_OK; }
	HRESULT SetPixelShader( IDirect3DPixelShader9 *p ) override { pPS = (MemPS *)p; return D3D_OK; }
	HRESULT SetVertexShaderConstantF( UINT n, const float *p, UINT nCount ) override;
	HRESULT GetVertexShaderConstantF( UINT n, float *p, UINT nCount ) override;
	HRESULT SetPixelShaderConstantF( UINT n, const float *p, UINT nCount ) override;
	HRESULT GetPixelShaderConstantF( UINT n, float *p, UINT nCount ) override;
	HRESULT SetStreamSource( UINT n, IDirect3DVertexBuffer9 *p, UINT nOffset, UINT nStride ) override;
	HRESULT GetStreamSource( UINT n, IDirect3DVertexBuffer9 **pp, UINT *pOffset, UINT *pStride ) override;
	HRESULT SetIndices( IDirect3DIndexBuffer9 *p ) override;
	HRESULT GetIndices( IDirect3DIndexBuffer9 **pp ) override { *pp = pIndices; if( pIndices ) pIndices->AddRef(); return D3D_OK; }
	HRESULT Clear( DWORD nRects, const D3DRECT *pRects, DWORD flags, D3DCOLOR color, float z, DWORD stencil ) override;
	HRESULT DrawPrimitive( D3DPRIMITIVETYPE t, UINT nStart, UINT nPrims ) override;
	HRESULT DrawIndexedPrimitive( D3DPRIMITIVETYPE t, INT nBase, UINT nMin, UINT nVerts, UINT nStartIndex, UINT nPrims ) override;
	HRESULT DrawPrimitiveUP( D3DPRIMITIVETYPE t, UINT nPrims, const void *pData, UINT nStride ) override;
	HRESULT DrawIndexedPrimitiveUP( D3DPRIMITIVETYPE t, UINT nMin, UINT nVerts, UINT nPrims, const void *pIdx, D3DFORMAT idxFmt, const void *pData, UINT nStride ) override;

	// Census (MA_PORT_D3D_CENSUS=N, d3d9_null.cpp): every distinct state value, format and draw
	// configuration, written to d3d_census.txt every N presented frames.
	void CensusDraw( D3DPRIMITIVETYPE prim, const char *pszKind );
	void CensusDump();
	std::string CensusTexDesc( int i );
};

} // namespace d3d9core

// The device factory Direct3DCreate9 uses (d3d9_null.cpp): the headless device unless a platform
// backend installed another one (the OpenGL device) before the engine creates its device.
typedef IDirect3DDevice9 *(*PortCreateDeviceFn)( IDirect3D9 *pD3D, const D3DPRESENT_PARAMETERS *pPP );
void port_PosixSetDeviceFactory( PortCreateDeviceFn pfn, const char *pszDescription );
