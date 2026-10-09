// test_portable_math.cpp - Equivalence check for the console-port branch's portable
// replacements of Fang's x86 inline asm (FANG_X86_ASM = 0).
//
// Build this same file twice (normal Win32 build, and with -DMA_NO_ASM=ON), run both,
// then compare their outputs with tools/compare_portable_math.py:
//   * SSE-translated quaternion code (fdx8gcmath_quat.inl) must be bit-identical.
//   * fmath_FloatToS32/U32 (fistp -> lrintf) must be bit-identical.
//   * Fast approximations (rsqrtss/rcpss) and x87 transcendental results are compared
//     against tolerances, since the portable versions are the exact CRT functions.
//
// Output: one line per result, "<tag> <index> <hex32> [<hex32> ...]".

#include "fang.h"
#include "fmath.h"
#include <stdio.h>
#include <math.h>
#include <string.h>

// fang_Assert() reports through the launcher (port/main_win.cpp); this test has no launcher.
extern "C" void port_LogFangAssertionStack( const char *pszFile, int nLine ) { (void)pszFile; (void)nLine; }

static u32 _nRng = 0x12345678u;
static u32 _Rand( void ) { _nRng ^= _nRng << 13; _nRng ^= _nRng >> 17; _nRng ^= _nRng << 5; return _nRng; }
static f32 _RandF( f32 fMin, f32 fMax ) { return fMin + (fMax - fMin) * ( (f32)( _Rand() & 0xffffff ) / (f32)0xffffff ); }

static void _Out( FILE *pF, const char *pszTag, int n, const void *p, int nFloats ) {
	u32 a[16]; memcpy( a, p, nFloats * 4 );
	fprintf( pF, "%s %d", pszTag, n );
	for( int i=0; i<nFloats; ++i ) fprintf( pF, " %08x", a[i] );
	fprintf( pF, "\n" );
}

static void _RandUnitQuat( CFQuatA &q ) {
	f32 x=_RandF(-1,1), y=_RandF(-1,1), z=_RandF(-1,1), w=_RandF(-1,1);
	f32 m = sqrtf( x*x + y*y + z*z + w*w ); if( m < 1e-3f ) { x=0; y=0; z=0; w=1; m=1; }
	q.x = x/m; q.y = y/m; q.z = z/m; q.w = w/m;
}

static void _RandVec( CFVec4A &v, f32 fRange ) { v.x=_RandF(-fRange,fRange); v.y=_RandF(-fRange,fRange); v.z=_RandF(-fRange,fRange); v.w=_RandF(-fRange,fRange); }

static void _RandTQuat( CFTQuatA &q ) {
	_RandUnitQuat( q );
	q.m_Pos.x = _RandF(-500,500); q.m_Pos.y = _RandF(-500,500); q.m_Pos.z = _RandF(-500,500);
	q.m_fScale = _RandF( 0.25f, 4.0f );
}

int main( int argc, char **argv ) {
	FILE *pF = ( argc > 1 ) ? fopen( argv[1], "w" ) : stdout;
	if( !pF ) return 1;
	fprintf( pF, "# FANG_X86_ASM=%d\n", (int)FANG_X86_ASM );

	const int N = 20000;

	// --- Quaternion point transforms (must match exactly) ---
	for( int i=0; i<N; ++i ) {
		CFQuatA q; CFVec4A v, r; _RandUnitQuat( q ); _RandVec( v, 1000.0f );
		q.MulPoint( r, v );              _Out( pF, "q.MulPoint2", i, &r, 4 );
		CFVec4A v2 = v; q.MulPoint( v2 );  _Out( pF, "q.MulPoint1", i, &v2, 4 );
		q.InvMulPoint( r, v );           _Out( pF, "q.InvMulPoint2", i, &r, 4 );
		v2 = v; q.InvMulPoint( v2 );     _Out( pF, "q.InvMulPoint1", i, &v2, 4 );
	}

	// --- Transform-quaternion (rotation + translation + scale) ---
	for( int i=0; i<N; ++i ) {
		CFTQuatA a, b, c; CFVec4A v, r;
		_RandTQuat( a ); _RandTQuat( b ); _RandVec( v, 1000.0f );

		c.Mul( a, b );                   _Out( pF, "tq.Mul2", i, &c, 8 );
		c = a; c.Mul( b );               _Out( pF, "tq.Mul1", i, &c, 8 );
		c = a; c.Mul( c, b );            _Out( pF, "tq.Mul2alias", i, &c, 8 );
		c = a; c.Mul( c );               _Out( pF, "tq.Mul1self", i, &c, 8 );
		a.MulPoint( r, v );              _Out( pF, "tq.MulPoint2", i, &r, 4 );
		CFVec4A v2 = v; a.MulPoint( v2 );  _Out( pF, "tq.MulPoint1", i, &v2, 4 );
	}

	// --- Float -> integer conversion (fistp, round-to-nearest-even) ---
	const f32 afEdge[] = { 0.5f, 1.5f, 2.5f, -0.5f, -1.5f, -2.5f, 0.49999997f, 1e6f+0.5f, -1e6f-0.5f, 0.0f, -0.0f, 8388607.5f };
	for( int i=0; i<(int)(sizeof(afEdge)/sizeof(afEdge[0])); ++i ) { s32 n = fmath_FloatToS32( afEdge[i] ); _Out( pF, "FloatToS32e", i, &n, 1 ); }
	for( int i=0; i<N; ++i ) { f32 f = _RandF( -2e9f, 2e9f ) * ( (i & 1) ? 1e-6f : 1.0f ); s32 n = fmath_FloatToS32( f ); _Out( pF, "FloatToS32", i, &n, 1 ); }
	for( int i=0; i<N; ++i ) { f32 f = _RandF( 0.0f, 4e9f ) * ( (i & 1) ? 1e-6f : 1.0f ); u32 n = fmath_FloatToU32( f ); _Out( pF, "FloatToU32", i, &n, 1 ); }

	// --- Approximations / transcendental (compared with tolerances) ---
	for( int i=0; i<N; ++i ) {
		f32 f = _RandF( 1e-4f, 1e6f ), g = _RandF( -1e4f, 1e4f ), a = _RandF( -100.0f, 100.0f );
		f32 o[12]; f32 s, c, ps, pc;
		o[0] = fmath_Sqrt( f ); o[1] = fmath_InvSqrt( f ); o[2] = fmath_Inv( f ); o[3] = fmath_Div( g, f );
		o[4] = fmath_AcuSqrt( f ); o[5] = fmath_AcuSin( a ); o[6] = fmath_AcuCos( a );
		fmath_AcuSinCos( a, &s, &c ); o[7] = s; o[8] = c;
		o[9] = fmath_AcuPositiveSin( a );
		fmath_AcuPositiveSinCos( a, &ps, &pc ); o[10] = ps; o[11] = pc;
		_Out( pF, "approx", i, o, 12 );
	}

	if( pF != stdout ) fclose( pF );
	return 0;
}
