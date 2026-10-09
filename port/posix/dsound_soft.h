// dsound_soft.h - output side of the software DirectSound (dsound_soft.cpp).
#pragma once
#include <stdint.h>

// Receives each mixed block: 48 kHz interleaved stereo, nFrames frames. Return true if the call
// blocked until the device needed the data (the mixer then runs at the device's pace), false to have
// the mixer keep wall-clock time itself.
typedef bool (*PortAudioSinkFn)( void *pUser, const int16_t *pFrames, int nFrames );
void port_PosixAudioSetSink( PortAudioSinkFn pfn, void *pUser );
