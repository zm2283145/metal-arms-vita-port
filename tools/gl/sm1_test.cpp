// sm1_test.cpp - translates shader model 1 token streams with port/gl/sm1_glsl.cpp and compiles the
// GLSL with OSMesa (Mesa's off-screen OpenGL), pixel shaders also with a cube sampler and a signed
// texture. Input: binary blobs (little-endian DWORDs), one shader each; tools/gl/extract_shaders.py
// makes them from the build's CompiledVShader* / CompiledPShader* headers.
//
//   clang++ -std=c++14 -Iport -o sm1_test tools/gl/sm1_test.cpp port/gl/sm1_glsl.cpp -lOSMesa
//   ./sm1_test blobs/*.bin            (SHOW=<name> prints the GLSL of matching shaders)
#include "gl/sm1_glsl.h"
#include <GL/osmesa.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

static PFNGLCREATESHADERPROC pCreateShader;
static PFNGLSHADERSOURCEPROC pShaderSource;
static PFNGLCOMPILESHADERPROC pCompileShader;
static PFNGLGETSHADERIVPROC pGetShaderiv;
static PFNGLGETSHADERINFOLOGPROC pGetShaderInfoLog;

static bool Compile( GLenum type, const std::string &src, const char *name )
{
	GLuint s = pCreateShader( type );
	const char *p = src.c_str();
	pShaderSource( s, 1, &p, NULL );
	pCompileShader( s );
	GLint ok = 0;
	pGetShaderiv( s, GL_COMPILE_STATUS, &ok );
	if( !ok ) { char log[4096]; pGetShaderInfoLog( s, sizeof(log), NULL, log ); printf( "COMPILE FAIL %s:\n%s\n---\n%s\n", name, log, src.c_str() ); }
	return ok != 0;
}

int main( int argc, char **argv )
{
	OSMesaContext ctx = OSMesaCreateContextExt( OSMESA_RGBA, 24, 0, 0, NULL );
	static unsigned char buf[64 * 64 * 4];
	OSMesaMakeCurrent( ctx, buf, GL_UNSIGNED_BYTE, 64, 64 );
	printf( "GL %s / %s\n", glGetString( GL_VERSION ), glGetString( GL_RENDERER ) );
	pCreateShader = (PFNGLCREATESHADERPROC)OSMesaGetProcAddress( "glCreateShader" );
	pShaderSource = (PFNGLSHADERSOURCEPROC)OSMesaGetProcAddress( "glShaderSource" );
	pCompileShader = (PFNGLCOMPILESHADERPROC)OSMesaGetProcAddress( "glCompileShader" );
	pGetShaderiv = (PFNGLGETSHADERIVPROC)OSMesaGetProcAddress( "glGetShaderiv" );
	pGetShaderInfoLog = (PFNGLGETSHADERINFOLOGPROC)OSMesaGetProcAddress( "glGetShaderInfoLog" );
	int nOk = 0, nFail = 0;
	for( int i = 1; i < argc; i++ )
	{
		FILE *f = fopen( argv[i], "rb" );
		if( !f ) continue;
		std::vector<uint32_t> v( 8192 );
		const size_t n = fread( v.data(), 4, v.size(), f );
		fclose( f );
		v.resize( n );
		for( int variant = 0; variant < 2; variant++ )
		{
			std::string glsl, err;
			Sm1Info info;
			if( !sm1_Translate( v.data(), variant ? 0x8 : 0, variant ? 0x1 : 0, &glsl, &info, &err ) ) { printf( "TRANSLATE FAIL %s: %s\n", argv[i], err.c_str() ); nFail++; break; }
			if( sm1_TokenCount( v.data() ) != n ) printf( "token count mismatch %s: %zu vs %zu\n", argv[i], sm1_TokenCount( v.data() ), n );
			std::string src = "#version 120\n" + glsl;
			if( info.bPixel ) src += "void main() { gl_FragColor = clamp(d3d_ps(), 0.0, 1.0); }\n";
			else src += "void main() { vec4 p; float ps; d3d_vs( p, ps ); gl_Position = p; }\n";
			if( Compile( info.bPixel ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER, src, argv[i] ) ) nOk++; else nFail++;
			if( getenv( "SHOW" ) && strstr( argv[i], getenv( "SHOW" ) ) ) printf( "%s\n", src.c_str() );
			if( !info.bPixel ) break;
		}
	}
	printf( "%d compiled, %d failed\n", nOk, nFail );
	return nFail != 0;
}
