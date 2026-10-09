// platform_sdl.cpp - the SDL2 platform backend for the POSIX builds (Linux desktop; the PS5 through
// the ps5-payload-dev SDL port, whose OpenGL is Mesa's OSMesa drawing into video out).
//
// Window and OpenGL context for the OpenGL Direct3D 9 device (port/gl), keyboard as Win32 virtual
// keys and window messages, the mouse as messages plus raw relative motion (pc_input.cpp's mouse
// look), game controllers as XInput pads, and the software DirectSound's output through an SDL
// audio device (the mixer runs at the device's pace).
#include "windows.h"
#include "posix/win32_posix_platform.h"
#include "posix/platform_posix.h"
#include "posix/present_tools.h"
#include "posix/dsound_soft.h"
#include "gl/gl_platform.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace {

SDL_Window *s_pWindow;
SDL_GLContext s_GL;
int s_nBackW = 640, s_nBackH = 480;		// the game's back buffer: client-area coordinates for the mouse
bool s_bCaptured, s_bWantCapture, s_bFocused = true;
SDL_GameController *s_apPads[4];
DWORD s_anPacket[4];
SDL_AudioDeviceID s_nAudio;
int s_nAudioQueueLimit = 48000 / 20 * 4;		// ~50 ms of 16-bit stereo queued ahead

void _Log( const char *fmt, ... ) __attribute__(( format( printf, 1, 2 ) ));
void _Log( const char *fmt, ... )
{
	va_list a; va_start( a, fmt );
	fprintf( stderr, "[sdl] " ); vfprintf( stderr, fmt, a );
	va_end( a );
}

// ---- OpenGL platform for the device -----------------------------------------
bool _MakeContext( int w, int h, bool bWindowed )
{
	s_nBackW = w; s_nBackH = h;
	if( !s_pWindow )
	{
		SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 2 );
		SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 1 );
		SDL_GL_SetAttribute( SDL_GL_DOUBLEBUFFER, 1 );
		SDL_GL_SetAttribute( SDL_GL_DEPTH_SIZE, 0 );		// the device renders into its own framebuffers
		Uint32 nFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#if defined(__PROSPERO__)
		nFlags |= SDL_WINDOW_FULLSCREEN;
		SDL_DisplayMode dm;
		if( SDL_GetDesktopDisplayMode( 0, &dm ) == 0 ) { w = dm.w; h = dm.h; }
#else
		if( !bWindowed ) nFlags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif
		s_pWindow = SDL_CreateWindow( "Metal Arms: Glitch in the System", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, nFlags );
		if( !s_pWindow ) { _Log( "SDL_CreateWindow: %s\n", SDL_GetError() ); return false; }
		s_GL = SDL_GL_CreateContext( s_pWindow );
		if( !s_GL ) { _Log( "SDL_GL_CreateContext: %s\n", SDL_GetError() ); return false; }
		const char *pszVsync = getenv( "MA_PORT_VSYNC" );
		SDL_GL_SetSwapInterval( pszVsync ? atoi( pszVsync ) : 1 );
		return true;
	}
#if !defined(__PROSPERO__)
	// A device reset with a new mode: follow it unless the player resized the window.
	SDL_SetWindowFullscreen( s_pWindow, bWindowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP );
	if( bWindowed ) SDL_SetWindowSize( s_pWindow, w, h );
#endif
	return SDL_GL_MakeCurrent( s_pWindow, s_GL ) == 0;
}
void *_GetProc( const char *psz ) { return SDL_GL_GetProcAddress( psz ); }
void _GetDrawableSize( int *w, int *h ) { SDL_GL_GetDrawableSize( s_pWindow, w, h ); }
void _Swap( void ) { SDL_GL_SwapWindow( s_pWindow ); }

const PortGLPlatform s_GLPlatform = { "POSIX OpenGL (SDL2)", false, _MakeContext, _GetProc, _GetDrawableSize, _Swap };

// ---- audio ------------------------------------------------------------------
bool _AudioSink( void *, const int16_t *pFrames, int nFrames )
{
	if( !s_nAudio ) return false;
	SDL_QueueAudio( s_nAudio, pFrames, (Uint32)nFrames * 4 );
	// Block while the device has plenty queued: the mixer then runs at the device's pace.
	for( int i = 0; i < 200 && (int)SDL_GetQueuedAudioSize( s_nAudio ) > s_nAudioQueueLimit; i++ ) SDL_Delay( 1 );
	return true;
}

// ---- keyboard ---------------------------------------------------------------
int _ScancodeToVk( SDL_Scancode sc )
{
	if( sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z ) return 'A' + ( sc - SDL_SCANCODE_A );
	if( sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9 ) return '1' + ( sc - SDL_SCANCODE_1 );
	if( sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12 ) return VK_F1 + ( sc - SDL_SCANCODE_F1 );
	if( sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9 ) return 0x61 + ( sc - SDL_SCANCODE_KP_1 );
	switch( sc )
	{
	case SDL_SCANCODE_0: return '0';
	case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return VK_RETURN;
	case SDL_SCANCODE_ESCAPE: return VK_ESCAPE;
	case SDL_SCANCODE_BACKSPACE: return VK_BACK;
	case SDL_SCANCODE_TAB: return VK_TAB;
	case SDL_SCANCODE_SPACE: return VK_SPACE;
	case SDL_SCANCODE_MINUS: return 0xBD;
	case SDL_SCANCODE_EQUALS: return 0xBB;
	case SDL_SCANCODE_LEFTBRACKET: return 0xDB;
	case SDL_SCANCODE_RIGHTBRACKET: return 0xDD;
	case SDL_SCANCODE_BACKSLASH: return 0xDC;
	case SDL_SCANCODE_SEMICOLON: return 0xBA;
	case SDL_SCANCODE_APOSTROPHE: return 0xDE;
	case SDL_SCANCODE_GRAVE: return VK_OEM_3;
	case SDL_SCANCODE_COMMA: return 0xBC;
	case SDL_SCANCODE_PERIOD: return 0xBE;
	case SDL_SCANCODE_SLASH: return 0xBF;
	case SDL_SCANCODE_CAPSLOCK: return 0x14;
	case SDL_SCANCODE_PRINTSCREEN: return 0x2C;
	case SDL_SCANCODE_SCROLLLOCK: return 0x91;
	case SDL_SCANCODE_PAUSE: return 0x13;
	case SDL_SCANCODE_INSERT: return 0x2D;
	case SDL_SCANCODE_HOME: return VK_HOME;
	case SDL_SCANCODE_PAGEUP: return VK_PRIOR;
	case SDL_SCANCODE_DELETE: return VK_DELETE;
	case SDL_SCANCODE_END: return VK_END;
	case SDL_SCANCODE_PAGEDOWN: return VK_NEXT;
	case SDL_SCANCODE_RIGHT: return VK_RIGHT;
	case SDL_SCANCODE_LEFT: return VK_LEFT;
	case SDL_SCANCODE_DOWN: return VK_DOWN;
	case SDL_SCANCODE_UP: return VK_UP;
	case SDL_SCANCODE_NUMLOCKCLEAR: return 0x90;
	case SDL_SCANCODE_KP_DIVIDE: return 0x6F;
	case SDL_SCANCODE_KP_MULTIPLY: return 0x6A;
	case SDL_SCANCODE_KP_MINUS: return 0x6D;
	case SDL_SCANCODE_KP_PLUS: return 0x6B;
	case SDL_SCANCODE_KP_0: return 0x60;
	case SDL_SCANCODE_KP_PERIOD: return 0x6E;
	case SDL_SCANCODE_LCTRL: return VK_LCONTROL;
	case SDL_SCANCODE_RCTRL: return VK_RCONTROL;
	case SDL_SCANCODE_LSHIFT: return VK_LSHIFT;
	case SDL_SCANCODE_RSHIFT: return VK_RSHIFT;
	case SDL_SCANCODE_LALT: return VK_LMENU;
	case SDL_SCANCODE_RALT: return VK_RMENU;
	case SDL_SCANCODE_LGUI: return 0x5B;
	case SDL_SCANCODE_RGUI: return 0x5C;
	default: return 0;
	}
}

// The generic Win32 key for a left/right modifier (what WM_KEYDOWN carries).
int _GenericVk( int vk )
{
	switch( vk )
	{
	case VK_LSHIFT: case VK_RSHIFT: return VK_SHIFT;
	case VK_LCONTROL: case VK_RCONTROL: return VK_CONTROL;
	case VK_LMENU: case VK_RMENU: return VK_MENU;
	default: return vk;
	}
}

void _Key( const SDL_KeyboardEvent &k, bool bDown )
{
	const int vk = _ScancodeToVk( k.keysym.scancode );
	if( !vk ) return;
#if !defined(__PROSPERO__)
	// Alt+Enter toggles fullscreen, as the Windows build does.
	if( bDown && vk == VK_RETURN && ( k.keysym.mod & KMOD_ALT ) && !k.repeat )
	{
		const bool bFull = ( SDL_GetWindowFlags( s_pWindow ) & SDL_WINDOW_FULLSCREEN_DESKTOP ) != 0;
		SDL_SetWindowFullscreen( s_pWindow, bFull ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP );
		return;
	}
#endif
	const int gvk = _GenericVk( vk );
	port_PosixSetKeyDown( vk, bDown );
	if( gvk != vk )
	{
		const bool bOther = vk == VK_LSHIFT ? GetAsyncKeyState( VK_RSHIFT ) : vk == VK_RSHIFT ? GetAsyncKeyState( VK_LSHIFT ) :
			vk == VK_LCONTROL ? GetAsyncKeyState( VK_RCONTROL ) : vk == VK_RCONTROL ? GetAsyncKeyState( VK_LCONTROL ) :
			vk == VK_LMENU ? GetAsyncKeyState( VK_RMENU ) : GetAsyncKeyState( VK_LMENU );
		port_PosixSetKeyDown( gvk, bDown || bOther );
	}
	LPARAM l = 1 | ( (LPARAM)( k.keysym.scancode & 0xFF ) << 16 );
	if( k.repeat ) l |= (LPARAM)1 << 30;
	if( !bDown ) l |= (LPARAM)0xC0000000;
	const bool bAlt = ( k.keysym.mod & KMOD_ALT ) != 0;
	port_PosixPostWindowMessage( bDown ? ( bAlt ? WM_SYSKEYDOWN : WM_KEYDOWN ) : ( bAlt ? WM_SYSKEYUP : WM_KEYUP ), (WPARAM)gvk, l );
}

void _Text( const char *psz )
{
	// UTF-8 to UTF-16 characters (the game's text entry is ASCII; others pass through).
	for( const unsigned char *p = (const unsigned char *)psz; *p; )
	{
		unsigned c = *p++;
		if( c >= 0xC0 )
		{
			int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
			c &= 0x3F >> n;
			while( n-- && ( *p & 0xC0 ) == 0x80 ) c = ( c << 6 ) | ( *p++ & 0x3F );
		}
		if( c < 0x10000 ) port_PosixPostWindowMessage( WM_CHAR, (WPARAM)c, 1 );
	}
}

// ---- mouse ------------------------------------------------------------------
// Window coordinates to the game's client coordinates (the back buffer, letterboxed as presented).
void _ToClient( int wx, int wy, int *px, int *py )
{
	int ww = 1, wh = 1;
	SDL_GetWindowSize( s_pWindow, &ww, &wh );
	const float fb = (float)s_nBackW / (float)s_nBackH, fw = (float)ww / (float)wh;
	float dw = (float)ww, dh = (float)wh;
	if( fw > fb ) dw = wh * fb; else dh = ww / fb;
	const float ox = ( ww - dw ) * 0.5f, oy = ( wh - dh ) * 0.5f;
	*px = (int)( ( wx - ox ) * s_nBackW / dw );
	*py = (int)( ( wy - oy ) * s_nBackH / dh );
}
void _ToWindow( int cx, int cy, int *px, int *py )
{
	int ww = 1, wh = 1;
	SDL_GetWindowSize( s_pWindow, &ww, &wh );
	const float fb = (float)s_nBackW / (float)s_nBackH, fw = (float)ww / (float)wh;
	float dw = (float)ww, dh = (float)wh;
	if( fw > fb ) dw = wh * fb; else dh = ww / fb;
	*px = (int)( ( ww - dw ) * 0.5f + cx * dw / s_nBackW );
	*py = (int)( ( wh - dh ) * 0.5f + cy * dh / s_nBackH );
}

WPARAM _MouseKeys()
{
	const Uint32 b = SDL_GetMouseState( nullptr, nullptr );
	WPARAM w = 0;
	if( b & SDL_BUTTON_LMASK ) w |= MK_LBUTTON;
	if( b & SDL_BUTTON_RMASK ) w |= MK_RBUTTON;
	if( b & SDL_BUTTON_MMASK ) w |= MK_MBUTTON;
	return w;
}

void _Raw( LONG dx, LONG dy, USHORT nFlags, SHORT nWheel )
{
	port_PosixPostWindowMessage( WM_INPUT, 0, port_PosixPushRawMouse( dx, dy, nFlags, nWheel ) );
}

void _UpdateCapture()
{
	const bool b = s_bWantCapture && s_bFocused;
	if( b == s_bCaptured ) return;
	SDL_SetRelativeMouseMode( b ? SDL_TRUE : SDL_FALSE );
	s_bCaptured = b;
}

// ---- game controllers -------------------------------------------------------
void _OpenPad( int nDevice )
{
	if( !SDL_IsGameController( nDevice ) ) return;
	for( int i = 0; i < 4; i++ )
		if( !s_apPads[i] )
		{
			s_apPads[i] = SDL_GameControllerOpen( nDevice );
			if( s_apPads[i] ) _Log( "controller %d: %s\n", i, SDL_GameControllerName( s_apPads[i] ) );
			return;
		}
}
void _ClosePad( SDL_JoystickID id )
{
	for( auto &p : s_apPads )
		if( p && SDL_JoystickInstanceID( SDL_GameControllerGetJoystick( p ) ) == id ) { SDL_GameControllerClose( p ); p = nullptr; }
}

} // namespace

// ---------------------------------------------------------------------------
// Backend interface (platform_posix.h, win32_posix_platform.h)
// ---------------------------------------------------------------------------
#if defined(__PROSPERO__)
extern "C" int sceSystemServiceGetAppIdOfRunningBigApp( void );
extern "C" int sceSystemServiceKillApp( int appId, int how, int reason, int core );

// The foreground app (whatever the payload was launched over) holds video out bus 0, so SDL's
// sceVideoOutOpen fails with EBUSY. MA_PORT_PS5_KILL_BIGAPP=1 closes it first, as the homebrew
// launcher does before starting a title, and gives the system a moment to release the display.
static void _FreeVideoOut( void )
{
	const char *psz = getenv( "MA_PORT_PS5_KILL_BIGAPP" );
	if( !psz || atoi( psz ) == 0 ) return;
	const int app = sceSystemServiceGetAppIdOfRunningBigApp();
	_Log( "[ps5] running BigApp: 0x%x\n", app );
	if( app <= 0 ) return;
	const int e = sceSystemServiceKillApp( app, -1, 0, 0 );
	_Log( "[ps5] sceSystemServiceKillApp: 0x%x\n", e );
	for( int i = 0; i < 40 && sceSystemServiceGetAppIdOfRunningBigApp() > 0; i++ ) usleep( 100000 );
	usleep( 500000 );
}
#endif

void posix_PlatformInit( void )
{
#if defined(__PROSPERO__)
	_FreeVideoOut();
#endif
	SDL_SetHint( SDL_HINT_NO_SIGNAL_HANDLERS, "1" );		// main_posix.cpp has its own
	if( SDL_Init( SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS ) != 0 )
	{
		_Log( "SDL_Init: %s\n", SDL_GetError() );
		return;
	}
	SDL_DisplayMode dm;
	if( SDL_GetDesktopDisplayMode( 0, &dm ) == 0 ) port_PosixSetDisplaySize( dm.w, dm.h );
	else port_PosixSetDisplaySize( 1280, 960 );
	port_PosixInstallPresentTools();
	port_PosixEnableRawMouse( true );
	port_GLInstall( &s_GLPlatform );

	if( SDL_InitSubSystem( SDL_INIT_AUDIO ) == 0 )
	{
		SDL_AudioSpec want, have;
		SDL_zero( want );
		want.freq = 48000; want.format = AUDIO_S16LSB; want.channels = 2; want.samples = 1024;
		s_nAudio = SDL_OpenAudioDevice( nullptr, 0, &want, &have, 0 );
		if( s_nAudio )
		{
			s_nAudioQueueLimit = (int)have.samples * 4 * 3;
			SDL_PauseAudioDevice( s_nAudio, 0 );
			port_PosixAudioSetSink( _AudioSink, nullptr );
			_Log( "audio: %s, %d Hz, %d-frame blocks\n", SDL_GetCurrentAudioDriver(), have.freq, have.samples );
		}
		else _Log( "no audio device: %s\n", SDL_GetError() );
	}
	for( int i = 0; i < SDL_NumJoysticks(); i++ ) _OpenPad( i );
}

void posix_PlatformShutdown( void )
{
	port_PosixAudioSetSink( nullptr, nullptr );
	if( s_nAudio ) SDL_CloseAudioDevice( s_nAudio );
	SDL_Quit();
}

void port_PosixPumpEvents( void )
{
	SDL_Event e;
	while( SDL_PollEvent( &e ) )
	{
		switch( e.type )
		{
		case SDL_QUIT: port_PosixPostWindowMessage( WM_CLOSE, 0, 0 ); break;
		case SDL_KEYDOWN: _Key( e.key, true ); break;
		case SDL_KEYUP: _Key( e.key, false ); break;
		case SDL_TEXTINPUT: _Text( e.text.text ); break;
		case SDL_MOUSEMOTION:
		{
			_Raw( e.motion.xrel, e.motion.yrel, 0, 0 );
			if( !s_bCaptured )
			{
				int x, y;
				_ToClient( e.motion.x, e.motion.y, &x, &y );
				port_PosixSetCursorPos( x, y );
				port_PosixPostWindowMessage( WM_MOUSEMOVE, _MouseKeys(), MAKELPARAM( x, y ) );
			}
			break;
		}
		case SDL_MOUSEBUTTONDOWN:
		case SDL_MOUSEBUTTONUP:
		{
			const bool bDown = e.type == SDL_MOUSEBUTTONDOWN;
			const Uint8 b = e.button.button;
			if( b == SDL_BUTTON_LEFT || b == SDL_BUTTON_RIGHT )
			{
				const bool bLeft = b == SDL_BUTTON_LEFT;
				_Raw( 0, 0, (USHORT)( bLeft ? ( bDown ? RI_MOUSE_LEFT_BUTTON_DOWN : RI_MOUSE_LEFT_BUTTON_UP ) : ( bDown ? RI_MOUSE_RIGHT_BUTTON_DOWN : RI_MOUSE_RIGHT_BUTTON_UP ) ), 0 );
				port_PosixSetKeyDown( bLeft ? VK_LBUTTON : VK_RBUTTON, bDown );
			}
			else if( b == SDL_BUTTON_MIDDLE ) port_PosixSetKeyDown( VK_MBUTTON, bDown );
			int x, y;
			_ToClient( e.button.x, e.button.y, &x, &y );
			UINT msg = 0;
			if( b == SDL_BUTTON_LEFT ) msg = bDown ? ( e.button.clicks == 2 ? WM_LBUTTONDBLCLK : WM_LBUTTONDOWN ) : WM_LBUTTONUP;
			else if( b == SDL_BUTTON_RIGHT ) msg = bDown ? WM_RBUTTONDOWN : WM_RBUTTONUP;
			else if( b == SDL_BUTTON_MIDDLE ) msg = bDown ? WM_MBUTTONDOWN : WM_MBUTTONUP;
			if( msg ) port_PosixPostWindowMessage( msg, _MouseKeys(), MAKELPARAM( x, y ) );
			break;
		}
		case SDL_MOUSEWHEEL:
		{
			const SHORT d = (SHORT)( e.wheel.y * 120 );
			_Raw( 0, 0, RI_MOUSE_WHEEL, d );
			port_PosixPostWindowMessage( WM_MOUSEWHEEL, MAKEWPARAM( _MouseKeys(), (WORD)d ), 0 );
			break;
		}
		case SDL_WINDOWEVENT:
			if( e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED || e.window.event == SDL_WINDOWEVENT_FOCUS_LOST )
			{
				s_bFocused = e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED;
				port_PosixPostWindowMessage( WM_ACTIVATEAPP, s_bFocused ? TRUE : FALSE, 0 );
				port_PosixPostWindowMessage( WM_ACTIVATE, s_bFocused ? WA_ACTIVE : WA_INACTIVE, 0 );
				_UpdateCapture();
			}
			break;
		case SDL_CONTROLLERDEVICEADDED: _OpenPad( e.cdevice.which ); break;
		case SDL_CONTROLLERDEVICEREMOVED: _ClosePad( e.cdevice.which ); break;
		default: break;
		}
	}
}

void port_PosixWarpMouse( int x, int y )
{
	if( !s_pWindow || s_bCaptured ) return;
	int wx, wy;
	_ToWindow( x, y, &wx, &wy );
	SDL_WarpMouseInWindow( s_pWindow, wx, wy );
}

void port_PosixCaptureMouse( bool bCapture ) { s_bWantCapture = bCapture; _UpdateCapture(); }
void port_PosixShowCursor( bool bShow ) { SDL_ShowCursor( bShow ? SDL_ENABLE : SDL_DISABLE ); }

bool port_PosixGetPadState( DWORD n, XINPUT_STATE *p )
{
	if( n >= 4 || !s_apPads[n] ) return false;
	SDL_GameController *c = s_apPads[n];
	if( !SDL_GameControllerGetAttached( c ) ) return false;
	SDL_GameControllerUpdate();
	XINPUT_GAMEPAD g;
	memset( &g, 0, sizeof(g) );
	static const struct { SDL_GameControllerButton b; WORD x; } s_aMap[] = {
		{ SDL_CONTROLLER_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN },
		{ SDL_CONTROLLER_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT },
		{ SDL_CONTROLLER_BUTTON_START, XINPUT_GAMEPAD_START }, { SDL_CONTROLLER_BUTTON_BACK, XINPUT_GAMEPAD_BACK },
		{ SDL_CONTROLLER_BUTTON_LEFTSTICK, XINPUT_GAMEPAD_LEFT_THUMB }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, XINPUT_GAMEPAD_RIGHT_THUMB },
		{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER },
		{ SDL_CONTROLLER_BUTTON_A, XINPUT_GAMEPAD_A }, { SDL_CONTROLLER_BUTTON_B, XINPUT_GAMEPAD_B },
		{ SDL_CONTROLLER_BUTTON_X, XINPUT_GAMEPAD_X }, { SDL_CONTROLLER_BUTTON_Y, XINPUT_GAMEPAD_Y },
	};
	for( auto &m : s_aMap ) if( SDL_GameControllerGetButton( c, m.b ) ) g.wButtons |= m.x;
	// The touchpad press stands in for Back/Select on PlayStation pads (no Share button in SDL's map).
	if( SDL_GameControllerGetButton( c, SDL_CONTROLLER_BUTTON_TOUCHPAD ) ) g.wButtons |= XINPUT_GAMEPAD_BACK;
	auto Trigger = [&]( SDL_GameControllerAxis a ) { int v = SDL_GameControllerGetAxis( c, a ); return (BYTE)( v <= 0 ? 0 : v * 255 / 32767 ); };
	auto Stick = [&]( SDL_GameControllerAxis a, bool bFlip ) { int v = SDL_GameControllerGetAxis( c, a ); if( bFlip ) v = -v - 1; return (SHORT)( v < -32768 ? -32768 : v > 32767 ? 32767 : v ); };
	g.bLeftTrigger = Trigger( SDL_CONTROLLER_AXIS_TRIGGERLEFT );
	g.bRightTrigger = Trigger( SDL_CONTROLLER_AXIS_TRIGGERRIGHT );
	g.sThumbLX = Stick( SDL_CONTROLLER_AXIS_LEFTX, false );
	g.sThumbLY = Stick( SDL_CONTROLLER_AXIS_LEFTY, true );		// SDL: down is positive; XInput: up is
	g.sThumbRX = Stick( SDL_CONTROLLER_AXIS_RIGHTX, false );
	g.sThumbRY = Stick( SDL_CONTROLLER_AXIS_RIGHTY, true );
	if( memcmp( &g, &p->Gamepad, sizeof(g) ) ) s_anPacket[n]++;
	p->dwPacketNumber = s_anPacket[n];
	p->Gamepad = g;
	return true;
}
