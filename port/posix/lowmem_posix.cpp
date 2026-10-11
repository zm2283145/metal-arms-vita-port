// lowmem_posix.cpp - keep every heap pointer and the game thread's stack below 4 GB on a 64-bit
// POSIX target (PS5 strategy A). Pair with low_arena.cpp.
//
//  * malloc family: link with
//        -Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc,--wrap=memalign,
//        --wrap=posix_memalign,--wrap=aligned_alloc,--wrap=malloc_usable_size
//    so every call from our own objects lands in the arena.  libc's internal allocations (strdup,
//    stdio buffers, ...) still come from the real malloc, so free/realloc/usable_size look at the
//    address and hand foreign blocks back to the real functions.
//  * C++ new/delete: replaced here (all the forms the compiler may emit).
//  * port_RunOnLowStack(): runs a function on a new thread whose stack is carved from the arena,
//    then joins it - the game loop goes there so locals whose address is kept in a u32 stay valid.
#include "portable/low_arena.h"
#include "lowmem_posix.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#if !defined(_WIN32) && !defined(__vita__)
#include <sys/mman.h>
#endif
#include <new>
#include <mutex>

#if defined(__vita__)
// 32-bit target: nothing to keep low. The game loop still gets its own thread with a large stack.
namespace {
struct LowStackCall { int (*pfn)( void * ); void *pArg; int nResult; };
void *LowStackEntry( void *p ) { LowStackCall *c = (LowStackCall *)p; c->nResult = c->pfn( c->pArg ); return NULL; }
}
extern "C" int port_RunOnLowStack( int (*pfn)( void * ), void *pArg, size_t nStackBytes, int *pnResult ) {
	pthread_attr_t attr;
	pthread_attr_init( &attr );
	pthread_attr_setstacksize( &attr, nStackBytes );
	LowStackCall call = { pfn, pArg, 0 };
	pthread_t th;
	int rc = pthread_create( &th, &attr, LowStackEntry, &call );
	pthread_attr_destroy( &attr );
	if( rc == 0 ) rc = pthread_join( th, NULL );
	if( rc == 0 && pnResult ) *pnResult = call.nResult;
	return rc;
}
#else

extern "C" {
void  *__real_malloc( size_t );
void   __real_free( void * );
void  *__real_calloc( size_t, size_t );
void  *__real_realloc( void *, size_t );
size_t __real_malloc_usable_size( void * );

void *__wrap_malloc( size_t n ) { return port_LowMalloc( n ? n : 1 ); }
void *__wrap_calloc( size_t c, size_t n ) { return port_LowCalloc( c ? c : 1, n ? n : 1 ); }
void *__wrap_memalign( size_t a, size_t n ) { return port_LowMemalign( a, n ? n : 1 ); }
void *__wrap_aligned_alloc( size_t a, size_t n ) { return port_LowMemalign( a, n ? n : 1 ); }

int __wrap_posix_memalign( void **pp, size_t a, size_t n ) {
	if( a < sizeof(void *) || (a & (a - 1)) ) return EINVAL;
	void *p = port_LowMemalign( a, n ? n : 1 );
	if( !p ) return ENOMEM;
	*pp = p;
	return 0;
}

void __wrap_free( void *p ) {
	if( !p ) return;
	if( port_LowOwns( p ) ) port_LowFree( p );
	else __real_free( p );
}

void *__wrap_realloc( void *p, size_t n ) {
	if( !p || port_LowOwns( p ) ) return port_LowRealloc( p, n );
	// A libc-internal block: move it into the arena so the caller ends up with a low pointer.
	size_t nOld = __real_malloc_usable_size( p );
	void *q = port_LowMalloc( n ? n : 1 );
	if( !q ) return NULL;
	memcpy( q, p, nOld < n ? nOld : n );
	__real_free( p );
	return q;
}

size_t __wrap_malloc_usable_size( void *p ) {
	if( !p ) return 0;
	return port_LowOwns( p ) ? port_LowUsableSize( p ) : __real_malloc_usable_size( p );
}
} // extern "C"

#if !defined(MA_PS5_APP)		// the PS5 app's runtime (app_cpp_runtime.cpp) has operators that call malloc / free
// Out of arena memory in operator new: bad_alloc, or (exceptions off, the PS5 app) a report and abort.
#if __cpp_exceptions
	#define _NEW_FAILED( n ) throw std::bad_alloc()
#else
	#define _NEW_FAILED( n ) ( fprintf( stderr, "operator new(%zu): low arena exhausted\n", (size_t)( n ) ), abort() )
#endif
static void *_New( size_t n ) {
	void *p = port_LowMalloc( n ? n : 1 );
	if( !p ) _NEW_FAILED( n );
	return p;
}
static void _Delete( void *p ) {
	if( !p ) return;
	if( port_LowOwns( p ) ) port_LowFree( p );
	else __real_free( p );
}

void *operator new( size_t n ) { return _New( n ); }
void *operator new[]( size_t n ) { return _New( n ); }
void *operator new( size_t n, const std::nothrow_t & ) noexcept { return port_LowMalloc( n ? n : 1 ); }
void *operator new[]( size_t n, const std::nothrow_t & ) noexcept { return port_LowMalloc( n ? n : 1 ); }
void operator delete( void *p ) noexcept { _Delete( p ); }
void operator delete[]( void *p ) noexcept { _Delete( p ); }
void operator delete( void *p, size_t ) noexcept { _Delete( p ); }
void operator delete[]( void *p, size_t ) noexcept { _Delete( p ); }
void operator delete( void *p, const std::nothrow_t & ) noexcept { _Delete( p ); }
void operator delete[]( void *p, const std::nothrow_t & ) noexcept { _Delete( p ); }
#if __cpp_aligned_new
void *operator new( size_t n, std::align_val_t a ) {
	void *p = port_LowMemalign( (size_t)a, n ? n : 1 );
	if( !p ) _NEW_FAILED( n );
	return p;
}
void *operator new[]( size_t n, std::align_val_t a ) { return operator new( n, a ); }
void operator delete( void *p, std::align_val_t ) noexcept { _Delete( p ); }
void operator delete[]( void *p, std::align_val_t ) noexcept { _Delete( p ); }
void operator delete( void *p, size_t, std::align_val_t ) noexcept { _Delete( p ); }
void operator delete[]( void *p, size_t, std::align_val_t ) noexcept { _Delete( p ); }
#endif
#endif // !MA_PS5_APP

namespace {
struct LowStackCall { int (*pfn)( void * ); void *pArg; int nResult; };
void *LowStackEntry( void *p ) {
	LowStackCall *c = (LowStackCall *)p;
	c->nResult = c->pfn( c->pArg );
	return NULL;
}
}

#if defined(MA_PS5_APP)
extern "C" void port_ConsoleLogHook( const char *psz ) __attribute__(( weak ));
static void _StackLog( const char *fmt, ... ) {
	if( !port_ConsoleLogHook ) return;
	char sz[256]; va_list a; va_start( a, fmt ); vsnprintf( sz, sizeof(sz), fmt, a ); va_end( a );
	port_ConsoleLogHook( sz );
}
#else
static void _StackLog( const char *, ... ) {}
#endif

extern "C" void *port_AllocLowStack( size_t nBytes ) {
#if defined(MA_PS5_APP)
	static std::mutex s_Lock;
	static uintptr_t s_nNext = 0x20000000;		// below the arena (0x40000000)
	std::lock_guard<std::mutex> g( s_Lock );
	for( int nTry = 0; nTry < 64; nTry++ ) {
		void *p = mmap( (void *)s_nNext, nBytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0 );
		if( p == MAP_FAILED ) return NULL;
		if( (uintptr_t)p + nBytes <= 0x100000000ull ) { s_nNext = (uintptr_t)p + nBytes + 16384; return p; }
		munmap( p, nBytes );
		s_nNext += 0x01000000;
		if( s_nNext >= 0x40000000 ) s_nNext = 0xC0000000u;	// past the arena
		if( s_nNext >= 0xF0000000u ) return NULL;
	}
	return NULL;
#else
	return port_LowMemalign( 16384, nBytes );
#endif
}

extern "C" void port_FreeLowStack( void *p, size_t nBytes ) {
	if( !p ) return;
#if defined(MA_PS5_APP)
	munmap( p, nBytes );
#else
	(void)nBytes;
	port_LowFree( p );
#endif
}

extern "C" int port_RunOnLowStack( int (*pfn)( void * ), void *pArg, size_t nStackBytes, int *pnResult ) {
	const size_t kPage = 16384;
	nStackBytes = (nStackBytes + kPage - 1) & ~(kPage - 1);
	void *pStack = port_AllocLowStack( nStackBytes );
	_StackLog( "[main] game thread stack at %p (%zu KB)\n", pStack, nStackBytes >> 10 );
	if( !pStack ) return ENOMEM;
	pthread_attr_t attr;
	pthread_attr_init( &attr );
	int rc = pthread_attr_setstack( &attr, pStack, nStackBytes );
	LowStackCall call = { pfn, pArg, 0 };
	pthread_t th;
	if( rc == 0 ) rc = pthread_create( &th, &attr, LowStackEntry, &call );
	_StackLog( "[main] pthread_create: %d\n", rc );
	pthread_attr_destroy( &attr );
	if( rc == 0 ) rc = pthread_join( th, NULL );
	port_FreeLowStack( pStack, nStackBytes );
	if( rc == 0 && pnResult ) *pnResult = call.nResult;
	return rc;
}

#endif // !__vita__
