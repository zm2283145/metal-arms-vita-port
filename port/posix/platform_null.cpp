// platform_null.cpp - the headless POSIX platform backend: no window system, no input devices, and
// no audio device (the software DirectSound still mixes and keeps time). Used by the Linux test build.
#include "windows.h"
#include "win32_posix_platform.h"
#include "platform_posix.h"
#include <stdlib.h>
#include <stdio.h>
#include "d3d9_null.h"

// MA_PORT_FRAME_LOG=N: print a line every N presented frames (tests check the game loop is running).
static void _PresentHook( void *pUser, const void *, UINT w, UINT h, UINT, UINT nFrame )
{
	const UINT nEvery = (UINT)(uintptr_t)pUser;
	if( nFrame % nEvery == 0 ) fprintf( stderr, "[present] frame %u (%ux%u) at %u ms\n", nFrame, w, h, GetTickCount() );
}

void posix_PlatformInit( void )
{
	// MA_PORT_DISPLAY=WxH sets the size the fake desktop reports (default 1280x960).
	int w = 1280, h = 960;
	if( const char *psz = getenv( "MA_PORT_DISPLAY" ) ) sscanf( psz, "%dx%d", &w, &h );
	port_PosixSetDisplaySize( w, h );
	if( const char *psz = getenv( "MA_PORT_FRAME_LOG" ) ) { int n = atoi( psz ); if( n > 0 ) port_PosixSetPresentHook( _PresentHook, (void *)(uintptr_t)n ); }
}
void posix_PlatformShutdown( void ) {}
void port_PosixPumpEvents( void ) {}
void port_PosixWarpMouse( int, int ) {}
bool port_PosixGetPadState( DWORD, XINPUT_STATE * ) { return false; }

// Discord Rich Presence (port/discord_rpc.cpp talks to Discord's Windows named pipe): off on POSIX.
#include "discord_rpc.h"
void discord_SetLog( void (*)( const char * ) ) {}
bool discord_Start( const char *, const char *, const char * ) { return false; }
void discord_SetActivity( const char *, const char *, bool ) {}
void discord_Stop() {}
