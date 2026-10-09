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
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// vitasdk startup: the newlib heap (everything the game allocates; vitaGL takes most of what is left
// for textures and buffers) and the main thread's stack (main_posix.cpp runs the game on its own
// thread with a 16 MB stack).
extern "C" {
int _newlib_heap_size_user = 300 * 1024 * 1024;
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
	s_bGL = vglInitExtended( 0, kScreenW, kScreenH, 16 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE );
	if( !s_bGL ) fprintf( stderr, "[vita] vglInitExtended failed\n" );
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

} // namespace

void posix_PlatformInit( void )
{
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
