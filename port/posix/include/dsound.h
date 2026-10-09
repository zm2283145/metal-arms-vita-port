// dsound.h for POSIX builds: the part of DirectSound 8 that Fang's fdx8audio.cpp uses.
//
// port/posix/dsound_soft.cpp implements it as a small software mixer (16-bit PCM secondary buffers
// with volume, pan, frequency, looping and head-relative 3D attenuation) that renders into the
// platform's audio output (SDL, the console audio API, or a silent real-time clock when there is
// no device), so play cursors advance in real time and streaming works the same way as on Windows.
#pragma once
#include "windows.h"
#include "mmreg.h"
#include <d3d9types.h>		// D3DVECTOR

#define DS_OK						S_OK
#define DSERR_GENERIC				E_FAIL
#define DSERR_INVALIDPARAM			E_INVALIDARG
#define DSERR_OUTOFMEMORY			E_OUTOFMEMORY
#define DSERR_UNSUPPORTED			E_NOTIMPL
#define DSERR_NODRIVER				((HRESULT)0x88780078)
#define DSERR_BUFFERLOST			((HRESULT)0x88780096)

#define DSSCL_NORMAL				1
#define DSSCL_PRIORITY				2

#define DSBCAPS_PRIMARYBUFFER		0x00000001
#define DSBCAPS_STATIC				0x00000002
#define DSBCAPS_LOCHARDWARE			0x00000004
#define DSBCAPS_LOCSOFTWARE			0x00000008
#define DSBCAPS_CTRL3D				0x00000010
#define DSBCAPS_CTRLFREQUENCY		0x00000020
#define DSBCAPS_CTRLPAN				0x00000040
#define DSBCAPS_CTRLVOLUME			0x00000080
#define DSBCAPS_CTRLPOSITIONNOTIFY	0x00000100
#define DSBCAPS_STICKYFOCUS			0x00004000
#define DSBCAPS_GLOBALFOCUS			0x00008000
#define DSBCAPS_GETCURRENTPOSITION2	0x00010000
#define DSBCAPS_MUTE3DATMAXDISTANCE	0x00020000
#define DSBCAPS_LOCDEFER			0x00040000

#define DSBPLAY_LOOPING				0x00000001
#define DSBLOCK_FROMWRITECURSOR		0x00000001
#define DSBLOCK_ENTIREBUFFER		0x00000002
#define DSBSTATUS_PLAYING			0x00000001
#define DSBSTATUS_BUFFERLOST		0x00000002
#define DSBSTATUS_LOOPING			0x00000004

#define DSBVOLUME_MIN				(-10000)
#define DSBVOLUME_MAX				0
#define DSBPAN_LEFT					(-10000)
#define DSBPAN_CENTER				0
#define DSBPAN_RIGHT				10000
#define DSBFREQUENCY_ORIGINAL		0
#define DSBFREQUENCY_MIN			100
#define DSBFREQUENCY_MAX			200000

#define DS3D_IMMEDIATE				0x00000000
#define DS3D_DEFERRED				0x00000001
#define DS3DMODE_NORMAL				0x00000000
#define DS3DMODE_HEADRELATIVE		0x00000001
#define DS3DMODE_DISABLE			0x00000002
#define DS3D_MINDISTANCEFACTOR		1.175494351e-38f
#define DS3D_MAXDISTANCEFACTOR		3.402823466e+38f
#define DS3D_DEFAULTDISTANCEFACTOR	1.0f
#define DS3D_MINROLLOFFFACTOR		0.0f
#define DS3D_MAXROLLOFFFACTOR		10.0f
#define DS3D_DEFAULTROLLOFFFACTOR	1.0f
#define DS3D_MINDOPPLERFACTOR		0.0f
#define DS3D_MAXDOPPLERFACTOR		10.0f
#define DS3D_DEFAULTDOPPLERFACTOR	1.0f
#define DS3D_DEFAULTMINDISTANCE		1.0f
#define DS3D_DEFAULTMAXDISTANCE		1000000000.0f
#define DS3D_MINCONEANGLE			0
#define DS3D_MAXCONEANGLE			360
#define DS3D_DEFAULTCONEANGLE		DS3D_MAXCONEANGLE
#define DS3D_DEFAULTCONEOUTSIDEVOLUME DSBVOLUME_MAX

typedef struct _DSBUFFERDESC {
	DWORD dwSize, dwFlags, dwBufferBytes, dwReserved;
	LPWAVEFORMATEX lpwfxFormat;
	GUID guid3DAlgorithm;
} DSBUFFERDESC, *LPDSBUFFERDESC;
typedef const DSBUFFERDESC *LPCDSBUFFERDESC;

typedef struct _DS3DBUFFER {
	DWORD dwSize;
	D3DVECTOR vPosition, vVelocity;
	DWORD dwInsideConeAngle, dwOutsideConeAngle;
	D3DVECTOR vConeOrientation;
	LONG lConeOutsideVolume;
	FLOAT flMinDistance, flMaxDistance;
	DWORD dwMode;
} DS3DBUFFER, *LPDS3DBUFFER;
typedef const DS3DBUFFER *LPCDS3DBUFFER;

typedef struct _DS3DLISTENER {
	DWORD dwSize;
	D3DVECTOR vPosition, vVelocity, vOrientFront, vOrientTop;
	FLOAT flDistanceFactor, flRolloffFactor, flDopplerFactor;
} DS3DLISTENER, *LPDS3DLISTENER;

struct IDirectSoundBuffer : public IUnknown {
	virtual HRESULT GetStatus( LPDWORD pnStatus ) = 0;
	virtual HRESULT GetCurrentPosition( LPDWORD pnPlay, LPDWORD pnWrite ) = 0;
	virtual HRESULT GetFrequency( LPDWORD pnFrequency ) = 0;
	virtual HRESULT GetVolume( LPLONG pnVolume ) = 0;
	virtual HRESULT Lock( DWORD nOffset, DWORD nBytes, LPVOID *ppv1, LPDWORD pn1, LPVOID *ppv2, LPDWORD pn2, DWORD nFlags ) = 0;
	virtual HRESULT Unlock( LPVOID pv1, DWORD n1, LPVOID pv2, DWORD n2 ) = 0;
	virtual HRESULT Play( DWORD nReserved, DWORD nPriority, DWORD nFlags ) = 0;
	virtual HRESULT Stop() = 0;
	virtual HRESULT SetCurrentPosition( DWORD nPosition ) = 0;
	virtual HRESULT SetFormat( LPCWAVEFORMATEX pFormat ) = 0;
	virtual HRESULT SetVolume( LONG nVolume ) = 0;
	virtual HRESULT SetPan( LONG nPan ) = 0;
	virtual HRESULT SetFrequency( DWORD nFrequency ) = 0;
	virtual HRESULT Restore() = 0;
};
struct IDirectSoundBuffer8 : public IDirectSoundBuffer {};
typedef IDirectSoundBuffer *LPDIRECTSOUNDBUFFER;
typedef IDirectSoundBuffer8 *LPDIRECTSOUNDBUFFER8;

struct IDirectSound3DBuffer : public IUnknown {
	virtual HRESULT SetAllParameters( LPCDS3DBUFFER p, DWORD nApply ) = 0;
	virtual HRESULT GetAllParameters( LPDS3DBUFFER p ) = 0;
	virtual HRESULT SetPosition( FLOAT x, FLOAT y, FLOAT z, DWORD nApply ) = 0;
	virtual HRESULT SetVelocity( FLOAT x, FLOAT y, FLOAT z, DWORD nApply ) = 0;
	virtual HRESULT SetMinDistance( FLOAT f, DWORD nApply ) = 0;
	virtual HRESULT SetMaxDistance( FLOAT f, DWORD nApply ) = 0;
	virtual HRESULT SetMode( DWORD nMode, DWORD nApply ) = 0;
};
struct IDirectSound3DBuffer8 : public IDirectSound3DBuffer {};
typedef IDirectSound3DBuffer *LPDIRECTSOUND3DBUFFER;
typedef IDirectSound3DBuffer8 *LPDIRECTSOUND3DBUFFER8;

struct IDirectSound3DListener : public IUnknown {
	virtual HRESULT SetAllParameters( const DS3DLISTENER *p, DWORD nApply ) = 0;
	virtual HRESULT SetPosition( FLOAT x, FLOAT y, FLOAT z, DWORD nApply ) = 0;
	virtual HRESULT SetVelocity( FLOAT x, FLOAT y, FLOAT z, DWORD nApply ) = 0;
	virtual HRESULT SetOrientation( FLOAT xF, FLOAT yF, FLOAT zF, FLOAT xT, FLOAT yT, FLOAT zT, DWORD nApply ) = 0;
	virtual HRESULT SetDistanceFactor( FLOAT f, DWORD nApply ) = 0;
	virtual HRESULT SetRolloffFactor( FLOAT f, DWORD nApply ) = 0;
	virtual HRESULT SetDopplerFactor( FLOAT f, DWORD nApply ) = 0;
	virtual HRESULT CommitDeferredSettings() = 0;
};
struct IDirectSound3DListener8 : public IDirectSound3DListener {};
typedef IDirectSound3DListener *LPDIRECTSOUND3DLISTENER;
typedef IDirectSound3DListener8 *LPDIRECTSOUND3DLISTENER8;

struct IDirectSound : public IUnknown {
	virtual HRESULT CreateSoundBuffer( LPCDSBUFFERDESC pDesc, LPDIRECTSOUNDBUFFER *ppBuffer, IUnknown *pOuter ) = 0;
	virtual HRESULT SetCooperativeLevel( HWND h, DWORD nLevel ) = 0;
	virtual HRESULT DuplicateSoundBuffer( LPDIRECTSOUNDBUFFER pOriginal, LPDIRECTSOUNDBUFFER *ppDuplicate ) = 0;
};
struct IDirectSound8 : public IDirectSound {};
typedef IDirectSound *LPDIRECTSOUND;
typedef IDirectSound8 *LPDIRECTSOUND8;

extern const GUID IID_IDirectSound3DBuffer;
extern const GUID IID_IDirectSound3DListener;
extern const GUID IID_IDirectSoundBuffer8;
extern "C" HRESULT DirectSoundCreate8( const GUID *pDevice, LPDIRECTSOUND8 *ppDS, IUnknown *pOuter );
