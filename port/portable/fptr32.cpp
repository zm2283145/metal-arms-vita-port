// fptr32.cpp - diagnostics for FPtr32<T> (ma/Lib/Fang2/fptr32.h). Console-port branch.
#include "fang.h"
#include "fptr32.h"

#if defined(_WIN64) || defined(__x86_64__) || defined(__aarch64__) || defined(__LP64__)
// A pointer above 4 GB was stored in a 4-byte file-structure slot. Strategy A keeps all game
// memory below 4 GB, so this is a bug in where that memory came from. Report it loudly once
// per distinct caller and continue (the stored value is truncated and will crash if used).
void fptr32_ReportHighPointer( const void *p ) {
	static int nReports = 0;
	if( nReports < 16 ) {
		++nReports;
		DEVPRINTF( "*** FPtr32: pointer %p does not fit in 32 bits (memory outside the low arena)\n", p );
		FASSERT_NOW_MSG( "FPtr32: high pointer stored in a 32-bit file-structure slot" );
	}
}
#endif
