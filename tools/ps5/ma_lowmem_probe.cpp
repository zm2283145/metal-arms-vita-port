// ma_lowmem_probe: checks port/portable/low_arena.cpp + port/posix/lowmem_posix.cpp on the target.
// Every heap pointer the program gets (malloc, new, std containers, threads) must be below 4 GB,
// libc-internal blocks must still free cleanly, and a function run with port_RunOnLowStack must see
// its locals below 4 GB.  Built as an ordinary SDK payload and loaded low by ma_lowimg_stub.
#include "portable/low_arena.h"
#include "posix/lowmem_posix.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <string>
#include <vector>
#include <map>
#include <memory>

static int g_nFail;
static void Check( const char *what, const void *p ) {
	bool lo = p && (uintptr_t)p < 0x100000000ull;
	printf( "  %-34s %#014lx %s\n", what, (unsigned long)(uintptr_t)p, lo ? "LOW" : "HIGH  <-- FAIL" );
	if( !lo ) g_nFail++;
}

static int Recurse( int n, volatile char *pPrev ) {
	volatile char buf[256];
	buf[0] = (char)n;
	if( (uintptr_t)buf >= 0x100000000ull ) return -1000000;
	return n ? Recurse( n - 1, buf ) + buf[0] - (char)n + 1 : (pPrev ? 1 : 0);
}

static int OnLowStack( void *pArg ) {
	int nLocal = 7;
	Check( "low-stack thread: local", &nLocal );
	int nDepth = Recurse( 2000, NULL );           // ~600 KB of frames
	printf( "  low-stack recursion 2000 deep: %s\n", nDepth == 2001 ? "OK" : "WRONG" );
	if( nDepth != 2001 ) g_nFail++;
	char *p = (char *)malloc( 1000 );
	Check( "low-stack thread: malloc", p );
	snprintf( p, 1000, "printf from low stack %d", *(int *)pArg );
	printf( "  %s\n", p );
	free( p );
	return 42;
}

static void *Hammer( void *pArg ) {
	unsigned s = (unsigned)(uintptr_t)pArg;
	void *ap[64] = {};
	for( int i = 0; i < 200000; i++ ) {
		s = s * 1103515245u + 12345u;
		int k = (s >> 16) & 63;
		free( ap[k] );
		ap[k] = malloc( (s >> 8) & 4095 );
		if( ap[k] && (uintptr_t)ap[k] >= 0x100000000ull ) return (void *)1;
	}
	for( auto p : ap ) free( p );
	return NULL;
}

int main( void ) {
	printf( "=== ma_lowmem_probe ===\n" );
	int nStack = 0;
	printf( "  main stack local                   %#014lx (expected high)\n", (unsigned long)(uintptr_t)&nStack );

	void *m = malloc( 100 );               Check( "malloc(100)", m );
	void *big = malloc( 64u << 20 );       Check( "malloc(64 MB)", big );
	void *c = calloc( 10, 10 );            Check( "calloc", c );
	void *a = aligned_alloc( 4096, 8192 ); Check( "aligned_alloc(4096)", a );
	if( (uintptr_t)a & 4095 ) { printf( "  aligned_alloc misaligned\n" ); g_nFail++; }
	int *pn = new int[1000];               Check( "new int[1000]", pn );
	std::string str( 500, 'x' );           Check( "std::string(500)", str.data() );
	std::vector<double> v( 100000 );       Check( "std::vector<double>(100000)", v.data() );
	std::map<int, int> mp; for( int i = 0; i < 100; i++ ) mp[i] = i;
	Check( "std::map node", &mp.begin()->second );
	auto sp = std::make_shared<std::vector<int>>( 50 ); Check( "make_shared", sp.get() );

	char *d = strdup( "libc-internal allocation" );
	printf( "  strdup (libc's own malloc)         %#014lx %s\n", (unsigned long)(uintptr_t)d, port_LowOwns( d ) ? "arena" : "libc heap" );
	d = (char *)realloc( d, 4096 );        Check( "realloc(strdup block)", d );
	printf( "  realloc kept contents: %s\n", strcmp( d, "libc-internal allocation" ) ? "NO  <-- FAIL" : "yes" );
	free( d ); free( m ); free( big ); free( c ); free( a ); delete[] pn;
	char *d2 = strdup( "freed via wrapped free" ); free( d2 );
	printf( "  free(strdup block) via wrapper: OK\n" );

	pthread_t th[4];
	for( int i = 0; i < 4; i++ ) pthread_create( &th[i], NULL, Hammer, (void *)(uintptr_t)(i + 1) );
	int nBad = 0;
	for( int i = 0; i < 4; i++ ) { void *r; pthread_join( th[i], &r ); nBad += r != NULL; }
	printf( "  4 threads x 200000 malloc/free: %s\n", nBad ? "HIGH POINTER  <-- FAIL" : "all low" );
	g_nFail += nBad;

	int nArg = 5, nResult = 0;
	int rc = port_RunOnLowStack( OnLowStack, &nArg, 1u << 20, &nResult );
	printf( "  port_RunOnLowStack rc=%d result=%d\n", rc, nResult );
	if( rc || nResult != 42 ) g_nFail++;

	int nCheck = port_LowArenaCheck();
	PortLowArenaStats_t st; port_LowArenaGetStats( &st );
	printf( "  arena %#lx + %lu MB, check=%d, live blocks %lu, peak %lu MB\n", (unsigned long)st.nBase,
	        (unsigned long)(st.nSize >> 20), nCheck, (unsigned long)st.nLiveBlocks, (unsigned long)(st.nPeakInUse >> 20) );
	if( nCheck ) g_nFail++;
	printf( "=== %s (%d failures) ===\n", g_nFail ? "FAIL" : "PASS", g_nFail );
	fflush( stdout );
	return g_nFail;
}
