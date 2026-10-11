// bink_ffmpeg.cpp - the Bink 1 runtime calls dx/fdx8movie2.cpp makes, on FFmpeg's Bink decoder.
//
// Console-port branch (POSIX builds: Linux, PS5, Vita). The retail movies (GC_*.bik, and the Xbox
// disc's xb_*.bik) are Bink 1; RAD's library exists only as a 32-bit Windows DLL. This implements
// the handful of entry points the movie module uses on a minimal static FFmpeg (libavformat's bink
// demuxer, libavcodec's bink / binkaudio decoders, nothing else; see tools/ffmpeg/build_ffmpeg.sh).
//
// Semantics follow Bink: after BinkOpen, FrameNum (1-based) is the frame to be shown; BinkDoFrame
// decodes it, BinkNextFrame advances, BinkWait says whether it is too early for the next frame.
// Video timing is wall clock from the first frame (paused time excluded). The first audio track
// (or the one set with BinkSetSoundTrack) plays through a looping DirectSound buffer of the port's
// software mixer, fed as frames decode. Files are read through the port's Win32 file calls, so no FFmpeg protocol code
// is needed.
#include "bink.h"
#include "radmem.h"

#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

extern "C" {
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/mem.h>
}

namespace {

char _szError[256] = "";
U32 _nRequestedTrack = 0;
bool _bHaveRequestedTrack = false;
LPDIRECTSOUND8 _pDS = nullptr;

void _SetError( const char *pszWhat, int nErr = 0 )
{
	char sz[96] = "";
	if( nErr ) av_strerror( nErr, sz, sizeof( sz ) );
	snprintf( _szError, sizeof( _szError ), "%s%s%s", pszWhat, nErr ? ": " : "", sz );
}

double _NowSeconds()
{
	LARGE_INTEGER n, f;
	QueryPerformanceCounter( &n );
	QueryPerformanceFrequency( &f );
	return (double)n.QuadPart / (double)f.QuadPart;
}

struct Movie
{
	BINK b;							// must be first: HBINK points at it
	HANDLE hFile = INVALID_HANDLE_VALUE;	// the port's CreateFileA fixes '\\' and letter case
	AVIOContext *pIO = nullptr;
	AVFormatContext *pFmt = nullptr;
	AVCodecContext *pVid = nullptr, *pAud = nullptr;
	int nVid = -1, nAud = -1;
	AVFrame *pFrame = nullptr;		// the last decoded video frame (YUV)
	AVFrame *pAudFrame = nullptr;
	AVPacket *pPkt = nullptr;
	bool bHaveFrame = false;

	double fFrameSeconds = 1.0 / 30.0;
	double fStart = 0.0;			// wall-clock time of frame 1 (shifted by pauses)
	double fPausedAt = 0.0;
	bool bPaused = false;
	bool bStarted = false;

	// Audio
	LPDIRECTSOUNDBUFFER pBuf = nullptr;
	U32 nChannels = 0, nRate = 0, nBufBytes = 0, nWritePos = 0;
	bool bBufPlaying = false;
	S32 nVolume = 32768;
	short *pnConv = nullptr;
	U32 nConvSamples = 0;
};

int _Read( void *pUser, uint8_t *pBuf, int nBytes )
{
	Movie *m = (Movie *)pUser;
	DWORD n = 0;
	if( !ReadFile( m->hFile, pBuf, (DWORD)nBytes, &n, NULL ) || !n ) return AVERROR_EOF;
	return (int)n;
}

int64_t _Seek( void *pUser, int64_t nOffset, int nWhence )
{
	Movie *m = (Movie *)pUser;
	if( nWhence == AVSEEK_SIZE ) return (int64_t)GetFileSize( m->hFile, NULL );
	const DWORD nMethod = ( nWhence & ~AVSEEK_FORCE ) == SEEK_END ? FILE_END : ( nWhence & ~AVSEEK_FORCE ) == SEEK_CUR ? FILE_CURRENT : FILE_BEGIN;
	const DWORD nPos = SetFilePointer( m->hFile, (LONG)nOffset, NULL, nMethod );
	if( nPos == INVALID_SET_FILE_POINTER ) return -1;
	return (int64_t)nPos;
}

AVCodecContext *_OpenDecoder( AVStream *pStream )
{
	const AVCodec *pCodec = avcodec_find_decoder( pStream->codecpar->codec_id );
	if( !pCodec ) return nullptr;
	AVCodecContext *c = avcodec_alloc_context3( pCodec );
	if( !c ) return nullptr;
	if( avcodec_parameters_to_context( c, pStream->codecpar ) < 0 || avcodec_open2( c, pCodec, nullptr ) < 0 )
	{
		avcodec_free_context( &c );
		return nullptr;
	}
	return c;
}

void _ApplyVolume( Movie *m )
{
	if( !m->pBuf ) return;
	LONG n = DSBVOLUME_MIN;
	if( m->nVolume > 0 )
	{
		n = (LONG)( 2000.0 * log10( (double)m->nVolume / 32768.0 ) );
		if( n < DSBVOLUME_MIN ) n = DSBVOLUME_MIN;
		if( n > DSBVOLUME_MAX ) n = DSBVOLUME_MAX;
	}
	m->pBuf->SetVolume( n );
}

void _CreateAudioBuffer( Movie *m )
{
	if( !_pDS && FAILED( DirectSoundCreate8( nullptr, &_pDS, nullptr ) ) ) { _pDS = nullptr; return; }
	WAVEFORMATEX f;
	memset( &f, 0, sizeof( f ) );
	f.wFormatTag = WAVE_FORMAT_PCM;
	f.nChannels = (WORD)m->nChannels;
	f.nSamplesPerSec = m->nRate;
	f.wBitsPerSample = 16;
	f.nBlockAlign = (WORD)( 2 * m->nChannels );
	f.nAvgBytesPerSec = m->nRate * f.nBlockAlign;
	DSBUFFERDESC d;
	memset( &d, 0, sizeof( d ) );
	d.dwSize = sizeof( d );
	d.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_GLOBALFOCUS;
	d.dwBufferBytes = m->nRate * f.nBlockAlign * 2;		// two seconds
	d.lpwfxFormat = &f;
	if( FAILED( _pDS->CreateSoundBuffer( &d, &m->pBuf, nullptr ) ) ) { m->pBuf = nullptr; return; }
	m->nBufBytes = d.dwBufferBytes;
	void *p1; DWORD n1;
	if( SUCCEEDED( m->pBuf->Lock( 0, 0, &p1, &n1, nullptr, nullptr, DSBLOCK_ENTIREBUFFER ) ) )
	{
		memset( p1, 0, n1 );
		m->pBuf->Unlock( p1, n1, nullptr, 0 );
	}
	_ApplyVolume( m );
}

// Queues one decoded audio frame into the looping buffer just ahead of the play cursor.
void _QueueAudio( Movie *m, const AVFrame *pF )
{
	if( !m->pBuf || pF->nb_samples <= 0 ) return;
	const U32 nCh = m->nChannels, nSamples = (U32)pF->nb_samples;
	if( m->nConvSamples < nSamples * nCh )
	{
		free( m->pnConv );
		m->nConvSamples = nSamples * nCh;
		m->pnConv = (short *)malloc( m->nConvSamples * sizeof( short ) );
		if( !m->pnConv ) { m->nConvSamples = 0; return; }
	}
	const bool bPlanar = av_sample_fmt_is_planar( (AVSampleFormat)pF->format );
	const AVSampleFormat eFmt = av_get_packed_sample_fmt( (AVSampleFormat)pF->format );
	for( U32 i = 0; i < nSamples; ++i )
	{
		for( U32 c = 0; c < nCh; ++c )
		{
			float v;
			const U32 nSrcCh = FFMIN( c, (U32)pF->ch_layout.nb_channels - 1 );
			if( eFmt == AV_SAMPLE_FMT_FLT )
				v = bPlanar ? ( (const float *)pF->extended_data[nSrcCh] )[i] : ( (const float *)pF->extended_data[0] )[i * pF->ch_layout.nb_channels + nSrcCh];
			else if( eFmt == AV_SAMPLE_FMT_S16 )
				v = ( bPlanar ? ( (const short *)pF->extended_data[nSrcCh] )[i] : ( (const short *)pF->extended_data[0] )[i * pF->ch_layout.nb_channels + nSrcCh] ) / 32768.0f;
			else
				v = 0.0f;
			int s = (int)lrintf( v * 32767.0f );
			m->pnConv[i * nCh + c] = (short)( s > 32767 ? 32767 : s < -32768 ? -32768 : s );
		}
	}
	U32 nBytes = nSamples * nCh * 2;
	if( nBytes > m->nBufBytes / 2 ) nBytes = m->nBufBytes / 2 / ( nCh * 2 ) * ( nCh * 2 );
	if( m->bBufPlaying )
	{
		// Underrun: the play cursor passed what was written. Restart just ahead of it.
		DWORD nPlay = 0, nWrite = 0;
		m->pBuf->GetCurrentPosition( &nPlay, &nWrite );
		const U32 nAhead = ( m->nWritePos + m->nBufBytes - nPlay ) % m->nBufBytes;
		if( nAhead > m->nBufBytes * 3 / 4 ) m->nWritePos = nWrite;
	}
	void *p1, *p2; DWORD n1, n2;
	if( FAILED( m->pBuf->Lock( m->nWritePos, nBytes, &p1, &n1, &p2, &n2, 0 ) ) ) return;
	memcpy( p1, m->pnConv, n1 );
	if( p2 && n2 ) memcpy( p2, (const char *)m->pnConv + n1, n2 );
	m->pBuf->Unlock( p1, n1, p2, n2 );
	m->nWritePos = ( m->nWritePos + nBytes ) % m->nBufBytes;
	if( !m->bBufPlaying && !m->bPaused )
	{
		m->pBuf->Play( 0, 0, DSBPLAY_LOOPING );
		m->bBufPlaying = true;
	}
}

void _SilenceAhead( Movie *m )
{
	// Stopping: clear the buffer so a later Play does not replay stale sound.
	if( !m->pBuf ) return;
	void *p1; DWORD n1;
	if( SUCCEEDED( m->pBuf->Lock( 0, 0, &p1, &n1, nullptr, nullptr, DSBLOCK_ENTIREBUFFER ) ) )
	{
		memset( p1, 0, n1 );
		m->pBuf->Unlock( p1, n1, nullptr, 0 );
	}
}

void _DrainAudioDecoder( Movie *m )
{
	while( avcodec_receive_frame( m->pAud, m->pAudFrame ) == 0 )
	{
		_QueueAudio( m, m->pAudFrame );
		av_frame_unref( m->pAudFrame );
	}
}

// Reads packets until the next video frame is decoded (audio packets met on the way are queued).
bool _DecodeNextVideoFrame( Movie *m )
{
	for( ;; )
	{
		const int r = avcodec_receive_frame( m->pVid, m->pFrame );
		if( r == 0 ) { m->bHaveFrame = true; return true; }
		if( r != AVERROR( EAGAIN ) ) return false;
		const int nRead = av_read_frame( m->pFmt, m->pPkt );
		if( nRead < 0 )
		{
			avcodec_send_packet( m->pVid, nullptr );	// flush
			const int r2 = avcodec_receive_frame( m->pVid, m->pFrame );
			if( r2 == 0 ) { m->bHaveFrame = true; return true; }
			return false;
		}
		if( m->pPkt->stream_index == m->nVid )
			avcodec_send_packet( m->pVid, m->pPkt );
		else if( m->pAud && m->pPkt->stream_index == m->nAud )
		{
			if( avcodec_send_packet( m->pAud, m->pPkt ) == 0 ) _DrainAudioDecoder( m );
		}
		av_packet_unref( m->pPkt );
	}
}

void _Rewind( Movie *m )
{
	av_seek_frame( m->pFmt, m->nVid, 0, AVSEEK_FLAG_BACKWARD | AVSEEK_FLAG_FRAME );
	avcodec_flush_buffers( m->pVid );
	if( m->pAud ) avcodec_flush_buffers( m->pAud );
}

void _Free( Movie *m )
{
	if( m->pBuf ) { m->pBuf->Stop(); m->pBuf->Release(); }
	av_frame_free( &m->pFrame );
	av_frame_free( &m->pAudFrame );
	av_packet_free( &m->pPkt );
	avcodec_free_context( &m->pVid );
	avcodec_free_context( &m->pAud );
	avformat_close_input( &m->pFmt );
	if( m->pIO ) { av_freep( &m->pIO->buffer ); avio_context_free( &m->pIO ); }
	if( m->hFile != INVALID_HANDLE_VALUE ) CloseHandle( m->hFile );
	free( m->pnConv );
	delete m;
}

inline unsigned char _Clamp( int v ) { return (unsigned char)( v < 0 ? 0 : v > 255 ? 255 : v ); }

}	// namespace


RADEXPFUNC void RADEXPLINK BinkLoadUnloadConverter( U32 surfaces, S32 inout ) { (void)surfaces; (void)inout; }
RADEXPFUNC void RADEXPLINK BinkSetError( const char PTR4 *err ) { snprintf( _szError, sizeof( _szError ), "%s", err ? err : "" ); }
RADEXPFUNC char PTR4 * RADEXPLINK BinkGetError( void ) { return _szError; }

RADEXPFUNC HBINK RADEXPLINK BinkOpen( const char PTR4 *name, U32 flags )
{
	Movie *m = new Movie;
	memset( &m->b, 0, sizeof( m->b ) );
	m->hFile = CreateFileA( name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL );
	if( m->hFile == INVALID_HANDLE_VALUE ) { _SetError( "could not open the movie file" ); _Free( m ); return 0; }
	const int nIOBytes = 64 * 1024;
	unsigned char *pIOBuf = (unsigned char *)av_malloc( nIOBytes );
	m->pIO = pIOBuf ? avio_alloc_context( pIOBuf, nIOBytes, 0, m, _Read, nullptr, _Seek ) : nullptr;
	m->pFmt = avformat_alloc_context();
	if( !m->pIO || !m->pFmt ) { if( !m->pIO ) av_free( pIOBuf ); _SetError( "out of memory" ); _Free( m ); return 0; }
	m->pFmt->pb = m->pIO;
	int r = avformat_open_input( &m->pFmt, name, av_find_input_format( "bink" ), nullptr );
	if( r < 0 ) { m->pFmt = nullptr; _SetError( "not a Bink file", r ); _Free( m ); return 0; }
	if( ( r = avformat_find_stream_info( m->pFmt, nullptr ) ) < 0 ) { _SetError( "bad Bink file", r ); _Free( m ); return 0; }

	int nAudioTracks = 0;
	for( unsigned i = 0; i < m->pFmt->nb_streams; ++i )
	{
		AVStream *s = m->pFmt->streams[i];
		if( s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && m->nVid < 0 ) m->nVid = (int)i;
		else if( s->codecpar->codec_type == AVMEDIA_TYPE_AUDIO )
		{
			// BINKSNDTRACK picks the track whose external ID the game set (the localized language
			// character); otherwise the first track plays.
			const bool bWanted = ( flags & BINKSNDTRACK ) && _bHaveRequestedTrack ? (U32)s->id == _nRequestedTrack : nAudioTracks == 0;
			if( bWanted && m->nAud < 0 ) m->nAud = (int)i;
			++nAudioTracks;
		}
	}
	if( m->nAud < 0 && nAudioTracks )
	{
		for( unsigned i = 0; i < m->pFmt->nb_streams; ++i )
			if( m->pFmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO ) { m->nAud = (int)i; break; }
	}
	if( m->nVid < 0 ) { _SetError( "no video in the movie" ); _Free( m ); return 0; }
	AVStream *pVS = m->pFmt->streams[m->nVid];
	m->pVid = _OpenDecoder( pVS );
	if( !m->pVid ) { _SetError( "no Bink video decoder" ); _Free( m ); return 0; }
	if( m->nAud >= 0 )
	{
		m->pAud = _OpenDecoder( m->pFmt->streams[m->nAud] );
		if( m->pAud )
		{
			m->nChannels = (U32)FFMIN( FFMAX( m->pAud->ch_layout.nb_channels, 1 ), 2 );
			m->nRate = (U32)m->pAud->sample_rate;
			_CreateAudioBuffer( m );
		}
	}
	m->pFrame = av_frame_alloc();
	m->pAudFrame = av_frame_alloc();
	m->pPkt = av_packet_alloc();
	if( !m->pFrame || !m->pAudFrame || !m->pPkt ) { _SetError( "out of memory" ); _Free( m ); return 0; }

	AVRational rate = pVS->avg_frame_rate.num ? pVS->avg_frame_rate : pVS->r_frame_rate;
	if( rate.num > 0 && rate.den > 0 ) m->fFrameSeconds = (double)rate.den / (double)rate.num;
	m->b.Width = (U32)m->pVid->width;
	m->b.Height = (U32)m->pVid->height;
	m->b.Frames = pVS->nb_frames > 0 ? (U32)pVS->nb_frames : (U32)( pVS->duration > 0 ? pVS->duration : 1 );
	m->b.FrameNum = 1;
	m->b.FrameRate = rate.num > 0 ? (U32)rate.num : 30;
	m->b.FrameRateDiv = rate.den > 0 ? (U32)rate.den : 1;
	m->b.NumTracks = nAudioTracks;
	return &m->b;
}

RADEXPFUNC S32 RADEXPLINK BinkDoFrame( HBINK bnk )
{
	Movie *m = (Movie *)bnk;
	if( !m ) return 0;
	if( !m->bStarted ) { m->bStarted = true; m->fStart = _NowSeconds(); }
	_DecodeNextVideoFrame( m );
	return 0;
}

RADEXPFUNC void RADEXPLINK BinkNextFrame( HBINK bnk )
{
	Movie *m = (Movie *)bnk;
	if( !m ) return;
	if( m->b.FrameNum >= m->b.Frames )
	{
		// Past the last frame: loop (the game stops non-looping movies before this).
		_Rewind( m );
		m->b.FrameNum = 1;
		m->fStart = _NowSeconds();
		return;
	}
	++m->b.FrameNum;
}

RADEXPFUNC S32 RADEXPLINK BinkWait( HBINK bnk )
{
	Movie *m = (Movie *)bnk;
	if( !m || !m->bStarted ) return 0;
	if( m->bPaused ) return 1;
	const double fDue = m->fStart + ( m->b.FrameNum - 1 ) * m->fFrameSeconds;
	return _NowSeconds() < fDue ? 1 : 0;
}

RADEXPFUNC void RADEXPLINK BinkClose( HBINK bnk )
{
	if( bnk ) _Free( (Movie *)bnk );
}

RADEXPFUNC S32 RADEXPLINK BinkPause( HBINK bnk, S32 pause )
{
	Movie *m = (Movie *)bnk;
	if( !m ) return pause;
	const bool bPause = pause != 0;
	if( bPause == m->bPaused ) return pause;
	m->bPaused = bPause;
	if( bPause )
	{
		m->fPausedAt = _NowSeconds();
		if( m->pBuf && m->bBufPlaying ) m->pBuf->Stop();
	}
	else
	{
		m->fStart += _NowSeconds() - m->fPausedAt;
		if( m->pBuf && m->bBufPlaying ) m->pBuf->Play( 0, 0, DSBPLAY_LOOPING );
	}
	return pause;
}

RADEXPFUNC S32 RADEXPLINK BinkCopyToBufferRect( HBINK bnk, void *dest, S32 destpitch, U32 destheight, U32 destx, U32 desty, U32 srcx, U32 srcy, U32 srcw, U32 srch, U32 flags )
{
	Movie *m = (Movie *)bnk;
	(void)flags;
	if( !m || !m->bHaveFrame || !dest ) return 0;
	const AVFrame *f = m->pFrame;
	if( f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVA420P ) return 0;
	const U32 w = FFMIN( srcw, (U32)f->width - FFMIN( srcx, (U32)f->width ) );
	const U32 h = FFMIN( FFMIN( srch, (U32)f->height - FFMIN( srcy, (U32)f->height ) ), destheight > desty ? destheight - desty : 0 );
	for( U32 y = 0; y < h; ++y )
	{
		const U32 sy = srcy + y;
		const uint8_t *pY = f->data[0] + sy * f->linesize[0];
		const uint8_t *pU = f->data[1] + ( sy >> 1 ) * f->linesize[1];
		const uint8_t *pV = f->data[2] + ( sy >> 1 ) * f->linesize[2];
		unsigned char *pOut = (unsigned char *)dest + ( desty + y ) * destpitch + destx * 4;
		for( U32 x = 0; x < w; ++x )
		{
			const U32 sx = srcx + x;
			// BT.601, studio range.
			const int c = 298 * ( (int)pY[sx] - 16 ), d = (int)pU[sx >> 1] - 128, e = (int)pV[sx >> 1] - 128;
			pOut[x * 4 + 0] = _Clamp( ( c + 516 * d + 128 ) >> 8 );
			pOut[x * 4 + 1] = _Clamp( ( c - 100 * d - 208 * e + 128 ) >> 8 );
			pOut[x * 4 + 2] = _Clamp( ( c + 409 * e + 128 ) >> 8 );
			pOut[x * 4 + 3] = 255;
		}
	}
	// Test aid: MA_PORT_BINK_DUMP=<dir> writes every 30th copied frame as a .ppm.
	static const char *s_pszDump = getenv( "MA_PORT_BINK_DUMP" );
	static unsigned s_nCopies;
	if( s_pszDump && ( s_nCopies++ % 30 ) == 0 )
	{
		char sz[512];
		snprintf( sz, sizeof( sz ), "%s/bink_%05u.ppm", s_pszDump, s_nCopies );
		if( FILE *pOut = fopen( sz, "wb" ) )
		{
			fprintf( pOut, "P6 %u %u 255\n", w, h );
			for( U32 y = 0; y < h; ++y )
				for( U32 x = 0; x < w; ++x )
				{
					const unsigned char *p = (const unsigned char *)dest + ( desty + y ) * destpitch + ( destx + x ) * 4;
					const unsigned char rgb[3] = { p[2], p[1], p[0] };
					fwrite( rgb, 1, 3, pOut );
				}
			fclose( pOut );
		}
	}
	return 0;
}

RADEXPFUNC S32 RADEXPLINK BinkCopyToBuffer( HBINK bnk, void *dest, S32 destpitch, U32 destheight, U32 destx, U32 desty, U32 flags )
{
	Movie *m = (Movie *)bnk;
	if( !m ) return 0;
	return BinkCopyToBufferRect( bnk, dest, destpitch, destheight, destx, desty, 0, 0, m->b.Width, m->b.Height, flags );
}

RADEXPFUNC void RADEXPLINK BinkSetVolume( HBINK bnk, U32 trackid, S32 volume )
{
	Movie *m = (Movie *)bnk;
	(void)trackid;	// one track plays
	if( !m ) return;
	m->nVolume = volume;
	_ApplyVolume( m );
}

RADEXPFUNC void RADEXPLINK BinkSetSoundTrack( U32 total_tracks, U32 PTR4 *tracks )
{
	_bHaveRequestedTrack = total_tracks > 0 && tracks;
	_nRequestedTrack = _bHaveRequestedTrack ? tracks[0] : 0;
}

RADEXPFUNC void RADEXPLINK BinkSetIOSize( U32 iosize ) { (void)iosize; }
RADEXPFUNC S32  RADEXPLINK BinkSetSoundSystem( BINKSNDSYSOPEN open, U32 param ) { (void)open; (void)param; return 1; }
RADEXPFUNC void RADEXPLINK RADSetMemory( RADMEMALLOC a, RADMEMFREE f ) { (void)a; (void)f; }
RADEXPFUNC S32  RADEXPLINK BinkDX8SurfaceType( void *lpD3Ds ) { (void)lpD3Ds; return BINKSURFACE32; }
#ifdef __RADWIN__
RADEXPFUNC BINKSNDOPEN RADEXPLINK BinkOpenDirectSound( U32 param ) { (void)param; return 0; }
#endif
