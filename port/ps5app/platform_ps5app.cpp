// platform_ps5app.cpp - the PS5 home-screen app's platform backend (a native folder title).
//
// The OpenGL device (port/gl) draws through ps5-opengl (Mesa over AGC, OpenGL 4.6 core profile) on
// its EGL window surface; the DualSense pads of the signed-in users are XInput pads 0-3 (ScePad);
// SceAudioOut plays the software DirectSound mix. Everything the program prints goes to
// /download0/ma_ps5.log and, when built with MA_PS5_LOG_HOST, to a TCP listener on the PC
// (port 18200, tools/ps5/log_listener.py).
//
// Controls (the Xbox layout the game uses): cross/circle/square/triangle = A/B/X/Y, L1/R1 =
// White/Black, L2/R2 = triggers, OPTIONS = Start, touch pad click = Back, L3/R3 = stick clicks.
#include "windows.h"
#include "posix/win32_posix_platform.h"
#include "posix/platform_posix.h"
#include "posix/present_tools.h"
#include "posix/dsound_soft.h"
#include "gl/gl_platform.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <ps5_opengl_display_modes.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

extern "C" {
int sceUserServiceInitialize( void * );
int sceUserServiceGetLoginUserIdList( int pUsers[4] );
int scePadInit( void );
int scePadOpen( int user, int type, int index, void *param );
int scePadReadState( int handle, void *pData );
int scePadClose( int handle );
int sceAudioOutInit( void );
int sceAudioOutOpen( int user, int type, int index, uint32_t len, uint32_t freq, uint32_t param );
int sceAudioOutOutput( int handle, const void *p );
int sceAudioOutClose( int handle );
int sceKernelDebugOutText( int channel, const char *text );
}
// (ps5-opengl's native-app/app_heap.c is not linked: the low arena serves every malloc in the
// program, the OpenGL runtime's included; see port/ps5app/mkapp.sh.)

namespace {

// ---- log ----------------------------------------------------------------------
// stdout and stderr are redirected into a pipe; a thread copies it to the log file and the PC.
#ifndef MA_PS5_LOG_HOST
	#define MA_PS5_LOG_HOST ""
#endif
const int kLogPort = 18200;
FILE *s_pLogFile;
int s_nLogSocket = -1;
int s_nNetFailures;
pthread_mutex_t s_LogLock = PTHREAD_MUTEX_INITIALIZER;

time_t s_nNextConnect;

// The network may not be up when the first lines are written: retry every few seconds.
int _ConnectLog( void )
{
	if( !MA_PS5_LOG_HOST[0] || s_nNetFailures >= 20 || time( nullptr ) < s_nNextConnect ) return -1;
	s_nNextConnect = time( nullptr ) + 3;
	int fd = socket( AF_INET, SOCK_STREAM, 0 );
	if( fd < 0 ) return -1;
	struct timeval tv = { 2, 0 };
	setsockopt( fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv) );
	sockaddr_in a;
	memset( &a, 0, sizeof(a) );
	a.sin_family = AF_INET;
	a.sin_port = htons( kLogPort );
	inet_pton( AF_INET, MA_PS5_LOG_HOST, &a.sin_addr );
	if( connect( fd, (sockaddr *)&a, sizeof(a) ) != 0 ) { close( fd ); s_nNetFailures++; return -1; }
	return fd;
}

// Lines also go to the kernel log (a klog reader sees them even when the file and the network do not work).
void _KlogWrite( const char *p, size_t n )
{
	char line[1024];
	while( n )
	{
		const size_t k = n < sizeof(line) - 1 ? n : sizeof(line) - 1;
		memcpy( line, p, k ); line[k] = 0;
		sceKernelDebugOutText( 0, line );
		p += k; n -= k;
	}
}

void _LogWrite( const char *p, size_t n )
{
	pthread_mutex_lock( &s_LogLock );
	_KlogWrite( p, n );
	if( s_pLogFile ) { fwrite( p, 1, n, s_pLogFile ); fflush( s_pLogFile ); }
	if( s_nLogSocket < 0 ) s_nLogSocket = _ConnectLog();
	while( s_nLogSocket >= 0 && n )
	{
		ssize_t k = send( s_nLogSocket, p, n, 0 );
		if( k <= 0 ) { close( s_nLogSocket ); s_nLogSocket = -1; s_nNetFailures++; break; }
		p += k; n -= (size_t)k;
	}
	pthread_mutex_unlock( &s_LogLock );
}

// The backend's own messages take the same route.
void _PsLog( const char *fmt, ... )
{
	char sz[1024];
	va_list a; va_start( a, fmt ); vsnprintf( sz, sizeof(sz), fmt, a ); va_end( a );
	_LogWrite( sz, strlen( sz ) );
}

void *_LogThread( void *pArg )
{
	const int fd = (int)(intptr_t)pArg;
	char buf[4096];
	for( ;; )
	{
		ssize_t n = read( fd, buf, sizeof(buf) );
		if( n > 0 ) _LogWrite( buf, (size_t)n );
		else if( n == 0 ) break;
		else usleep( 1000 );
	}
	return nullptr;
}

// Runs before main(): everything printed from then on lands in the log.
__attribute__(( constructor )) void _StartLog( void )
{
	s_pLogFile = fopen( "/download0/ma_ps5.log", "w" );
	int fds[2];
	if( pipe( fds ) == 0 && dup2( fds[1], 1 ) >= 0 && dup2( fds[1], 2 ) >= 0 )
	{
		pthread_t th;
		pthread_create( &th, nullptr, _LogThread, (void *)(intptr_t)fds[0] );
		pthread_detach( th );
		setvbuf( stdout, nullptr, _IONBF, 0 );
		setvbuf( stderr, nullptr, _IONBF, 0 );
	}
	else
	{
		// No pipe here: the game's log goes through port_ConsoleLogHook; raw stdout/stderr (libc
		// and driver messages) get their own file.
		sceKernelDebugOutText( 0, "[ps5] no stdout pipe; game log via the log hook\n" );
		freopen( "/download0/stdout.log", "w", stdout );
		freopen( "/download0/stderr.log", "w", stderr );
	}
	char sz[160];
	snprintf( sz, sizeof(sz), "Metal Arms PS5 app: log started%s%s\n", MA_PS5_LOG_HOST[0] ? ", streaming to " : "", MA_PS5_LOG_HOST );
	_LogWrite( sz, strlen( sz ) );
}

// ---- OpenGL (EGL) -------------------------------------------------------------
EGLDisplay s_Display = EGL_NO_DISPLAY;
EGLSurface s_Surface = EGL_NO_SURFACE;
EGLContext s_Context = EGL_NO_CONTEXT;
EGLint s_nWinW = 1920, s_nWinH = 1080;

bool _MakeContext( int, int, bool )
{
	if( s_Context != EGL_NO_CONTEXT ) return eglMakeCurrent( s_Display, s_Surface, s_Surface, s_Context ) == EGL_TRUE;
	static const EGLint aConfig[] = {
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
		EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
	static const EGLint aContext[] = {
		EGL_CONTEXT_MAJOR_VERSION_KHR, 4, EGL_CONTEXT_MINOR_VERSION_KHR, 6,
		EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR, EGL_NONE };
	mkdir( "/download0/shadercache", 0777 );
	setenv( "PS5_SHADER_CACHE_DIR", "/download0/shadercache", 1 );
	EGLConfig config = nullptr;
	EGLint nMajor = 0, nMinor = 0, nCount = 0;
	s_Display = eglGetDisplay( EGL_DEFAULT_DISPLAY );
	if( s_Display == EGL_NO_DISPLAY || !eglInitialize( s_Display, &nMajor, &nMinor ) || !eglBindAPI( EGL_OPENGL_API ) ||
		!eglChooseConfig( s_Display, aConfig, &config, 1, &nCount ) || nCount != 1 )
	{
		_PsLog( "[ps5] EGL initialisation failed: 0x%04x\n", (unsigned)eglGetError() );
		return false;
	}
	s_Surface = eglCreateWindowSurface( s_Display, config, (EGLNativeWindowType)0, nullptr );
	s_Context = eglCreateContext( s_Display, config, EGL_NO_CONTEXT, aContext );
	if( s_Surface == EGL_NO_SURFACE || s_Context == EGL_NO_CONTEXT || !eglMakeCurrent( s_Display, s_Surface, s_Surface, s_Context ) )
	{
		_PsLog( "[ps5] EGL surface/context failed: 0x%04x\n", (unsigned)eglGetError() );
		return false;
	}
	eglQuerySurface( s_Display, s_Surface, EGL_WIDTH, &s_nWinW );
	eglQuerySurface( s_Display, s_Surface, EGL_HEIGHT, &s_nWinH );
	const char *pszVsync = getenv( "MA_PORT_VSYNC" );
	eglSwapInterval( s_Display, pszVsync ? atoi( pszVsync ) : 1 );
	_PsLog( "[ps5] EGL %d.%d, window %dx%d\n", nMajor, nMinor, (int)s_nWinW, (int)s_nWinH );
	return true;
}
void *_GetProc( const char *psz ) { return (void *)eglGetProcAddress( psz ); }
void _GetDrawableSize( int *w, int *h ) { *w = s_nWinW; *h = s_nWinH; }
void _Swap( void )
{
	if( !eglSwapBuffers( s_Display, s_Surface ) )
	{
		static int nLogged;
		if( nLogged++ < 8 ) _PsLog( "[ps5] eglSwapBuffers failed: 0x%04x\n", (unsigned)eglGetError() );
	}
}

const PortGLPlatform s_GLPlatform = { "PS5 OpenGL 4.6 (ps5-opengl)", false, _MakeContext, _GetProc, _GetDrawableSize, _Swap };

// ---- pads -----------------------------------------------------------------------
// ScePadData (the layout the ps5-payload-dev SDL port uses).
struct PadData
{
	uint32_t nButtons;
	uint8_t lx, ly, rx, ry;
	uint8_t l2, r2;
	uint16_t pad0;
	float quat[4], vel[3], accel[3];
	struct { uint8_t nFingers; uint8_t pad1[3]; uint32_t pad2; struct { uint16_t x, y; uint8_t id, pad[3]; } aTouch[2]; } touch;
	uint8_t bConnected;
	uint64_t nTimestamp;
	uint8_t ext[16];
	uint8_t nCount;
	uint8_t unknown[15];
};
enum : uint32_t {
	kPadL3 = 0x2, kPadR3 = 0x4, kPadOptions = 0x8, kPadUp = 0x10, kPadRight = 0x20, kPadDown = 0x40, kPadLeft = 0x80,
	kPadL2 = 0x100, kPadR2 = 0x200, kPadL1 = 0x400, kPadR1 = 0x800, kPadTriangle = 0x1000, kPadCircle = 0x2000,
	kPadCross = 0x4000, kPadSquare = 0x8000, kPadTouch = 0x100000, kPadIntercepted = 0x80000000u };
struct PadSlot { int nUser = -1; int nHandle = -1; DWORD nPacket = 0; XINPUT_GAMEPAD last = {}; };
PadSlot s_aPads[4];
bool s_bPadsReady;
unsigned s_nDetectTick;

void _DetectPads( void )
{
	int aUsers[4] = { -1, -1, -1, -1 };
	if( sceUserServiceGetLoginUserIdList( aUsers ) != 0 ) return;
	for( PadSlot &s : s_aPads )
	{
		if( s.nUser < 0 ) continue;
		bool bPresent = false;
		for( int u : aUsers ) bPresent |= u == s.nUser;
		if( !bPresent ) { if( s.nHandle >= 0 ) scePadClose( s.nHandle ); s.nUser = s.nHandle = -1; }
	}
	for( int u : aUsers )
	{
		if( u < 0 ) continue;
		bool bKnown = false;
		for( PadSlot &s : s_aPads ) bKnown |= s.nUser == u;
		if( bKnown ) continue;
		for( int i = 0; i < 4; i++ )
		{
			PadSlot &s = s_aPads[i];
			if( s.nUser >= 0 ) continue;
			s.nHandle = scePadOpen( u, 0, 0, nullptr );
			_PsLog( "[ps5] pad %d: user 0x%08x -> handle 0x%x\n", i, u, (unsigned)s.nHandle );
			if( s.nHandle >= 0 ) s.nUser = u; else s.nHandle = -1;
			break;
		}
	}
}

SHORT _Axis( uint8_t v, bool bFlip )
{
	int n = ( (int)v - 128 ) * 256;
	if( bFlip ) n = -n - 1;
	return (SHORT)( n < -32768 ? -32768 : n > 32767 ? 32767 : n );
}

// ---- audio ----------------------------------------------------------------------
// The mixer hands over 480-frame blocks; SceAudioOut takes 256-frame multiples: 512-frame grains
// (10.7 ms). sceAudioOutOutput blocks until the port wants data, which paces the mixer.
// 1024 frames (21 ms) per output call: when the mixer is late the port replays its last grain
// (a stuck, repeating sound), so the grain is long enough to ride out the game's slow frames.
const int kGrain = 1024;
int s_nAudio = -1;
int16_t s_aAudio[kGrain * 2];
int s_nAudioFill;

extern "C" int scePthreadSetprio( void *thread, int prio );
extern "C" void *scePthreadSelf( void );

bool _AudioSink( void *, const int16_t *pFrames, int nFrames )
{
	if( s_nAudio < 0 ) return false;
	static bool s_bPrio;
	if( !s_bPrio )
	{
		// The mixer thread calls this: run it above the game's threads (256 is the highest priority,
		// 700 the default) so busy frames cannot starve the audio port.
		s_bPrio = true;
		const int e = scePthreadSetprio( scePthreadSelf(), 300 );
		_PsLog( "[ps5] audio mixer thread priority 300: 0x%x\n", (unsigned)e );
	}
	while( nFrames > 0 )
	{
		const int n = nFrames < kGrain - s_nAudioFill ? nFrames : kGrain - s_nAudioFill;
		memcpy( s_aAudio + s_nAudioFill * 2, pFrames, (size_t)n * 4 );
		s_nAudioFill += n; pFrames += n * 2; nFrames -= n;
		if( s_nAudioFill == kGrain ) { sceAudioOutOutput( s_nAudio, s_aAudio ); s_nAudioFill = 0; }
	}
	return true;
}

} // namespace

extern "C" uint64_t port_Ps5LibcMonotonicNs( void );		// win32_posix.cpp
extern "C" uint64_t port_Ps5TscNs( void );

// Everything the game logs (main_posix.cpp _LogV, the OpenGL device): file, kernel log, PC.
extern "C" void port_ConsoleLogHook( const char *psz ) { _LogWrite( psz, strlen( psz ) ); }

// ---------------------------------------------------------------------------
// Backend interface (platform_posix.h, win32_posix_platform.h)
// ---------------------------------------------------------------------------
void posix_PlatformInit( void )
{
	// Mesa's on-disk shader cache: shaders compiled once are not compiled again on later runs.
	mkdir( "/download0/mesa_cache", 0777 );
	setenv( "MESA_SHADER_CACHE_DIR", "/download0/mesa_cache", 0 );
	setenv( "MESA_SHADER_CACHE_MAX_SIZE", "256M", 0 );
	{
		// How the two clocks advance across 100 ms (diagnostics: the game's timing uses the TSC).
		const uint64_t a0 = port_Ps5LibcMonotonicNs(), b0 = port_Ps5TscNs();
		usleep( 100000 );
		const uint64_t a1 = port_Ps5LibcMonotonicNs(), b1 = port_Ps5TscNs();
		_PsLog( "[ps5] clocks over usleep(100 ms): libc monotonic %.3f ms, TSC %.3f ms\n", ( a1 - a0 ) / 1e6, ( b1 - b0 ) / 1e6 );
	}
	_PsLog( "[ps5] user service\n" );
	int e = sceUserServiceInitialize( nullptr );
	if( e != 0 && e != (int)0x80960003 ) _PsLog( "[ps5] sceUserServiceInitialize: 0x%08x\n", (unsigned)e );
	_PsLog( "[ps5] pads\n" );
	if( ( e = scePadInit() ) != 0 ) _PsLog( "[ps5] scePadInit: 0x%08x\n", (unsigned)e );
	else { s_bPadsReady = true; _DetectPads(); }
	port_PosixSetDisplaySize( 1920, 1080 );
	port_PosixInstallPresentTools();
	port_GLInstall( &s_GLPlatform );
	_PsLog( "[ps5] audio\n" );
	e = sceAudioOutInit();
	if( e != 0 && e != (int)0x8026000e ) _PsLog( "[ps5] sceAudioOutInit: 0x%08x\n", (unsigned)e );
	s_nAudio = sceAudioOutOpen( 0xff, 0, 0, kGrain, 48000, 1 /* S16 stereo */ );
	_PsLog( "[ps5] sceAudioOutOpen: 0x%x\n", (unsigned)s_nAudio );
	if( s_nAudio > 0 ) port_PosixAudioSetSink( _AudioSink, nullptr );
	else s_nAudio = -1;
}

void posix_PlatformShutdown( void )
{
	port_PosixAudioSetSink( nullptr, nullptr );
	if( s_nAudio > 0 ) sceAudioOutClose( s_nAudio );
	s_nAudio = -1;
}

void port_PosixPumpEvents( void ) {}
void port_PosixWarpMouse( int, int ) {}
void port_PosixCaptureMouse( bool ) {}
void port_PosixShowCursor( bool ) {}

// L3 + R3: the next frame goes to the PC (TCP 18201, tools/ps5/shot_listener.ps1) as a BMP.
const int kShotPort = 18201;
void _SendShot( const void *pPixels, unsigned w, unsigned h, unsigned nPitch )
{
	if( !MA_PS5_LOG_HOST[0] || !pPixels || !w || !h ) return;
	const int fd = socket( AF_INET, SOCK_STREAM, 0 );
	if( fd < 0 ) return;
	struct timeval tv = { 5, 0 };
	setsockopt( fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv) );
	sockaddr_in a;
	memset( &a, 0, sizeof(a) );
	a.sin_family = AF_INET;
	a.sin_port = htons( kShotPort );
	inet_pton( AF_INET, MA_PS5_LOG_HOST, &a.sin_addr );
	if( connect( fd, (sockaddr *)&a, sizeof(a) ) != 0 ) { close( fd ); _PsLog( "[ps5] screenshot: no listener on the PC (port %d)\n", kShotPort ); return; }
	#pragma pack( push, 1 )
	struct { uint16_t bfType; uint32_t bfSize; uint32_t bfReserved; uint32_t bfOffBits;
			 uint32_t biSize; int32_t biWidth, biHeight; uint16_t biPlanes, biBitCount; uint32_t biCompression, biSizeImage;
			 int32_t biXPels, biYPels; uint32_t biClrUsed, biClrImportant; } hdr;
	#pragma pack( pop )
	memset( &hdr, 0, sizeof(hdr) );
	hdr.bfType = 0x4d42; hdr.bfOffBits = sizeof(hdr); hdr.bfSize = sizeof(hdr) + w * h * 4;
	hdr.biSize = 40; hdr.biWidth = (int32_t)w; hdr.biHeight = -(int32_t)h; hdr.biPlanes = 1; hdr.biBitCount = 32; hdr.biSizeImage = w * h * 4;
	bool bOk = send( fd, &hdr, sizeof(hdr), 0 ) == (ssize_t)sizeof(hdr);
	for( unsigned y = 0; bOk && y < h; y++ )
	{
		const char *pRow = (const char *)pPixels + (size_t)y * nPitch;
		size_t left = (size_t)w * 4;
		while( left && bOk ) { const ssize_t k = send( fd, pRow, left, 0 ); if( k <= 0 ) bOk = false; else { pRow += k; left -= (size_t)k; } }
	}
	close( fd );
	_PsLog( "[ps5] screenshot %ux%u %s\n", w, h, bOk ? "sent" : "failed" );
}

bool port_PosixGetPadState( DWORD n, XINPUT_STATE *p )
{
	if( !s_bPadsReady || n >= 4 ) return false;
	if( n == 0 && ( ++s_nDetectTick % 120 ) == 0 ) _DetectPads();		// users sign in and out at any time
	PadSlot &s = s_aPads[n];
	if( s.nHandle < 0 ) return false;
	PadData d;
	memset( &d, 0, sizeof(d) );
	if( scePadReadState( s.nHandle, &d ) != 0 || !d.bConnected ) return false;
	if( d.nButtons & kPadIntercepted ) { d.nButtons = 0; d.l2 = d.r2 = 0; d.lx = d.ly = d.rx = d.ry = 128; }	// the system menu has the pad
	XINPUT_GAMEPAD g;
	memset( &g, 0, sizeof(g) );
	const uint32_t b = d.nButtons;
	if( b & kPadUp ) g.wButtons |= XINPUT_GAMEPAD_DPAD_UP;
	if( b & kPadDown ) g.wButtons |= XINPUT_GAMEPAD_DPAD_DOWN;
	if( b & kPadLeft ) g.wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;
	if( b & kPadRight ) g.wButtons |= XINPUT_GAMEPAD_DPAD_RIGHT;
	if( b & kPadOptions ) g.wButtons |= XINPUT_GAMEPAD_START;
	if( b & kPadTouch ) g.wButtons |= XINPUT_GAMEPAD_BACK;
	if( b & kPadL3 ) g.wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
	if( b & kPadR3 ) g.wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
	if( b & kPadL1 ) g.wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
	if( b & kPadR1 ) g.wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
	if( b & kPadCross ) g.wButtons |= XINPUT_GAMEPAD_A;
	if( b & kPadCircle ) g.wButtons |= XINPUT_GAMEPAD_B;
	if( b & kPadSquare ) g.wButtons |= XINPUT_GAMEPAD_X;
	if( b & kPadTriangle ) g.wButtons |= XINPUT_GAMEPAD_Y;
	g.bLeftTrigger = d.l2;
	g.bRightTrigger = d.r2;
	g.sThumbLX = _Axis( d.lx, false );
	g.sThumbLY = _Axis( d.ly, true );		// ScePad: down is 255; XInput: up is positive
	g.sThumbRX = _Axis( d.rx, false );
	g.sThumbRY = _Axis( d.ry, true );
	{
		const WORD kBoth = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
		if( ( g.wButtons & kBoth ) == kBoth && ( s.last.wButtons & kBoth ) != kBoth ) port_PosixRequestShot( _SendShot );
	}
	if( memcmp( &g, &s.last, sizeof(g) ) ) { s.nPacket++; s.last = g; }
	p->dwPacketNumber = s.nPacket;
	p->Gamepad = g;
	return true;
}
