// Xbox retail sound data for the DirectSound audio path (see xbaudio.h).
//
// mettlearms_xb.mst is a little-endian Fang master file (FDataPrjFile_Header_t, 108 bytes, then
// 36-byte directory entries). A wave bank (.wvb) is FDataWvbFile_Bank_t (32 bytes), uWaves
// FDataWvbFile_Wave_t (40 bytes), then uWaves XBOXADPCMWAVEFORMATs (20 bytes) and the sample data;
// each wave's uOffset/uLength address the sample data. Every retail wave is mono 22050 Hz Xbox ADPCM.
// All offsets and sizes are validated before use.

#include "xbaudio.h"
#include "fdx8data.h"
#include "fres.h"
#include "fclib.h"
#include "fmath.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifdef MA_POSIX
#include <string>
std::string port_PosixResolvePath( const char *pszPath, bool bForCreate );	// win32_posix.cpp: '\\' and case fixes
static FILE *_Open( const char *pszPath ) { return fopen( port_PosixResolvePath( pszPath, false ).c_str(), "rb" ); }
#else
static FILE *_Open( const char *pszPath ) { return fopen( pszPath, "rb" ); }
#endif

namespace {

struct Entry {
	char szName[17];
	u32 nOffset;
	u32 nBytes;
};

BOOL _bTried;
FILE *_pFile;
u32 _nFileBytes;
Entry *_paEntries;
u32 _nEntries;

u16 _LE16( const u8 *p ) { return (u16)( p[0] | ( p[1] << 8 ) ); }
u32 _LE32( const u8 *p ) { return (u32)p[0] | ( (u32)p[1] << 8 ) | ( (u32)p[2] << 16 ) | ( (u32)p[3] << 24 ); }
f32 _LEF32( const u8 *p ) { u32 n = _LE32( p ); f32 f; memcpy( &f, &n, sizeof(f) ); return f; }
BOOL _InRange( u32 nOffset, u32 nBytes, u32 nTotal ) { return nOffset <= nTotal && nBytes <= nTotal - nOffset; }

void _RootPath( char *pszOut, u32 nBytes, cchar *pszFile ) {
	cchar *pszRoot = Fang_ConfigDefs.pszFile_GameRootPathName ? Fang_ConfigDefs.pszFile_GameRootPathName : "";
	snprintf( pszOut, nBytes, "%sxbox/%s", pszRoot, pszFile );
	pszOut[nBytes - 1] = 0;
}

int _CompareNoCase( cchar *a, cchar *b ) {
	for( ;; ++a, ++b ) {
		const int ca = tolower( (unsigned char)*a ), cb = tolower( (unsigned char)*b );
		if( ca != cb || !ca ) return ca - cb;
	}
}

const Entry *_Find( cchar *pszName ) {
	for( u32 i = 0; i < _nEntries; ++i ) {
		if( !_CompareNoCase( _paEntries[i].szName, pszName ) ) return &_paEntries[i];
	}
	return NULL;
}

u8 *_ReadEntry( const Entry *pEntry ) {
	u8 *pData = (u8 *)malloc( pEntry->nBytes ? pEntry->nBytes : 1 );
	if( !pData ) return NULL;
	if( fseek( _pFile, (long)pEntry->nOffset, SEEK_SET ) != 0 || fread( pData, 1, pEntry->nBytes, _pFile ) != pEntry->nBytes ) {
		free( pData );
		return NULL;
	}
	return pData;
}

const s16 _anStepTable[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
	157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552,
	1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
	12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
const s8 _anIndexTable[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

struct ImaState {
	s32 nPredictor;
	s32 nIndex;
	s16 Step( u32 nNibble ) {
		const s32 nStep = _anStepTable[nIndex];
		s32 nDiff = nStep >> 3;
		if( nNibble & 1 ) nDiff += nStep >> 2;
		if( nNibble & 2 ) nDiff += nStep >> 1;
		if( nNibble & 4 ) nDiff += nStep;
		nPredictor += ( nNibble & 8 ) ? -nDiff : nDiff;
		if( nPredictor > 32767 ) nPredictor = 32767; else if( nPredictor < -32768 ) nPredictor = -32768;
		nIndex += _anIndexTable[nNibble & 15];
		if( nIndex < 0 ) nIndex = 0; else if( nIndex > 88 ) nIndex = 88;
		return (s16)nPredictor;
	}
};

const u32 _BLOCK_BYTES_PER_CHANNEL = 36;
const u32 _SAMPLES_PER_BLOCK = 65;

}	// namespace


u32 xbaudio_DecodeAdpcm( const u8 *pData, u32 nBytes, u32 nChannels, s16 *pnOut, u32 nMaxSamplesPerChannel ) {
	if( nChannels < 1 || nChannels > 2 ) return 0;
	const u32 nBlockAlign = _BLOCK_BYTES_PER_CHANNEL * nChannels;
	u32 nDone = 0;
	for( u32 nPos = 0; nPos + nBlockAlign <= nBytes && nDone + _SAMPLES_PER_BLOCK <= nMaxSamplesPerChannel; nPos += nBlockAlign ) {
		const u8 *pBlock = pData + nPos;
		ImaState aState[2];
		for( u32 c = 0; c < nChannels; ++c ) {
			aState[c].nPredictor = (s16)_LE16( pBlock + c * 4 );
			aState[c].nIndex = pBlock[c * 4 + 2];
			if( aState[c].nIndex > 88 ) aState[c].nIndex = 88;
			pnOut[nDone * nChannels + c] = (s16)aState[c].nPredictor;
		}
		// After the headers: groups of 4 bytes (8 samples) per channel, channels alternating, low nibble first.
		const u8 *pNibbles = pBlock + 4 * nChannels;
		for( u32 nGroup = 0; nGroup < 8; ++nGroup ) {
			for( u32 c = 0; c < nChannels; ++c ) {
				const u8 *pGroup = pNibbles + ( nGroup * nChannels + c ) * 4;
				for( u32 k = 0; k < 8; ++k ) {
					const u32 nNibble = ( pGroup[k >> 1] >> ( ( k & 1 ) * 4 ) ) & 15;
					pnOut[( nDone + 1 + nGroup * 8 + k ) * nChannels + c] = aState[c].Step( nNibble );
				}
			}
		}
		nDone += _SAMPLES_PER_BLOCK;
	}
	return nDone;
}


BOOL xbaudio_Init( void ) {
	if( _bTried ) return _pFile != NULL;
	_bTried = TRUE;
	char szPath[512];
	_RootPath( szPath, sizeof(szPath), "mettlearms_xb.mst" );
	_pFile = _Open( szPath );
	if( !_pFile ) {
		DEVPRINTF( "xbaudio: no Xbox data (%s); using the GameCube sounds.\n", szPath );
		return FALSE;
	}
	u8 aHeader[108];
	fseek( _pFile, 0, SEEK_END );
	_nFileBytes = (u32)ftell( _pFile );
	fseek( _pFile, 0, SEEK_SET );
	if( fread( aHeader, 1, sizeof(aHeader), _pFile ) != sizeof(aHeader) || memcmp( aHeader, "FANG", 4 ) != 0 ) {
		DEVPRINTF( "xbaudio: '%s' is not an Xbox master file.\n", szPath );
		xbaudio_Uninit();
		return FALSE;
	}
	const u32 nEntries = _LE32( aHeader + 12 );
	if( !nEntries || nEntries > 100000 || !_InRange( 108, nEntries * 36, _nFileBytes ) ) {
		DEVPRINTF( "xbaudio: bad directory in '%s'.\n", szPath );
		xbaudio_Uninit();
		return FALSE;
	}
	u8 *pDir = (u8 *)malloc( nEntries * 36 );
	_paEntries = (Entry *)malloc( nEntries * sizeof(Entry) );
	if( !pDir || !_paEntries || fread( pDir, 1, nEntries * 36, _pFile ) != nEntries * 36 ) {
		free( pDir );
		xbaudio_Uninit();
		return FALSE;
	}
	for( u32 i = 0; i < nEntries; ++i ) {
		const u8 *p = pDir + i * 36;
		Entry &rEntry = _paEntries[_nEntries];
		memcpy( rEntry.szName, p, 16 );
		rEntry.szName[16] = 0;
		rEntry.nOffset = _LE32( p + 20 );
		rEntry.nBytes = _LE32( p + 24 );
		if( rEntry.szName[0] && _InRange( rEntry.nOffset, rEntry.nBytes, _nFileBytes ) ) ++_nEntries;
	}
	free( pDir );
	DEVPRINTF( "xbaudio: using the Xbox sound banks and streams (%u files in %s).\n", _nEntries, szPath );
	return TRUE;
}

void xbaudio_Uninit( void ) {
	if( _pFile ) fclose( _pFile );
	_pFile = NULL;
	free( _paEntries );
	_paEntries = NULL;
	_nEntries = 0;
}

BOOL xbaudio_IsAvailable( void ) {
	return _pFile != NULL;
}

BOOL xbaudio_GetStreamPath( cchar *pszName, char *pszPath, u32 nPathBytes ) {
	if( !xbaudio_Init() || !pszName ) return FALSE;
	char szFile[128];
	snprintf( szFile, sizeof(szFile), "%s.wvs", pszName );
	_RootPath( pszPath, nPathBytes, szFile );
	FILE *pFile = _Open( pszPath );
	if( !pFile ) return FALSE;
	fclose( pFile );
	return TRUE;
}

FDataWvbFile_Bank_t *xbaudio_LoadBank( cchar *pszResName ) {
	FASSERT( sizeof(FDataWvbFile_Bank_t) == 32 && sizeof(FDataWvbFile_Wave_t) == 40 );
	if( !pszResName || !xbaudio_Init() ) return NULL;
	char szName[64];
	snprintf( szName, sizeof(szName), "%s.wvb", pszResName );
	const Entry *pEntry = _Find( szName );
	if( !pEntry ) {
		DEVPRINTF( "xbaudio: no Xbox bank '%s'; using the GameCube one.\n", szName );
		return NULL;
	}
	u8 *pSource = _ReadEntry( pEntry );
	if( !pSource ) return NULL;
	const u32 nBytes = pEntry->nBytes;

	const u32 nWaves = nBytes >= 32 ? _LE32( pSource + 12 ) : 0;
	const u32 nFormatsAt = 32 + nWaves * 40, nSamplesAt = nFormatsAt + nWaves * 20;
	if( !nWaves || nWaves > 4096 || !_InRange( 0, nSamplesAt, nBytes ) ) {
		DEVPRINTF( "xbaudio: '%s' is not an Xbox wave bank.\n", szName );
		free( pSource );
		return NULL;
	}
	// Validate every wave and size the PCM.
	u32 nPcmBytes = 0;
	for( u32 i = 0; i < nWaves; ++i ) {
		const u8 *pWave = pSource + 32 + i * 40, *pFormat = pSource + nFormatsAt + i * 20;
		const u32 nLength = _LE32( pWave + 12 ), nOffset = _LE32( pWave + 16 );
		const u32 nTag = _LE16( pFormat ), nChannels = _LE16( pFormat + 2 ), nBlockAlign = _LE16( pFormat + 12 );
		if( nTag != FDX8DATA_WAVEFORMATEX_ID_XBOX_ADPCM || nChannels < 1 || nChannels > 2 || nBlockAlign != 36 * nChannels ||
			!_InRange( nSamplesAt + nOffset, nLength, nBytes ) ) {
			DEVPRINTF( "xbaudio: wave %u of '%s' is not Xbox ADPCM this port plays.\n", i, szName );
			free( pSource );
			return NULL;
		}
		nPcmBytes += ( nLength / nBlockAlign ) * _SAMPLES_PER_BLOCK * 2 * nChannels;
	}

	const u32 nFormatBytes = nWaves * sizeof(FDX8Data_WaveFormatEx_t);
	const u32 nTotal = sizeof(FDataWvbFile_Bank_t) + nWaves * sizeof(FDataWvbFile_Wave_t) + nFormatBytes + nPcmBytes;
	FDataWvbFile_Bank_t *pBank = (FDataWvbFile_Bank_t *)fres_AlignedAllocAndZero( nTotal, 16 );
	if( !pBank ) {
		DEVPRINTF( "xbaudio: not enough memory for the %u bytes of wave bank '%s'.\n", nTotal, szName );
		free( pSource );
		return NULL;
	}
	fclib_strncpy( pBank->szName, (cchar *)pSource, FDATA_AUDIO_FILENAME_LEN - 1 );
	pBank->uWaves = nWaves;
	FDataWvbFile_Wave_t *paWaves = (FDataWvbFile_Wave_t *)&pBank[1];
	pBank->pData = &paWaves[nWaves];
	pBank->uDataLength = nFormatBytes + nPcmBytes;
	FDX8Data_WaveFormatEx_t *paFormats = (FDX8Data_WaveFormatEx_t *)pBank->pData;
	u8 *pPcm = (u8 *)pBank->pData + nFormatBytes;

	u32 nPcmOffset = 0;
	for( u32 i = 0; i < nWaves; ++i ) {
		const u8 *pWave = pSource + 32 + i * 40, *pFormat = pSource + nFormatsAt + i * 20;
		const u32 nLength = _LE32( pWave + 12 ), nOffset = _LE32( pWave + 16 );
		const u32 nChannels = _LE16( pFormat + 2 ), nRate = _LE32( pFormat + 4 ), nBlockAlign = _LE16( pFormat + 12 );
		const u32 nSamples = ( nLength / nBlockAlign ) * _SAMPLES_PER_BLOCK;
		xbaudio_DecodeAdpcm( pSource + nSamplesAt + nOffset, nLength, nChannels, (s16 *)( pPcm + nPcmOffset ), nSamples );

		FDataWvbFile_Wave_t &rWave = paWaves[i];
		fclib_strncpy( rWave.szName, (cchar *)pWave, FDATA_AUDIO_FILENAME_LEN - 1 );
		rWave.uLength = nSamples * 2 * nChannels;
		rWave.uOffset = nPcmOffset;
		rWave.oBankHandle = (FAudio_BankHandle_t)pBank;
		rWave.uIndex = i;
		rWave.fLengthInSeconds = nRate ? (f32)nSamples / (f32)nRate : 0.0f;
		rWave.nNumChannels = (u16)nChannels;
		rWave.nFlags = _LE16( pWave + 34 );
		rWave.fFreqHz = (f32)nRate;

		WAVEFORMATEX &rFormat = paFormats[i].WaveFormatEx;
		rFormat.wFormatTag = FDX8DATA_WAVEFORMATEX_ID_PCM;
		rFormat.nChannels = (WORD)nChannels;
		rFormat.nSamplesPerSec = nRate;
		rFormat.wBitsPerSample = 16;
		rFormat.nBlockAlign = (WORD)( 2 * nChannels );
		rFormat.nAvgBytesPerSec = nRate * 2 * nChannels;
		rFormat.cbSize = 0;
		nPcmOffset += rWave.uLength;
	}
	free( pSource );
	return pBank;
}

BOOL xbaudio_ReadStreamHeader( const void *pHeader, u32 nHeaderBytes, u32 nFileBytes, XBAudioStreamInfo_t *pInfo ) {
	const u8 *p = (const u8 *)pHeader;
	if( !p || !pInfo || nHeaderBytes < XBAUDIO_WVS_HEADER_BYTES ) return FALSE;
	const u32 nDataBytes = _LE32( p );
	const f32 fRate = _LEF32( p + 8 );
	const u32 nTag = _LE16( p + 12 ), nChannels = _LE16( p + 14 ), nRate = _LE32( p + 16 ), nBlockAlign = _LE16( p + 24 );
	if( nTag != FDX8DATA_WAVEFORMATEX_ID_XBOX_ADPCM || nChannels < 1 || nChannels > 2 || nBlockAlign != 36 * nChannels ||
		nRate < 4000 || nRate > 48000 || !( fRate >= 4000.0f ) || !_InRange( XBAUDIO_WVS_HEADER_BYTES, nDataBytes, nFileBytes ) ) {
		return FALSE;
	}
	pInfo->nChannels = nChannels;
	pInfo->nRate = nRate;
	pInfo->nDataBytes = nDataBytes;
	pInfo->nBlockAlign = nBlockAlign;
	pInfo->nSamplesPerChannel = ( nDataBytes / nBlockAlign ) * _SAMPLES_PER_BLOCK;
	pInfo->fSeconds = (f32)pInfo->nSamplesPerChannel / (f32)nRate;
	return TRUE;
}

BOOL xbaudio_DecodeStream( const void *pFile, u32 nFileBytes, const XBAudioStreamInfo_t *pInfo, s16 *pnOut, volatile s32 *pnCancel ) {
	const u8 *pBytes = (const u8 *)pFile;
	if( !pBytes || !pInfo || !pnOut || !_InRange( XBAUDIO_WVS_HEADER_BYTES, pInfo->nDataBytes, nFileBytes ) ) return FALSE;
	// In slices, so a cancelled load stops soon.
	const u32 nSliceBlocks = 4096;
	u32 nDone = 0;
	for( u32 nPos = 0; nPos < pInfo->nDataBytes; nPos += nSliceBlocks * pInfo->nBlockAlign ) {
		if( pnCancel && *pnCancel ) return FALSE;
		const u32 nBytes = FMATH_MIN( nSliceBlocks * pInfo->nBlockAlign, pInfo->nDataBytes - nPos );
		nDone += xbaudio_DecodeAdpcm( pBytes + XBAUDIO_WVS_HEADER_BYTES + nPos, nBytes, pInfo->nChannels,
			pnOut + nDone * pInfo->nChannels, pInfo->nSamplesPerChannel - nDone );
	}
	return TRUE;
}
