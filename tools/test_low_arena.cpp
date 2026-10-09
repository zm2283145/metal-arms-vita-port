// Stress test for port/portable/low_arena.cpp: random malloc/memalign/realloc/free with content
// patterns, consistency walk every N ops, every address checked to be below 4 GB.
#include "low_arena.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <thread>
#include <vector>

struct Slot { uint8_t *p; size_t n; uint8_t tag; };

static int Fail( const char *what, long i ) { printf( "FAIL: %s at op %ld\n", what, i ); return 1; }

static int Worker( unsigned seed, long nOps, bool bCheck ) {
	std::vector<Slot> v( 2048 );
	for( auto &s : v ) s = { NULL, 0, 0 };
	srand( seed );
	for( long i = 0; i < nOps; i++ ) {
		Slot &s = v[rand() % v.size()];
		if( s.p ) {
			for( size_t k = 0; k < s.n; k++ ) if( s.p[k] != (uint8_t)(s.tag + k) ) return Fail( "content", i );
		}
		int op = rand() % 4;
		size_t n = (rand() % 8 == 0) ? (size_t)(rand() % 2000000) : (size_t)(rand() % 600);
		if( op == 0 || !s.p ) {
			port_LowFree( s.p );
			size_t a = (size_t)1 << (rand() % 13);
			s.p = (uint8_t *)((rand() & 1) ? port_LowMemalign( a, n ) : port_LowMalloc( n ));
			if( !s.p ) { s.n = 0; continue; }
			if( (rand() & 1) == 0 && ((uintptr_t)s.p & 15) ) return Fail( "align16", i );
			s.n = n;
		} else if( op == 1 ) {
			uint8_t *q = (uint8_t *)port_LowRealloc( s.p, n );
			if( !q && n ) continue;
			size_t keep = s.n < n ? s.n : n;
			for( size_t k = 0; k < keep; k++ ) if( q[k] != (uint8_t)(s.tag + k) ) return Fail( "realloc content", i );
			s.p = q; s.n = n;
		} else {
			port_LowFree( s.p ); s.p = NULL; s.n = 0; continue;
		}
		if( s.p ) {
			if( (uint64_t)(uintptr_t)s.p + s.n > 0x100000000ull ) return Fail( "above 4GB", i );
			if( port_LowUsableSize( s.p ) < s.n ) return Fail( "usable size", i );
			s.tag = (uint8_t)rand();
			for( size_t k = 0; k < s.n; k++ ) s.p[k] = (uint8_t)(s.tag + k);
		}
		if( bCheck && i % 5000 == 0 ) { int r = port_LowArenaCheck(); if( r ) { printf( "check=%d\n", r ); return Fail( "check", i ); } }
	}
	for( auto &s : v ) port_LowFree( s.p );
	return 0;
}

static int TestMemalign() {
	for( size_t a = 1; a <= 65536; a <<= 1 ) {
		void *p = port_LowMemalign( a, 100 );
		if( !p || ((uintptr_t)p & (a - 1)) ) { printf( "memalign %zu -> %p\n", a, p ); return 1; }
		port_LowFree( p );
	}
	return port_LowArenaCheck();
}

int main() {
	if( port_LowArenaInit( 0x40000000u, 256u << 20 ) ) { printf( "init failed\n" ); return 1; }
	PortLowArenaStats_t st;
	port_LowArenaGetStats( &st );
	printf( "arena at %#zx size %zu MB\n", st.nBase, st.nSize >> 20 );
	if( TestMemalign() ) return 1;
	if( Worker( 1, 60000, true ) ) return 1;
	std::vector<std::thread> t;
	int rc[4] = {0};
	for( int i = 0; i < 4; i++ ) t.emplace_back( [i, &rc] { rc[i] = Worker( 100 + i, 30000, false ); } );
	for( auto &x : t ) x.join();
	for( int i = 0; i < 4; i++ ) if( rc[i] ) return 1;
	int c = port_LowArenaCheck();
	port_LowArenaGetStats( &st );
	printf( "check=%d live=%zu inuse=%zu peak=%zu MB free blocks=%zu largest=%zu MB\n", c, st.nLiveBlocks, st.nBytesInUse, st.nPeakInUse >> 20, st.nFreeBlocks, st.nLargestFree >> 20 );
	if( c || st.nLiveBlocks || st.nFreeBlocks != 1 ) { printf( "FAIL: arena not back to one free block\n" ); return 1; }
	printf( "PASS\n" );
	return 0;
}
