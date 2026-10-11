// platform_vita.cpp - the PS Vita platform backend (vitasdk).
//
// vitaGL gives the OpenGL device (port/gl) its OpenGL ES 2 context (GLSL goes through vitaGL's
// translator and the system shader compiler, so ur0:data/libshacccg.suprx must be installed); the
// buttons, sticks and touch panels are XInput pad 0; sceAudioOut plays the software DirectSound.
//
// Controls (Xbox layout the game uses):  cross/circle/square/triangle = A/B/X/Y, L/R = left/right
// trigger, rear touch left/right half = White/Black (LB/RB), front touch left/right half = left /
// right stick click, start/select = Start/Back. On a PS TV with a DualShock the real L1/R1/L3/R3
// work too.
#include "windows.h"
#include "posix/win32_posix_platform.h"
#include "posix/platform_posix.h"
#include "posix/present_tools.h"
#include "posix/dsound_soft.h"
#include "gl/gl_platform.h"

#include <vitaGL.h>
#pragma push_macro( "FAR" )
#undef FAR
#include <kubridge.h>
#pragma pop_macro( "FAR" )
#include <psp2/io/fcntl.h>
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// vitasdk startup: the newlib heap (everything the game allocates; vitaGL takes most of what is left
// for textures and buffers) and the main thread's stack (main_posix.cpp runs the game on its own
// thread with a 16 MB stack).
extern "C" {
int _newlib_heap_size_user = 192 * 1024 * 1024;	// the game (an Xbox-era title) plus its 64 MB Fang heap fit easily;
												// vitaGL needs the rest of user memory for its pools
unsigned int sceUserMainThreadStackSize = 1 * 1024 * 1024;
}

namespace {

const int kScreenW = 960, kScreenH = 544;
bool s_bGL;
int s_nAudioPort = -1;
int16_t s_aAudio[960 * 2];
int s_nAudioFill;
DWORD s_nPacket;
XINPUT_GAMEPAD s_LastPad;

bool _MakeContext( int, int, bool )
{
	if( s_bGL ) return true;
	vglSetupRuntimeShaderCompiler( SHARK_OPT_UNSAFE, GL_TRUE, GL_TRUE, GL_TRUE );
	// Leave 16 MB of system RAM to the newlib heap's growth; the rest goes to vitaGL's pools.
	// vglInitExtended's return value is not success: it is GL_TRUE when the requested size was
	// larger than the display allows and a smaller one was used instead.
	if( vglInitExtended( 0, kScreenW, kScreenH, 16 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE ) )
		fprintf( stderr, "[vita] vitaGL used a smaller framebuffer than %dx%d\n", kScreenW, kScreenH );
	s_bGL = true;
	{
		SceKernelFreeMemorySizeInfo info;
		info.size = sizeof(info);
		sceKernelGetFreeMemorySize( &info );
		fprintf( stderr, "[vita] vitaGL up; free memory: user %d KB, cdram %d KB, phycont %d KB\n",
				 info.size_user / 1024, info.size_cdram / 1024, info.size_phycont / 1024 );
	}
	return s_bGL;
}
void *_GetProc( const char *psz ) { return vglGetProcAddress( psz ); }
void _GetDrawableSize( int *w, int *h ) { *w = kScreenW; *h = kScreenH; }
void _Swap( void ) { vglSwapBuffers( GL_FALSE ); }

const PortGLPlatform s_GLPlatform = { "PS Vita OpenGL ES (vitaGL)", true, _MakeContext, _GetProc, _GetDrawableSize, _Swap };

// The mixer hands over 480-frame blocks; sceAudioOut wants a multiple of 64 frames per call, so two
// blocks go out together (960 frames, 20 ms). sceAudioOutOutput blocks until the port needs data,
// so the mixer runs at the device's pace.
bool _AudioSink( void *, const int16_t *pFrames, int nFrames )
{
	if( s_nAudioPort < 0 ) return false;
	while( nFrames > 0 )
	{
		const int n = nFrames < 960 - s_nAudioFill ? nFrames : 960 - s_nAudioFill;
		memcpy( s_aAudio + s_nAudioFill * 2, pFrames, (size_t)n * 4 );
		s_nAudioFill += n; pFrames += n * 2; nFrames -= n;
		if( s_nAudioFill == 960 ) { sceAudioOutOutput( s_nAudioPort, s_aAudio ); s_nAudioFill = 0; }
	}
	return true;
}

SHORT _Axis( unsigned char v, bool bFlip )
{
	int n = ( (int)v - 128 ) * 256;
	if( bFlip ) n = -n - 1;
	return (SHORT)( n < -32768 ? -32768 : n > 32767 ? 32767 : n );
}

// ---- thread watchdog (diagnostics) ---------------------------------------------
// Every thread the port starts registers here; MA_PORT_WATCHDOG (on by default for now) writes each
// one's state, wait object, priority and CPU time to ux0:data/metalarms/watchdog.txt every 2 s, so a
// hang shows which thread is stuck and on what (blocked vs starved).
struct WatchedThread { SceUID id; char szName[32]; };
}
extern "C" { volatile int g_nVitaCrumb; volatile const char *g_pszVitaCrumbText; extern volatile unsigned g_anGLCount[8]; }
namespace {
WatchedThread s_aWatched[32];
volatile int s_nWatched;

int _Watchdog( SceSize, void * )
{
	FILE *pf = fopen( "ux0:data/metalarms/watchdog.txt", "w" );
	if( !pf ) return 0;
	for( int nTick = 0; nTick < 90; nTick++ )
	{
		sceKernelDelayThread( 2 * 1000 * 1000 );
		fprintf( pf, "--- t=%ds crumb %d '%.60s'\n    gl: draws %u, stages compiled %u, programs linked %u (%u ms), presents %u, texture uploads %u, phase %u\n",
				 ( nTick + 1 ) * 2, g_nVitaCrumb, g_pszVitaCrumbText ? (const char *)g_pszVitaCrumbText : "",
				 g_anGLCount[0], g_anGLCount[1], g_anGLCount[2], g_anGLCount[5], g_anGLCount[3], g_anGLCount[4], g_anGLCount[6] );
		for( int i = 0; i < s_nWatched; i++ )
		{
			SceKernelThreadInfo ti;
			memset( &ti, 0, sizeof(ti) );
			ti.size = sizeof(ti);
			if( sceKernelGetThreadInfo( s_aWatched[i].id, &ti ) < 0 ) { fprintf( pf, "%-12s 0x%x: gone\n", s_aWatched[i].szName, s_aWatched[i].id ); continue; }
			fprintf( pf, "%-12s 0x%x status 0x%x wait type 0x%x id 0x%x prio 0x%x cpu %d run %llu ms\n", s_aWatched[i].szName,
					 s_aWatched[i].id, (unsigned)ti.status, (unsigned)ti.waitType, (unsigned)ti.waitId, (unsigned)ti.currentPriority,
					 (int)ti.currentCpuId, (unsigned long long)( ti.runClocks / 1000 ) );
		}
		fflush( pf );
	}
	fclose( pf );
	return 0;
}

// ---- crash report ----------------------------------------------------------------
// kubridge exception handlers: a data abort, prefetch abort or undefined instruction writes the
// registers (and the code addresses relative to CreateThread, which tools map back to functions
// with the ELF) to ux0:data/metalarms/crash.txt, then hands over to the system's handler.
KuKernelExceptionHandler s_apOldHandler[3];

void _CrashWrite( SceUID fd, const char *fmt, ... )
{
	char sz[256];
	va_list a; va_start( a, fmt ); int n = vsnprintf( sz, sizeof(sz), fmt, a ); va_end( a );
	if( n > 0 ) sceIoWrite( fd, sz, n < (int)sizeof(sz) ? n : (int)sizeof(sz) - 1 );
}

void _OnException( KuKernelExceptionContext *c )
{
	const uint32_t base = (uint32_t)(uintptr_t)&CreateThread;
	SceUID fd = sceIoOpen( "ux0:data/metalarms/crash.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666 );
	if( fd >= 0 )
	{
		_CrashWrite( fd, "exception type %u in thread 0x%x  FSR 0x%08x FAR 0x%08x\n", (unsigned)c->exceptionType, sceKernelGetThreadId(), (unsigned)c->FSR, (unsigned)( &c->FSR )[1] );
		_CrashWrite( fd, "pc 0x%08x (CreateThread%+ld)  lr 0x%08x (CreateThread%+ld)  sp 0x%08x\n", (unsigned)c->pc, (long)( c->pc - base ), (unsigned)c->lr, (long)( c->lr - base ), (unsigned)c->sp );
		const uint32_t *r = &c->r0;
		for( int i = 0; i < 13; i++ ) _CrashWrite( fd, "r%-2d 0x%08x\n", i, (unsigned)r[i] );
		const uint32_t *sp = (const uint32_t *)(uintptr_t)c->sp;
		_CrashWrite( fd, "stack (CreateThread-relative where it looks like code):\n" );
		for( int i = 0; i < 64; i++ )
		{
			const uint32_t v = sp[i];
			if( v - base + 0x800000u < 0x1000000u ) _CrashWrite( fd, "  [%d] 0x%08x (CreateThread%+ld)\n", i, (unsigned)v, (long)( v - base ) );
		}
		sceIoClose( fd );
	}
	const SceUInt32 t = c->exceptionType < 3 ? c->exceptionType : 0;
	if( s_apOldHandler[t] ) s_apOldHandler[t]( c );
}

} // namespace

extern "C" void port_VitaWatchThread( const char *pszName )
{
	const int n = __sync_fetch_and_add( &s_nWatched, 1 );
	if( n >= 32 ) return;
	s_aWatched[n].id = sceKernelGetThreadId();
	strncpy( s_aWatched[n].szName, pszName, 31 );
}

void posix_PlatformInit( void )
{
	// The OpenGL device and vitaGL report on stdout / stderr: keep them next to ma_port.log.
	freopen( "ux0:data/metalarms/stdout.txt", "w", stdout );
	setvbuf( stdout, nullptr, _IONBF, 0 );
	freopen( "ux0:data/metalarms/stderr.txt", "w", stderr );
	setvbuf( stderr, nullptr, _IONBF, 0 );
	port_VitaWatchThread( "game" );		// posix_PlatformInit runs on the game thread
	// The system starts homebrew at 333 MHz CPU / 111 MHz GPU: run at the highest clocks.
	scePowerSetArmClockFrequency( 444 );
	scePowerSetBusClockFrequency( 222 );
	scePowerSetGpuClockFrequency( 222 );
	scePowerSetGpuXbarClockFrequency( 166 );
	for( SceUInt32 t = 0; t < 3; t++ ) kuKernelRegisterExceptionHandler( t, _OnException, &s_apOldHandler[t], nullptr );
	{
		SceUID th = sceKernelCreateThread( "ma_watchdog", _Watchdog, 0x10000100 - 10, 0x4000, 0, 0, nullptr );
		if( th >= 0 ) sceKernelStartThread( th, 0, nullptr );
	}
	port_PosixSetDisplaySize( kScreenW, kScreenH );
	port_PosixInstallPresentTools();
	port_GLInstall( &s_GLPlatform );
	sceCtrlSetSamplingModeExt( SCE_CTRL_MODE_ANALOG_WIDE );
	sceTouchSetSamplingState( SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START );
	sceTouchSetSamplingState( SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START );
	s_nAudioPort = sceAudioOutOpenPort( SCE_AUDIO_OUT_PORT_TYPE_BGM, 960, 48000, SCE_AUDIO_OUT_MODE_STEREO );
	if( s_nAudioPort >= 0 )
	{
		int vol[2] = { SCE_AUDIO_OUT_MAX_VOL, SCE_AUDIO_OUT_MAX_VOL };
		sceAudioOutSetVolume( s_nAudioPort, (SceAudioOutChannelFlag)( SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH ), vol );
		port_PosixAudioSetSink( _AudioSink, nullptr );
	}
	else fprintf( stderr, "[vita] sceAudioOutOpenPort: 0x%08x\n", s_nAudioPort );
}

void posix_PlatformShutdown( void )
{
	port_PosixAudioSetSink( nullptr, nullptr );
	if( s_nAudioPort >= 0 ) sceAudioOutReleasePort( s_nAudioPort );
	(void)s_bGL;		// vitaGL is torn down with the process
}

void port_PosixPumpEvents( void ) {}
void port_PosixWarpMouse( int, int ) {}
void port_PosixCaptureMouse( bool ) {}
void port_PosixShowCursor( bool ) {}

bool port_PosixGetPadState( DWORD n, XINPUT_STATE *p )
{
	if( n != 0 ) return false;
	SceCtrlData c;
	memset( &c, 0, sizeof(c) );
	sceCtrlPeekBufferPositiveExt2( 0, &c, 1 );
	XINPUT_GAMEPAD g;
	memset( &g, 0, sizeof(g) );
	const unsigned b = c.buttons;
	if( b & SCE_CTRL_UP ) g.wButtons |= XINPUT_GAMEPAD_DPAD_UP;
	if( b & SCE_CTRL_DOWN ) g.wButtons |= XINPUT_GAMEPAD_DPAD_DOWN;
	if( b & SCE_CTRL_LEFT ) g.wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;
	if( b & SCE_CTRL_RIGHT ) g.wButtons |= XINPUT_GAMEPAD_DPAD_RIGHT;
	if( b & SCE_CTRL_START ) g.wButtons |= XINPUT_GAMEPAD_START;
	if( b & SCE_CTRL_SELECT ) g.wButtons |= XINPUT_GAMEPAD_BACK;
	if( b & SCE_CTRL_CROSS ) g.wButtons |= XINPUT_GAMEPAD_A;
	if( b & SCE_CTRL_CIRCLE ) g.wButtons |= XINPUT_GAMEPAD_B;
	if( b & SCE_CTRL_SQUARE ) g.wButtons |= XINPUT_GAMEPAD_X;
	if( b & SCE_CTRL_TRIANGLE ) g.wButtons |= XINPUT_GAMEPAD_Y;
	if( b & SCE_CTRL_L1 ) g.wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;		// PS TV pads
	if( b & SCE_CTRL_R1 ) g.wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
	if( b & SCE_CTRL_L3 ) g.wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
	if( b & SCE_CTRL_R3 ) g.wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
	if( b & SCE_CTRL_LTRIGGER ) g.bLeftTrigger = 255;
	if( b & SCE_CTRL_RTRIGGER ) g.bRightTrigger = 255;
	// Touch panels: x runs 0..1919 on both (front: 0..1087 high, back: ~108..995).
	SceTouchData t;
	if( sceTouchPeek( SCE_TOUCH_PORT_BACK, &t, 1 ) >= 0 )
		for( SceUInt32 i = 0; i < t.reportNum; i++ ) g.wButtons |= t.report[i].x < 960 ? XINPUT_GAMEPAD_LEFT_SHOULDER : XINPUT_GAMEPAD_RIGHT_SHOULDER;
	if( sceTouchPeek( SCE_TOUCH_PORT_FRONT, &t, 1 ) >= 0 )
		for( SceUInt32 i = 0; i < t.reportNum; i++ ) g.wButtons |= t.report[i].x < 960 ? XINPUT_GAMEPAD_LEFT_THUMB : XINPUT_GAMEPAD_RIGHT_THUMB;
	g.sThumbLX = _Axis( c.lx, false );
	g.sThumbLY = _Axis( c.ly, true );		// Vita: down is 255; XInput: up is positive
	g.sThumbRX = _Axis( c.rx, false );
	g.sThumbRY = _Axis( c.ry, true );
	if( memcmp( &g, &s_LastPad, sizeof(g) ) ) { s_nPacket++; s_LastPad = g; }
	p->dwPacketNumber = s_nPacket;
	p->Gamepad = g;
	return true;
}
