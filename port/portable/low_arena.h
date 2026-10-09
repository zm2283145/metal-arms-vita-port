// low_arena.h - a heap whose every address is below 4 GB.
//
// The Fang2 engine and the Metal Arms game code store pointers in u32 fields all over the place
// (GameCube data layout, (u32) casts, FPtr32 slots).  On 64-bit consoles (PS5 strategy A) the CRT
// heap hands out addresses far above 4 GB, so the engine's own allocations (fang_Malloc, which
// backs the fres/fmem stacks and the heaps) are redirected here instead.
//
// The arena is one contiguous reservation placed below 4 GB (fixed address hint on POSIX,
// any address on a /LARGEADDRESSAWARE:NO Windows build), managed by a boundary-tag first-fit
// allocator with an address-ordered free list and immediate coalescing.  Thread safe.
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Reserve the arena.  nBaseHint 0 = let the platform choose (must still end below 4 GB).
// Returns 0 on success.  Called automatically (with the defaults below) by the first alloc.
int    port_LowArenaInit( size_t nBaseHint, size_t nBytes );

void  *port_LowMalloc( size_t nBytes );
void  *port_LowMemalign( size_t nAlignment, size_t nBytes );   // nAlignment: power of 2
void  *port_LowCalloc( size_t nCount, size_t nBytes );
void  *port_LowRealloc( void *p, size_t nBytes );
void   port_LowFree( void *p );
size_t port_LowUsableSize( const void *p );
int    port_LowOwns( const void *p );      // nonzero if p lies inside the arena reservation

typedef struct {
	size_t nBase, nSize;          // reservation
	size_t nBytesInUse;           // payload + headers of live blocks
	size_t nPeakInUse;
	size_t nLiveBlocks;
	size_t nFreeBlocks;
	size_t nLargestFree;
} PortLowArenaStats_t;
void   port_LowArenaGetStats( PortLowArenaStats_t *pStats );
int    port_LowArenaCheck( void );   // walks every block; returns 0 if consistent

// Defaults (override at compile time).
#ifndef PORT_LOW_ARENA_DEFAULT_BASE
	#if defined(__PROSPERO__) || defined(MA_PS5)
		#define PORT_LOW_ARENA_DEFAULT_BASE 0x40000000u
	#else
		#define PORT_LOW_ARENA_DEFAULT_BASE 0
	#endif
#endif
#ifndef PORT_LOW_ARENA_DEFAULT_SIZE
	#if defined(MA_PS5_APP)
		// The PS5 app: the OpenGL runtime's allocations (shader compiler, command buffers) share
		// the arena with the game's, since the malloc wrapping covers the whole link.
		#define PORT_LOW_ARENA_DEFAULT_SIZE (2048u * 1024u * 1024u)
	#else
		#define PORT_LOW_ARENA_DEFAULT_SIZE (768u * 1024u * 1024u)
	#endif
#endif

#ifdef __cplusplus
}
#endif
