// dm_probe: how much main direct memory can this payload get, before and after a 768 MB anonymous
// mapping like the game's low arena? Frees everything it takes.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/mman.h>
int sceKernelAllocateMainDirectMemory( size_t len, size_t align, int type, off_t *phys );
int sceKernelReleaseDirectMemory( off_t start, size_t len );
size_t sceKernelGetDirectMemorySize( void );
int sceKernelAvailableDirectMemorySize( off_t start, off_t end, size_t align, off_t *pStart, size_t *pSize );
int sceKernelAvailableFlexibleMemorySize( size_t *p );
static void report( const char *what )
{
	off_t s = 0; size_t n = 0, fl = 0;
	int e1 = sceKernelAvailableDirectMemorySize( 0, (off_t)sceKernelGetDirectMemorySize(), 0, &s, &n );
	int e2 = sceKernelAvailableFlexibleMemorySize( &fl );
	printf( "%s: direct total %zu MB, largest free %zu MB (0x%x), flexible free %zu MB (0x%x)\n", what,
	        sceKernelGetDirectMemorySize() >> 20, n >> 20, e1, fl >> 20, e2 );
	size_t sizes[] = { 64u << 20, 32u << 20, 16u << 20 };
	for( int i = 0; i < 3; i++ )
	{
		off_t p = 0; errno = 0;
		int e = sceKernelAllocateMainDirectMemory( sizes[i], 0x20000, 3, &p );
		printf( "  AllocateMainDirectMemory(%zu MB) -> 0x%x errno %d %s\n", sizes[i] >> 20, e, errno, e ? strerror( errno ) : "ok" );
		if( !e ) { sceKernelReleaseDirectMemory( p, sizes[i] ); break; }
	}
}
int main( void )
{
	setvbuf( stdout, NULL, _IONBF, 0 );
	report( "start" );
	size_t n = 768u << 20;
	void *m = mmap( (void *)0x40000000, n, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED | 0x4000, -1, 0 );
	printf( "mmap 768 MB -> %p\n", m );
	if( m != MAP_FAILED )
	{
		report( "after mmap" );
		for( size_t o = 0; o < n; o += 1 << 20 ) ((volatile char *)m)[o] = 1;
		report( "after touching it" );
		munmap( m, n );
	}
	printf( "dm_probe: done\n" );
	return 0;
}
