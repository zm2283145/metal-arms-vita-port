// main_posix.cpp - entry point of the POSIX builds of the Metal Arms port (Linux test build; the
// console builds use the same flow under their own loaders).
//
// Same boot sequence and command line as port/main_win.cpp (see the usage text there): configure Fang,
// pick a video mode, start gameloop_Start(), which runs the game on its own thread, and pump the main
// window's messages until the game exits. Logging goes to stdout and the -log file; crashes print a
// backtrace. The platform backend (posix_Platform*) is headless here.
#include "fang.h"
#include "fclib.h"
#include "fvid.h"
#include "floop.h"
#include "ffile.h"
#include "fmovie2.h"
#include "gameloop.h"
#include "launcher.h"
#include "pc_input.h"
#include "pc_display.h"
#include "posix/platform_posix.h"
#include "posix/lowmem_posix.h"

#include <windows.h>
#if !defined(__vita__)
	#include <execinfo.h>
#endif
#include <signal.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mutex>
#include <thread>
#include <chrono>

extern BOOL FDX8Vid_bPortBorderless;	// Fang2/dx/fdx8vid.cpp

#if defined(MA_PS5) || defined(__vita__)
	// Consoles: no command line; the data, logs and saves live under one folder and extra arguments
	// come from <folder>/args.txt (see main()).
	#if defined(__vita__)
		#define _CONSOLE_ROOT		"ux0:data/metalarms"
		#define _CONSOLE_NAME		"PS Vita"
	#elif defined(MA_PS5_APP)
		// The home-screen app: the game data sits in the title folder (/app0, read-only); the log,
		// saves and args.txt go to the title's writable /download0.
		#define _CONSOLE_ROOT		"/download0"
		#define _CONSOLE_NAME		"PS5 app"
		#define _DEFAULT_DATA_DIR	"/app0"
	#else
		#define _CONSOLE_ROOT		"/data/metalarms"
		#define _CONSOLE_NAME		"PS5"
	#endif
	#ifndef _DEFAULT_DATA_DIR
		#define _DEFAULT_DATA_DIR	_CONSOLE_ROOT
	#endif
	#define _DEFAULT_LOG_FILE		_CONSOLE_ROOT "/ma_port.log"
	#define _DEFAULT_ASSET_LOG_FILE	_CONSOLE_ROOT "/ma_port_asset_log.txt"
#else
	#define _DEFAULT_DATA_DIR		"gamedata/files"
	#define _DEFAULT_LOG_FILE		"ma_port.log"
	#define _DEFAULT_ASSET_LOG_FILE	"ma_port_asset_log.txt"
#endif
#define _DEFAULT_MASTER_FILE	"mettlearms_gc.mst"

#if defined(__vita__)
static const f32 _FANG_HEAP_MB = 64.0f;			// the original PC build's size (the Vita has 512 MB in all)
#else
static const f32 _FANG_HEAP_MB = 128.0f;		// desktop has plenty; the original PC build used 64
#endif

static char _szDataDir[MAX_PATH];
static char _szGameRoot[MAX_PATH + 2];
static char _szMasterName[MAX_PATH];			// bare file name from -mst
static char _szMasterFile[MAX_PATH * 2];		// full path
static char _szMovieDir[MAX_PATH * 2];
static char _szLogFile[MAX_PATH];
static char _szAssetLogFile[MAX_PATH];
static char _szStartLevel[64];
static char _szMission[64];
static char _szWorldOnly[64];
static char _szCharacterMeshList[MAX_PATH];
static char _szInstanceLabel[64];
static bool _bStartAt = false;
static float _afStartAt[4];				// -start-at X,Y,Z[,YAW degrees]
static float _fTestWinLevelSecs = 0.0f;	// -test-win-level S
static char _szTestGive[64];				// -test-give ITEM: give player 1 this weapon/throwable and select it
#if defined(__vita__)
static int _nReqWidth = 960, _nReqHeight = 544;			// the Vita's screen (larger modes are not offered)
#elif defined(MA_PS5_APP)
static int _nReqWidth = 1920, _nReqHeight = 1080;
#else
static int _nReqWidth = 1280, _nReqHeight = 960;
#endif
static bool _bFullscreen = false;
static bool _bBorderless = false;
static bool _bModeArg = false, _bResArg = false;	// the command line chose these; settings.ini is not used for them
static bool _bNoAudio = false;
static bool _bMute = false;
extern BOOL FAudio_bPortMuteOutput;	// Fang2/dx/fdx8audio.cpp
static int _nCampaignCoopPlayers = 1;
static bool _bDebugInfo = false;
static bool _bConsole = false;
static bool _bPortDiag = false;
static bool _bNoVsync = false;
static char _szDiscordAppId[32];
// The port's own Discord application, used unless -discord-app-id / MA_PORT_DISCORD_APP_ID names another.
static const char _szDefaultDiscordAppId[] = "1553650972218363985";
static char _szDiscordLargeImage[128];
static char _szDiscordLargeText[128];
static bool _bDevMenu = false;

static float _fExitAfterSecs = 0.0f;		// -exit-after S: end the process S seconds after start (headless tests)
static FILE *_pLog = NULL;
static DWORD _nMainThreadId = 0;
static GameloopInitParm_t _GameInitParms;

// ---------------------------------------------------------------------------
// Logging (synchronous: one lock, stdout + the log file)
// ---------------------------------------------------------------------------
static std::recursive_mutex _LogLock;

static void _LogFlush( void )
{
	std::lock_guard<std::recursive_mutex> g( _LogLock );
	fflush( stdout );
	if( _pLog ) fflush( _pLog );
}

#if defined(__vita__)
extern "C" { extern volatile int g_nVitaCrumb; extern volatile const char *g_pszVitaCrumbText; }	// platform_vita.cpp watchdog
#define _CRUMB( n ) ( g_nVitaCrumb = ( n ) )
#else
#define _CRUMB( n ) ( (void)0 )
#endif
// A platform backend may take over the console output (port/ps5app/platform_ps5app.cpp: log file,
// kernel log and the PC listener, since its stdout goes nowhere).
extern "C" void port_ConsoleLogHook( const char *psz ) __attribute__(( weak ));
static void _LogV( const char *pszFormat, va_list Args )
{
	char szBuf[2048];
	_CRUMB( 1 );
	_vsnprintf( szBuf, sizeof(szBuf) - 1, pszFormat, Args );
	szBuf[sizeof(szBuf) - 1] = 0;
#if defined(__vita__)
	static char szLast[64]; strncpy( szLast, szBuf, 63 ); g_pszVitaCrumbText = szLast;
#endif
	_CRUMB( 2 );
	std::lock_guard<std::recursive_mutex> g( _LogLock );
	_CRUMB( 3 );
	if( port_ConsoleLogHook ) port_ConsoleLogHook( szBuf );		// the PS5 app: its own log sinks
	else fputs( szBuf, stdout );
	_CRUMB( 4 );
	if( _pLog ) fputs( szBuf, _pLog );
	_CRUMB( 5 );
}

static void _Log( const char *pszFormat, ... )
{
	va_list Args;
	va_start( Args, pszFormat );
	_LogV( pszFormat, Args );
	va_end( Args );
}

static void _FangPrintf( cchar *pszFormat, FANG_VA_LIST Args )
{
	_LogV( pszFormat, Args );
}

static void _LogBacktrace( int nSkip )
{
#if defined(__vita__)
	(void)nSkip;		// no unwinder in the Vita's newlib: the crash dump (and vita-parse-core) has the stack
#else
	void *apFrames[48];
	int n = backtrace( apFrames, 48 );
	char **ppsz = backtrace_symbols( apFrames, n );
	for( int i = nSkip; i < n; i++ ) _Log( "    #%d %p %s\n", i - nSkip, apFrames[i], ppsz ? ppsz[i] : "" );
	free( ppsz );
#endif
	_LogFlush();
}

// Fang assertions: log the first occurrence of each site with a stack (the run continues; see
// MA_PORT_ASSERTS in fang.cpp).
extern "C" void port_LogFangAssertionStack( const char *pszFile, int nLine )
{
	std::lock_guard<std::recursive_mutex> g( _LogLock );
	static unsigned anSites[64], nSites;
	unsigned nKey = 2166136261u;
	for( const char *psz = pszFile; psz && *psz; ++psz ) nKey = ( nKey ^ (unsigned char)*psz ) * 16777619u;
	nKey = ( nKey ^ (unsigned)nLine ) * 16777619u;
	for( unsigned i = 0; i < nSites; i++ ) if( anSites[i] == nKey ) return;
	if( nSites < 64 ) anSites[nSites++] = nKey;
	_Log( "    (first Fang assertion at %s:%d; stack follows)\n", pszFile ? pszFile : "?", nLine );
	_LogBacktrace( 1 );
}

extern "C" int port_GetStartAt( float *pafXYZYaw )
{
	if( !_bStartAt ) return 0;
	memcpy( pafXYZYaw, _afStartAt, sizeof(_afStartAt) );
	return 1;
}
extern "C" const char *port_GetTestGive( void ) { return _szTestGive[0] ? _szTestGive : NULL; }
extern "C" float port_GetTestWinLevelSecs( void ) { return _fTestWinLevelSecs; }

#if !defined(__vita__)
static void _CrashSignal( int nSig, siginfo_t *pInfo, void * )
{
	static volatile int nReentry = 0;
	if( nReentry++ ) _exit( 128 + nSig );
	_Log( "\n*** CRASH: signal %d (%s) at address %p (thread %u)\n", nSig, strsignal( nSig ), pInfo ? pInfo->si_addr : NULL, GetCurrentThreadId() );
	_LogBacktrace( 1 );
	signal( nSig, SIG_DFL );
	raise( nSig );
}
#endif

static void _ExitSignal( int nSig )
{
	_LogFlush();
	_exit( 128 + nSig );
}

static void _InstallCrashHandlers( void )
{
#if !defined(__vita__)		// the Vita has no fault signals: the system writes a crash dump instead
	struct sigaction sa;
	memset( &sa, 0, sizeof(sa) );
	sa.sa_sigaction = _CrashSignal;
	sa.sa_flags = SA_SIGINFO;
	sigemptyset( &sa.sa_mask );
	sigaction( SIGSEGV, &sa, NULL );
	sigaction( SIGBUS, &sa, NULL );
	sigaction( SIGILL, &sa, NULL );
	sigaction( SIGFPE, &sa, NULL );
	sigaction( SIGABRT, &sa, NULL );
#endif
	signal( SIGTERM, _ExitSignal );
	signal( SIGINT, _ExitSignal );
}

static void _GameloopExit( void )
{
	PostThreadMessage( _nMainThreadId, WM_QUIT, 0, 0 );
}

static void _GameloopMinimize( void )
{
}

// ---------------------------------------------------------------------------
// Command line (as port/main_win.cpp)
// ---------------------------------------------------------------------------

static void _Usage( void )
{
	_Log( "Usage: ma_port [-data <dir>] [-mst <file>] [-res WxH] [-fullscreen] [-no-audio] [-console] [-port-diag] [-discord-app-id <id> [-discord-large-image <asset-key-or-url>] [-discord-large-text <tooltip>]] [-debug-info] [-dev-menu] [-level <world-resource> | -mission <world-resource> [-coop 2-4] | -world-only <world-resource> | -export-character-meshes <list-file>] [-log <file>] [-asset-log <file>] [-instance-label <name>] [-shots <dir> [-shot-every <frames>]] [-mouse-sensitivity <n>] [-aim-assist auto|on|off] [-input-layout shared|separate] [-button-prompts auto|keyboard|xbox|playstation] [-save-dir <dir>] [-start-at X,Y,Z[,YAW]] [-sfx-db <dB>] [-player-sfx-db <dB>]\n" );
}

static bool _DataDirHasMaster( const char *pszDataDir )
{
	char szMasterPath[MAX_PATH * 3];
	int nLength = snprintf( szMasterPath, sizeof( szMasterPath ), "%s/%s", pszDataDir, _szMasterName );
	if( nLength <= 0 || nLength >= sizeof( szMasterPath ) )
		return false;
	DWORD dwAttributes = GetFileAttributesA( szMasterPath );
	return dwAttributes != INVALID_FILE_ATTRIBUTES && !( dwAttributes & FILE_ATTRIBUTE_DIRECTORY );
}

static bool _ResolveDataDirFromExecutable( void )
{
	// Explorer starts a clicked EXE with its own directory as the working directory. Walk up
	// from the EXE so the repository's default gamedata/files works from build/Release too.
	char szSearchDir[MAX_PATH];
	DWORD nPathLength = GetModuleFileNameA( NULL, szSearchDir, sizeof( szSearchDir ) );
	if( nPathLength == 0 || nPathLength >= sizeof( szSearchDir ) )
		return false;
	char *pszSlash = strrchr( szSearchDir, '\\' );
	char *pszForwardSlash = strrchr( szSearchDir, '/' );
	if( pszForwardSlash && ( !pszSlash || pszForwardSlash > pszSlash ) )
		pszSlash = pszForwardSlash;
	if( !pszSlash )
		return false;
	*pszSlash = 0;

	const bool bDataDirAbsolute = _szDataDir[0] == '\\' || _szDataDir[0] == '/' ||
		( _szDataDir[0] && _szDataDir[1] == ':' && ( _szDataDir[2] == '\\' || _szDataDir[2] == '/' ) );
	if( bDataDirAbsolute )
		return false;

	for( int nDepth = 0; nDepth < 8; ++nDepth )
	{
		char szCandidate[MAX_PATH * 2];
		int nCandidateLength = snprintf( szCandidate, sizeof( szCandidate ), "%s/%s", szSearchDir, _szDataDir );
		if( nCandidateLength > 0 && nCandidateLength < sizeof( szCandidate ) &&
			_DataDirHasMaster( szCandidate ) && strlen( szCandidate ) < sizeof( _szDataDir ) )
		{
			strcpy( _szDataDir, szCandidate );
			return true;
		}

		pszSlash = strrchr( szSearchDir, '\\' );
		pszForwardSlash = strrchr( szSearchDir, '/' );
		if( pszForwardSlash && ( !pszSlash || pszForwardSlash > pszSlash ) )
			pszSlash = pszForwardSlash;
		if( !pszSlash || pszSlash <= szSearchDir + 2 )
			break;
		*pszSlash = 0;
	}
	return false;
}

static bool _ParseArgs( int argc, char **argv )
{
	strcpy( _szDataDir, _DEFAULT_DATA_DIR );
	strcpy( _szMasterName, _DEFAULT_MASTER_FILE );
	strcpy( _szLogFile, _DEFAULT_LOG_FILE );
	strcpy( _szAssetLogFile, _DEFAULT_ASSET_LOG_FILE );
	_szStartLevel[0] = 0;
	_szMission[0] = 0;
	_szWorldOnly[0] = 0;
	_szCharacterMeshList[0] = 0;
	_szInstanceLabel[0] = 0;

	for( int i = 1; i < argc; i++ )
	{
		const char *pszArg = argv[i];
		const bool bHasValue = (i + 1 < argc);

		if( !_stricmp( pszArg, "-data" ) && bHasValue ) {
			strncpy( _szDataDir, argv[++i], MAX_PATH - 1 );
		}
		else if( !_stricmp( pszArg, "-mst" ) && bHasValue )			strncpy( _szMasterName, argv[++i], MAX_PATH - 1 );
		else if( !_stricmp( pszArg, "-log" ) && bHasValue )			strncpy( _szLogFile, argv[++i], MAX_PATH - 1 );
		else if( !_stricmp( pszArg, "-asset-log" ) && bHasValue )		strncpy( _szAssetLogFile, argv[++i], MAX_PATH - 1 );
		else if( !_stricmp( pszArg, "-level" ) && bHasValue )		strncpy( _szStartLevel, argv[++i], sizeof(_szStartLevel) - 1 );
		else if( !_stricmp( pszArg, "-mission" ) && bHasValue )		strncpy( _szMission, argv[++i], sizeof(_szMission) - 1 );
		else if( !_stricmp( pszArg, "-coop" ) && bHasValue ) {
			char *pEnd = NULL;
			const long nPlayers = strtol( argv[++i], &pEnd, 10 );
			if( !pEnd || *pEnd || nPlayers < 2 || nPlayers > 4 ) {
				_Log( "-coop must be 2, 3, or 4.\n" );
				return false;
			}
			_nCampaignCoopPlayers = (int)nPlayers;
		}
		else if( !_stricmp( pszArg, "-world-only" ) && bHasValue )	strncpy( _szWorldOnly, argv[++i], sizeof(_szWorldOnly) - 1 );
		else if( !_stricmp( pszArg, "-export-character-meshes" ) && bHasValue )	strncpy( _szCharacterMeshList, argv[++i], sizeof(_szCharacterMeshList) - 1 );
		else if( !_stricmp( pszArg, "-instance-label" ) && bHasValue ) strncpy( _szInstanceLabel, argv[++i], sizeof(_szInstanceLabel) - 1 );
		else if( !_stricmp( pszArg, "-fullscreen" ) )				{ _bFullscreen = true; _bBorderless = false; _bModeArg = true; }
		else if( !_stricmp( pszArg, "-borderless" ) )				{ _bFullscreen = false; _bBorderless = true; _bModeArg = true; }
		else if( !_stricmp( pszArg, "-windowed" ) )				{ _bFullscreen = _bBorderless = false; _bModeArg = true; }
		else if( !_stricmp( pszArg, "-no-audio" ) )				_bNoAudio = true;
		else if( !_stricmp( pszArg, "-mute" ) )					_bMute = true;
		else if( !_stricmp( pszArg, "-debug-info" ) )				_bDebugInfo = true;
		else if( !_stricmp( pszArg, "-console" ) )					_bConsole = true;
		else if( !_stricmp( pszArg, "-port-diag" ) )				_bPortDiag = true;
		else if( !_stricmp( pszArg, "-no-vsync" ) )					_bNoVsync = true;
		else if( !_stricmp( pszArg, "-discord-app-id" ) && bHasValue )	strncpy( _szDiscordAppId, argv[++i], sizeof(_szDiscordAppId) - 1 );
		else if( !_stricmp( pszArg, "-discord-large-image" ) && bHasValue ) strncpy( _szDiscordLargeImage, argv[++i], sizeof(_szDiscordLargeImage) - 1 );
		else if( !_stricmp( pszArg, "-discord-large-text" ) && bHasValue ) strncpy( _szDiscordLargeText, argv[++i], sizeof(_szDiscordLargeText) - 1 );
		else if( !_stricmp( pszArg, "-dev-menu" ) )					_bDevMenu = true;
		else if( !_stricmp( pszArg, "-mouse-sensitivity" ) && bHasValue ) {
			char *pEnd;
			const char *pszValue = argv[++i];
			double fValue = strtod( pszValue, &pEnd );
			if( *pEnd || !(fValue >= 0.001 && fValue <= 10.0) ) {
				_Log( "Mouse sensitivity must be between 0.001 and 10 degrees per count.\n" );
				return false;
			}
			SetEnvironmentVariableA( "MA_PORT_MOUSE_SENSITIVITY", pszValue );
		}
		else if( !_stricmp( pszArg, "-aim-assist" ) && bHasValue ) {
			PcAimAssistMode nMode;
			if( !pcinput_ParseAimAssistMode( argv[i + 1], &nMode ) ) {
				_Log( "-aim-assist must be auto (controller only), on, or off.\n" );
				return false;
			}
			SetEnvironmentVariableA( "MA_PORT_AIM_ASSIST", argv[++i] );
		}
		else if( !_stricmp( pszArg, "-input-layout" ) && bHasValue ) {
			PcInputLayout nLayout;
			if( !pcinput_ParseLayout( argv[i + 1], &nLayout ) ) {
				_Log( "-input-layout must be shared or separate.\n" );
				return false;
			}
			SetEnvironmentVariableA( "MA_PORT_INPUT_LAYOUT", argv[++i] );
		}
		else if( !_stricmp( pszArg, "-button-prompts" ) && bHasValue ) {
			PcPromptStyle nStyle;
			if( !pcinput_ParsePromptStyle( argv[i + 1], &nStyle ) ) {
				_Log( "-button-prompts must be auto, keyboard, xbox, or playstation.\n" );
				return false;
			}
			SetEnvironmentVariableA( "MA_PORT_BUTTON_PROMPTS", argv[++i] );
		}
		else if( !_stricmp( pszArg, "-test-keys" ) && bHasValue )	SetEnvironmentVariableA( "MA_PORT_TEST_KEYS", argv[++i] );	// read by pc_input.cpp
		else if( !_stricmp( pszArg, "-shots" ) && bHasValue )		SetEnvironmentVariableA( "MA_PORT_SHOTS", argv[++i] );	// read by compat/d3d8_compat.cpp
		else if( !_stricmp( pszArg, "-shot-every" ) && bHasValue )	SetEnvironmentVariableA( "MA_PORT_SHOT_EVERY", argv[++i] );
		else if( !_stricmp( pszArg, "-save-dir" ) && bHasValue )	SetEnvironmentVariableA( "MA_PORT_SAVE_DIR", argv[++i] );	// read by Fang2/dx/fdx8storage.cpp
		else if( !_stricmp( pszArg, "-player-sfx-db" ) && bHasValue )	SetEnvironmentVariableA( "MA_PORT_PLAYER_SFX_DB", argv[++i] );	// read by Fang2/dx/fdx8audio.cpp
		else if( !_stricmp( pszArg, "-sfx-db" ) && bHasValue )			SetEnvironmentVariableA( "MA_PORT_SFX_DB", argv[++i] );		// read by Fang2/dx/fdx8audio.cpp
		else if( !_stricmp( pszArg, "-aniso" ) && bHasValue )			SetEnvironmentVariableA( "MA_PORT_ANISO", argv[++i] );		// read by compat/d3d8_compat.cpp
		else if( !_stricmp( pszArg, "-test-win-level" ) && bHasValue )	_fTestWinLevelSecs = (float)atof( argv[++i] );				// read by gamepad.cpp
		else if( !_stricmp( pszArg, "-test-give" ) && bHasValue )		strncpy( _szTestGive, argv[++i], sizeof(_szTestGive) - 1 );	// read by player.cpp
		else if( !_stricmp( pszArg, "-coop-hold" ) && bHasValue )	SetEnvironmentVariableA( "MA_PORT_COOP_HOLD", _stricmp( argv[++i], "off" ) ? "1" : "0" );	// read by entity.cpp
		else if( !_stricmp( pszArg, "-start-at" ) && bHasValue )
		{
			_afStartAt[3] = 0.0f;
			if( sscanf( argv[++i], "%f,%f,%f,%f", &_afStartAt[0], &_afStartAt[1], &_afStartAt[2], &_afStartAt[3] ) < 3 )
			{
				_Log( "Bad -start-at value '%s' (expected X,Y,Z or X,Y,Z,YAW)\n", argv[i] );
				return false;
			}
			_bStartAt = true;
		}
		else if( !_stricmp( pszArg, "-exit-after" ) && bHasValue )	_fExitAfterSecs = (float)atof( argv[++i] );		// POSIX: timed test runs
		else if( !_stricmp( pszArg, "-res" ) && bHasValue )
		{
			if( sscanf( argv[++i], "%dx%d", &_nReqWidth, &_nReqHeight ) != 2 || _nReqWidth < 320 || _nReqHeight < 200 )
			{
				_Log( "Bad -res value '%s' (expected e.g. 1280x960)\n", argv[i] );
				return false;
			}
			_bResArg = true;
		}
		else
		{
			_Log( "Unknown or incomplete option: %s\n", pszArg );
			_Usage();
			return false;
		}
	}
	if( (!!_szStartLevel[0] + !!_szWorldOnly[0] + !!_szCharacterMeshList[0] + !!_szMission[0]) > 1 )
	{
		_Log( "Choose only one of -level, -mission, -world-only, or -export-character-meshes.\n" );
		_Usage();
		return false;
	}
	if( _nCampaignCoopPlayers > 1 ) {
		if( !_szMission[0] ) {
			_Log( "-coop requires -mission <registered campaign world>.\n" );
			return false;
		}
	}
	if( !_DataDirHasMaster( _szDataDir ) && !_ResolveDataDirFromExecutable() )
	{
		char szMessage[MAX_PATH + 256];
		snprintf( szMessage, sizeof( szMessage ), "Could not find '%s' in the game data folder:\n\n%s\n\n"
			"Use -data to point to the folder containing the master file.", _szMasterName, _szDataDir );
		MessageBoxA( NULL, szMessage, "Metal Arms PC Port: Game Data Not Found", MB_OK | MB_ICONERROR );
		return false;
	}
	_szDiscordAppId[sizeof(_szDiscordAppId) - 1] = 0;
	_szDiscordLargeImage[sizeof(_szDiscordLargeImage) - 1] = 0;
	_szDiscordLargeText[sizeof(_szDiscordLargeText) - 1] = 0;

	// Normalize the data directory to end in a backslash and derive the other paths from it.
	strncpy( _szGameRoot, _szDataDir, MAX_PATH );
	size_t nLen = strlen( _szGameRoot );
	if( nLen == 0 || (_szGameRoot[nLen - 1] != '\\' && _szGameRoot[nLen - 1] != '/') )
	{
		_szGameRoot[nLen++] = '/';
		_szGameRoot[nLen] = 0;
	}
	sprintf( _szMasterFile, "%s%s", _szGameRoot, _szMasterName );
	sprintf( _szMovieDir, "%sMovies/", _szGameRoot );
	return true;
}

// ---------------------------------------------------------------------------
// Video
// ---------------------------------------------------------------------------

static bool _PickVideoMode( FVidWin_t *pWin )
{
	fvid_Enumerate( FVID_RENDERER_HARDWARE );

	const u32 nDevCount = fvid_GetDeviceCount();
	if( nDevCount == 0 )
	{
		_Log( "No Direct3D devices were found.\n" );
		return false;
	}

	int nBestDev = -1, nBestMode = -1;
	long nBestScore = 0x7fffffff;

	for( u32 d = 0; d < nDevCount; d++ )
	{
		const FVidDev_t *pDev = fvid_GetDeviceInfo( d );
		if( pDev->nRenderer != FVID_RENDERER_HARDWARE ) continue;

		const u32 nModeCount = fvid_GetModeCount( d );
		for( u32 m = 0; m < nModeCount; m++ )
		{
			const FVidMode_t *pMode = fvid_GetModeInfo( d, m );

			const bool bWindowed = !!(pMode->nFlags & FVID_MODEFLAG_WINDOWED);
			if( !bWindowed && pMode->nColorBits == 32 )
			{
				pcdisplay_AddAvailableResolution( (int)pMode->nPixelsAcross, (int)pMode->nPixelsDown );
			}
			if( bWindowed == _bFullscreen ) continue;
			if( pMode->nColorBits != 32 || pMode->nDepthBits < 24 ) continue;

			long nScore = labs( (long)pMode->nPixelsAcross - _nReqWidth ) + labs( (long)pMode->nPixelsDown - _nReqHeight );
			nScore = nScore * 4 + (pMode->nStencilBits ? 0 : 1);		// prefer a stencil buffer when otherwise equal
			if( nScore < nBestScore )
			{
				nBestScore = nScore;
				nBestDev = (int)d;
				nBestMode = (int)m;
			}
		}
	}

	if( nBestDev < 0 )
	{
		_Log( "No suitable %s video mode was found.\n", _bFullscreen ? "fullscreen" : "windowed" );
		return false;
	}

	const FVidDev_t *pDev = fvid_GetDeviceInfo( (u32)nBestDev );
	const FVidMode_t *pMode = fvid_GetModeInfo( (u32)nBestDev, (u32)nBestMode );
	_Log( "Video: %s, %dx%d, %d-bit color, %d-bit depth, %d-bit stencil, %s\n", pDev->szName,
		  pMode->nPixelsAcross, pMode->nPixelsDown, pMode->nColorBits, pMode->nDepthBits, pMode->nStencilBits,
		  (pMode->nFlags & FVID_MODEFLAG_WINDOWED) ? "windowed" : "fullscreen" );

	pWin->VidDev = *pDev;
	pWin->VidMode = *pMode;
	return true;
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

// Start-up milestones for consoles whose stdout goes nowhere visible (the PS5 app's log hook).
static void _Crumb( const char *psz ) { if( port_ConsoleLogHook ) port_ConsoleLogHook( psz ); }

static int _Main( int argc, char **argv )
{
	_Crumb( "[main] game thread started\n" );
	_nMainThreadId = GetCurrentThreadId();
	_Crumb( "[main] thread id ok\n" );
	_InstallCrashHandlers();
	_Crumb( "[main] crash handlers ok\n" );
	setvbuf( stdout, NULL, _IOLBF, 0 );
	_Crumb( "[main] platform init\n" );
	posix_PlatformInit();
	_Crumb( "[main] platform ready\n" );

	if( !_ParseArgs( argc, argv ) )
	{
		_Crumb( "[main] bad arguments\n" );
		return 2;
	}
	fmovie2_SetAudioEnabled( !_bNoAudio && !_bMute );
	FAudio_bPortMuteOutput = _bMute ? TRUE : FALSE;

	char szDiag[8];
	Fang_bPortDiag = _bPortDiag || ( GetEnvironmentVariableA( "MA_PORT_DIAG", szDiag, sizeof(szDiag) ) > 0 && szDiag[0] == '1' );

	_pLog = fopen( _szLogFile, "w" );
	if( _fExitAfterSecs > 0.0f )
	{
		// The game only exits from its menus, so timed runs (Linux sweeps, the headless PS5) end here.
		std::thread( []()
		{
			std::this_thread::sleep_for( std::chrono::milliseconds( (long long)( _fExitAfterSecs * 1000.0f ) ) );
			_Log( "Port: -exit-after %.1f s reached; exiting.\n", _fExitAfterSecs );
			_LogFlush();
			fflush( NULL );
			_exit( 0 );
		} ).detach();
	}
	if( _pLog ) setvbuf( _pLog, NULL, _IOLBF, 0 );		// line-buffered: tests stop the game with a signal
	atexit( _LogFlush );

	_Log( "Metal Arms port\n  data:   %s\n  master: %s\n  movies: %s\n", _szGameRoot, _szMasterFile, _szMovieDir );

	//////////////////////////////////////////////////////////////////////
	// Fang engine
	fang_Init();

	Fang_ConfigDefs.pFang_FcnPrintf = _FangPrintf;
	Fang_ConfigDefs.nRes_HeapBytes = (u32)( _FANG_HEAP_MB * 1024.0f * 1024.0f );
	Fang_ConfigDefs.pszFile_GameRootPathName = _szGameRoot;
	Fang_ConfigDefs.pszFile_MasterFilePathName = _szMasterFile;
	Fang_ConfigDefs.pszMovie_BasePathName = _szMovieDir;
	Fang_ConfigDefs.nAudio_MaxSoundBytes = 1024 * (36 * 1024);
	Fang_ConfigDefs.nAMem_FastAuxiliaryMemoryBytes = 8192000;	// the DX maximum: two 1 MB checkpoint streams plus data streaming
	Fang_ConfigDefs.nWorld_MaxIntersects = 3500;
	Fang_ConfigDefs.bCheckPoint_StartupSystem = TRUE;
	Fang_ConfigDefs.nText_MaxCharsPerFrame = 550;
	Fang_ConfigDefs.nText_MaxCharsPerPrintf = 190;
	Fang_ConfigDefs.nMaxParticleEmitters = 500;
	Fang_ConfigDefs.nMaxParticles = 3000;
	Fang_ConfigDefs.nMaxParticleEmitterSprites = 1000;
	// fdraw streams primitives into one dynamic VB. More space means fewer DISCARD locks
	// when 2D effects wrap it within a frame; the Fang default is only 2,048 vertices.
	Fang_ConfigDefs.nDraw_D3DVBVertexCount = 8192;
	_Log( "Dynamic draw buffer: %u vertices.\n", Fang_ConfigDefs.nDraw_D3DVBVertexCount );
	Fang_nLaunchType = FANG_LAUNCH_TYPE_STANDALONE;

	if( !fang_Startup() )
	{
		_Log( "Fang engine failed to start.\n" );
		return 1;
	}

	// Development builds default to drawing debug overlays (Gameloop_bDrawDebugInfo). On screen the
	// script monitors cover gameplay and a script error pauses the game until Jump is pressed, so
	// they are opt-in; scripts log messages and errors either way.
	Gameloop_bDrawDebugInfo = _bDebugInfo;
	Launcher_bShowDevBootMenu = _bDevMenu;

	if( !ffile_LogSetFilename( _szAssetLogFile ) )
	{
		_Log( "Could not create the Fang resource log.\n" );
		fang_Shutdown();
		return 1;
	}

	//////////////////////////////////////////////////////////////////////
	// Game loop parameters
	memset( &_GameInitParms, 0, sizeof(_GameInitParms) );

	_GameInitParms.fTargetFPS = GAMELOOP_DEFAULT_TARGET_FPS;
	_GameInitParms.bSkipLevelSelect = _szStartLevel[0] != 0 || _szMission[0] != 0 || _szCharacterMeshList[0] != 0;
	_GameInitParms.bLoadRegisteredMission = _szMission[0] != 0;
	_GameInitParms.nQuickLaunchCampaignPlayers = (u8)_nCampaignCoopPlayers;
	_GameInitParms.bPlayerDeath = TRUE;					// Match the original launcher default; campaign actors must be able to die.
	_GameInitParms.nAnimPlaybackRate = GAMELOOP_DEFAULT_ANIM_PLAYBACK;
	_GameInitParms.bViewBounds = GAMELOOP_DEFAULT_VIEW_BOUNDS;
	_GameInitParms.bShowFPS = FALSE;
	_GameInitParms.bDrawScreenSafeArea = FALSE;
	_GameInitParms.nPlatform = GAMELOOP_PLATFORM_GC;			// the retail data set is the GameCube one
	_GameInitParms.nMaxSoundMgrSounds = GAMELOOP_DEFAULT_MAX_SOUNDS;
	_GameInitParms.pszInputFilename = _szMission[0] ? _szMission : (_szStartLevel[0] ? _szStartLevel :
		(_szCharacterMeshList[0] ? _szCharacterMeshList : NULL));
	_GameInitParms.pszScreenShotDir = GAMELOOP_DEFAULT_SCREENSHOT_DIR;
	_GameInitParms.BGColorRGB.Black();
	_GameInitParms.pExitFunc = _GameloopExit;
	_GameInitParms.pMinFunc = _GameloopMinimize;
	_GameInitParms.nMemCardUsageFlags = GAMELOOP_MEMCARD_NONE;
	_GameInitParms.pszMemCardDir = NULL;
	_GameInitParms.pauInputEmulationMap = NULL;
	_GameInitParms.pszInputEmulationDevName = NULL;
	_GameInitParms.bInstallAudio = !_bNoAudio;
	_GameInitParms.bLoadWorldOnly = _szWorldOnly[0] != 0;
	_GameInitParms.bExportCharacterMeshes = _szCharacterMeshList[0] != 0;
	_GameInitParms.pszCharacterMeshList = _GameInitParms.bExportCharacterMeshes ? _szCharacterMeshList : NULL;
	if( _GameInitParms.bLoadWorldOnly )
	{
		_GameInitParms.bSkipLevelSelect = TRUE;
		_GameInitParms.pszInputFilename = _szWorldOnly;
	}
	_GameInitParms.bGovernFrameRate = FALSE;
	_GameInitParms.bDemoLaunched = FALSE;
	_GameInitParms.uTimeoutInterval = 0;

	// Display mode and resolution come from settings.ini [Display] unless the command line chose them.
	// Fullscreen without a saved resolution, and borderless always, use the desktop's.
	pcdisplay_Load();
	if( !_bModeArg )
	{
		_bFullscreen = pcdisplay_Mode() == PCDISPLAY_FULLSCREEN;
		_bBorderless = pcdisplay_Mode() == PCDISPLAY_BORDERLESS;
#if defined(__vita__)
		// The windowed modes are a fixed 4:3 list larger than the 960x544 screen (the window would
		// not fit): run fullscreen at the screen's own mode.
		_bFullscreen = true; _bBorderless = false;
#endif
	}
	const int nDesktopWidth = GetSystemMetrics( SM_CXSCREEN ), nDesktopHeight = GetSystemMetrics( SM_CYSCREEN );
	if( _bBorderless )
	{
		_nReqWidth = nDesktopWidth;
		_nReqHeight = nDesktopHeight;
	}
	else if( !_bResArg )
	{
		int nSavedWidth, nSavedHeight;
		pcdisplay_Resolution( &nSavedWidth, &nSavedHeight );
		if( nSavedWidth && nSavedHeight )
		{
			_nReqWidth = nSavedWidth;
			_nReqHeight = nSavedHeight;
		}
		else if( _bFullscreen )
		{
			_nReqWidth = nDesktopWidth;
			_nReqHeight = nDesktopHeight;
		}
	}

	FVidWin_t &Win = _GameInitParms.VidWin;
	memset( &Win, 0, sizeof(Win) );
	if( !_PickVideoMode( &Win ) )
	{
		fang_Shutdown();
		return 1;
	}
	FDX8Vid_bPortBorderless = _bBorderless ? TRUE : FALSE;
	pcdisplay_SetLaunched( _bFullscreen ? PCDISPLAY_FULLSCREEN : (_bBorderless ? PCDISPLAY_BORDERLESS : PCDISPLAY_WINDOWED),
		(int)Win.VidMode.nPixelsAcross, (int)Win.VidMode.nPixelsDown );
	if( _bBorderless )
	{
		_Log( "Video: borderless window covering the %dx%d desktop\n", nDesktopWidth, nDesktopHeight );
	}
	Win.nSwapInterval = _bNoVsync ? 0 : 1;						// vsync unless -no-vsync
	Win.fUnitFSAA = 0.0f;
	Win.hInstance = GetModuleHandle( NULL );
	Win.hWnd = 0;
	Win.nIconIDI = 0;
	Win.bAllowPowerSuspend = TRUE;
	Win.pFcnSuspend = NULL;
	// Identify test windows so concurrent instances can be monitored without confusing them with the
	// user's game session, and label whether each test has audio enabled.
	if( _szInstanceLabel[0] )
	{
		if( _bNoAudio || _bMute )
			snprintf( Win.szWindowTitle, sizeof( Win.szWindowTitle ), "Metal Arms: %.29s [TEST RUN - %s]", _szInstanceLabel, _bMute ? "MUTED" : "NO AUDIO" );
		else
			snprintf( Win.szWindowTitle, sizeof( Win.szWindowTitle ), "Metal Arms: %.29s [TEST RUN - AUDIO]", _szInstanceLabel );
	}
	else
		strcpy( Win.szWindowTitle, _bNoAudio ? "Metal Arms: Glitch in the System  [TEST RUN - NO AUDIO]" :
			( _bMute ? "Metal Arms: Glitch in the System  [TEST RUN - MUTED]" : "Metal Arms: Glitch in the System" ) );

	//////////////////////////////////////////////////////////////////////
	// Go. gameloop_Start() creates the window on this thread and runs the game on another.
	if( !gameloop_Start( &_GameInitParms ) )
	{
		_Log( "The game loop could not be started.\n" );
		fang_Shutdown();
		return 1;
	}

	// The render window belongs to this thread, so pump its messages until the game exits.
	MSG Msg;
	while( GetMessage( &Msg, NULL, 0, 0 ) > 0 )
	{
		TranslateMessage( &Msg );
		DispatchMessage( &Msg );
	}

	gameloop_End();
	fang_Shutdown();
	posix_PlatformShutdown();

	_LogFlush();
	if( _pLog ) fclose( _pLog );
	return 0;
}

// The whole program runs on a stack from the low arena (strategy A; see lowmem_posix.cpp).
namespace { struct MainArgs { int argc; char **argv; }; }
static int _MainTrampoline( void *p ) { MainArgs *a = (MainArgs *)p; return _Main( a->argc, a->argv ); }

int main( int argc, char **argv )
{
#if defined(MA_PS5) || defined(__vita__)
	// Arguments from <console root>/args.txt (whitespace separated), after the program name;
	// NAME=VALUE entries set environment variables (MA_PORT_FRAME_LOG=600, MA_PORT_VOCAB_CHECK=1, ...).
	static char szArgs[4096];
	static char *apszArgv[64];
	int nArgc = 0;
	apszArgv[nArgc++] = (char *)"ma_port";
	_Crumb( "[main] main() entered\n" );
	FILE *pf = fopen( _CONSOLE_ROOT "/args.txt", "r" );
#if defined(MA_PS5_APP)
	if( !pf ) pf = fopen( "/app0/args.txt", "r" );		// defaults shipped in the title folder
#endif
	setenv( "MA_PORT_SAVE_DIR", _CONSOLE_ROOT "/saves", 0 );	// the app folder is read-only on both consoles
	if( pf )
	{
		size_t n = fread( szArgs, 1, sizeof(szArgs) - 1, pf );
		fclose( pf );
		szArgs[n] = 0;
		for( char *p = strtok( szArgs, " \t\r\n" ); p && nArgc < 63; p = strtok( NULL, " \t\r\n" ) )
		{
			char *pEq = strchr( p, '=' );
			if( pEq && p[0] >= 'A' && p[0] <= 'Z' ) { *pEq = 0; setenv( p, pEq + 1, 1 ); continue; }	// NAME=VALUE sets an environment variable
			apszArgv[nArgc++] = p;
		}
	}
	apszArgv[nArgc] = NULL;
	argc = nArgc;
	argv = apszArgv;
	setenv( "MA_PORT_ASSERTS", "log", 0 );		// nobody can answer an assertion prompt on the console
	setvbuf( stdout, NULL, _IONBF, 0 );
	printf( "Metal Arms port (" _CONSOLE_NAME "): %d argument(s) from " _CONSOLE_ROOT "/args.txt\n", argc - 1 );
#endif
	_Crumb( "[main] starting the game thread\n" );
	MainArgs Args = { argc, argv };
	int nResult = 1;
	if( port_RunOnLowStack( _MainTrampoline, &Args, 16u << 20, &nResult ) != 0 )
	{
		fprintf( stderr, "Could not start the main thread on a low stack.\n" );
		return 1;
	}
	// End the process the way Windows does: the engine's helper threads (pad sampler, file reader,
	// audio mixer) are still running, so static destructors must not run underneath them.
	_LogFlush();
	if( _pLog ) fflush( _pLog );
	fflush( NULL );
	_exit( nResult );
}
