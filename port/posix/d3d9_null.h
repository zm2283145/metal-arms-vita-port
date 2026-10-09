// d3d9_null.h - hooks into the port's Direct3D 9 devices (d3d9_null.cpp, port/gl/d3d9_gl.cpp).
#pragma once
#include "windows.h"

// Called on every Present with the back buffer (X8R8G8B8 rows of nPitch bytes). The headless device
// never draws into it; the OpenGL device reads the frame back into it first when the "want pixels"
// callback (if any) returns true for that frame, so tests can save screenshots.
typedef void (*PortPresentHookFn)( void *pUser, const void *pPixels, UINT nWidth, UINT nHeight, UINT nPitch, UINT nFrame );
void port_PosixSetPresentHook( PortPresentHookFn pfn, void *pUser );
void port_PosixSetPresentReadback( bool (*pfnWantPixels)( UINT nFrame ) );
