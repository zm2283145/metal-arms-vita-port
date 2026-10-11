// Xbox retail sound data for the DirectSound audio path.
//
// When the Xbox disc's data sits in an "xbox" folder next to the GameCube files (the master file
// mettlearms_xb.mst and the loose .wvs streams), the game's wave banks and streams come from it:
// the Xbox banks are the Direct3D/DirectSound engine's own format (Xbox ADPCM, 22 kHz) and its
// music is 44 kHz stereo, both better than the GameCube's MusyX data. Everything else still loads
// from the GameCube data; without the folder nothing changes.
#pragma once

#include "fang.h"
#include "fdata.h"

// Opens <game root>xbox/mettlearms_xb.mst if it is there (once; later calls return the result).
BOOL xbaudio_Init( void );
void xbaudio_Uninit( void );
BOOL xbaudio_IsAvailable( void );

// Path of an Xbox stream (<game root>xbox/<name>.wvs) if that file exists, else FALSE.
BOOL xbaudio_GetStreamPath( cchar *pszName, char *pszPath, u32 nPathBytes );

// Loads the Xbox wave bank <pszResName>.wvb and converts it to the layout the Windows audio code
// keeps for a loaded bank (bank, waves, one PCM FDX8Data_WaveFormatEx_t per wave, then 16-bit PCM),
// allocated with fres_AlignedAllocAndZero. NULL if there is no such Xbox bank or it is not valid.
FDataWvbFile_Bank_t *xbaudio_LoadBank( cchar *pszResName );

// An Xbox stream (.wvs): FDX8Data_WvsFile_Header_t, then Xbox ADPCM (IMA, 36-byte blocks per channel).
typedef struct {
	u32 nChannels;
	u32 nRate;
	u32 nSamplesPerChannel;
	u32 nDataBytes;
	u32 nBlockAlign;
	f32 fSeconds;
} XBAudioStreamInfo_t;

#define XBAUDIO_WVS_HEADER_BYTES	32

BOOL xbaudio_ReadStreamHeader( const void *pHeader, u32 nHeaderBytes, u32 nFileBytes, XBAudioStreamInfo_t *pInfo );
BOOL xbaudio_DecodeStream( const void *pFile, u32 nFileBytes, const XBAudioStreamInfo_t *pInfo, s16 *pnOut, volatile s32 *pnCancel );

// Decodes Xbox ADPCM blocks (nBlockAlign = 36 * nChannels bytes, 65 samples per channel each) into
// interleaved 16-bit PCM. Returns the samples per channel written (at most nMaxSamplesPerChannel).
u32 xbaudio_DecodeAdpcm( const u8 *pData, u32 nBytes, u32 nChannels, s16 *pnOut, u32 nMaxSamplesPerChannel );
