// dsound_soft.cpp - a software DirectSound 8 for the POSIX builds (see port/posix/include/dsound.h).
//
// Secondary buffers hold 8- or 16-bit PCM, mono or stereo, at any rate. A mixer thread renders them
// in 10 ms blocks at 48 kHz stereo (volume, pan, frequency, looping, head-relative 3D distance and
// pan) and hands each block to the platform's audio sink (port_PosixAudioSetSink); with no sink the
// blocks are dropped but timing is kept, so play cursors always advance in real time.
#include "dsound.h"
#include "dsound_soft.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>
#include <vector>
#include <string.h>
#include <stdio.h>

const GUID IID_IDirectSound3DBuffer = { 0x279AFA86, 0x4981, 0x11CE, { 0xA5, 0x21, 0x00, 0x20, 0xAF, 0x0B, 0xE5, 0x60 } };
const GUID IID_IDirectSound3DListener = { 0x279AFA84, 0x4981, 0x11CE, { 0xA5, 0x21, 0x00, 0x20, 0xAF, 0x0B, 0xE5, 0x60 } };
const GUID IID_IDirectSoundBuffer8 = { 0x6825A449, 0x7524, 0x4D82, { 0x92, 0x0F, 0x50, 0xE3, 0x6A, 0xB3, 0xAB, 0x1E } };

extern "C" void port_ConsoleLogHook( const char *psz ) __attribute__(( weak ));

namespace {

const int kOutRate = 48000;
const int kBlockFrames = 480;			// 10 ms

std::recursive_mutex g_Lock;			// all buffer state
PortAudioSinkFn g_pfnSink;
void *g_pSinkUser;

float _VolToGain( LONG v ) { if( v <= DSBVOLUME_MIN ) return 0.0f; if( v >= 0 ) return 1.0f; return powf( 10.0f, (float)v / 2000.0f ); }

struct Listener3D {
	float fDistanceFactor = 1.0f, fRolloff = 1.0f;
	D3DVECTOR vPos = { 0, 0, 0 }, vFront = { 0, 0, 1 }, vTop = { 0, 1, 0 };
} g_Listener;

class SoftBuffer;
std::vector<SoftBuffer *> g_Buffers;

class Soft3DBuffer;

class SoftBuffer : public IDirectSoundBuffer8 {
public:
	std::atomic<ULONG> nRefs{ 1 };
	std::vector<uint8_t> data;
	WAVEFORMATEX fmt;
	DWORD nFlags;
	bool bPrimary;
	LONG nVolume = 0, nPan = 0;
	DWORD nFrequency = 0;			// 0 = the format's rate
	bool bPlaying = false, bLooping = false;
	double dPos = 0.0;				// in frames
	// 3D (head-relative positions from fdx8audio.cpp)
	DS3DBUFFER p3D;
	Soft3DBuffer *p3DIface = nullptr;

	SoftBuffer( const DSBUFFERDESC *pDesc )
	{
		nFlags = pDesc->dwFlags;
		bPrimary = !!( nFlags & DSBCAPS_PRIMARYBUFFER );
		memset( &fmt, 0, sizeof(fmt) );
		if( pDesc->lpwfxFormat ) fmt = *pDesc->lpwfxFormat;
		else { fmt.wFormatTag = WAVE_FORMAT_PCM; fmt.nChannels = 2; fmt.nSamplesPerSec = kOutRate; fmt.wBitsPerSample = 16; fmt.nBlockAlign = 4; fmt.nAvgBytesPerSec = kOutRate * 4; }
		if( !fmt.nBlockAlign ) fmt.nBlockAlign = (WORD)( fmt.nChannels * fmt.wBitsPerSample / 8 );
		if( !bPrimary ) data.assign( pDesc->dwBufferBytes, fmt.wBitsPerSample == 8 ? 0x80 : 0 );
		memset( &p3D, 0, sizeof(p3D) );
		p3D.dwSize = sizeof(p3D);
		p3D.flMinDistance = DS3D_DEFAULTMINDISTANCE;
		p3D.flMaxDistance = DS3D_DEFAULTMAXDISTANCE;
		p3D.dwMode = DS3DMODE_NORMAL;
	}
	~SoftBuffer();

	DWORD Frames() const { return fmt.nBlockAlign ? (DWORD)( data.size() / fmt.nBlockAlign ) : 0; }

	// IUnknown
	HRESULT QueryInterface( REFIID riid, void **ppv ) override;
	ULONG AddRef() override { return ++nRefs; }
	ULONG Release() override
	{
		ULONG n = --nRefs;
		if( n == 0 ) delete this;
		return n;
	}
	// IDirectSoundBuffer
	HRESULT GetStatus( LPDWORD pn ) override
	{
		std::lock_guard<std::recursive_mutex> g( g_Lock );
		*pn = ( bPlaying ? DSBSTATUS_PLAYING : 0 ) | ( bPlaying && bLooping ? DSBSTATUS_LOOPING : 0 );
		return DS_OK;
	}
	HRESULT GetCurrentPosition( LPDWORD pnPlay, LPDWORD pnWrite ) override
	{
		std::lock_guard<std::recursive_mutex> g( g_Lock );
		DWORD nPlay = (DWORD)dPos * fmt.nBlockAlign;
		if( nPlay >= data.size() ) nPlay = 0;
		if( pnPlay ) *pnPlay = nPlay;
		if( pnWrite )
		{
			// DirectSound keeps the write cursor ~15 ms ahead of the play cursor.
			DWORD nAhead = ( fmt.nAvgBytesPerSec * 15 / 1000 ) / fmt.nBlockAlign * fmt.nBlockAlign;
			*pnWrite = data.empty() ? 0 : (DWORD)( ( nPlay + nAhead ) % data.size() );
		}
		return DS_OK;
	}
	HRESULT GetFrequency( LPDWORD pn ) override { *pn = nFrequency ? nFrequency : fmt.nSamplesPerSec; return DS_OK; }
	HRESULT GetVolume( LPLONG pn ) override { *pn = nVolume; return DS_OK; }
	HRESULT Lock( DWORD nOffset, DWORD nBytes, LPVOID *ppv1, LPDWORD pn1, LPVOID *ppv2, LPDWORD pn2, DWORD nLockFlags ) override
	{
		if( bPrimary || data.empty() ) return DSERR_INVALIDPARAM;
		if( nLockFlags & DSBLOCK_ENTIREBUFFER ) { nOffset = 0; nBytes = (DWORD)data.size(); }
		if( nLockFlags & DSBLOCK_FROMWRITECURSOR ) { DWORD w; GetCurrentPosition( NULL, &w ); nOffset = w; }
		if( nOffset >= data.size() || nBytes > data.size() ) return DSERR_INVALIDPARAM;
		const DWORD nFirst = (DWORD)std::min<size_t>( nBytes, data.size() - nOffset );
		*ppv1 = data.data() + nOffset;
		*pn1 = nFirst;
		if( ppv2 ) *ppv2 = ( nBytes > nFirst ) ? data.data() : nullptr;
		if( pn2 ) *pn2 = nBytes - nFirst;
		return DS_OK;
	}
	HRESULT Unlock( LPVOID, DWORD, LPVOID, DWORD ) override { return DS_OK; }
	HRESULT Play( DWORD, DWORD, DWORD nPlayFlags ) override
	{
		std::lock_guard<std::recursive_mutex> g( g_Lock );
		bPlaying = true;
		bLooping = !!( nPlayFlags & DSBPLAY_LOOPING );
		return DS_OK;
	}
	HRESULT Stop() override { std::lock_guard<std::recursive_mutex> g( g_Lock ); bPlaying = false; return DS_OK; }
	HRESULT SetCurrentPosition( DWORD nPos ) override
	{
		std::lock_guard<std::recursive_mutex> g( g_Lock );
		dPos = fmt.nBlockAlign ? (double)( nPos / fmt.nBlockAlign ) : 0.0;
		return DS_OK;
	}
	HRESULT SetFormat( LPCWAVEFORMATEX p ) override { if( bPrimary && p ) fmt = *p; return DS_OK; }
	HRESULT SetVolume( LONG n ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); nVolume = std::max<LONG>( DSBVOLUME_MIN, std::min<LONG>( DSBVOLUME_MAX, n ) ); return DS_OK; }
	HRESULT SetPan( LONG n ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); nPan = std::max<LONG>( DSBPAN_LEFT, std::min<LONG>( DSBPAN_RIGHT, n ) ); return DS_OK; }
	HRESULT SetFrequency( DWORD n ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); nFrequency = n; return DS_OK; }
	HRESULT Restore() override { return DS_OK; }

	void Sample( DWORD n, bool b16, bool bStereo, float *pl, float *pr ) const
	{
		const uint8_t *p = data.data() + (size_t)n * fmt.nBlockAlign;
		if( b16 ) { int16_t s0, s1; memcpy( &s0, p, 2 ); s1 = s0; if( bStereo ) memcpy( &s1, p + 2, 2 ); *pl = s0 / 32768.0f; *pr = s1 / 32768.0f; }
		else { *pl = ( p[0] - 128 ) / 128.0f; *pr = bStereo ? ( p[1] - 128 ) / 128.0f : *pl; }
	}

	// Mixes this buffer into pOut (interleaved stereo float, nFrames). g_Lock held.
	void Mix( float *pOut, int nFrames )
	{
		if( !bPlaying || data.empty() || !fmt.nBlockAlign ) return;
		const DWORD nTotal = Frames();
		const double dStep = (double)( nFrequency ? nFrequency : fmt.nSamplesPerSec ) / kOutRate;
		float fGain = _VolToGain( nVolume ), fPan = (float)nPan / 10000.0f;
		if( nFlags & DSBCAPS_CTRL3D ) Apply3D( fGain, fPan );
		const float fL = fGain * ( fPan > 0.0f ? 1.0f - fPan : 1.0f ), fR = fGain * ( fPan < 0.0f ? 1.0f + fPan : 1.0f );
		const bool b16 = fmt.wBitsPerSample == 16, bStereo = fmt.nChannels >= 2;
		for( int i = 0; i < nFrames; i++ )
		{
			DWORD n = (DWORD)dPos;
			if( n >= nTotal )
			{
				if( !bLooping ) { bPlaying = false; dPos = 0.0; return; }
				dPos -= nTotal * floor( dPos / nTotal );
				n = (DWORD)dPos;
				if( n >= nTotal ) n = 0;
			}
			// Linear interpolation between this frame and the next (nearest-sample resampling of the
			// GameCube's 22-32 kHz sounds up to 48 kHz aliases badly).
			DWORD n2 = n + 1;
			if( n2 >= nTotal ) n2 = bLooping ? 0 : n;
			const float fFrac = (float)( dPos - (double)n );
			float l, r, l2, r2;
			Sample( n, b16, bStereo, &l, &r );
			Sample( n2, b16, bStereo, &l2, &r2 );
			l += ( l2 - l ) * fFrac;
			r += ( r2 - r ) * fFrac;
			pOut[i * 2] += l * fL;
			pOut[i * 2 + 1] += r * fR;
			dPos += dStep;
		}
	}

	// DirectSound 3D: rolloff from the minimum distance, mute (or clamp) at the maximum, and a pan
	// from the head-relative x direction. Positions are in the engine's units.
	void Apply3D( float &fGain, float &fPan )
	{
		if( p3D.dwMode == DS3DMODE_DISABLE ) return;
		D3DVECTOR v = p3D.vPosition;
		if( p3D.dwMode != DS3DMODE_HEADRELATIVE ) { v.x -= g_Listener.vPos.x; v.y -= g_Listener.vPos.y; v.z -= g_Listener.vPos.z; }
		float fDist = sqrtf( v.x * v.x + v.y * v.y + v.z * v.z );
		const float fMin = std::max( p3D.flMinDistance, 1e-6f );
		if( fDist > p3D.flMaxDistance )
		{
			if( nFlags & DSBCAPS_MUTE3DATMAXDISTANCE ) { fGain = 0.0f; return; }
			fDist = p3D.flMaxDistance;
		}
		if( fDist > fMin ) fGain *= fMin / ( fMin + g_Listener.fRolloff * ( fDist - fMin ) );
		if( fDist > 1e-6f ) fPan = std::max( -1.0f, std::min( 1.0f, fPan + v.x / fDist ) );
	}
};

class Soft3DBuffer : public IDirectSound3DBuffer8 {
public:
	SoftBuffer *pOwner;
	explicit Soft3DBuffer( SoftBuffer *p ) : pOwner( p ) {}
	HRESULT QueryInterface( REFIID riid, void **ppv ) override { return pOwner->QueryInterface( riid, ppv ); }
	ULONG AddRef() override { return pOwner->AddRef(); }
	ULONG Release() override { return pOwner->Release(); }
	HRESULT SetAllParameters( LPCDS3DBUFFER p, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); pOwner->p3D = *p; return DS_OK; }
	HRESULT GetAllParameters( LPDS3DBUFFER p ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); *p = pOwner->p3D; return DS_OK; }
	HRESULT SetPosition( FLOAT x, FLOAT y, FLOAT z, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); pOwner->p3D.vPosition = { x, y, z }; return DS_OK; }
	HRESULT SetVelocity( FLOAT x, FLOAT y, FLOAT z, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); pOwner->p3D.vVelocity = { x, y, z }; return DS_OK; }
	HRESULT SetMinDistance( FLOAT f, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); pOwner->p3D.flMinDistance = f; return DS_OK; }
	HRESULT SetMaxDistance( FLOAT f, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); pOwner->p3D.flMaxDistance = f; return DS_OK; }
	HRESULT SetMode( DWORD n, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); pOwner->p3D.dwMode = n; return DS_OK; }
};

class SoftListener : public IDirectSound3DListener8 {
public:
	std::atomic<ULONG> nRefs{ 1 };
	HRESULT QueryInterface( REFIID, void **ppv ) override { *ppv = nullptr; return E_NOINTERFACE; }
	ULONG AddRef() override { return ++nRefs; }
	ULONG Release() override { ULONG n = --nRefs; if( !n ) delete this; return n; }
	HRESULT SetAllParameters( const DS3DLISTENER *p, DWORD ) override
	{
		std::lock_guard<std::recursive_mutex> g( g_Lock );
		g_Listener.vPos = p->vPosition; g_Listener.vFront = p->vOrientFront; g_Listener.vTop = p->vOrientTop;
		g_Listener.fDistanceFactor = p->flDistanceFactor; g_Listener.fRolloff = p->flRolloffFactor;
		return DS_OK;
	}
	HRESULT SetPosition( FLOAT x, FLOAT y, FLOAT z, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); g_Listener.vPos = { x, y, z }; return DS_OK; }
	HRESULT SetVelocity( FLOAT, FLOAT, FLOAT, DWORD ) override { return DS_OK; }
	HRESULT SetOrientation( FLOAT xF, FLOAT yF, FLOAT zF, FLOAT xT, FLOAT yT, FLOAT zT, DWORD ) override
	{
		std::lock_guard<std::recursive_mutex> g( g_Lock );
		g_Listener.vFront = { xF, yF, zF }; g_Listener.vTop = { xT, yT, zT };
		return DS_OK;
	}
	HRESULT SetDistanceFactor( FLOAT f, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); g_Listener.fDistanceFactor = f; return DS_OK; }
	HRESULT SetRolloffFactor( FLOAT f, DWORD ) override { std::lock_guard<std::recursive_mutex> g( g_Lock ); g_Listener.fRolloff = f; return DS_OK; }
	HRESULT SetDopplerFactor( FLOAT, DWORD ) override { return DS_OK; }
	HRESULT CommitDeferredSettings() override { return DS_OK; }
};

HRESULT SoftBuffer::QueryInterface( REFIID riid, void **ppv )
{
	if( riid == IID_IDirectSound3DBuffer )
	{
		if( !( nFlags & DSBCAPS_CTRL3D ) || bPrimary ) { *ppv = nullptr; return E_NOINTERFACE; }
		if( !p3DIface ) p3DIface = new Soft3DBuffer( this );
		AddRef();
		*ppv = static_cast<IDirectSound3DBuffer *>( p3DIface );
		return S_OK;
	}
	if( riid == IID_IDirectSound3DListener )
	{
		if( !bPrimary ) { *ppv = nullptr; return E_NOINTERFACE; }
		*ppv = static_cast<IDirectSound3DListener *>( new SoftListener );
		return S_OK;
	}
	AddRef();
	*ppv = static_cast<IDirectSoundBuffer *>( this );
	return S_OK;
}

SoftBuffer::~SoftBuffer()
{
	std::lock_guard<std::recursive_mutex> g( g_Lock );
	for( auto it = g_Buffers.begin(); it != g_Buffers.end(); ++it ) if( *it == this ) { g_Buffers.erase( it ); break; }
	delete p3DIface;
}

// The mixer thread: one 10 ms block per 10 ms of wall time.
std::thread g_Mixer;
std::atomic<bool> g_bMixerQuit{ false };
std::atomic<int> g_nDevices{ 0 };

void _MixerMain()
{
	std::vector<float> mix( kBlockFrames * 2 );
	std::vector<int16_t> out( kBlockFrames * 2 );
	auto next = std::chrono::steady_clock::now();
	while( !g_bMixerQuit )
	{
		std::fill( mix.begin(), mix.end(), 0.0f );
		PortAudioSinkFn pfn;
		void *pUser;
		{
			std::lock_guard<std::recursive_mutex> g( g_Lock );
			for( SoftBuffer *b : g_Buffers ) b->Mix( mix.data(), kBlockFrames );
			pfn = g_pfnSink;
			pUser = g_pSinkUser;
			// Diagnostics: every ~5 s, how many buffers exist / play / loop (orphaned loops build up).
			static int s_nTick;
			if( ++s_nTick % 500 == 0 && port_ConsoleLogHook )
			{
				int nPlaying = 0, nLooping = 0;
				for( SoftBuffer *b : g_Buffers ) if( b->bPlaying ) { nPlaying++; if( b->bLooping ) nLooping++; }
				char sz[160];
				snprintf( sz, sizeof(sz), "[audio] %d buffers, %d playing, %d looping\n", (int)g_Buffers.size(), nPlaying, nLooping );
				port_ConsoleLogHook( sz );
			}
		}
		for( size_t i = 0; i < mix.size(); i++ )
		{
			float s = mix[i] * 32767.0f;
			out[i] = (int16_t)( s > 32767.0f ? 32767 : ( s < -32768.0f ? -32768 : (int)s ) );
		}
		// Test aid: MA_PORT_AUDIO_RAW=<file> also writes the mix there (48 kHz stereo s16le).
		static FILE *s_pRaw = nullptr; static bool s_bRawTried = false;
		if( !s_bRawTried ) { s_bRawTried = true; if( const char *e = getenv( "MA_PORT_AUDIO_RAW" ) ) s_pRaw = fopen( e, "wb" ); }
		if( s_pRaw ) { fwrite( out.data(), 2, out.size(), s_pRaw ); fflush( s_pRaw ); }
		// A blocking sink paces the mixer itself; otherwise keep wall-clock time.
		if( !pfn || !pfn( pUser, out.data(), kBlockFrames ) )
		{
			next += std::chrono::milliseconds( 10 );
			std::this_thread::sleep_until( next );
		}
		else next = std::chrono::steady_clock::now();
	}
}

class SoftDevice : public IDirectSound8 {
public:
	std::atomic<ULONG> nRefs{ 1 };
	SoftDevice()
	{
		if( g_nDevices++ == 0 ) { g_bMixerQuit = false; g_Mixer = std::thread( _MixerMain ); }
	}
	~SoftDevice()
	{
		if( --g_nDevices == 0 ) { g_bMixerQuit = true; if( g_Mixer.joinable() ) g_Mixer.join(); }
	}
	HRESULT QueryInterface( REFIID, void **ppv ) override { AddRef(); *ppv = this; return S_OK; }
	ULONG AddRef() override { return ++nRefs; }
	ULONG Release() override { ULONG n = --nRefs; if( !n ) delete this; return n; }
	HRESULT CreateSoundBuffer( LPCDSBUFFERDESC pDesc, LPDIRECTSOUNDBUFFER *pp, IUnknown * ) override
	{
		if( !pDesc || !pp ) return DSERR_INVALIDPARAM;
		const bool bPrimary = !!( pDesc->dwFlags & DSBCAPS_PRIMARYBUFFER );
		if( !bPrimary && ( !pDesc->lpwfxFormat || !pDesc->dwBufferBytes ) ) return DSERR_INVALIDPARAM;
		if( !bPrimary && pDesc->lpwfxFormat->wFormatTag != WAVE_FORMAT_PCM ) return DSERR_UNSUPPORTED;
		SoftBuffer *b = new SoftBuffer( pDesc );
		if( !bPrimary ) { std::lock_guard<std::recursive_mutex> g( g_Lock ); g_Buffers.push_back( b ); }
		*pp = b;
		return DS_OK;
	}
	HRESULT SetCooperativeLevel( HWND, DWORD ) override { return DS_OK; }
	HRESULT DuplicateSoundBuffer( LPDIRECTSOUNDBUFFER pOrig, LPDIRECTSOUNDBUFFER *pp ) override
	{
		SoftBuffer *o = (SoftBuffer *)pOrig;
		DSBUFFERDESC d = { sizeof(d), o->nFlags, (DWORD)o->data.size(), 0, &o->fmt, {} };
		HRESULT hr = CreateSoundBuffer( &d, pp, nullptr );
		if( SUCCEEDED( hr ) ) ( (SoftBuffer *)*pp )->data = o->data;
		return hr;
	}
};

} // namespace

void port_PosixAudioSetSink( PortAudioSinkFn pfn, void *pUser )
{
	std::lock_guard<std::recursive_mutex> g( g_Lock );
	g_pfnSink = pfn;
	g_pSinkUser = pUser;
}

extern "C" HRESULT DirectSoundCreate8( const GUID *, LPDIRECTSOUND8 *pp, IUnknown * )
{
	if( !pp ) return DSERR_INVALIDPARAM;
	*pp = new SoftDevice;
	return DS_OK;
}
