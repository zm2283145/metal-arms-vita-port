// present_tools.cpp - frame log on Present (see present_tools.h).
#include "windows.h"
#include "present_tools.h"
#include "d3d9_null.h"

#include <stdio.h>
#include <stdlib.h>

static UINT s_nFrameLogEvery;

extern "C" volatile unsigned g_anGLCount[8] __attribute__(( weak ));		// gl/d3d9_gl.cpp, when linked
extern "C" void port_ConsoleLogHook( const char *psz ) __attribute__(( weak ));

// Every s_nFrameLogEvery frames: the frame rate since the last line, and (OpenGL device) draws per
// frame and the shader programs linked so far with their total link time.
static PortShotSinkFn volatile s_pfnShot;
static bool _WantPixels( UINT ) { return s_pfnShot != nullptr; }
void port_PosixRequestShot( PortShotSinkFn pfnSink ) { s_pfnShot = pfnSink; }

static void _PresentHook( void *, const void *pPixels, UINT w, UINT h, UINT nPitch, UINT nFrame )
{
	if( PortShotSinkFn pfn = s_pfnShot ) { s_pfnShot = nullptr; pfn( pPixels, w, h, nPitch ); }
	if( !s_nFrameLogEvery || nFrame % s_nFrameLogEvery ) return;
	static DWORD s_nLastMs;
	static unsigned s_nLastDraws, s_nLastKB;
	const DWORD now = GetTickCount();
	const float fps = s_nLastMs && now > s_nLastMs ? s_nFrameLogEvery * 1000.0f / (float)( now - s_nLastMs ) : 0.0f;
	char sz[256];
	int n = snprintf( sz, sizeof(sz), "[present] frame %u (%ux%u) at %u ms, %.1f fps", nFrame, w, h, (unsigned)now, fps );
	if( &g_anGLCount )
	{
		const unsigned draws = g_anGLCount[0];
		const unsigned kb = g_anGLCount[7];
		n += snprintf( sz + n, sizeof(sz) - n, ", %u draws/frame, %u KB buffer uploads/frame, %u programs (%u ms linking)", ( draws - s_nLastDraws ) / s_nFrameLogEvery,
			( kb - s_nLastKB ) / s_nFrameLogEvery, g_anGLCount[2], g_anGLCount[5] );
		s_nLastDraws = draws; s_nLastKB = kb;
	}
	snprintf( sz + n, sizeof(sz) - n, "\n" );
	s_nLastMs = now;
	if( port_ConsoleLogHook ) port_ConsoleLogHook( sz ); else fputs( sz, stderr );
}

void port_PosixInstallPresentTools( void )
{
	if( const char *psz = getenv( "MA_PORT_FRAME_LOG" ) ) s_nFrameLogEvery = (UINT)atoi( psz );
	port_PosixSetPresentHook( _PresentHook, nullptr );		// also serves port_PosixRequestShot
	port_PosixSetPresentReadback( _WantPixels );
}
