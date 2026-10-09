// bink_null.cpp - Do-nothing Bink 1 runtime for builds without RAD's library.
//
// Console-port branch. The retail movies are Bink 1 and the only Bink library in the tree is
// the 32-bit Windows import library, so 64-bit and console builds link this instead. BinkOpen
// always fails, which dx/fdx8movie2.cpp already handles: it logs the error and the game skips
// the movie. Real playback on Vita/PS5 is planned via FFmpeg's Bink decoder
// (docs/console-port-plan.md, Phase 1.2). Build with __RADINEXE__ so bink.h does not declare
// these functions dllimport.
#include "bink.h"
#include "radmem.h"

static char _szError[] = "Bink is not available in this build (movies are skipped)";

RADEXPFUNC void RADEXPLINK BinkLoadUnloadConverter( U32 surfaces, S32 inout ) { (void)surfaces; (void)inout; }
RADEXPFUNC void RADEXPLINK BinkSetError( const char PTR4 *err ) { (void)err; }
RADEXPFUNC char PTR4 * RADEXPLINK BinkGetError( void ) { return _szError; }
RADEXPFUNC HBINK RADEXPLINK BinkOpen( const char PTR4 *name, U32 flags ) { (void)name; (void)flags; return 0; }
RADEXPFUNC S32  RADEXPLINK BinkDoFrame( HBINK bnk ) { (void)bnk; return 0; }
RADEXPFUNC void RADEXPLINK BinkNextFrame( HBINK bnk ) { (void)bnk; }
RADEXPFUNC S32  RADEXPLINK BinkWait( HBINK bnk ) { (void)bnk; return 0; }
RADEXPFUNC void RADEXPLINK BinkClose( HBINK bnk ) { (void)bnk; }
RADEXPFUNC S32  RADEXPLINK BinkPause( HBINK bnk, S32 pause ) { (void)bnk; return pause; }
RADEXPFUNC S32  RADEXPLINK BinkCopyToBuffer( HBINK bnk, void *dest, S32 destpitch, U32 destheight, U32 destx, U32 desty, U32 flags ) {
	(void)bnk; (void)dest; (void)destpitch; (void)destheight; (void)destx; (void)desty; (void)flags; return 0;
}
RADEXPFUNC S32  RADEXPLINK BinkCopyToBufferRect( HBINK bnk, void *dest, S32 destpitch, U32 destheight, U32 destx, U32 desty, U32 srcx, U32 srcy, U32 srcw, U32 srch, U32 flags ) {
	(void)bnk; (void)dest; (void)destpitch; (void)destheight; (void)destx; (void)desty; (void)srcx; (void)srcy; (void)srcw; (void)srch; (void)flags; return 0;
}
RADEXPFUNC void RADEXPLINK BinkSetVolume( HBINK bnk, U32 trackid, S32 volume ) { (void)bnk; (void)trackid; (void)volume; }
RADEXPFUNC void RADEXPLINK BinkSetSoundTrack( U32 total_tracks, U32 PTR4 *tracks ) { (void)total_tracks; (void)tracks; }
RADEXPFUNC void RADEXPLINK BinkSetIOSize( U32 iosize ) { (void)iosize; }
RADEXPFUNC S32  RADEXPLINK BinkSetSoundSystem( BINKSNDSYSOPEN open, U32 param ) { (void)open; (void)param; return 0; }
RADEXPFUNC void RADEXPLINK RADSetMemory( RADMEMALLOC a, RADMEMFREE f ) { (void)a; (void)f; }
RADEXPFUNC S32  RADEXPLINK BinkDX8SurfaceType( void *lpD3Ds ) { (void)lpD3Ds; return 0; }
#ifdef __RADWIN__
RADEXPFUNC BINKSNDOPEN RADEXPLINK BinkOpenDirectSound( U32 param ) { (void)param; return 0; }
#endif
