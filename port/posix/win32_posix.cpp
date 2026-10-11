// win32_posix.cpp - the Win32 subset declared in port/posix/include/win32_posix.h, over POSIX.
//
// Files: paths may use '\\' and any letter case (the engine was written for Windows); both are
// resolved against the real file system. Overlapped and ReadFileEx reads complete synchronously;
// ReadFileEx completion routines queue on the calling thread and run in its next alertable wait,
// as on Windows. Kernel objects (events, semaphores, mutexes, threads) share one handle type.
// Windows and messages: one fake window per CreateWindowEx, a message queue per thread, and a
// window procedure table, so fdx8vid.cpp and fdx8loop.cpp run unchanged. The platform layer posts
// input as window messages (port_PosixPostWindowMessage) and sets key state (port_PosixSetKeyDown).
#include "windows.h"
#include "Xinput.h"
#include "win32_posix_platform.h"
#include "portable/low_arena.h"
#include "posix/lowmem_posix.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#if !defined(__vita__)
	#include <fnmatch.h>
#endif
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#if defined(MA_PS5_APP)
#include <fcntl.h>
extern "C" int getdents( int fd, char *buf, int nbytes );
extern "C" void port_ConsoleLogHook( const char *psz ) __attribute__(( weak ));
#endif

#undef wcslen
#undef wcscpy

// ---------------------------------------------------------------------------------------------
// Errors and strings
// ---------------------------------------------------------------------------------------------
static thread_local DWORD t_nLastError;
extern "C" DWORD GetLastError( void ) { return t_nLastError; }
extern "C" void SetLastError( DWORD n ) { t_nLastError = n; }

static DWORD _ErrnoToWin( int e )
{
	switch( e )
	{
	case ENOENT: return ERROR_FILE_NOT_FOUND;
	case ENOTDIR: return ERROR_PATH_NOT_FOUND;
	case EACCES: case EPERM: case EROFS: return ERROR_ACCESS_DENIED;
	case EEXIST: return ERROR_ALREADY_EXISTS;
	case ENOSPC: return ERROR_DISK_FULL;
	case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
	default: return 1;		// ERROR_INVALID_FUNCTION
	}
}
static void _SetErrno( void ) { t_nLastError = _ErrnoToWin( errno ); }

static std::string _Narrow( const wchar_t *pw )
{
	std::string s;
	if( !pw ) return s;
	for( ; *pw; pw++ )
	{
		unsigned c = (unsigned short)*pw;
		if( c < 0x80 ) s += (char)c;
		else if( c < 0x800 ) { s += (char)( 0xC0 | ( c >> 6 ) ); s += (char)( 0x80 | ( c & 0x3F ) ); }
		else { s += (char)( 0xE0 | ( c >> 12 ) ); s += (char)( 0x80 | ( ( c >> 6 ) & 0x3F ) ); s += (char)( 0x80 | ( c & 0x3F ) ); }
	}
	return s;
}
static void _Widen( const char *ps, wchar_t *pw, size_t nMax )
{
	size_t n = 0;
	const unsigned char *p = (const unsigned char *)ps;
	while( *p && n + 1 < nMax )
	{
		unsigned c = *p++;
		if( c >= 0xE0 && p[0] && p[1] ) { c = ( ( c & 0x0F ) << 12 ) | ( ( p[0] & 0x3F ) << 6 ) | ( p[1] & 0x3F ); p += 2; }
		else if( c >= 0xC0 && p[0] ) { c = ( ( c & 0x1F ) << 6 ) | ( p[0] & 0x3F ); p += 1; }
		pw[n++] = (wchar_t)c;
	}
	if( nMax ) pw[n] = 0;
}

// ---------------------------------------------------------------------------------------------
// Paths: '\\' -> '/', drive letters dropped, then a case-insensitive lookup of each component that
// does not exist with the given case.
// ---------------------------------------------------------------------------------------------
static std::string _FixSlashes( const char *psz )
{
	std::string s( psz ? psz : "" );
	for( char &c : s ) if( c == '\\' ) c = '/';
	if( s.size() >= 2 && s[1] == ':' && isalpha( (unsigned char)s[0] ) ) s.erase( 0, 2 );
	return s;
}

// FindFirstFile masks: '*' and '?', case-insensitive (Win32 semantics; no fnmatch on the Vita).
static bool _WildMatch( const char *pat, const char *s )
{
	const char *star = nullptr, *ss = s;
	while( *s )
	{
		if( *pat == '?' || ( *pat && tolower( (unsigned char)*pat ) == tolower( (unsigned char)*s ) ) ) { pat++; s++; }
		else if( *pat == '*' ) { star = pat++; ss = s; }
		else if( star ) { pat = star + 1; s = ++ss; }
		else return false;
	}
	while( *pat == '*' ) pat++;
	return *pat == 0;
}

// The names in a directory ("." and ".." included). False if it cannot be opened (errno set).
static bool _ReadDirNames( const std::string &dir, std::vector<std::string> &names )
{
#if defined(MA_PS5_APP)
	// The app's libc module has its own struct dirent layout, so readdir() names come out wrong
	// here: read the kernel's records (FreeBSD 11 layout, as declared in the SDK) directly.
	const int fd = open( dir.c_str(), O_RDONLY | O_DIRECTORY );
	if( fd < 0 ) return false;
	alignas(8) char buf[8192];
	int n;
	while( ( n = getdents( fd, buf, sizeof(buf) ) ) > 0 )
	{
		for( int off = 0; off < n; )
		{
			const dirent *e = (const dirent *)( buf + off );
			if( e->d_reclen == 0 ) break;
			if( e->d_fileno ) names.push_back( std::string( e->d_name, e->d_namlen ) );
			off += e->d_reclen;
		}
	}
	close( fd );
	return true;
#else
	DIR *d = opendir( dir.c_str() );
	if( !d ) return false;
	while( dirent *e = readdir( d ) ) names.push_back( e->d_name );
	closedir( d );
	return true;
#endif
}

std::string port_PosixResolvePath( const char *pszPath, bool bForCreate )
{
	std::string s = _FixSlashes( pszPath );
	struct stat st;
	if( s.empty() || stat( s.c_str(), &st ) == 0 ) return s;

	// Walk the components, fixing case where the exact name is missing.
	std::string out;
	size_t i = 0;
	if( s[0] == '/' ) { out = "/"; i = 1; }
	while( i <= s.size() )
	{
		size_t j = s.find( '/', i );
		if( j == std::string::npos ) j = s.size();
		std::string part = s.substr( i, j - i );
		const bool bLast = ( j >= s.size() );
		if( !part.empty() )
		{
			std::string cand = out + part;
			if( stat( cand.c_str(), &st ) != 0 && part != "." && part != ".." )
			{
				std::vector<std::string> names;
				bool bFound = false;
				if( _ReadDirNames( out.empty() ? "." : out, names ) )
					for( const std::string &n : names )
						if( !strcasecmp( n.c_str(), part.c_str() ) ) { cand = out + n; bFound = true; break; }
				if( !bFound && !( bLast && bForCreate ) ) return s;		// does not exist in any case
			}
			out = cand;
			if( !bLast ) out += '/';
		}
		i = j + 1;
	}
	return out;
}

// ---------------------------------------------------------------------------------------------
// Handles
// ---------------------------------------------------------------------------------------------
namespace {

enum HandleKind { HK_FILE = 0x46494C45, HK_FIND, HK_EVENT, HK_SEMAPHORE, HK_MUTEX, HK_THREAD, HK_MODULE };

struct Handle { HandleKind nKind; explicit Handle( HandleKind k ) : nKind( k ) {} virtual ~Handle() {} };

struct FileHandle : Handle {
	int fd = -1;
	std::string path;
	FileHandle() : Handle( HK_FILE ) {}
	~FileHandle() { if( fd >= 0 ) close( fd ); }
};

struct FindHandle : Handle {
	std::vector<std::string> names;
	std::string dir;
	size_t next = 0;
	FindHandle() : Handle( HK_FIND ) {}
};

// All waitable objects use one lock and one condition variable: simple, and waits here are rare
// and short (loader threads, the pad sampler, the game/render handshake).
std::mutex g_WaitLock;
std::condition_variable g_WaitCv;

// Waitable objects are reference counted: CloseHandle drops the creator's reference and every wait in
// progress holds one, so a handle closed while another thread waits on it stays valid (as on Windows).
struct Waitable : Handle {
	std::atomic<int> nRefs{ 1 };
	explicit Waitable( HandleKind k ) : Handle( k ) {}
	void Ref() { ++nRefs; }
	void Unref() { if( --nRefs == 0 ) delete this; }
	virtual bool IsSignaled() = 0;		// g_WaitLock held
	virtual void Acquire() {}			// g_WaitLock held; consume the signal (auto-reset, semaphore, mutex)
};

struct EventHandle : Waitable {
	bool bManual, bSet;
	EventHandle( bool m, bool s ) : Waitable( HK_EVENT ), bManual( m ), bSet( s ) {}
	bool IsSignaled() override { return bSet; }
	void Acquire() override { if( !bManual ) bSet = false; }
};

struct SemaphoreHandle : Waitable {
	LONG nCount, nMax;
	SemaphoreHandle( LONG c, LONG m ) : Waitable( HK_SEMAPHORE ), nCount( c ), nMax( m ) {}
	bool IsSignaled() override { return nCount > 0; }
	void Acquire() override { nCount--; }
};

struct MutexHandle : Waitable {
	std::thread::id owner;
	int nDepth = 0;
	MutexHandle() : Waitable( HK_MUTEX ) {}
	bool IsSignaled() override { return nDepth == 0 || owner == std::this_thread::get_id(); }
	void Acquire() override { owner = std::this_thread::get_id(); nDepth++; }
};

struct ThreadHandle : Waitable {
	pthread_t th;
	bool bStarted = false, bDone = false, bGate = false;
	DWORD nExitCode = STILL_ACTIVE;
	DWORD nId = 0;
	LPTHREAD_START_ROUTINE pfn = nullptr;
	LPVOID pArg = nullptr;
	ThreadHandle() : Waitable( HK_THREAD ) { nRefs = 2; }		// the creator's handle + the running thread
	bool IsSignaled() override { return bDone; }
};

struct ModuleHandle : Handle {
	std::string name;
	ModuleHandle() : Handle( HK_MODULE ) {}
};

template<class T> T *_As( HANDLE h, HandleKind k )
{
	if( !h || h == INVALID_HANDLE_VALUE ) return nullptr;
	Handle *p = (Handle *)h;
	return p->nKind == k ? (T *)p : nullptr;
}

// Per-thread queue of ReadFileEx completions ("APCs").
struct Apc { LPOVERLAPPED_COMPLETION_ROUTINE pfn; DWORD nError, nBytes; LPOVERLAPPED pOv; };
thread_local std::deque<Apc> t_Apcs;

bool _RunApcs( void )
{
	bool bAny = false;
	while( !t_Apcs.empty() )
	{
		Apc a = t_Apcs.front();
		t_Apcs.pop_front();
		a.pfn( a.nError, a.nBytes, a.pOv );
		bAny = true;
	}
	return bAny;
}

std::atomic<DWORD> g_nNextThreadId{ 1000 };
thread_local DWORD t_nThreadId;

} // namespace

extern "C" DWORD GetCurrentThreadId( void )
{
	if( !t_nThreadId ) t_nThreadId = g_nNextThreadId++;
	return t_nThreadId;
}
extern "C" DWORD GetCurrentProcessId( void ) { return (DWORD)getpid(); }

extern "C" BOOL CloseHandle( HANDLE h )
{
	if( !h || h == INVALID_HANDLE_VALUE ) { t_nLastError = ERROR_INVALID_HANDLE; return FALSE; }
	Handle *p = (Handle *)h;
	if( p->nKind == HK_THREAD )
	{
		ThreadHandle *t = (ThreadHandle *)p;
		if( !t->bStarted )		// never resumed: let it run to completion so its resources are freed
		{
			std::lock_guard<std::mutex> g( g_WaitLock );
			t->bGate = true;
			g_WaitCv.notify_all();
		}
		t->Unref();
		return TRUE;
	}
	if( p->nKind == HK_EVENT || p->nKind == HK_SEMAPHORE || p->nKind == HK_MUTEX ) { ( (Waitable *)p )->Unref(); return TRUE; }
	delete p;
	return TRUE;
}

// ---------------------------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------------------------
#if defined(MA_PS5_APP)
// The PS5 app: the time-stamp counter, read through the kernel library (clock_gettime here goes
// through the app's own libc module; see _CheckClocks in the platform backend's log).
extern "C" uint64_t sceKernelReadTsc( void );
extern "C" uint64_t sceKernelGetTscFrequency( void );
static uint64_t _NowNs( void )
{
	static const uint64_t s_nFreq = sceKernelGetTscFrequency();
	static const uint64_t s_nStart = sceKernelReadTsc();
	const uint64_t t = sceKernelReadTsc() - s_nStart;
	return ( t / s_nFreq ) * 1000000000ull + ( t % s_nFreq ) * 1000000000ull / s_nFreq;
}
extern "C" uint64_t port_Ps5LibcMonotonicNs( void )
{
	timespec ts;
	clock_gettime( CLOCK_MONOTONIC, &ts );
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
extern "C" uint64_t port_Ps5TscNs( void ) { return _NowNs(); }
#else
static uint64_t _NowNs( void )
{
	timespec ts;
	clock_gettime( CLOCK_MONOTONIC, &ts );
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#endif
extern "C" DWORD GetTickCount( void ) { return (DWORD)( _NowNs() / 1000000ull ); }
extern "C" ULONGLONG GetTickCount64( void ) { return _NowNs() / 1000000ull; }
extern "C" BOOL QueryPerformanceCounter( LARGE_INTEGER *p ) { p->QuadPart = (LONGLONG)_NowNs(); return TRUE; }
extern "C" BOOL QueryPerformanceFrequency( LARGE_INTEGER *p ) { p->QuadPart = 1000000000ll; return TRUE; }
#if defined(__vita__)
// The Vita: threads of equal priority are not time-sliced, so Sleep must really give up the CPU;
// sceKernelDelayThread does (Sleep(0) included).
extern "C" int sceKernelDelayThread( unsigned int usec );
#endif
extern "C" void Sleep( DWORD n )
{
#if defined(__vita__)
	sceKernelDelayThread( n ? n * 1000u : 100u );		// Sleep(0): give the CPU to another thread
#else
	if( n == 0 ) { sched_yield(); return; }
	std::this_thread::sleep_for( std::chrono::milliseconds( n ) );
#endif
}

// Waits on cv for at most nMs (spurious wakeups allowed: callers re-check their condition).
static void _TimedWait( std::condition_variable &cv, std::unique_lock<std::mutex> &lk, unsigned nMs )
{
	cv.wait_for( lk, std::chrono::milliseconds( nMs ) );
}
extern "C" DWORD SleepEx( DWORD n, BOOL bAlertable )
{
	if( bAlertable && _RunApcs() ) return WAIT_IO_COMPLETION;
	Sleep( n );
	if( bAlertable && _RunApcs() ) return WAIT_IO_COMPLETION;
	return 0;
}

static void _ToSystemTime( time_t t, long nMs, bool bLocal, LPSYSTEMTIME p )
{
	struct tm tmv;
	if( bLocal ) localtime_r( &t, &tmv ); else gmtime_r( &t, &tmv );
	p->wYear = (WORD)( tmv.tm_year + 1900 ); p->wMonth = (WORD)( tmv.tm_mon + 1 ); p->wDayOfWeek = (WORD)tmv.tm_wday;
	p->wDay = (WORD)tmv.tm_mday; p->wHour = (WORD)tmv.tm_hour; p->wMinute = (WORD)tmv.tm_min; p->wSecond = (WORD)tmv.tm_sec;
	p->wMilliseconds = (WORD)nMs;
}
extern "C" void GetLocalTime( LPSYSTEMTIME p ) { timeval tv; gettimeofday( &tv, NULL ); _ToSystemTime( tv.tv_sec, tv.tv_usec / 1000, true, p ); }
extern "C" void GetSystemTime( LPSYSTEMTIME p ) { timeval tv; gettimeofday( &tv, NULL ); _ToSystemTime( tv.tv_sec, tv.tv_usec / 1000, false, p ); }

// FILETIME: 100 ns units since 1601-01-01.
static const uint64_t _EPOCH_DIFF_100NS = 116444736000000000ull;
static FILETIME _ToFileTime( time_t t, long nNs )
{
	uint64_t v = (uint64_t)t * 10000000ull + (uint64_t)nNs / 100ull + _EPOCH_DIFF_100NS;
	FILETIME ft = { (DWORD)v, (DWORD)( v >> 32 ) };
	return ft;
}
extern "C" BOOL FileTimeToSystemTime( const FILETIME *pft, LPSYSTEMTIME p )
{
	uint64_t v = ( (uint64_t)pft->dwHighDateTime << 32 ) | pft->dwLowDateTime;
	if( v < _EPOCH_DIFF_100NS ) return FALSE;
	v -= _EPOCH_DIFF_100NS;
	_ToSystemTime( (time_t)( v / 10000000ull ), (long)( ( v / 10000ull ) % 1000ull ), false, p );
	return TRUE;
}
// File times from struct stat (newlib's has whole seconds only).
#if defined(__vita__)
	#define _MTime( st ) ( (st).st_mtime )
	#define _MTimeNs( st ) 0l
	#define _ATime( st ) ( (st).st_atime )
	#define _ATimeNs( st ) 0l
#else
	#define _MTime( st ) ( (st).st_mtim.tv_sec )
	#define _MTimeNs( st ) ( (long)(st).st_mtim.tv_nsec )
	#define _ATime( st ) ( (st).st_atim.tv_sec )
	#define _ATimeNs( st ) ( (long)(st).st_atim.tv_nsec )
#endif

#if defined(__vita__)
// newlib has no timegm: seconds since 1970 for a UTC calendar date (days-from-civil).
static time_t timegm( const struct tm *t )
{
	long y = t->tm_year + 1900, m = t->tm_mon + 1;
	y -= m <= 2;
	const long era = ( y >= 0 ? y : y - 399 ) / 400;
	const long yoe = y - era * 400, doy = ( 153 * ( m + ( m > 2 ? -3 : 9 ) ) + 2 ) / 5 + t->tm_mday - 1;
	const long days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
	return (time_t)( days * 86400 + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec );
}
#endif
extern "C" BOOL SystemTimeToFileTime( const SYSTEMTIME *p, LPFILETIME pft )
{
	struct tm tmv = {};
	tmv.tm_year = p->wYear - 1900; tmv.tm_mon = p->wMonth - 1; tmv.tm_mday = p->wDay;
	tmv.tm_hour = p->wHour; tmv.tm_min = p->wMinute; tmv.tm_sec = p->wSecond;
	*pft = _ToFileTime( timegm( &tmv ), (long)p->wMilliseconds * 1000000l );
	return TRUE;
}

// ---------------------------------------------------------------------------------------------
// Process, environment, debug output
// ---------------------------------------------------------------------------------------------
extern "C" void OutputDebugStringA( LPCSTR ) {}

extern "C" DWORD GetEnvironmentVariableA( LPCSTR pszName, LPSTR pszBuf, DWORD nSize )
{
	const char *v = getenv( pszName );
	if( !v ) { t_nLastError = 203; return 0; }		// ERROR_ENVVAR_NOT_FOUND
	DWORD n = (DWORD)strlen( v );
	if( !pszBuf || nSize <= n ) return n + 1;
	memcpy( pszBuf, v, n + 1 );
	return n;
}
extern "C" DWORD GetEnvironmentVariableW( LPCWSTR pszName, LPWSTR pszBuf, DWORD nSize )
{
	const char *v = getenv( _Narrow( pszName ).c_str() );
	if( !v ) { t_nLastError = 203; return 0; }
	DWORD n = (DWORD)strlen( v );
	if( !pszBuf || nSize <= n ) return n + 1;
	_Widen( v, pszBuf, nSize );
	return n;
}
extern "C" BOOL SetEnvironmentVariableA( LPCSTR pszName, LPCSTR pszValue )
{
	return ( pszValue ? setenv( pszName, pszValue, 1 ) : unsetenv( pszName ) ) == 0;
}
extern "C" HKL GetKeyboardLayout( DWORD ) { return (HKL)(uintptr_t)0x04090409; }	// en-US
extern "C" int MessageBoxA( HWND, LPCSTR pszText, LPCSTR pszCaption, UINT )
{
	fprintf( stderr, "\n*** %s: %s\n", pszCaption ? pszCaption : "Message", pszText ? pszText : "" );
	return IDOK;
}
extern "C" void ExitProcess( UINT nCode ) { fflush( NULL ); _exit( (int)nCode ); }
extern "C" DWORD GetModuleFileNameA( HMODULE, LPSTR pszBuf, DWORD nSize )
{
#if defined(__vita__)
	ssize_t n = snprintf( pszBuf, nSize, "app0:eboot.bin" );
	if( n >= (ssize_t)nSize ) n = nSize ? (ssize_t)nSize - 1 : 0;
#else
	ssize_t n = readlink( "/proc/self/exe", pszBuf, nSize ? nSize - 1 : 0 );
#endif
	if( n < 0 ) { if( nSize ) pszBuf[0] = 0; return 0; }
	pszBuf[n] = 0;
	return (DWORD)n;
}
extern "C" DWORD GetCurrentDirectoryA( DWORD nBuf, LPSTR pszBuf )
{
	char sz[4096];
	if( !getcwd( sz, sizeof(sz) ) ) return 0;
	DWORD n = (DWORD)strlen( sz );
	if( nBuf <= n ) return n + 1;
	memcpy( pszBuf, sz, n + 1 );
	return n;
}
extern "C" BOOL SetCurrentDirectoryA( LPCSTR psz ) { return chdir( port_PosixResolvePath( psz, false ).c_str() ) == 0; }
extern "C" void GlobalMemoryStatus( MEMORYSTATUS_PORT *p )
{
	memset( p, 0, sizeof(*p) );
	p->dwLength = sizeof(*p);
#if defined(_SC_PHYS_PAGES) && defined(_SC_AVPHYS_PAGES)
	long nPages = sysconf( _SC_PHYS_PAGES ), nAvail = sysconf( _SC_AVPHYS_PAGES ), nPage = sysconf( _SC_PAGESIZE );
#else
	long nPages = 1l << 18, nAvail = 1l << 18, nPage = 4096;		// report 1 GB
#endif
	p->dwTotalPhys = (SIZE_T)nPages * (SIZE_T)nPage;
	p->dwAvailPhys = (SIZE_T)nAvail * (SIZE_T)nPage;
	p->dwTotalVirtual = p->dwAvailVirtual = (SIZE_T)2 << 30;
}

extern "C" LONG InterlockedIncrement( volatile LONG *p ) { return __atomic_add_fetch( p, 1, __ATOMIC_SEQ_CST ); }
extern "C" LONG InterlockedDecrement( volatile LONG *p ) { return __atomic_sub_fetch( p, 1, __ATOMIC_SEQ_CST ); }
extern "C" LONG InterlockedExchange( volatile LONG *p, LONG v ) { return __atomic_exchange_n( p, v, __ATOMIC_SEQ_CST ); }
extern "C" LONG InterlockedExchangeAdd( volatile LONG *p, LONG v ) { return __atomic_fetch_add( p, v, __ATOMIC_SEQ_CST ); }
extern "C" LONG InterlockedCompareExchange( volatile LONG *p, LONG v, LONG cmp )
{
	__atomic_compare_exchange_n( p, &cmp, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST );
	return cmp;
}

// ---------------------------------------------------------------------------------------------
// Critical sections, events, semaphores, mutexes, waits
// ---------------------------------------------------------------------------------------------
extern "C" void InitializeCriticalSection( LPCRITICAL_SECTION p ) { p->pImpl = new std::recursive_mutex; }
extern "C" void DeleteCriticalSection( LPCRITICAL_SECTION p ) { delete (std::recursive_mutex *)p->pImpl; p->pImpl = nullptr; }
extern "C" void EnterCriticalSection( LPCRITICAL_SECTION p ) { ( (std::recursive_mutex *)p->pImpl )->lock(); }
extern "C" void LeaveCriticalSection( LPCRITICAL_SECTION p ) { ( (std::recursive_mutex *)p->pImpl )->unlock(); }
extern "C" BOOL TryEnterCriticalSection( LPCRITICAL_SECTION p ) { return ( (std::recursive_mutex *)p->pImpl )->try_lock(); }

extern "C" HANDLE CreateEventA( LPSECURITY_ATTRIBUTES, BOOL bManual, BOOL bInitial, LPCSTR ) { return new EventHandle( !!bManual, !!bInitial ); }
extern "C" BOOL SetEvent( HANDLE h )
{
	EventHandle *e = _As<EventHandle>( h, HK_EVENT );
	if( !e ) return FALSE;
	std::lock_guard<std::mutex> g( g_WaitLock );
	e->bSet = true;
	g_WaitCv.notify_all();
	return TRUE;
}
extern "C" BOOL ResetEvent( HANDLE h )
{
	EventHandle *e = _As<EventHandle>( h, HK_EVENT );
	if( !e ) return FALSE;
	std::lock_guard<std::mutex> g( g_WaitLock );
	e->bSet = false;
	return TRUE;
}
extern "C" HANDLE CreateSemaphoreA( LPSECURITY_ATTRIBUTES, LONG nInitial, LONG nMax, LPCSTR ) { return new SemaphoreHandle( nInitial, nMax ); }
extern "C" BOOL ReleaseSemaphore( HANDLE h, LONG nRelease, LPLONG pnPrev )
{
	SemaphoreHandle *s = _As<SemaphoreHandle>( h, HK_SEMAPHORE );
	if( !s ) return FALSE;
	std::lock_guard<std::mutex> g( g_WaitLock );
	if( pnPrev ) *pnPrev = s->nCount;
	if( s->nCount + nRelease > s->nMax ) return FALSE;
	s->nCount += nRelease;
	g_WaitCv.notify_all();
	return TRUE;
}
extern "C" HANDLE CreateMutexA( LPSECURITY_ATTRIBUTES, BOOL bInitialOwner, LPCSTR )
{
	MutexHandle *m = new MutexHandle;
	if( bInitialOwner ) { m->owner = std::this_thread::get_id(); m->nDepth = 1; }
	return m;
}
extern "C" BOOL ReleaseMutex( HANDLE h )
{
	MutexHandle *m = _As<MutexHandle>( h, HK_MUTEX );
	if( !m ) return FALSE;
	std::lock_guard<std::mutex> g( g_WaitLock );
	if( m->nDepth == 0 || m->owner != std::this_thread::get_id() ) return FALSE;
	if( --m->nDepth == 0 ) { m->owner = std::thread::id(); g_WaitCv.notify_all(); }
	return TRUE;
}

static Waitable *_AsWaitable( HANDLE h )
{
	if( !h || h == INVALID_HANDLE_VALUE ) return nullptr;
	Handle *p = (Handle *)h;
	switch( p->nKind ) { case HK_EVENT: case HK_SEMAPHORE: case HK_MUTEX: case HK_THREAD: return (Waitable *)p; default: return nullptr; }
}

extern "C" DWORD WaitForMultipleObjectsEx( DWORD nCount, const HANDLE *ph, BOOL bAll, DWORD nMs, BOOL bAlertable )
{
	if( bAlertable && _RunApcs() ) return WAIT_IO_COMPLETION;
	std::vector<Waitable *> w( nCount );
	for( DWORD i = 0; i < nCount; i++ ) { w[i] = _AsWaitable( ph[i] ); if( !w[i] ) { t_nLastError = ERROR_INVALID_HANDLE; return WAIT_FAILED; } }
	for( auto *p : w ) p->Ref();
	struct Unrefs { std::vector<Waitable *> &v; ~Unrefs() { for( auto *p : v ) p->Unref(); } } unrefs{ w };
	auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds( nMs == INFINITE ? 0 : nMs );
	std::unique_lock<std::mutex> lk( g_WaitLock );
	for( ;; )
	{
		if( bAll )
		{
			bool bReady = true;
			for( auto *p : w ) bReady = bReady && p->IsSignaled();
			if( bReady ) { for( auto *p : w ) p->Acquire(); return WAIT_OBJECT_0; }
		}
		else
		{
			for( DWORD i = 0; i < nCount; i++ ) if( w[i]->IsSignaled() ) { w[i]->Acquire(); return WAIT_OBJECT_0 + i; }
		}
		if( nMs == 0 ) return WAIT_TIMEOUT;
		if( bAlertable && !t_Apcs.empty() ) { lk.unlock(); _RunApcs(); return WAIT_IO_COMPLETION; }
		if( nMs == INFINITE ) _TimedWait( g_WaitCv, lk, 50 );
		else
		{
			const auto now = std::chrono::steady_clock::now();
			if( now < deadline )
			{
				const long long nLeft = std::chrono::duration_cast<std::chrono::milliseconds>( deadline - now ).count();
				_TimedWait( g_WaitCv, lk, (unsigned)( nLeft < 1 ? 1 : nLeft ) );
				continue;
			}

			for( DWORD i = 0; i < nCount; i++ ) if( !bAll && w[i]->IsSignaled() ) { w[i]->Acquire(); return WAIT_OBJECT_0 + i; }
			return WAIT_TIMEOUT;
		}
	}
}
extern "C" DWORD WaitForMultipleObjects( DWORD nCount, const HANDLE *ph, BOOL bAll, DWORD nMs ) { return WaitForMultipleObjectsEx( nCount, ph, bAll, nMs, FALSE ); }
extern "C" DWORD WaitForSingleObjectEx( HANDLE h, DWORD nMs, BOOL bAlertable ) { return WaitForMultipleObjectsEx( 1, &h, FALSE, nMs, bAlertable ); }
extern "C" DWORD WaitForSingleObject( HANDLE h, DWORD nMs ) { return WaitForMultipleObjectsEx( 1, &h, FALSE, nMs, FALSE ); }

// ---------------------------------------------------------------------------------------------
// Threads
// ---------------------------------------------------------------------------------------------
#if defined(__vita__)
extern "C" void port_VitaWatchThread( const char *pszName );		// platform_vita.cpp
#endif
// PS5 app: a thread that ends crashes the process (the system's thread-exit path jumps into the
// libc module's non-executable header, SYSTEM_XO_VIOLATION). Finished threads park instead.
static void _ParkFinishedThread( void )
{
#if defined(MA_PS5_APP)
	for( ;; ) sleep( 3600 );
#endif
}

static void *_ThreadMain( void *p )
{
	ThreadHandle *t = (ThreadHandle *)p;
	t_nThreadId = t->nId;
#if defined(__vita__)
	{ char sz[32]; snprintf( sz, sizeof(sz), "w%u@%+ld", t->nId, (long)( (char *)t->pfn - (char *)&CreateThread ) ); port_VitaWatchThread( sz ); }
#endif
	{
		std::unique_lock<std::mutex> lk( g_WaitLock );
		g_WaitCv.wait( lk, [t] { return t->bGate; } );
	}
	DWORD nCode = t->pfn( t->pArg );
	{
		std::lock_guard<std::mutex> g( g_WaitLock );
		t->nExitCode = nCode;
		t->bDone = true;
		g_WaitCv.notify_all();
	}
	t->Unref();
	_ParkFinishedThread();
	return nullptr;
}

extern "C" HANDLE CreateThread( LPSECURITY_ATTRIBUTES, SIZE_T nStack, LPTHREAD_START_ROUTINE pfn, LPVOID pArg, DWORD nFlags, LPDWORD pnId )
{
	ThreadHandle *t = new ThreadHandle;
	t->pfn = pfn;
	t->pArg = pArg;
	t->nId = g_nNextThreadId++;
	t->bGate = !( nFlags & CREATE_SUSPENDED );
	t->bStarted = t->bGate;
	pthread_attr_t a;
	pthread_attr_init( &a );
	pthread_attr_setdetachstate( &a, PTHREAD_CREATE_DETACHED );
	size_t nWant = nStack ? nStack : ( 1u << 20 );
	if( nWant < ( 1u << 20 ) ) nWant = 1u << 20;		// Windows commits stacks lazily; be generous
	nWant = ( nWant + 16383 ) & ~(size_t)16383;
	// Strategy A: the stack comes from the low arena, so locals whose address the engine keeps in a
	// 32-bit field stay valid. (Kept for the life of the process: threads here are few and long-lived.)
#if defined(__vita__)
	void *pStack = nullptr;		// 32-bit: any stack will do
	// vitaGL compiles shaders at run time (SceShaccCg) on whichever thread draws, and the compiler
	// needs a deep stack: give every thread 8 MB.
	if( nWant < ( 8u << 20 ) ) nWant = 8u << 20;
	pthread_attr_setstacksize( &a, nWant );
#else
	void *pStack = port_AllocLowStack( nWant );
	if( pStack ) pthread_attr_setstack( &a, pStack, nWant );
	else pthread_attr_setstacksize( &a, nWant );
#endif
	const int rc = pthread_create( &t->th, &a, _ThreadMain, t );
	pthread_attr_destroy( &a );
	if( rc ) { delete t; t_nLastError = ERROR_NOT_ENOUGH_MEMORY; return NULL; }
	if( pnId ) *pnId = t->nId;
	if( getenv( "MA_PORT_THREAD_LOG" ) ) fprintf( stderr, "[thread %u] start %p arg %p stack %p+%zu\n", t->nId, (void *)pfn, pArg, pStack, nWant );
	return t;
}
extern "C" DWORD ResumeThread( HANDLE h )
{
	ThreadHandle *t = _As<ThreadHandle>( h, HK_THREAD );
	if( !t ) return (DWORD)-1;
	std::lock_guard<std::mutex> g( g_WaitLock );
	DWORD nPrev = t->bGate ? 0 : 1;
	t->bGate = t->bStarted = true;
	g_WaitCv.notify_all();
	return nPrev;
}
extern "C" DWORD SuspendThread( HANDLE ) { return (DWORD)-1; }		// not supported (diagnostics only)
extern "C" BOOL SetThreadPriority( HANDLE, int ) { return TRUE; }
extern "C" BOOL GetExitCodeThread( HANDLE h, LPDWORD pn )
{
	ThreadHandle *t = _As<ThreadHandle>( h, HK_THREAD );
	if( !t ) return FALSE;
	std::lock_guard<std::mutex> g( g_WaitLock );
	*pn = t->nExitCode;
	return TRUE;
}

// process.h
namespace { struct BeginThreadArgs { unsigned (*pfn)( void * ); void *pArg; }; }
static DWORD WINAPI _BeginThreadTrampoline( LPVOID p )
{
	BeginThreadArgs a = *(BeginThreadArgs *)p;
	delete (BeginThreadArgs *)p;
	return a.pfn( a.pArg );
}
extern "C" uintptr_t _beginthreadex( void *, unsigned nStack, unsigned (*pfn)( void * ), void *pArg, unsigned nFlags, unsigned *pnId )
{
	BeginThreadArgs *a = new BeginThreadArgs{ pfn, pArg };
	DWORD nId = 0;
	HANDLE h = CreateThread( NULL, nStack, _BeginThreadTrampoline, a, nFlags, &nId );
	if( !h ) { delete a; return 0; }
	if( pnId ) *pnId = nId;
	return (uintptr_t)h;
}
extern "C" void _endthreadex( unsigned nCode ) { _ParkFinishedThread(); pthread_exit( (void *)(uintptr_t)nCode ); }

// ---------------------------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------------------------
extern "C" HANDLE CreateFileA( LPCSTR pszName, DWORD nAccess, DWORD, LPSECURITY_ATTRIBUTES, DWORD nCreation, DWORD, HANDLE )
{
	const bool bWrite = !!( nAccess & GENERIC_WRITE ), bRead = !!( nAccess & GENERIC_READ ) || !bWrite;
	int nFlags = ( bRead && bWrite ) ? O_RDWR : ( bWrite ? O_WRONLY : O_RDONLY );
	switch( nCreation )
	{
	case CREATE_NEW: nFlags |= O_CREAT | O_EXCL; break;
	case CREATE_ALWAYS: nFlags |= O_CREAT | O_TRUNC; break;
	case OPEN_ALWAYS: nFlags |= O_CREAT; break;
	case TRUNCATE_EXISTING: nFlags |= O_TRUNC; break;
	default: break;		// OPEN_EXISTING
	}
	const std::string path = port_PosixResolvePath( pszName, !!( nFlags & O_CREAT ) );
	struct stat st;
	const bool bExisted = stat( path.c_str(), &st ) == 0;
	if( bExisted && S_ISDIR( st.st_mode ) ) { t_nLastError = ERROR_ACCESS_DENIED; return INVALID_HANDLE_VALUE; }
	int fd = open( path.c_str(), nFlags | O_CLOEXEC, 0644 );
	if( fd < 0 ) { _SetErrno(); if( errno == EEXIST ) t_nLastError = ERROR_FILE_EXISTS; return INVALID_HANDLE_VALUE; }
	FileHandle *f = new FileHandle;
	f->fd = fd;
	f->path = path;
	// Windows reports ERROR_ALREADY_EXISTS on success for CREATE_ALWAYS / OPEN_ALWAYS of an existing file.
	t_nLastError = ( bExisted && ( nCreation == CREATE_ALWAYS || nCreation == OPEN_ALWAYS ) ) ? ERROR_ALREADY_EXISTS : 0;
	return f;
}
extern "C" HANDLE CreateFileW( LPCWSTR pszName, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES p, DWORD c, DWORD f, HANDLE t )
{
	return CreateFileA( _Narrow( pszName ).c_str(), a, s, p, c, f, t );
}

static BOOL _ReadAt( FileHandle *f, LPVOID pBuf, DWORD nBytes, LPDWORD pnRead, LPOVERLAPPED pOv )
{
	ssize_t n;
	if( pOv )
	{
		off_t nOff = (off_t)( ( (uint64_t)pOv->OffsetHigh << 32 ) | pOv->Offset );
		size_t nDone = 0;
		do { n = pread( f->fd, (char *)pBuf + nDone, nBytes - nDone, nOff + (off_t)nDone ); if( n > 0 ) nDone += (size_t)n; } while( n > 0 && nDone < nBytes );
		if( n < 0 ) { _SetErrno(); pOv->Internal = t_nLastError; return FALSE; }
		pOv->Internal = 0;
		pOv->InternalHigh = nDone;
		if( pnRead ) *pnRead = (DWORD)nDone;
		if( pOv->hEvent && _AsWaitable( pOv->hEvent ) ) SetEvent( pOv->hEvent );
		if( nDone == 0 && nBytes ) { t_nLastError = ERROR_HANDLE_EOF; return FALSE; }
		return TRUE;
	}
	size_t nDone = 0;
	do { n = read( f->fd, (char *)pBuf + nDone, nBytes - nDone ); if( n > 0 ) nDone += (size_t)n; } while( n > 0 && nDone < nBytes );
	if( n < 0 ) { _SetErrno(); return FALSE; }
	if( pnRead ) *pnRead = (DWORD)nDone;
	return TRUE;
}

extern "C" BOOL ReadFile( HANDLE h, LPVOID pBuf, DWORD nBytes, LPDWORD pnRead, LPOVERLAPPED pOv )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	if( !f ) { t_nLastError = ERROR_INVALID_HANDLE; return FALSE; }
	return _ReadAt( f, pBuf, nBytes, pnRead, pOv );
}
extern "C" BOOL ReadFileEx( HANDLE h, LPVOID pBuf, DWORD nBytes, LPOVERLAPPED pOv, LPOVERLAPPED_COMPLETION_ROUTINE pfn )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	if( !f || !pOv ) { t_nLastError = ERROR_INVALID_HANDLE; return FALSE; }
	HANDLE hSavedEvent = pOv->hEvent;		// ReadFileEx leaves hEvent to the caller (fdx8file keeps an index there)
	pOv->hEvent = NULL;
	DWORD nRead = 0;
	BOOL bOk = _ReadAt( f, pBuf, nBytes, &nRead, pOv );
	pOv->hEvent = hSavedEvent;
	if( !bOk && t_nLastError != ERROR_HANDLE_EOF ) return FALSE;
	t_Apcs.push_back( Apc{ pfn, bOk ? 0u : (DWORD)ERROR_HANDLE_EOF, nRead, pOv } );
	t_nLastError = 0;
	return TRUE;
}
extern "C" BOOL GetOverlappedResult( HANDLE, LPOVERLAPPED pOv, LPDWORD pnBytes, BOOL )
{
	if( pnBytes ) *pnBytes = (DWORD)pOv->InternalHigh;
	return pOv->Internal == 0;
}
extern "C" BOOL CancelIo( HANDLE ) { return TRUE; }

extern "C" BOOL WriteFile( HANDLE h, LPCVOID pBuf, DWORD nBytes, LPDWORD pnWritten, LPOVERLAPPED pOv )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	if( !f ) { t_nLastError = ERROR_INVALID_HANDLE; return FALSE; }
	size_t nDone = 0;
	ssize_t n;
	off_t nOff = pOv ? (off_t)( ( (uint64_t)pOv->OffsetHigh << 32 ) | pOv->Offset ) : 0;
	do
	{
		n = pOv ? pwrite( f->fd, (const char *)pBuf + nDone, nBytes - nDone, nOff + (off_t)nDone )
				: write( f->fd, (const char *)pBuf + nDone, nBytes - nDone );
		if( n > 0 ) nDone += (size_t)n;
	} while( n > 0 && nDone < nBytes );
	if( pnWritten ) *pnWritten = (DWORD)nDone;
	if( n < 0 ) { _SetErrno(); return FALSE; }
	if( pOv ) { pOv->Internal = 0; pOv->InternalHigh = nDone; if( pOv->hEvent && _AsWaitable( pOv->hEvent ) ) SetEvent( pOv->hEvent ); }
	return TRUE;
}
extern "C" DWORD SetFilePointer( HANDLE h, LONG nDist, PLONG pnHigh, DWORD nMethod )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	if( !f ) { t_nLastError = ERROR_INVALID_HANDLE; return INVALID_SET_FILE_POINTER; }
	int64_t d = pnHigh ? (int64_t)( ( (uint64_t)(uint32_t)*pnHigh << 32 ) | (uint32_t)nDist ) : (int64_t)nDist;
	off_t r = lseek( f->fd, (off_t)d, nMethod == FILE_BEGIN ? SEEK_SET : ( nMethod == FILE_CURRENT ? SEEK_CUR : SEEK_END ) );
	if( r < 0 ) { _SetErrno(); return INVALID_SET_FILE_POINTER; }
	if( pnHigh ) *pnHigh = (LONG)( (uint64_t)r >> 32 );
	t_nLastError = 0;
	return (DWORD)r;
}
extern "C" BOOL SetFilePointerEx( HANDLE h, LARGE_INTEGER nDist, LARGE_INTEGER *pnNew, DWORD nMethod )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	if( !f ) return FALSE;
	off_t r = lseek( f->fd, (off_t)nDist.QuadPart, nMethod == FILE_BEGIN ? SEEK_SET : ( nMethod == FILE_CURRENT ? SEEK_CUR : SEEK_END ) );
	if( r < 0 ) { _SetErrno(); return FALSE; }
	if( pnNew ) pnNew->QuadPart = r;
	return TRUE;
}
extern "C" DWORD GetFileSize( HANDLE h, LPDWORD pnHigh )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	struct stat st;
	if( !f || fstat( f->fd, &st ) ) { t_nLastError = ERROR_INVALID_HANDLE; return INVALID_FILE_SIZE; }
	if( pnHigh ) *pnHigh = (DWORD)( (uint64_t)st.st_size >> 32 );
	return (DWORD)st.st_size;
}
extern "C" BOOL GetFileSizeEx( HANDLE h, LARGE_INTEGER *p )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	struct stat st;
	if( !f || fstat( f->fd, &st ) ) return FALSE;
	p->QuadPart = st.st_size;
	return TRUE;
}
extern "C" BOOL SetEndOfFile( HANDLE h )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	if( !f ) return FALSE;
	off_t cur = lseek( f->fd, 0, SEEK_CUR );
	return cur >= 0 && ftruncate( f->fd, cur ) == 0;
}
extern "C" BOOL FlushFileBuffers( HANDLE h )
{
	FileHandle *f = _As<FileHandle>( h, HK_FILE );
	return f && fsync( f->fd ) == 0;
}

extern "C" BOOL DeleteFileA( LPCSTR psz ) { if( unlink( port_PosixResolvePath( psz, false ).c_str() ) ) { _SetErrno(); return FALSE; } return TRUE; }
extern "C" BOOL DeleteFileW( LPCWSTR psz ) { return DeleteFileA( _Narrow( psz ).c_str() ); }
extern "C" BOOL CopyFileA( LPCSTR pszFrom, LPCSTR pszTo, BOOL bFailIfExists )
{
	const std::string from = port_PosixResolvePath( pszFrom, false ), to = port_PosixResolvePath( pszTo, true );
	int in = open( from.c_str(), O_RDONLY | O_CLOEXEC );
	if( in < 0 ) { _SetErrno(); return FALSE; }
	int out = open( to.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | ( bFailIfExists ? O_EXCL : 0 ), 0644 );
	if( out < 0 ) { _SetErrno(); if( errno == EEXIST ) t_nLastError = ERROR_FILE_EXISTS; close( in ); return FALSE; }
	char buf[65536];
	ssize_t n;
	bool bOk = true;
	while( ( n = read( in, buf, sizeof(buf) ) ) > 0 ) if( write( out, buf, (size_t)n ) != n ) { bOk = false; break; }
	if( n < 0 ) bOk = false;
	close( in );
	if( close( out ) ) bOk = false;
	if( !bOk ) _SetErrno();
	return bOk;
}
extern "C" BOOL CopyFileW( LPCWSTR a, LPCWSTR b, BOOL c ) { return CopyFileA( _Narrow( a ).c_str(), _Narrow( b ).c_str(), c ); }
extern "C" BOOL MoveFileExA( LPCSTR pszFrom, LPCSTR pszTo, DWORD nFlags )
{
	const std::string from = port_PosixResolvePath( pszFrom, false ), to = port_PosixResolvePath( pszTo, true );
	struct stat st;
	if( !( nFlags & MOVEFILE_REPLACE_EXISTING ) && stat( to.c_str(), &st ) == 0 ) { t_nLastError = ERROR_ALREADY_EXISTS; return FALSE; }
	if( rename( from.c_str(), to.c_str() ) ) { _SetErrno(); return FALSE; }
#if !defined(__vita__)
	if( nFlags & MOVEFILE_WRITE_THROUGH ) sync();
#endif
	return TRUE;
}
extern "C" BOOL MoveFileExW( LPCWSTR a, LPCWSTR b, DWORD n ) { return MoveFileExA( _Narrow( a ).c_str(), _Narrow( b ).c_str(), n ); }
extern "C" BOOL CreateDirectoryA( LPCSTR psz, LPSECURITY_ATTRIBUTES )
{
	if( mkdir( port_PosixResolvePath( psz, true ).c_str(), 0755 ) ) { _SetErrno(); return FALSE; }
	return TRUE;
}
extern "C" BOOL CreateDirectoryW( LPCWSTR psz, LPSECURITY_ATTRIBUTES p ) { return CreateDirectoryA( _Narrow( psz ).c_str(), p ); }
extern "C" BOOL RemoveDirectoryA( LPCSTR psz ) { if( rmdir( port_PosixResolvePath( psz, false ).c_str() ) ) { _SetErrno(); return FALSE; } return TRUE; }
extern "C" BOOL RemoveDirectoryW( LPCWSTR psz ) { return RemoveDirectoryA( _Narrow( psz ).c_str() ); }

static DWORD _Attributes( const struct stat &st, const char *pszName )
{
	DWORD a = S_ISDIR( st.st_mode ) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
	if( !( st.st_mode & S_IWUSR ) ) a |= FILE_ATTRIBUTE_READONLY;
	const char *pszBase = strrchr( pszName, '/' );
	pszBase = pszBase ? pszBase + 1 : pszName;
	if( pszBase[0] == '.' && strcmp( pszBase, "." ) && strcmp( pszBase, ".." ) ) a |= FILE_ATTRIBUTE_HIDDEN;
	return a;
}
extern "C" DWORD GetFileAttributesA( LPCSTR psz )
{
	const std::string p = port_PosixResolvePath( psz, false );
	struct stat st;
	if( stat( p.c_str(), &st ) ) { _SetErrno(); return INVALID_FILE_ATTRIBUTES; }
	return _Attributes( st, p.c_str() );
}
extern "C" DWORD GetFileAttributesW( LPCWSTR psz ) { return GetFileAttributesA( _Narrow( psz ).c_str() ); }
extern "C" BOOL GetFileAttributesExA( LPCSTR psz, GET_FILEEX_INFO_LEVELS, LPVOID pInfo )
{
	const std::string p = port_PosixResolvePath( psz, false );
	struct stat st;
	if( stat( p.c_str(), &st ) ) { _SetErrno(); return FALSE; }
	WIN32_FILE_ATTRIBUTE_DATA *d = (WIN32_FILE_ATTRIBUTE_DATA *)pInfo;
	d->dwFileAttributes = _Attributes( st, p.c_str() );
	d->ftCreationTime = d->ftLastWriteTime = _ToFileTime( _MTime( st ), _MTimeNs( st ) );
	d->ftLastAccessTime = _ToFileTime( _ATime( st ), _ATimeNs( st ) );
	d->nFileSizeHigh = (DWORD)( (uint64_t)st.st_size >> 32 );
	d->nFileSizeLow = (DWORD)st.st_size;
	return TRUE;
}
extern "C" BOOL GetFileAttributesExW( LPCWSTR psz, GET_FILEEX_INFO_LEVELS l, LPVOID p ) { return GetFileAttributesExA( _Narrow( psz ).c_str(), l, p ); }

static bool _FillFind( FindHandle *f, WIN32_FIND_DATAA *pA, WIN32_FIND_DATAW *pW )
{
	if( f->next >= f->names.size() ) { t_nLastError = ERROR_NO_MORE_FILES; return false; }
	const std::string &name = f->names[f->next++];
	const std::string full = f->dir + name;
	struct stat st;
	memset( &st, 0, sizeof(st) );
	stat( full.c_str(), &st );
	WIN32_FIND_DATAA a;
	memset( &a, 0, sizeof(a) );
	a.dwFileAttributes = _Attributes( st, full.c_str() );
	a.ftCreationTime = a.ftLastWriteTime = _ToFileTime( _MTime( st ), _MTimeNs( st ) );
	a.ftLastAccessTime = _ToFileTime( _ATime( st ), _ATimeNs( st ) );
	a.nFileSizeHigh = (DWORD)( (uint64_t)st.st_size >> 32 );
	a.nFileSizeLow = (DWORD)st.st_size;
	snprintf( a.cFileName, sizeof(a.cFileName), "%s", name.c_str() );
	if( pA ) *pA = a;
	if( pW )
	{
		memset( pW, 0, sizeof(*pW) );
		pW->dwFileAttributes = a.dwFileAttributes;
		pW->ftCreationTime = a.ftCreationTime; pW->ftLastAccessTime = a.ftLastAccessTime; pW->ftLastWriteTime = a.ftLastWriteTime;
		pW->nFileSizeHigh = a.nFileSizeHigh; pW->nFileSizeLow = a.nFileSizeLow;
		_Widen( name.c_str(), pW->cFileName, 260 );
	}
	return true;
}
static HANDLE _FindFirst( const char *pszPattern, WIN32_FIND_DATAA *pA, WIN32_FIND_DATAW *pW )
{
	std::string pat = _FixSlashes( pszPattern );
	size_t slash = pat.rfind( '/' );
	std::string dir = slash == std::string::npos ? "" : pat.substr( 0, slash + 1 );
	std::string mask = slash == std::string::npos ? pat : pat.substr( slash + 1 );
	if( mask == "*.*" ) mask = "*";
	std::string realDir = dir.empty() ? "" : port_PosixResolvePath( dir.c_str(), false );
	if( !realDir.empty() && realDir.back() != '/' ) realDir += '/';
	FindHandle *f = new FindHandle;
	f->dir = realDir;
	std::vector<std::string> names;
	if( !_ReadDirNames( realDir.empty() ? "." : realDir, names ) ) { _SetErrno(); delete f; return INVALID_HANDLE_VALUE; }
	for( const std::string &n : names )
		if( _WildMatch( mask.c_str(), n.c_str() ) ) f->names.push_back( n );
#if defined(MA_PS5_APP)
	if( port_ConsoleLogHook )		// diagnostics while the PS5 file layer is new
	{
		std::string line = "[find] " + realDir + mask + ": " + std::to_string( names.size() ) + " entries, " + std::to_string( f->names.size() ) + " match";
		for( size_t k = 0; k < f->names.size() && k < 4; k++ ) line += " '" + f->names[k] + "'";
		line += "\n";
		port_ConsoleLogHook( line.c_str() );
	}
#endif
	if( !_FillFind( f, pA, pW ) ) { delete f; t_nLastError = ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
	return f;
}
extern "C" HANDLE FindFirstFileA( LPCSTR psz, LPWIN32_FIND_DATAA p ) { return _FindFirst( psz, p, NULL ); }
extern "C" HANDLE FindFirstFileW( LPCWSTR psz, LPWIN32_FIND_DATAW p ) { return _FindFirst( _Narrow( psz ).c_str(), NULL, p ); }
extern "C" BOOL FindNextFileA( HANDLE h, LPWIN32_FIND_DATAA p ) { FindHandle *f = _As<FindHandle>( h, HK_FIND ); return f && _FillFind( f, p, NULL ); }
extern "C" BOOL FindNextFileW( HANDLE h, LPWIN32_FIND_DATAW p ) { FindHandle *f = _As<FindHandle>( h, HK_FIND ); return f && _FillFind( f, NULL, p ); }
extern "C" BOOL FindClose( HANDLE h ) { FindHandle *f = _As<FindHandle>( h, HK_FIND ); if( !f ) return FALSE; delete f; return TRUE; }

extern "C" DWORD GetFullPathNameA( LPCSTR pszName, DWORD nBuf, LPSTR pszBuf, LPSTR *ppszFilePart )
{
	std::string p = _FixSlashes( pszName );
	// A device path (the Vita's "ux0:data/...") is already absolute: keep the device prefix.
	std::string prefix;
	{
		const size_t colon = p.find( ':' ), slash = p.find( '/' );
		if( colon != std::string::npos && colon > 0 && ( slash == std::string::npos || colon < slash ) )
		{
			prefix = p.substr( 0, colon + 1 );
			p = "/" + p.substr( colon + 1 );
		}
	}
	if( prefix.empty() && ( p.empty() || p[0] != '/' ) )
	{
		char cwd[4096];
		if( !getcwd( cwd, sizeof(cwd) ) ) return 0;
		p = std::string( cwd ) + "/" + p;
	}
	// collapse "/./" and "/x/../"
	std::vector<std::string> parts;
	size_t i = 1;
	while( i <= p.size() )
	{
		size_t j = p.find( '/', i );
		if( j == std::string::npos ) j = p.size();
		std::string s = p.substr( i, j - i );
		if( s == ".." ) { if( !parts.empty() ) parts.pop_back(); }
		else if( !s.empty() && s != "." ) parts.push_back( s );
		i = j + 1;
	}
	std::string out;
	for( auto &s : parts ) out += "/" + s;
	if( out.empty() ) out = "/";
	if( !p.empty() && p.back() == '/' && out != "/" ) out += "/";
	out = prefix + out;
	if( nBuf <= out.size() ) return (DWORD)out.size() + 1;
	memcpy( pszBuf, out.c_str(), out.size() + 1 );
	if( ppszFilePart ) { char *s = strrchr( pszBuf, '/' ); *ppszFilePart = s ? s + 1 : pszBuf; }
	return (DWORD)out.size();
}
extern "C" DWORD GetFullPathNameW( LPCWSTR pszName, DWORD nBuf, LPWSTR pszBuf, LPWSTR *ppszFilePart )
{
	char sz[4096];
	DWORD n = GetFullPathNameA( _Narrow( pszName ).c_str(), sizeof(sz), sz, NULL );
	if( !n || n >= sizeof(sz) ) return 0;
	if( nBuf <= n ) return n + 1;
	_Widen( sz, pszBuf, nBuf );
	if( ppszFilePart )
	{
		LPWSTR s = NULL;
		for( LPWSTR q = pszBuf; *q; q++ ) if( *q == L'/' ) s = q;
		*ppszFilePart = s ? s + 1 : pszBuf;
	}
	return n;
}

// ---------------------------------------------------------------------------------------------
// Ini files
// ---------------------------------------------------------------------------------------------
namespace {
typedef std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> IniData;
std::mutex g_IniLock;

std::string _Trim( const std::string &s )
{
	size_t a = s.find_first_not_of( " \t\r\n" ), b = s.find_last_not_of( " \t\r\n" );
	return a == std::string::npos ? std::string() : s.substr( a, b - a + 1 );
}
IniData _IniRead( const std::string &path )
{
	IniData d;
	FILE *f = fopen( path.c_str(), "r" );
	if( !f ) return d;
	char line[2048];
	while( fgets( line, sizeof(line), f ) )
	{
		std::string s = _Trim( line );
		if( s.empty() || s[0] == ';' || s[0] == '#' ) continue;
		if( s[0] == '[' ) { size_t e = s.find( ']' ); d.push_back( { _Trim( s.substr( 1, e == std::string::npos ? std::string::npos : e - 1 ) ), {} } ); continue; }
		size_t eq = s.find( '=' );
		if( eq == std::string::npos || d.empty() ) continue;
		d.back().second.push_back( { _Trim( s.substr( 0, eq ) ), _Trim( s.substr( eq + 1 ) ) } );
	}
	fclose( f );
	return d;
}
}

extern "C" DWORD GetPrivateProfileStringA( LPCSTR pszSection, LPCSTR pszKey, LPCSTR pszDefault, LPSTR pszOut, DWORD nSize, LPCSTR pszFile )
{
	if( !pszOut || !nSize ) return 0;
	std::lock_guard<std::mutex> g( g_IniLock );
	IniData d = _IniRead( port_PosixResolvePath( pszFile, false ) );
	std::string v = pszDefault ? pszDefault : "";
	for( auto &sec : d )
		if( !strcasecmp( sec.first.c_str(), pszSection ) )
			for( auto &kv : sec.second ) if( pszKey && !strcasecmp( kv.first.c_str(), pszKey ) ) v = kv.second;
	snprintf( pszOut, nSize, "%s", v.c_str() );
	return (DWORD)strlen( pszOut );
}
extern "C" UINT GetPrivateProfileIntA( LPCSTR pszSection, LPCSTR pszKey, INT nDefault, LPCSTR pszFile )
{
	char sz[64];
	if( !GetPrivateProfileStringA( pszSection, pszKey, "", sz, sizeof(sz), pszFile ) || !sz[0] ) return (UINT)nDefault;
	return (UINT)strtol( sz, NULL, 10 );
}
extern "C" BOOL WritePrivateProfileStringA( LPCSTR pszSection, LPCSTR pszKey, LPCSTR pszValue, LPCSTR pszFile )
{
	std::lock_guard<std::mutex> g( g_IniLock );
	const std::string path = port_PosixResolvePath( pszFile, true );
	IniData d = _IniRead( path );
	auto *pSec = (IniData::value_type *)nullptr;
	for( auto &sec : d ) if( !strcasecmp( sec.first.c_str(), pszSection ) ) pSec = &sec;
	if( !pSec ) { if( !pszKey ) return TRUE; d.push_back( { pszSection, {} } ); pSec = &d.back(); }
	if( !pszKey ) { pSec->second.clear(); }
	else
	{
		bool bSet = false;
		for( auto it = pSec->second.begin(); it != pSec->second.end(); ++it )
			if( !strcasecmp( it->first.c_str(), pszKey ) )
			{
				if( pszValue ) { it->second = pszValue; bSet = true; }
				else { pSec->second.erase( it ); bSet = true; }
				break;
			}
		if( !bSet && pszValue ) pSec->second.push_back( { pszKey, pszValue } );
	}
	FILE *f = fopen( path.c_str(), "w" );
	if( !f ) { _SetErrno(); return FALSE; }
	for( auto &sec : d )
	{
		fprintf( f, "[%s]\n", sec.first.c_str() );
		for( auto &kv : sec.second ) fprintf( f, "%s=%s\n", kv.first.c_str(), kv.second.c_str() );
		fprintf( f, "\n" );
	}
	fclose( f );
	return TRUE;
}

// ---------------------------------------------------------------------------------------------
// Windows and messages
// ---------------------------------------------------------------------------------------------
namespace {
struct FakeWindow {
	WNDPROC pfnProc = nullptr;
	DWORD nStyle = 0, nExStyle = 0;
	LONG_PTR nUserData = 0;
	RECT rc = { 0, 0, 640, 480 };
	DWORD nThread = 0;
	std::string title;
};
std::mutex g_WinLock;
std::map<std::string, WNDCLASSA> g_Classes;
std::vector<FakeWindow *> g_Windows;
struct QueueEntry { MSG msg; };
std::map<DWORD, std::deque<MSG>> g_Queues;		// per thread
std::condition_variable g_QueueCv;
HWND g_hForeground, g_hFocus, g_hCapture;
POINT g_ptCursor;
int g_nDisplayW = 1280, g_nDisplayH = 960;
bool g_abKeys[256];

FakeWindow *_Win( HWND h )
{
	for( auto *w : g_Windows ) if( (HWND)w == h ) return w;
	return nullptr;
}
}

void port_PosixSetDisplaySize( int w, int h ) { std::lock_guard<std::mutex> g( g_WinLock ); g_nDisplayW = w; g_nDisplayH = h; }
void port_PosixSetKeyDown( int nVk, bool bDown ) { if( nVk >= 0 && nVk < 256 ) g_abKeys[nVk] = bDown; }
void port_PosixSetCursorPos( int x, int y ) { std::lock_guard<std::mutex> g( g_WinLock ); g_ptCursor.x = x; g_ptCursor.y = y; }
HWND port_PosixMainWindow( void ) { std::lock_guard<std::mutex> g( g_WinLock ); return g_Windows.empty() ? NULL : (HWND)g_Windows.front(); }
void port_PosixPostWindowMessage( UINT nMsg, WPARAM w, LPARAM l )
{
	HWND h = port_PosixMainWindow();
	if( h ) PostMessageA( h, nMsg, w, l );
}

extern "C" LRESULT DefWindowProcA( HWND h, UINT nMsg, WPARAM, LPARAM )
{
	if( nMsg == WM_CLOSE ) DestroyWindow( h );
	return 0;
}
extern "C" LRESULT CallWindowProcA( WNDPROC pfn, HWND h, UINT nMsg, WPARAM w, LPARAM l ) { return pfn ? pfn( h, nMsg, w, l ) : DefWindowProcA( h, nMsg, w, l ); }
extern "C" ATOM RegisterClassA( const WNDCLASSA *p )
{
	std::lock_guard<std::mutex> g( g_WinLock );
	g_Classes[ p->lpszClassName ? p->lpszClassName : "" ] = *p;
	return (ATOM)g_Classes.size();
}
extern "C" BOOL UnregisterClassA( LPCSTR psz, HINSTANCE ) { std::lock_guard<std::mutex> g( g_WinLock ); g_Classes.erase( psz ? psz : "" ); return TRUE; }
extern "C" HWND CreateWindowExA( DWORD nEx, LPCSTR pszClass, LPCSTR pszName, DWORD nStyle, int x, int y, int w, int h, HWND, HMENU, HINSTANCE, LPVOID )
{
	FakeWindow *pw = new FakeWindow;
	{
		std::lock_guard<std::mutex> g( g_WinLock );
		auto it = g_Classes.find( pszClass ? pszClass : "" );
		pw->pfnProc = it != g_Classes.end() ? it->second.lpfnWndProc : nullptr;
		pw->nStyle = nStyle;
		pw->nExStyle = nEx;
		if( x == CW_USEDEFAULT ) x = 0;
		if( y == CW_USEDEFAULT ) y = 0;
		if( w == CW_USEDEFAULT || w <= 0 ) w = g_nDisplayW;
		if( h == CW_USEDEFAULT || h <= 0 ) h = g_nDisplayH;
		pw->rc = { x, y, x + w, y + h };
		pw->nThread = GetCurrentThreadId();
		pw->title = pszName ? pszName : "";
		g_Windows.push_back( pw );
		g_hForeground = g_hFocus = (HWND)pw;
	}
	if( pw->pfnProc ) pw->pfnProc( (HWND)pw, WM_CREATE, 0, 0 );
	return (HWND)pw;
}
extern "C" BOOL DestroyWindow( HWND h )
{
	FakeWindow *w;
	{
		std::lock_guard<std::mutex> g( g_WinLock );
		w = _Win( h );
		if( !w ) return FALSE;
	}
	if( w->pfnProc ) w->pfnProc( h, WM_DESTROY, 0, 0 );
	std::lock_guard<std::mutex> g( g_WinLock );
	for( auto it = g_Windows.begin(); it != g_Windows.end(); ++it ) if( *it == w ) { g_Windows.erase( it ); break; }
	if( g_hForeground == h ) g_hForeground = NULL;
	if( g_hFocus == h ) g_hFocus = NULL;
	delete w;
	return TRUE;
}
extern "C" BOOL ShowWindow( HWND, int ) { return TRUE; }
extern "C" BOOL UpdateWindow( HWND ) { return TRUE; }
extern "C" BOOL MoveWindow( HWND h, int x, int y, int w, int hgt, BOOL )
{
	std::lock_guard<std::mutex> g( g_WinLock );
	FakeWindow *pw = _Win( h );
	if( !pw ) return FALSE;
	pw->rc = { x, y, x + w, y + hgt };
	return TRUE;
}
extern "C" BOOL SetWindowPos( HWND h, HWND, int x, int y, int cx, int cy, UINT nFlags )
{
	std::lock_guard<std::mutex> g( g_WinLock );
	FakeWindow *pw = _Win( h );
	if( !pw ) return FALSE;
	if( !( nFlags & SWP_NOMOVE ) ) { LONG w = pw->rc.right - pw->rc.left, hh = pw->rc.bottom - pw->rc.top; pw->rc = { x, y, x + w, y + hh }; }
	if( !( nFlags & SWP_NOSIZE ) ) { pw->rc.right = pw->rc.left + cx; pw->rc.bottom = pw->rc.top + cy; }
	return TRUE;
}
extern "C" BOOL GetWindowRect( HWND h, LPRECT p )
{
	std::lock_guard<std::mutex> g( g_WinLock );
	FakeWindow *pw = _Win( h );
	if( !pw ) { *p = { 0, 0, g_nDisplayW, g_nDisplayH }; return h == NULL; }
	*p = pw->rc;
	return TRUE;
}
extern "C" BOOL GetClientRect( HWND h, LPRECT p )
{
	RECT r;
	if( !GetWindowRect( h, &r ) ) return FALSE;
	*p = { 0, 0, r.right - r.left, r.bottom - r.top };
	return TRUE;
}
extern "C" BOOL AdjustWindowRect( LPRECT, DWORD, BOOL ) { return TRUE; }		// no decorations
extern "C" BOOL AdjustWindowRectEx( LPRECT, DWORD, BOOL, DWORD ) { return TRUE; }
extern "C" BOOL ClientToScreen( HWND h, LPPOINT p ) { RECT r; if( !GetWindowRect( h, &r ) ) return FALSE; p->x += r.left; p->y += r.top; return TRUE; }
extern "C" BOOL ScreenToClient( HWND h, LPPOINT p ) { RECT r; if( !GetWindowRect( h, &r ) ) return FALSE; p->x -= r.left; p->y -= r.top; return TRUE; }
extern "C" BOOL GetWindowPlacement( HWND h, WINDOWPLACEMENT *p )
{
	memset( p, 0, sizeof(*p) );
	p->length = sizeof(*p);
	p->showCmd = SW_SHOWNORMAL;
	return GetWindowRect( h, &p->rcNormalPosition );
}
extern "C" BOOL SetWindowPlacement( HWND h, const WINDOWPLACEMENT *p )
{
	const RECT &r = p->rcNormalPosition;
	return MoveWindow( h, r.left, r.top, r.right - r.left, r.bottom - r.top, FALSE );
}
extern "C" HWND GetParent( HWND ) { return NULL; }
extern "C" HWND GetForegroundWindow( void ) { return g_hForeground; }
extern "C" BOOL SetForegroundWindow( HWND h ) { g_hForeground = h; return TRUE; }
extern "C" HWND SetFocus( HWND h ) { HWND o = g_hFocus; g_hFocus = h; return o; }
extern "C" HWND GetFocus( void ) { return g_hFocus; }
extern "C" HWND SetActiveWindow( HWND h ) { HWND o = g_hForeground; g_hForeground = h; return o; }
extern "C" BOOL IsIconic( HWND ) { return FALSE; }
extern "C" BOOL IsWindow( HWND h ) { std::lock_guard<std::mutex> g( g_WinLock ); return _Win( h ) != nullptr; }
extern "C" BOOL SetWindowTextA( HWND h, LPCSTR psz ) { std::lock_guard<std::mutex> g( g_WinLock ); FakeWindow *w = _Win( h ); if( w ) w->title = psz ? psz : ""; return w != nullptr; }
extern "C" LONG_PTR GetWindowLongPtrA( HWND h, int n )
{
	std::lock_guard<std::mutex> g( g_WinLock );
	FakeWindow *w = _Win( h );
	if( !w ) return 0;
	switch( n )
	{
	case GWLP_WNDPROC: return (LONG_PTR)w->pfnProc;
	case GWL_STYLE: return w->nStyle;
	case GWL_EXSTYLE: return w->nExStyle;
	case GWLP_USERDATA: return w->nUserData;
	default: return 0;
	}
}
extern "C" LONG_PTR SetWindowLongPtrA( HWND h, int n, LONG_PTR v )
{
	std::lock_guard<std::mutex> g( g_WinLock );
	FakeWindow *w = _Win( h );
	if( !w ) return 0;
	LONG_PTR old = 0;
	switch( n )
	{
	case GWLP_WNDPROC: old = (LONG_PTR)w->pfnProc; w->pfnProc = (WNDPROC)v; break;
	case GWL_STYLE: old = w->nStyle; w->nStyle = (DWORD)v; break;
	case GWL_EXSTYLE: old = w->nExStyle; w->nExStyle = (DWORD)v; break;
	case GWLP_USERDATA: old = w->nUserData; w->nUserData = v; break;
	}
	return old;
}
extern "C" LONG GetWindowLongA( HWND h, int n ) { return (LONG)GetWindowLongPtrA( h, n ); }
extern "C" LONG SetWindowLongA( HWND h, int n, LONG v ) { return (LONG)SetWindowLongPtrA( h, n, v ); }
extern "C" ULONG_PTR SetClassLongPtrA( HWND, int, LONG_PTR ) { return 0; }

static void _Post( DWORD nThread, const MSG &m )
{
	std::lock_guard<std::mutex> g( g_WinLock );
	g_Queues[nThread].push_back( m );
	g_QueueCv.notify_all();
}
extern "C" BOOL PostMessageA( HWND h, UINT nMsg, WPARAM w, LPARAM l )
{
	DWORD nThread;
	{
		std::lock_guard<std::mutex> g( g_WinLock );
		FakeWindow *pw = _Win( h );
		if( !pw ) return FALSE;
		nThread = pw->nThread;
	}
	MSG m = { h, nMsg, w, l, GetTickCount(), g_ptCursor };
	_Post( nThread, m );
	return TRUE;
}
extern "C" BOOL PostThreadMessageA( DWORD nThread, UINT nMsg, WPARAM w, LPARAM l )
{
	MSG m = { NULL, nMsg, w, l, GetTickCount(), g_ptCursor };
	_Post( nThread, m );
	return TRUE;
}
extern "C" void PostQuitMessage( int nCode ) { PostThreadMessageA( GetCurrentThreadId(), WM_QUIT, (WPARAM)nCode, 0 ); }
extern "C" LRESULT SendMessageA( HWND h, UINT nMsg, WPARAM w, LPARAM l )
{
	WNDPROC pfn;
	{
		std::lock_guard<std::mutex> g( g_WinLock );
		FakeWindow *pw = _Win( h );
		if( !pw ) return 0;
		pfn = pw->pfnProc;
	}
	return CallWindowProcA( pfn, h, nMsg, w, l );
}
extern "C" BOOL PeekMessageA( LPMSG pMsg, HWND, UINT, UINT, UINT nRemove )
{
	port_PosixPumpEvents();		// let the platform layer translate its events into messages
	std::lock_guard<std::mutex> g( g_WinLock );
	auto &q = g_Queues[GetCurrentThreadId()];
	if( q.empty() ) return FALSE;
	*pMsg = q.front();
	if( nRemove & PM_REMOVE ) q.pop_front();
	return TRUE;
}
extern "C" BOOL GetMessageA( LPMSG pMsg, HWND, UINT, UINT )
{
	const DWORD nThread = GetCurrentThreadId();
	for( ;; )
	{
		port_PosixPumpEvents();
		std::unique_lock<std::mutex> lk( g_WinLock );
		auto &q = g_Queues[nThread];
		if( !q.empty() )
		{
			*pMsg = q.front();
			q.pop_front();
			return pMsg->message != WM_QUIT;
		}
		_TimedWait( g_QueueCv, lk, 4 );
	}
}
extern "C" BOOL TranslateMessage( const MSG * ) { return FALSE; }
extern "C" LRESULT DispatchMessageA( const MSG *p ) { return p->hwnd ? SendMessageA( p->hwnd, p->message, p->wParam, p->lParam ) : 0; }

extern "C" HCURSOR LoadCursorA( HINSTANCE, LPCSTR ) { return (HCURSOR)(uintptr_t)1; }
extern "C" HICON LoadIconA( HINSTANCE, LPCSTR ) { return (HICON)(uintptr_t)1; }
extern "C" HCURSOR SetCursor( HCURSOR h ) { return h; }
extern "C" int ShowCursor( BOOL b )
{
	static int s_nCount = 0;		// Win32's display counter: the cursor shows while it is >= 0
	s_nCount += b ? 1 : -1;
	port_PosixShowCursor( s_nCount >= 0 );
	return s_nCount;
}
extern "C" BOOL GetCursorPos( LPPOINT p ) { std::lock_guard<std::mutex> g( g_WinLock ); *p = g_ptCursor; return TRUE; }
extern "C" BOOL SetCursorPos( int x, int y ) { port_PosixSetCursorPos( x, y ); port_PosixWarpMouse( x, y ); return TRUE; }
extern "C" BOOL ClipCursor( const RECT *p ) { port_PosixCaptureMouse( p != nullptr ); return TRUE; }
extern "C" HWND SetCapture( HWND h ) { HWND o = g_hCapture; g_hCapture = h; return o; }
extern "C" BOOL ReleaseCapture( void ) { g_hCapture = NULL; return TRUE; }
extern "C" HICON CreateIconIndirect( PICONINFO ) { return (HICON)(uintptr_t)1; }
extern "C" BOOL GetIconInfo( HICON, PICONINFO p ) { memset( p, 0, sizeof(*p) ); return FALSE; }
extern "C" BOOL DestroyIcon( HICON ) { return TRUE; }
extern "C" BOOL DestroyCursor( HCURSOR ) { return TRUE; }
extern "C" BOOL SetRect( LPRECT p, int l, int t, int r, int b ) { p->left = l; p->top = t; p->right = r; p->bottom = b; return TRUE; }
extern "C" BOOL PtInRect( const RECT *p, POINT pt ) { return pt.x >= p->left && pt.x < p->right && pt.y >= p->top && pt.y < p->bottom; }
extern "C" BOOL SystemParametersInfoA( UINT nAction, UINT, PVOID pParam, UINT )
{
	if( nAction == SPI_GETWORKAREA && pParam ) { std::lock_guard<std::mutex> g( g_WinLock ); *(RECT *)pParam = { 0, 0, g_nDisplayW, g_nDisplayH }; }
	return TRUE;
}
extern "C" int GetSystemMetrics( int n )
{
	std::lock_guard<std::mutex> g( g_WinLock );
	return n == SM_CXSCREEN ? g_nDisplayW : ( n == SM_CYSCREEN ? g_nDisplayH : 0 );
}
extern "C" HDC GetDC( HWND ) { return (HDC)(uintptr_t)1; }
extern "C" int ReleaseDC( HWND, HDC ) { return 1; }
extern "C" HDC CreateCompatibleDC( HDC ) { return (HDC)(uintptr_t)1; }
extern "C" BOOL DeleteDC( HDC ) { return TRUE; }
extern "C" HGDIOBJ SelectObject( HDC, HGDIOBJ h ) { return h; }
extern "C" BOOL DeleteObject( HGDIOBJ ) { return TRUE; }
extern "C" HGDIOBJ GetStockObject( int ) { return (HGDIOBJ)(uintptr_t)1; }
extern "C" int GetObjectA( HGDIOBJ, int n, LPVOID p ) { if( p && n > 0 ) memset( p, 0, (size_t)n ); return 0; }
extern "C" HBITMAP CreateBitmap( int, int, UINT, UINT, const void * ) { return NULL; }
extern "C" HBITMAP CreateDIBSection( HDC, const BITMAPINFO *, UINT, void **pp, HANDLE, DWORD ) { if( pp ) *pp = NULL; return NULL; }
extern "C" int GetDIBits( HDC, HBITMAP, UINT, UINT, LPVOID, BITMAPINFO *, UINT ) { return 0; }

// ---------------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------------
extern "C" SHORT GetAsyncKeyState( int n ) { return ( n >= 0 && n < 256 && g_abKeys[n] ) ? (SHORT)0x8000 : 0; }
extern "C" SHORT GetKeyState( int n ) { return GetAsyncKeyState( n ); }
// Raw mouse packets from the backend: a ring the WM_INPUT handles index into.
static std::atomic<bool> g_bRawMouse{ false };
static RAWMOUSE g_aRawRing[256];
static std::atomic<unsigned> g_nRawNext{ 0 };
void port_PosixEnableRawMouse( bool bEnable ) { g_bRawMouse = bEnable; }
LPARAM port_PosixPushRawMouse( LONG nDX, LONG nDY, USHORT nButtonFlags, SHORT nWheel )
{
	const unsigned n = g_nRawNext++;
	RAWMOUSE &m = g_aRawRing[n & 255];
	memset( &m, 0, sizeof(m) );
	m.usFlags = MOUSE_MOVE_RELATIVE;
	m.usButtonFlags = nButtonFlags;
	m.usButtonData = (USHORT)nWheel;
	m.lLastX = nDX; m.lLastY = nDY;
	return (LPARAM)( n + 1 );
}
extern "C" BOOL RegisterRawInputDevices( const RAWINPUTDEVICE *, UINT, UINT )
{
	if( g_bRawMouse ) return TRUE;
	t_nLastError = 50;	// ERROR_NOT_SUPPORTED
	return FALSE;
}
extern "C" UINT GetRawInputData( HRAWINPUT h, UINT nCmd, LPVOID pData, UINT *pn, UINT nHeader )
{
	const unsigned n = (unsigned)(uintptr_t)h;
	if( !n || nCmd != RID_INPUT || !pn || g_nRawNext - n >= 256 ) { if( pn ) *pn = 0; return (UINT)-1; }	// stale packet
	const UINT nSize = (UINT)sizeof(RAWINPUT);
	if( !pData ) { *pn = nSize; return 0; }
	if( *pn < nSize ) return (UINT)-1;
	RAWINPUT *p = (RAWINPUT *)pData;
	memset( p, 0, nSize );
	p->header.dwType = RIM_TYPEMOUSE;
	p->header.dwSize = nSize;
	p->data.mouse = g_aRawRing[( n - 1 ) & 255];
	(void)nHeader;
	return nSize;
}

// XInput: "loading" any xinput DLL yields a built-in module backed by the platform's controllers.
static DWORD WINAPI _XInputGetState( DWORD nIndex, XINPUT_STATE *p )
{
	memset( p, 0, sizeof(*p) );
	return port_PosixGetPadState( nIndex, p ) ? 0 : 1167;	// ERROR_DEVICE_NOT_CONNECTED
}
static DWORD WINAPI _XInputSetState( DWORD, void * ) { return 0; }

extern "C" HMODULE LoadLibraryA( LPCSTR pszName )
{
	const char *pszBase = pszName;
	for( const char *p = pszName; *p; p++ ) if( *p == '\\' || *p == '/' ) pszBase = p + 1;
	if( !strncasecmp( pszBase, "xinput", 6 ) )
	{
		ModuleHandle *m = new ModuleHandle;
		m->name = "xinput";
		return (HMODULE)m;
	}
	t_nLastError = 126;		// ERROR_MOD_NOT_FOUND
	return NULL;
}
extern "C" HMODULE LoadLibraryExA( LPCSTR pszName, HANDLE, DWORD ) { return LoadLibraryA( pszName ); }
extern "C" FARPROC GetProcAddress( HMODULE h, LPCSTR pszName )
{
	ModuleHandle *m = _As<ModuleHandle>( h, HK_MODULE );
	if( !m || !pszName || (uintptr_t)pszName < 0x10000 ) return NULL;
	if( m->name == "xinput" )
	{
		if( !strcmp( pszName, "XInputGetState" ) ) return (FARPROC)_XInputGetState;
		if( !strcmp( pszName, "XInputSetState" ) ) return (FARPROC)_XInputSetState;
	}
	return NULL;
}
extern "C" BOOL FreeLibrary( HMODULE h ) { ModuleHandle *m = _As<ModuleHandle>( h, HK_MODULE ); if( !m ) return FALSE; delete m; return TRUE; }
extern "C" HMODULE GetModuleHandleA( LPCSTR pszName )
{
	static ModuleHandle s_Exe;		// GetModuleHandle(NULL): the executable; nothing else is "loaded"
	return pszName ? NULL : (HMODULE)&s_Exe;
}
extern "C" UINT GetSystemDirectoryA( LPSTR pszBuf, UINT nSize ) { const char *s = "/usr/lib"; if( nSize > strlen( s ) ) strcpy( pszBuf, s ); return (UINT)strlen( s ); }
