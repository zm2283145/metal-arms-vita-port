// posix_prefix.h - force-included (-include) into every C/C++ file of the POSIX builds
// (Linux test build, PS5, Vita). Supplies the Microsoft C runtime names the code base uses.
//
// Wide strings: the code base treats wchar as a 16-bit type (Windows/GameCube). POSIX builds use
// -fshort-wchar so L"..." literals are 16-bit too, but the C library's wcs*/swprintf functions were
// compiled for a 4-byte wchar_t, so every wide-string call is redirected to the 16-bit
// implementations in port/posix/crt_posix.cpp.
#pragma once

#if !defined(__WCHAR_MAX__) || __WCHAR_MAX__ > 0xFFFF
	#error "POSIX builds of the port need -fshort-wchar (16-bit wchar_t)"
#endif

#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <wchar.h>		// pulled in first so the macros below do not rename libc's own declarations

#ifdef __cplusplus
extern "C" {
#endif

// MSVC semantics: return -1 (and do not promise a terminator) when the output is truncated.
int port_snprintf_ms( char *pszBuf, size_t nCount, const char *pszFormat, ... );
int port_vsnprintf_ms( char *pszBuf, size_t nCount, const char *pszFormat, va_list Args );

// 16-bit wide strings (wchar_t is 2 bytes under -fshort-wchar).
size_t   port_wcslen16( const wchar_t *s );
wchar_t *port_wcscpy16( wchar_t *d, const wchar_t *s );
wchar_t *port_wcsncpy16( wchar_t *d, const wchar_t *s, size_t n );
wchar_t *port_wcscat16( wchar_t *d, const wchar_t *s );
int      port_wcscmp16( const wchar_t *a, const wchar_t *b );
int      port_wcsncmp16( const wchar_t *a, const wchar_t *b, size_t n );
int      port_wcsicmp16( const wchar_t *a, const wchar_t *b );
int      port_wcsnicmp16( const wchar_t *a, const wchar_t *b, size_t n );
wchar_t *port_wcschr16( const wchar_t *s, wchar_t c );
wchar_t *port_wcsrchr16( const wchar_t *s, wchar_t c );
wchar_t *port_wcsstr16( const wchar_t *s, const wchar_t *f );
// MSVC _vsnwprintf: %s/%c take wide arguments, %hs/%S/%hc narrow, %ls/%lc wide.
// Returns -1 when truncated (MSVC), else the number of characters written.
int port_vsnwprintf16( wchar_t *pBuf, size_t nCount, const wchar_t *pFormat, va_list Args );
int port_snwprintf16( wchar_t *pBuf, size_t nCount, const wchar_t *pFormat, ... );
// ISO swprintf(buf, count, fmt, ...) with the same conversions.
int port_swprintf16( wchar_t *pBuf, size_t nCount, const wchar_t *pFormat, ... );

#ifdef __cplusplus
}
#endif

#define _stricmp		strcasecmp
#define stricmp			strcasecmp
#define _strnicmp		strncasecmp
#define strnicmp		strncasecmp
#define _snprintf		port_snprintf_ms
#define _vsnprintf		port_vsnprintf_ms

#define wcslen			port_wcslen16
#define lstrlenW(s)		((int)port_wcslen16(s))
#define wcscpy			port_wcscpy16
#define wcsncpy			port_wcsncpy16
#define wcscat			port_wcscat16
#define wcscmp			port_wcscmp16
#define wcsncmp			port_wcsncmp16
#define _wcsicmp		port_wcsicmp16
#define _wcsnicmp		port_wcsnicmp16
#define wcschr			port_wcschr16
#define wcsrchr			port_wcsrchr16
#define wcsstr			port_wcsstr16
#define _vsnwprintf		port_vsnwprintf16
#define _snwprintf		port_snwprintf16
#define swprintf		port_swprintf16

#ifndef MAX_PATH
	#define MAX_PATH		260
#endif
#ifndef _MAX_PATH
	#define _MAX_PATH		260
#endif

// MSVC <float.h>: _finite / _isnan.
static inline int _finite( double x ) { return __builtin_isfinite( x ); }
static inline int _isnan( double x ) { return __builtin_isnan( x ); }
