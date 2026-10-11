// platform_osmesa.cpp - a headless POSIX platform backend that renders through the OpenGL device
// into an off-screen OSMesa buffer (Mesa's software rasterizer). It is the Linux test vehicle for the
// renderer: the same GL code the PS5 runs (where SDL draws through OSMesa too), with screenshots
// (MA_PORT_SHOTS) to compare against the Windows build. No input devices, no audio device.
#include "windows.h"
#include "posix/win32_posix_platform.h"
#include "posix/platform_posix.h"
#include "posix/present_tools.h"
#include "gl_platform.h"

#include <GL/osmesa.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

static OSMesaContext s_Ctx;
static std::vector<unsigned char> s_Buf;
static int s_nW, s_nH;

static bool _MakeContext( int w, int h, bool )
{
	if( !s_Ctx )
	{
		// MA_PORT_GL_CORE=1: an OpenGL 3.3 core profile context, the PS5 app's (ps5-opengl) dialect.
		if( getenv( "MA_PORT_GL_CORE" ) )
		{
			const int attribs[] = { OSMESA_FORMAT, OSMESA_RGBA, OSMESA_DEPTH_BITS, 24, OSMESA_STENCIL_BITS, 8,
									OSMESA_PROFILE, OSMESA_CORE_PROFILE, OSMESA_CONTEXT_MAJOR_VERSION, 3,
									OSMESA_CONTEXT_MINOR_VERSION, 3, 0 };
			s_Ctx = OSMesaCreateContextAttribs( attribs, nullptr );
		}
		else s_Ctx = OSMesaCreateContextExt( OSMESA_RGBA, 24, 8, 0, nullptr );
		if( !s_Ctx ) return false;
	}
	s_nW = w; s_nH = h;
	s_Buf.assign( (size_t)w * h * 4, 0 );
	return OSMesaMakeCurrent( s_Ctx, s_Buf.data(), 0x1401 /* GL_UNSIGNED_BYTE */, w, h ) != 0;
}
static void *_GetProc( const char *psz ) { return (void *)OSMesaGetProcAddress( psz ); }
static void _GetDrawableSize( int *w, int *h ) { *w = s_nW; *h = s_nH; }
static void _Swap( void ) {}

// MA_PORT_GL_ES=1: generate GLSL ES 1.00 (the Vita's dialect; Mesa accepts it in this context).
static PortGLPlatform s_Platform = { "POSIX OpenGL (OSMesa)", false, _MakeContext, _GetProc, _GetDrawableSize, _Swap };

void posix_PlatformInit( void )
{
	int w = 1280, h = 960;
	if( const char *psz = getenv( "MA_PORT_DISPLAY" ) ) sscanf( psz, "%dx%d", &w, &h );
	port_PosixSetDisplaySize( w, h );
	port_PosixInstallPresentTools();
	s_Platform.bGLES = getenv( "MA_PORT_GL_ES" ) != nullptr;
	port_GLInstall( &s_Platform );
}
void posix_PlatformShutdown( void ) {}
void port_PosixPumpEvents( void ) {}
void port_PosixWarpMouse( int, int ) {}
// MA_PORT_FAKE_PAD=1: pad 0 is connected with nothing pressed (exercises the pad paths the consoles take).
bool port_PosixGetPadState( DWORD n, XINPUT_STATE *p )
{
	if( n != 0 || !getenv( "MA_PORT_FAKE_PAD" ) ) return false;
	memset( p, 0, sizeof(*p) );
	return true;
}
void port_PosixCaptureMouse( bool ) {}
void port_PosixShowCursor( bool ) {}
