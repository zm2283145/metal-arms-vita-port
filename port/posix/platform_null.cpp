// platform_null.cpp - the headless POSIX platform backend: no window system, no input devices, and
// no audio device (the software DirectSound still mixes and keeps time). Used by the Linux test build.
#include "windows.h"
#include "win32_posix_platform.h"
#include "platform_posix.h"
#include "present_tools.h"
#include <stdlib.h>
#include <stdio.h>

void posix_PlatformInit( void )
{
	// MA_PORT_DISPLAY=WxH sets the size the fake desktop reports (default 1280x960).
	int w = 1280, h = 960;
	if( const char *psz = getenv( "MA_PORT_DISPLAY" ) ) sscanf( psz, "%dx%d", &w, &h );
	port_PosixSetDisplaySize( w, h );
	port_PosixInstallPresentTools();
}
void posix_PlatformShutdown( void ) {}
void port_PosixPumpEvents( void ) {}
void port_PosixWarpMouse( int, int ) {}
bool port_PosixGetPadState( DWORD, XINPUT_STATE * ) { return false; }
void port_PosixCaptureMouse( bool ) {}
void port_PosixShowCursor( bool ) {}
