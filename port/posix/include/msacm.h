// msacm.h for POSIX builds. fdx8audio.cpp can decode Xbox ADPCM through the xbadpcm.acm codec;
// the GameCube data never uses it (port/gcaudio.cpp converts MusyX samples to PCM), so every call
// here fails and the engine logs that the codec is unavailable, as on a PC without the codec.
#pragma once
#include "mmreg.h"
typedef HANDLE HACMDRIVERID, HACMDRIVER, HACMSTREAM;
typedef LRESULT (*ACMDRIVERPROC)( DWORD_PTR, HACMDRIVERID, UINT, LPARAM, LPARAM );
typedef UINT MMRESULT;
typedef struct tACMSTREAMHEADER {
	DWORD cbStruct, fdwStatus; DWORD_PTR dwUser; LPBYTE pbSrc; DWORD cbSrcLength, cbSrcLengthUsed;
	DWORD_PTR dwSrcUser; LPBYTE pbDst; DWORD cbDstLength, cbDstLengthUsed; DWORD_PTR dwDstUser; DWORD dwReservedDriver[15];
} ACMSTREAMHEADER;
#define ACM_DRIVERADDF_FUNCTION				0x00000003
#define ACM_DRIVERADDF_LOCAL				0x00000000
#define ACM_FORMATSUGGESTF_WFORMATTAG		0x00010000
#define ACM_FORMATSUGGESTF_NCHANNELS		0x00020000
#define ACM_FORMATSUGGESTF_NSAMPLESPERSEC	0x00040000
#define ACM_FORMATSUGGESTF_WBITSPERSAMPLE	0x00080000
#define ACM_STREAMOPENF_NONREALTIME			0x00000004
#define ACM_STREAMSIZEF_SOURCE				0x00000000
#define ACM_STREAMCONVERTF_START			0x00000010
#define _PORT_ACM_FAIL						1
static inline MMRESULT acmDriverAdd( HACMDRIVERID *, HINSTANCE, LPARAM, DWORD, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmDriverRemove( HACMDRIVERID, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmDriverOpen( HACMDRIVER *, HACMDRIVERID, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmDriverClose( HACMDRIVER, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmFormatSuggest( HACMDRIVER, LPWAVEFORMATEX, LPWAVEFORMATEX, DWORD, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmStreamOpen( HACMSTREAM *, HACMDRIVER, LPWAVEFORMATEX, LPWAVEFORMATEX, void *, DWORD_PTR, DWORD_PTR, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmStreamSize( HACMSTREAM, DWORD, unsigned long *, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmStreamPrepareHeader( HACMSTREAM, ACMSTREAMHEADER *, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmStreamUnprepareHeader( HACMSTREAM, ACMSTREAMHEADER *, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmStreamConvert( HACMSTREAM, ACMSTREAMHEADER *, DWORD ) { return _PORT_ACM_FAIL; }
static inline MMRESULT acmStreamClose( HACMSTREAM, DWORD ) { return _PORT_ACM_FAIL; }
