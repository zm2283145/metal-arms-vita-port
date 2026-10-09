// present_tools.cpp - frame log on Present (see present_tools.h).
#include "windows.h"
#include "present_tools.h"
#include "d3d9_null.h"

#include <stdio.h>
#include <stdlib.h>

static UINT s_nFrameLogEvery;

static void _PresentHook( void *, const void *, UINT w, UINT h, UINT, UINT nFrame )
{
	if( s_nFrameLogEvery && nFrame % s_nFrameLogEvery == 0 ) fprintf( stderr, "[present] frame %u (%ux%u) at %u ms\n", nFrame, w, h, GetTickCount() );
}

void port_PosixInstallPresentTools( void )
{
	if( const char *psz = getenv( "MA_PORT_FRAME_LOG" ) ) s_nFrameLogEvery = (UINT)atoi( psz );
	if( s_nFrameLogEvery ) port_PosixSetPresentHook( _PresentHook, nullptr );
}
