// platform_clock.h - Monotonic high-resolution clock for portable (non-x86-asm) builds.
//
// Console-port branch. Replaces the RDTSC reads in Fang's dx/fdx8cpu.cpp and
// dx/fdx8timer.cpp when FANG_X86_ASM is 0. Frequency must fit in 32 bits because
// Fang stores timer frequencies as u32.
//
//   Windows   : QueryPerformanceCounter (typically 10 MHz)
//   PS Vita   : sceKernelGetProcessTimeWide (1 MHz)          [__vita__]
//   Others    : clock_gettime(CLOCK_MONOTONIC), reported at 1 MHz (PS5 payload SDK, Linux)
#ifndef _PLATFORM_CLOCK_H_
#define _PLATFORM_CLOCK_H_

#if defined(_WIN32)
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#include <windows.h>

	static inline unsigned long long fplat_ClockTicks( void ) {
		LARGE_INTEGER t; QueryPerformanceCounter( &t ); return (unsigned long long)t.QuadPart;
	}
	static inline unsigned int fplat_ClockFrequency( void ) {
		LARGE_INTEGER f; QueryPerformanceFrequency( &f ); return (unsigned int)f.QuadPart;
	}
#elif defined(__vita__)
	#include <psp2/kernel/processmgr.h>

	static inline unsigned long long fplat_ClockTicks( void ) { return (unsigned long long)sceKernelGetProcessTimeWide(); }
	static inline unsigned int fplat_ClockFrequency( void ) { return 1000000u; }
#else
	#include <time.h>

	static inline unsigned long long fplat_ClockTicks( void ) {
		struct timespec ts; clock_gettime( CLOCK_MONOTONIC, &ts );
		return (unsigned long long)ts.tv_sec * 1000000ull + (unsigned long long)( ts.tv_nsec / 1000 );
	}
	static inline unsigned int fplat_ClockFrequency( void ) { return 1000000u; }
#endif

#endif
