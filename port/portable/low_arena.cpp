// low_arena.cpp - see low_arena.h.
//
// Block layout (all sizes multiples of 16, every payload 16-byte aligned):
//
//   [ nPrevSize | nSizeFlags ][ payload ............................ ]
//     size_t      size_t        free blocks keep pNextFree/pPrevFree here
//
// nSizeFlags = total block size (header included) | USED bit.  nPrevSize is the total size of the
// physically preceding block (0 for the first block), so both neighbours are reachable in O(1) and
// a freed block is merged with free neighbours immediately.  Free blocks live in 64 segregated
// bins indexed by floor(log2(size)); a request takes the first fitting block of its own bin, or any
// block of a higher bin.  A zero-size USED sentinel header terminates the arena.
#include "low_arena.h"

#if defined(__vita__)
// 32-bit target: every pointer already fits in 32 bits, so the "arena" is the C heap.
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
int    port_LowArenaInit( size_t, size_t ) { return 0; }
void  *port_LowMalloc( size_t n ) { return memalign( 16, n ? n : 1 ); }
void  *port_LowMemalign( size_t a, size_t n ) { return memalign( a < 16 ? 16 : a, n ? n : 1 ); }
void  *port_LowCalloc( size_t c, size_t n ) { void *p = port_LowMalloc( c * n ); if( p ) memset( p, 0, c * n ); return p; }
void  *port_LowRealloc( void *p, size_t n ) { return realloc( p, n ? n : 1 ); }
void   port_LowFree( void *p ) { free( p ); }
size_t port_LowUsableSize( const void *p ) { return p ? malloc_usable_size( (void *)p ) : 0; }
int    port_LowOwns( const void *p ) { return p != NULL; }
void   port_LowArenaGetStats( PortLowArenaStats_t *s ) { memset( s, 0, sizeof(*s) ); }
int    port_LowArenaCheck( void ) { return 0; }
}
#else

#include <string.h>
#include <stdint.h>
#include <mutex>
#if defined(MA_PS5_APP)
extern "C" {
int64_t sceKernelGetDirectMemorySize( void );
int32_t sceKernelAllocateDirectMemory( int64_t start, int64_t end, size_t len, size_t align, int type, int64_t *phys );
int32_t sceKernelMapDirectMemory( void **addr, size_t len, int prot, int flags, int64_t phys, size_t align );
int32_t sceKernelReleaseDirectMemory( int64_t start, size_t len );
void port_ConsoleLogHook( const char *psz ) __attribute__(( weak ));
}
#include <stdio.h>
#endif

#if defined(_WIN32)
	#define WIN32_LEAN_AND_MEAN
	#include <windows.h>
#else
	#include <sys/mman.h>
	#ifndef MAP_ANONYMOUS
		#define MAP_ANONYMOUS MAP_ANON
	#endif
#endif

namespace {

const size_t kAlign   = 16;
const size_t kHdr     = 2 * sizeof(size_t) <= 16 ? 16 : 2 * sizeof(size_t);
const size_t kMinBlk  = kHdr + 16;       // header + room for the two free-list links
const size_t kUsed    = 1;
const int    kNumBins = 64;

struct Block {
	size_t nPrevSize;
	size_t nSizeFlags;
	// payload follows; when free:
	Block *pNextFree;
	Block *pPrevFree;
};

inline size_t BlkSize( const Block *b ) { return b->nSizeFlags & ~(kAlign - 1); }
inline bool   BlkUsed( const Block *b ) { return (b->nSizeFlags & kUsed) != 0; }
inline Block *Next( Block *b ) { return (Block *)((uint8_t *)b + BlkSize( b )); }
inline Block *Prev( Block *b ) { return (Block *)((uint8_t *)b - b->nPrevSize); }
inline void  *Payload( Block *b ) { return (uint8_t *)b + kHdr; }
inline Block *FromPayload( const void *p ) { return (Block *)((uint8_t *)p - kHdr); }
inline size_t RoundUp( size_t n, size_t a ) { return (n + a - 1) & ~(a - 1); }

int BinIndex( size_t n ) {
	int i = 0;
	while( n > 1 && i < kNumBins - 1 ) { n >>= 1; i++; }
	return i;
}

std::mutex  g_Lock;
bool        g_bInit;
uint8_t    *g_pBase;
size_t      g_nSize;
Block      *g_apBins[kNumBins];
size_t      g_nInUse, g_nPeak, g_nLive;

void BinInsert( Block *b ) {
	int i = BinIndex( BlkSize( b ) );
	b->pPrevFree = NULL;
	b->pNextFree = g_apBins[i];
	if( g_apBins[i] ) g_apBins[i]->pPrevFree = b;
	g_apBins[i] = b;
}

void BinRemove( Block *b ) {
	if( b->pPrevFree ) b->pPrevFree->pNextFree = b->pNextFree;
	else g_apBins[BinIndex( BlkSize( b ) )] = b->pNextFree;
	if( b->pNextFree ) b->pNextFree->pPrevFree = b->pPrevFree;
}

// Sets b's size (keeping its USED bit) and fixes the successor's back link.
void SetSize( Block *b, size_t n ) {
	b->nSizeFlags = n | (b->nSizeFlags & kUsed);
	Next( b )->nPrevSize = n;
}

// b is free and not in a bin: merge with free neighbours, insert result.  Returns the merged block.
Block *Coalesce( Block *b ) {
	Block *n = Next( b );
	if( !BlkUsed( n ) ) { BinRemove( n ); SetSize( b, BlkSize( b ) + BlkSize( n ) ); }
	if( b->nPrevSize ) {
		Block *p = Prev( b );
		if( !BlkUsed( p ) ) { BinRemove( p ); SetSize( p, BlkSize( p ) + BlkSize( b ) ); b = p; }
	}
	BinInsert( b );
	return b;
}

// b is USED with size >= nNeed: give the tail back if it is big enough to be a block.
void SplitTail( Block *b, size_t nNeed ) {
	size_t nSize = BlkSize( b );
	if( nSize - nNeed < kMinBlk ) return;
	SetSize( b, nNeed );
	Block *t = Next( b );
	t->nPrevSize = nNeed;
	t->nSizeFlags = 0;
	SetSize( t, nSize - nNeed );
	Coalesce( t );
}

bool Reserve( size_t nHint, size_t nBytes ) {
	uint8_t *p = NULL;
#if defined(_WIN32)
	p = (uint8_t *)VirtualAlloc( (void *)nHint, nBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE );
	if( !p && nHint ) p = (uint8_t *)VirtualAlloc( NULL, nBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE );
	if( !p ) return false;
	if( (uint64_t)(uintptr_t)p + nBytes > 0x100000000ull ) { VirtualFree( p, 0, MEM_RELEASE ); return false; }
#else
	#if defined(MA_PS5_APP)
	// A folder title gets only a few hundred MB of flexible (mmap) memory, so the arena is direct
	// memory (CPU-cached, the type the OpenGL runtime uses for its CPU heaps) mapped at the hint.
	{
		int64_t nPhys = 0;
		void *pMap = (void *)nHint;
		const size_t kAlign2M = 2u << 20;
		const int32_t eAlloc = sceKernelAllocateDirectMemory( 0, sceKernelGetDirectMemorySize(), nBytes, kAlign2M, 12, &nPhys );
		if( port_ConsoleLogHook ) {
			char sz[160];
			snprintf( sz, sizeof(sz), "[arena] direct memory %zu MB (of %lld MB): 0x%x\n", nBytes >> 20, (long long)( sceKernelGetDirectMemorySize() >> 20 ), (unsigned)eAlloc );
			port_ConsoleLogHook( sz );
		}
		if( eAlloc == 0 )
		{
			// 0x10 fixed address, 0x80 do not replace an existing mapping.
			int e = sceKernelMapDirectMemory( &pMap, nBytes, PROT_READ | PROT_WRITE, nHint ? 0x90 : 0, nPhys, kAlign2M );
			if( e != 0 && nHint ) { pMap = (void *)nHint; e = sceKernelMapDirectMemory( &pMap, nBytes, PROT_READ | PROT_WRITE, 0, nPhys, kAlign2M ); }
			if( port_ConsoleLogHook ) {
				char sz[160];
				snprintf( sz, sizeof(sz), "[arena] map: 0x%x at %p\n", (unsigned)e, pMap );
				port_ConsoleLogHook( sz );
			}
			if( e == 0 && pMap && (uint64_t)(uintptr_t)pMap + nBytes <= 0x100000000ull )
			{
				g_pBase = (uint8_t *)pMap;
				g_nSize = nBytes;
				return true;
			}
			if( e == 0 && pMap ) munmap( pMap, nBytes );
			sceKernelReleaseDirectMemory( nPhys, nBytes );
		}
	}
	#endif
	int nFlags = MAP_ANONYMOUS | MAP_PRIVATE;
	if( nHint ) {
	#if defined(MAP_FIXED_NOREPLACE)
		nFlags |= MAP_FIXED_NOREPLACE;
	#elif defined(MAP_EXCL)
		nFlags |= MAP_FIXED | MAP_EXCL;            // FreeBSD / PS5: fail instead of clobbering
	#endif
	} else {
	#if defined(MAP_32BIT)
		nFlags |= MAP_32BIT;                        // Linux; ignored on PS5, hence the hint there
	#endif
	}
	void *m = mmap( (void *)nHint, nBytes, PROT_READ | PROT_WRITE, nFlags, -1, 0 );
	if( m == MAP_FAILED ) return false;
	p = (uint8_t *)m;
	if( (uint64_t)(uintptr_t)p + nBytes > 0x100000000ull ) { munmap( m, nBytes ); return false; }
#endif
	g_pBase = p;
	g_nSize = nBytes;
	return true;
}

int InitLocked( size_t nHint, size_t nBytes ) {
	if( g_bInit ) return 0;
	nBytes &= ~(kAlign - 1);
	if( nBytes < 4 * kMinBlk || !Reserve( nHint, nBytes ) ) return -1;
	// One big free block followed by the zero-size USED sentinel.
	Block *b = (Block *)g_pBase;
	Block *s = (Block *)(g_pBase + nBytes - kHdr);
	b->nPrevSize = 0;
	b->nSizeFlags = nBytes - kHdr;
	s->nPrevSize = nBytes - kHdr;
	s->nSizeFlags = kUsed;
	BinInsert( b );
	g_bInit = true;
	return 0;
}

bool EnsureInit() {
	if( g_bInit ) return true;
	if( InitLocked( PORT_LOW_ARENA_DEFAULT_BASE, PORT_LOW_ARENA_DEFAULT_SIZE ) == 0 ) return true;
#if defined(MA_PS5_APP)
	// What a title may map varies with the system's budget: step down until something fits.
	static const size_t s_anMB[] = { 1536, 1024, 768, 512 };
	for( size_t nMB : s_anMB ) {
		if( InitLocked( PORT_LOW_ARENA_DEFAULT_BASE, nMB << 20 ) == 0 ) break;
	}
	if( port_ConsoleLogHook ) {
		char sz[160];
		snprintf( sz, sizeof(sz), "[arena] %s: %zu MB at %p\n", g_bInit ? "ready" : "FAILED", g_nSize >> 20, (void *)g_pBase );
		port_ConsoleLogHook( sz );
	}
#endif
	return g_bInit;
}

// Finds and unlinks a free block with size >= nNeed.
Block *TakeFit( size_t nNeed ) {
	for( int i = BinIndex( nNeed ); i < kNumBins; i++ ) {
		for( Block *b = g_apBins[i]; b; b = b->pNextFree ) {
			if( BlkSize( b ) >= nNeed ) { BinRemove( b ); b->nSizeFlags |= kUsed; return b; }
		}
	}
	return NULL;
}

void Account( Block *b, bool bAlloc ) {
	if( bAlloc ) { g_nInUse += BlkSize( b ); g_nLive++; if( g_nInUse > g_nPeak ) g_nPeak = g_nInUse; }
	else         { g_nInUse -= BlkSize( b ); g_nLive--; }
}

void *MallocLocked( size_t nBytes ) {
	if( !EnsureInit() ) return NULL;
	if( nBytes > g_nSize ) return NULL;
	size_t nNeed = RoundUp( nBytes + kHdr, kAlign );
	if( nNeed < kMinBlk ) nNeed = kMinBlk;
	Block *b = TakeFit( nNeed );
	if( !b ) return NULL;
	SplitTail( b, nNeed );
	Account( b, true );
	return Payload( b );
}

void *MemalignLocked( size_t nAlign, size_t nBytes ) {
	if( nAlign <= kAlign ) return MallocLocked( nBytes );
	if( !EnsureInit() || nBytes > g_nSize ) return NULL;
	size_t nNeed = RoundUp( nBytes + kHdr, kAlign );
	if( nNeed < kMinBlk ) nNeed = kMinBlk;
	Block *b = TakeFit( nNeed + nAlign + kMinBlk );
	if( !b ) return NULL;
	uintptr_t nPay = (uintptr_t)Payload( b );
	uintptr_t nAligned = (nPay + nAlign - 1) & ~(uintptr_t)(nAlign - 1);
	while( nAligned != nPay && nAligned - nPay < kMinBlk ) nAligned += nAlign;   // front gap must be a block
	if( nAligned != nPay ) {
		size_t nFront = nAligned - nPay;
		size_t nTotal = BlkSize( b );
		Block *a = (Block *)((uint8_t *)b + nFront);
		// front piece becomes free
		b->nSizeFlags = kUsed;          // temporarily keep used so SetSize keeps flag consistent
		SetSize( b, nFront );
		a->nPrevSize = nFront;
		a->nSizeFlags = kUsed;
		SetSize( a, nTotal - nFront );
		b->nSizeFlags &= ~kUsed;
		Coalesce( b );
		b = a;
	}
	SplitTail( b, nNeed );
	Account( b, true );
	return Payload( b );
}

void FreeLocked( void *p ) {
	if( !p ) return;
	Block *b = FromPayload( p );
	Account( b, false );
	b->nSizeFlags &= ~kUsed;
	Coalesce( b );
}

} // namespace

extern "C" {

int port_LowArenaInit( size_t nBaseHint, size_t nBytes ) {
	std::lock_guard<std::mutex> g( g_Lock );
	return InitLocked( nBaseHint, nBytes );
}

void *port_LowMalloc( size_t nBytes ) {
	std::lock_guard<std::mutex> g( g_Lock );
	return MallocLocked( nBytes );
}

void *port_LowMemalign( size_t nAlignment, size_t nBytes ) {
	if( nAlignment & (nAlignment - 1) ) return NULL;
	std::lock_guard<std::mutex> g( g_Lock );
	return MemalignLocked( nAlignment, nBytes );
}

void *port_LowCalloc( size_t nCount, size_t nBytes ) {
	if( nBytes && nCount > (size_t)-1 / nBytes ) return NULL;
	void *p = port_LowMalloc( nCount * nBytes );
	if( p ) memset( p, 0, nCount * nBytes );
	return p;
}

int port_LowOwns( const void *p ) {
	return g_bInit && (const uint8_t *)p >= g_pBase && (const uint8_t *)p < g_pBase + g_nSize;
}

size_t port_LowUsableSize( const void *p ) {
	return p ? BlkSize( FromPayload( p ) ) - kHdr : 0;
}

void *port_LowRealloc( void *p, size_t nBytes ) {
	if( !p ) return port_LowMalloc( nBytes );
	if( !nBytes ) { port_LowFree( p ); return NULL; }
	{
		std::lock_guard<std::mutex> g( g_Lock );
		Block *b = FromPayload( p );
		size_t nNeed = RoundUp( nBytes + kHdr, kAlign );
		if( nNeed < kMinBlk ) nNeed = kMinBlk;
		size_t nOld = BlkSize( b );
		if( nNeed <= nOld ) {
			g_nInUse -= nOld; SplitTail( b, nNeed ); g_nInUse += BlkSize( b );
			return p;
		}
		Block *n = Next( b );   // grow in place into a free successor
		if( !BlkUsed( n ) && nOld + BlkSize( n ) >= nNeed ) {
			BinRemove( n );
			SetSize( b, nOld + BlkSize( n ) );
			g_nInUse -= nOld; SplitTail( b, nNeed ); g_nInUse += BlkSize( b );
			if( g_nInUse > g_nPeak ) g_nPeak = g_nInUse;
			return p;
		}
	}
	void *q = port_LowMalloc( nBytes );
	if( !q ) return NULL;
	memcpy( q, p, port_LowUsableSize( p ) );
	port_LowFree( p );
	return q;
}

void port_LowFree( void *p ) {
	std::lock_guard<std::mutex> g( g_Lock );
	FreeLocked( p );
}

void port_LowArenaGetStats( PortLowArenaStats_t *s ) {
	std::lock_guard<std::mutex> g( g_Lock );
	memset( s, 0, sizeof(*s) );
	if( !g_bInit ) return;
	s->nBase = (size_t)(uintptr_t)g_pBase;
	s->nSize = g_nSize;
	s->nBytesInUse = g_nInUse;
	s->nPeakInUse = g_nPeak;
	s->nLiveBlocks = g_nLive;
	for( int i = 0; i < kNumBins; i++ )
		for( Block *b = g_apBins[i]; b; b = b->pNextFree ) {
			s->nFreeBlocks++;
			if( BlkSize( b ) > s->nLargestFree ) s->nLargestFree = BlkSize( b );
		}
}

int port_LowArenaCheck( void ) {
	std::lock_guard<std::mutex> g( g_Lock );
	if( !g_bInit ) return 0;
	size_t nPrev = 0, nFreeWalk = 0, nUsed = 0, nLive = 0;
	bool bPrevFree = false;
	Block *b = (Block *)g_pBase;
	for( ;; ) {
		if( b->nPrevSize != nPrev ) return 1;
		size_t n = BlkSize( b );
		if( n == 0 ) break;                                   // sentinel
		if( n < kMinBlk || (uint8_t *)b + n > g_pBase + g_nSize - kHdr ) return 2;
		if( BlkUsed( b ) ) { nUsed += n; nLive++; bPrevFree = false; }
		else { if( bPrevFree ) return 3; nFreeWalk++; bPrevFree = true; }  // two adjacent free = missed merge
		nPrev = n;
		b = Next( b );
	}
	if( (uint8_t *)b != g_pBase + g_nSize - kHdr || !BlkUsed( b ) ) return 4;
	size_t nFreeBins = 0;
	for( int i = 0; i < kNumBins; i++ )
		for( Block *f = g_apBins[i]; f; f = f->pNextFree ) {
			if( BlkUsed( f ) || BinIndex( BlkSize( f ) ) != i ) return 5;
			if( f->pNextFree && f->pNextFree->pPrevFree != f ) return 6;
			nFreeBins++;
		}
	if( nFreeBins != nFreeWalk ) return 7;
	if( nUsed != g_nInUse || nLive != g_nLive ) return 8;
	return 0;
}

} // extern "C"

#endif // !__vita__
