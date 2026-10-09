// d3d9_null.h - hooks into the headless Direct3D 9 device (d3d9_null.cpp).
#pragma once
#include "windows.h"

// Called on every Present with the back buffer (X8R8G8B8 rows of nPitch bytes): the headless device
// never draws into it, but tests can count frames and the screenshot path has something to read.
typedef void (*PortPresentHookFn)( void *pUser, const void *pPixels, UINT nWidth, UINT nHeight, UINT nPitch, UINT nFrame );
void port_PosixSetPresentHook( PortPresentHookFn pfn, void *pUser );
