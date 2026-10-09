// gl_platform.h - what a platform backend supplies to the OpenGL Direct3D 9 device (d3d9_gl.cpp).
//
// The SDL2 backend (Linux, PS5 through the ps5-payload-dev SDL port and OSMesa) and the OSMesa test
// backend fill this in and call port_GLInstall before the engine creates its Direct3D device.
#pragma once

struct PortGLPlatform
{
	const char *pszName;									// shown as the adapter description
	bool bGLES;												// GLSL ES 1.00 instead of GLSL 1.20
	// Creates (or resizes) the window/drawable and makes a GL context current on the calling thread.
	bool (*pfnMakeContext)( int nBackBufferWidth, int nBackBufferHeight, bool bWindowed );
	void *(*pfnGetProc)( const char *pszName );
	void (*pfnGetDrawableSize)( int *pnWidth, int *pnHeight );
	void (*pfnSwap)( void );
};

// Installs the OpenGL device as the one Direct3DCreate9's CreateDevice returns.
void port_GLInstall( const PortGLPlatform *pPlatform );
