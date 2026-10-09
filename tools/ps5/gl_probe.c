// gl_probe: can a payload use the console's own OpenGL ES (libSceGLSlimVSH, the system browser's GL)?
//
// Loads the library, initialises EGL on the default display, creates a pbuffer surface and an
// OpenGL ES 2 context, prints the GL strings, clears and reads back a pixel, then tries a window
// surface on a NULL native window. Prints each step's result; writes nothing on the console.
//   $SDK/bin/prospero-clang -Wall -O2 -o gl_probe.elf gl_probe.c
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef void *EGLDisplay, *EGLConfig, *EGLSurface, *EGLContext;
typedef int32_t EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int GLenum;
typedef unsigned char GLubyte;

#define EGL_DEFAULT_DISPLAY ((void *)0)
#define EGL_NONE 0x3038
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_ALPHA_SIZE 0x3021
#define EGL_DEPTH_SIZE 0x3025
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 0x0001
#define EGL_WINDOW_BIT 0x0004
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES2_BIT 0x0004
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_VENDOR 0x3053
#define EGL_VERSION 0x3054
#define EGL_EXTENSIONS 0x3055
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#define GL_EXTENSIONS 0x1F03
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401

#define LOAD( lib, name ) name##_ = ( __typeof__( name##_ ) )dlsym( lib, #name ); printf( "  %-26s %p\n", #name, (void *)name##_ )

static EGLDisplay ( *eglGetDisplay_ )( void * );
static EGLBoolean ( *eglInitialize_ )( EGLDisplay, EGLint *, EGLint * );
static const char *( *eglQueryString_ )( EGLDisplay, EGLint );
static EGLBoolean ( *eglChooseConfig_ )( EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint * );
static EGLSurface ( *eglCreatePbufferSurface_ )( EGLDisplay, EGLConfig, const EGLint * );
static EGLSurface ( *eglCreateWindowSurface_ )( EGLDisplay, EGLConfig, void *, const EGLint * );
static EGLContext ( *eglCreateContext_ )( EGLDisplay, EGLConfig, EGLContext, const EGLint * );
static EGLBoolean ( *eglMakeCurrent_ )( EGLDisplay, EGLSurface, EGLSurface, EGLContext );
static EGLint ( *eglGetError_ )( void );
static const GLubyte *( *glGetString_ )( GLenum );
static void ( *glClearColor_ )( float, float, float, float );
static void ( *glClear_ )( unsigned );
static void ( *glReadPixels_ )( int, int, int, int, GLenum, GLenum, void * );
static void ( *glFinish_ )( void );

int main( void )
{
	setvbuf( stdout, NULL, _IONBF, 0 );
	printf( "gl_probe: dlopen libSceGLSlimVSH.sprx\n" );
	void *lib = dlopen( "libSceGLSlimVSH.sprx", RTLD_LAZY );
	if( !lib ) { printf( "  dlopen failed: %s\n", dlerror() ); return 1; }
	LOAD( lib, eglGetDisplay ); LOAD( lib, eglInitialize ); LOAD( lib, eglQueryString ); LOAD( lib, eglChooseConfig );
	LOAD( lib, eglCreatePbufferSurface ); LOAD( lib, eglCreateWindowSurface ); LOAD( lib, eglCreateContext ); LOAD( lib, eglMakeCurrent );
	LOAD( lib, eglGetError ); LOAD( lib, glGetString ); LOAD( lib, glClearColor ); LOAD( lib, glClear ); LOAD( lib, glReadPixels ); LOAD( lib, glFinish );
	if( !eglGetDisplay_ || !eglInitialize_ ) return 1;

	EGLDisplay dpy = eglGetDisplay_( EGL_DEFAULT_DISPLAY );
	printf( "eglGetDisplay -> %p (error 0x%x)\n", dpy, eglGetError_() );
	EGLint maj = 0, min = 0;
	EGLBoolean ok = eglInitialize_( dpy, &maj, &min );
	printf( "eglInitialize -> %u, version %d.%d (error 0x%x)\n", ok, maj, min, eglGetError_() );
	if( !ok ) return 1;
	printf( "EGL vendor: %s\nEGL version: %s\nEGL extensions: %s\n", eglQueryString_( dpy, EGL_VENDOR ), eglQueryString_( dpy, EGL_VERSION ), eglQueryString_( dpy, EGL_EXTENSIONS ) );

	const EGLint cfgAttr[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24,
		EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
	EGLConfig cfg = 0;
	EGLint n = 0;
	ok = eglChooseConfig_( dpy, cfgAttr, &cfg, 1, &n );
	printf( "eglChooseConfig (pbuffer, ES2) -> %u, %d config(s) (error 0x%x)\n", ok, n, eglGetError_() );
	if( !ok || !n ) return 1;
	const EGLint pbAttr[] = { EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE };
	EGLSurface surf = eglCreatePbufferSurface_( dpy, cfg, pbAttr );
	printf( "eglCreatePbufferSurface -> %p (error 0x%x)\n", surf, eglGetError_() );
	const EGLint ctxAttr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	EGLContext ctx = eglCreateContext_( dpy, cfg, 0, ctxAttr );
	printf( "eglCreateContext -> %p (error 0x%x)\n", ctx, eglGetError_() );
	if( !surf || !ctx ) return 1;
	ok = eglMakeCurrent_( dpy, surf, surf, ctx );
	printf( "eglMakeCurrent -> %u (error 0x%x)\n", ok, eglGetError_() );
	if( !ok ) return 1;
	printf( "GL vendor: %s\nGL renderer: %s\nGL version: %s\nGLSL: %s\n", glGetString_( GL_VENDOR ), glGetString_( GL_RENDERER ), glGetString_( GL_VERSION ), glGetString_( GL_SHADING_LANGUAGE_VERSION ) );
	const char *ext = (const char *)glGetString_( GL_EXTENSIONS );
	printf( "GL extensions: %.1500s\n", ext ? ext : "(null)" );
	glClearColor_( 0.25f, 0.5f, 0.75f, 1.0f );
	glClear_( GL_COLOR_BUFFER_BIT );
	glFinish_();
	uint8_t px[4] = { 0 };
	glReadPixels_( 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px );
	printf( "clear + readback: %u %u %u %u (expect 64 128 191 255)\n", px[0], px[1], px[2], px[3] );

	const EGLint winCfgAttr[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
	EGLConfig wcfg = 0;
	ok = eglChooseConfig_( dpy, winCfgAttr, &wcfg, 1, &n );
	printf( "eglChooseConfig (window) -> %u, %d config(s) (error 0x%x)\n", ok, n, eglGetError_() );
	if( ok && n )
	{
		EGLSurface ws = eglCreateWindowSurface_( dpy, wcfg, NULL, NULL );
		printf( "eglCreateWindowSurface(NULL window) -> %p (error 0x%x)\n", ws, eglGetError_() );
	}
	printf( "gl_probe: done\n" );
	return 0;
}
