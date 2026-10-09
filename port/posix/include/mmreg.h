// mmreg.h for POSIX builds: the wave-format structures the engine's data files use.
#pragma once
#include "windows.h"
#pragma pack(push, 1)
typedef struct tWAVEFORMATEX {
	WORD  wFormatTag;
	WORD  nChannels;
	DWORD nSamplesPerSec;
	DWORD nAvgBytesPerSec;
	WORD  nBlockAlign;
	WORD  wBitsPerSample;
	WORD  cbSize;
} WAVEFORMATEX, *PWAVEFORMATEX, *LPWAVEFORMATEX;
typedef const WAVEFORMATEX *LPCWAVEFORMATEX;
#pragma pack(pop)
#ifndef WAVE_FORMAT_PCM
#define WAVE_FORMAT_PCM 1
#endif
