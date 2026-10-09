// crt_posix.cpp - Microsoft C runtime pieces for the POSIX builds. See posix_prefix.h.
//
// wchar_t is 16-bit here (-fshort-wchar) but the C library's wide functions assume 32-bit, so the
// wide-string functions the engine uses are implemented for 16-bit code units. Text is treated as
// UCS-2 (the game's strings are Latin-1 and the GameCube font tables use 16-bit codes).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The prefix maps the libc names to the functions below; undo that inside this file.
#undef wcslen
#undef wcscpy
#undef wcsncpy
#undef wcscat
#undef wcscmp
#undef wcsncmp
#undef _wcsicmp
#undef _wcsnicmp
#undef wcschr
#undef wcsrchr
#undef wcsstr
#undef _vsnwprintf
#undef _snwprintf
#undef swprintf
#undef _snprintf
#undef _vsnprintf

typedef wchar_t wc16;
static_assert( sizeof(wc16) == 2, "build with -fshort-wchar" );

extern "C" {

size_t port_wcslen16( const wc16 *s ) { size_t n = 0; while( s[n] ) n++; return n; }
wc16 *port_wcscpy16( wc16 *d, const wc16 *s ) { wc16 *r = d; while( (*d++ = *s++) ) {} return r; }
wc16 *port_wcsncpy16( wc16 *d, const wc16 *s, size_t n )
{
	size_t i = 0;
	for( ; i < n && s[i]; i++ ) d[i] = s[i];
	for( ; i < n; i++ ) d[i] = 0;
	return d;
}
wc16 *port_wcscat16( wc16 *d, const wc16 *s ) { port_wcscpy16( d + port_wcslen16( d ), s ); return d; }
int port_wcscmp16( const wc16 *a, const wc16 *b )
{
	while( *a && *a == *b ) { a++; b++; }
	return (int)(unsigned short)*a - (int)(unsigned short)*b;
}
int port_wcsncmp16( const wc16 *a, const wc16 *b, size_t n )
{
	for( ; n; n--, a++, b++ ) { if( *a != *b ) return (int)(unsigned short)*a - (int)(unsigned short)*b; if( !*a ) break; }
	return 0;
}
static inline unsigned _Lower( wc16 c ) { unsigned u = (unsigned short)c; return ( u >= 'A' && u <= 'Z' ) || ( u >= 0xC0 && u <= 0xDE && u != 0xD7 ) ? u + 32 : u; }
int port_wcsicmp16( const wc16 *a, const wc16 *b )
{
	while( *a && _Lower( *a ) == _Lower( *b ) ) { a++; b++; }
	return (int)_Lower( *a ) - (int)_Lower( *b );
}
int port_wcsnicmp16( const wc16 *a, const wc16 *b, size_t n )
{
	for( ; n; n--, a++, b++ ) { if( _Lower( *a ) != _Lower( *b ) ) return (int)_Lower( *a ) - (int)_Lower( *b ); if( !*a ) break; }
	return 0;
}
wc16 *port_wcschr16( const wc16 *s, wc16 c ) { for( ;; s++ ) { if( *s == c ) return (wc16 *)s; if( !*s ) return NULL; } }
wc16 *port_wcsrchr16( const wc16 *s, wc16 c ) { const wc16 *r = NULL; for( ;; s++ ) { if( *s == c ) r = s; if( !*s ) return (wc16 *)r; } }
wc16 *port_wcsstr16( const wc16 *s, const wc16 *f )
{
	size_t n = port_wcslen16( f );
	if( !n ) return (wc16 *)s;
	for( ; *s; s++ ) if( !port_wcsncmp16( s, f, n ) ) return (wc16 *)s;
	return NULL;
}

} // extern "C"

// Formatter shared by the printf families. MSVC rules: in the wide functions %s and %c take wide
// arguments and %S / %C narrow; in the narrow ones the reverse; %hs / %hc are always narrow and
// %ls / %lc / %ws always wide (16-bit here, which is why libc's own %ls cannot be used). Numeric conversions go through the
// narrow vsnprintf with the same flags, width, precision and length.
// Returns the length the full output needs; writes at most nCount - 1 code units plus a terminator.
template<typename OutT, typename FmtT, bool bWideDefault>
static size_t _Format( OutT *pOut, size_t nCount, const FmtT *pFmt, va_list Args )
{
	size_t nPos = 0;
	auto Put = [&]( unsigned c ) { if( nPos + 1 < nCount ) pOut[nPos] = ( sizeof(OutT) == 1 && c > 0xFF ) ? (OutT)'?' : (OutT)c; nPos++; };
	auto U = []( FmtT c ) -> unsigned { return sizeof(FmtT) == 1 ? (unsigned)(unsigned char)c : (unsigned)(unsigned short)c; };

	while( *pFmt )
	{
		if( *pFmt != '%' ) { Put( U( *pFmt++ ) ); continue; }
		const FmtT *pStart = pFmt++;
		if( *pFmt == '%' ) { Put( '%' ); pFmt++; continue; }

		char szSpec[32];
		size_t nSpec = 0;
		szSpec[nSpec++] = '%';
		bool bLeft = false;
		// flags
		while( *pFmt == L'-' || *pFmt == L'+' || *pFmt == L' ' || *pFmt == L'#' || *pFmt == L'0' )
		{
			if( *pFmt == L'-' ) bLeft = true;
			if( nSpec < 20 ) szSpec[nSpec++] = (char)*pFmt;
			pFmt++;
		}
		// width
		int nWidth = -1, nPrec = -1;
		if( *pFmt == L'*' ) { nWidth = va_arg( Args, int ); if( nWidth < 0 ) { bLeft = true; nWidth = -nWidth; } pFmt++; }
		else if( *pFmt >= L'0' && *pFmt <= L'9' ) { nWidth = 0; while( *pFmt >= L'0' && *pFmt <= L'9' ) nWidth = nWidth * 10 + ( *pFmt++ - L'0' ); }
		// precision
		if( *pFmt == L'.' )
		{
			pFmt++;
			nPrec = 0;
			if( *pFmt == L'*' ) { nPrec = va_arg( Args, int ); pFmt++; }
			else while( *pFmt >= L'0' && *pFmt <= L'9' ) nPrec = nPrec * 10 + ( *pFmt++ - L'0' );
		}
		// length
		enum { LEN_NONE, LEN_H, LEN_HH, LEN_L, LEN_LL, LEN_I64, LEN_Z } nLen = LEN_NONE;
		if( *pFmt == L'h' ) { pFmt++; nLen = LEN_H; if( *pFmt == L'h' ) { pFmt++; nLen = LEN_HH; } }
		else if( *pFmt == L'l' ) { pFmt++; nLen = LEN_L; if( *pFmt == L'l' ) { pFmt++; nLen = LEN_LL; } }
		else if( *pFmt == L'w' ) { pFmt++; nLen = LEN_L; }
		else if( *pFmt == L'z' || *pFmt == L'I' && pFmt[1] != L'6' ) { pFmt++; nLen = LEN_Z; }
		else if( *pFmt == L'I' && pFmt[1] == L'6' && pFmt[2] == L'4' ) { pFmt += 3; nLen = LEN_I64; }
		else if( *pFmt == L'L' || *pFmt == L'q' || *pFmt == L'j' || *pFmt == L't' ) { pFmt++; nLen = LEN_LL; }

		const unsigned cConv = *pFmt ? U( *pFmt++ ) : 0;
		if( !cConv ) { for( const FmtT *p = pStart; p < pFmt; p++ ) Put( U( *p ) ); break; }

		// strings and characters
		if( cConv == L's' || cConv == L'S' || cConv == L'c' || cConv == L'C' )
		{
			const bool bUpper = ( cConv == L'S' || cConv == L'C' );
			const bool bNarrow = ( nLen == LEN_H ) || ( nLen == LEN_NONE && ( bWideDefault ? bUpper : !bUpper ) );
			const bool bChar = ( cConv == L'c' || cConv == L'C' );
			wc16 cOne[2] = { 0, 0 };
			const wc16 *pW = NULL;
			const char *pN = NULL;
			if( bChar )
			{
				cOne[0] = bNarrow ? (wc16)(unsigned char)va_arg( Args, int ) : (wc16)va_arg( Args, int );	// both are promoted to int
				pW = cOne;
			}
			else if( bNarrow ) { pN = va_arg( Args, const char * ); if( !pN ) pN = "(null)"; }
			else { pW = va_arg( Args, const wc16 * ); if( !pW ) pW = L"(null)"; }

			size_t nLenStr = 0;
			if( pW ) { while( pW[nLenStr] && ( nPrec < 0 || bChar || (int)nLenStr < nPrec ) ) nLenStr++; if( bChar ) nLenStr = 1; }
			else { while( pN[nLenStr] && ( nPrec < 0 || (int)nLenStr < nPrec ) ) nLenStr++; }
			const int nPad = ( nWidth > (int)nLenStr ) ? nWidth - (int)nLenStr : 0;
			if( !bLeft ) for( int i = 0; i < nPad; i++ ) Put( ' ' );
			for( size_t i = 0; i < nLenStr; i++ ) Put( pW ? (unsigned)(unsigned short)pW[i] : (unsigned)(unsigned char)pN[i] );
			if( bLeft ) for( int i = 0; i < nPad; i++ ) Put( ' ' );
			continue;
		}

		// everything else: build a narrow spec and format into a temporary
		if( nWidth >= 0 ) nSpec += snprintf( szSpec + nSpec, sizeof(szSpec) - nSpec, "%d", nWidth );
		if( nPrec >= 0 ) nSpec += snprintf( szSpec + nSpec, sizeof(szSpec) - nSpec, ".%d", nPrec );
		char szTmp[512];
		szTmp[0] = 0;
		switch( cConv )
		{
		case L'd': case L'i': case L'u': case L'x': case L'X': case L'o':
			{
				const bool bSigned = ( cConv == L'd' || cConv == L'i' );
				long long v;
				if( nLen == LEN_LL || nLen == LEN_I64 ) v = va_arg( Args, long long );
				else if( nLen == LEN_Z ) v = (long long)va_arg( Args, size_t );
				else if( nLen == LEN_L ) v = bSigned ? (long long)va_arg( Args, int ) : (long long)va_arg( Args, unsigned int );	// MSVC long is 32-bit
				else v = bSigned ? (long long)va_arg( Args, int ) : (long long)va_arg( Args, unsigned int );
				if( nLen == LEN_H ) v = bSigned ? (long long)(short)v : (long long)(unsigned short)v;
				if( nLen == LEN_HH ) v = bSigned ? (long long)(signed char)v : (long long)(unsigned char)v;
				szSpec[nSpec++] = 'l'; szSpec[nSpec++] = 'l'; szSpec[nSpec++] = (char)cConv; szSpec[nSpec] = 0;
				snprintf( szTmp, sizeof(szTmp), szSpec, v );
			}
			break;
		case L'f': case L'F': case L'e': case L'E': case L'g': case L'G': case L'a': case L'A':
			szSpec[nSpec++] = (char)cConv; szSpec[nSpec] = 0;
			snprintf( szTmp, sizeof(szTmp), szSpec, va_arg( Args, double ) );
			break;
		case L'p':
			szSpec[nSpec++] = 'p'; szSpec[nSpec] = 0;
			snprintf( szTmp, sizeof(szTmp), szSpec, va_arg( Args, void * ) );
			break;
		case L'n':
			{
				int *pn = va_arg( Args, int * );
				if( pn ) *pn = (int)nPos;
			}
			break;
		default:
			for( const FmtT *p = pStart; p < pFmt; p++ ) Put( U( *p ) );
			break;
		}
		for( const char *p = szTmp; *p; p++ ) Put( (unsigned char)*p );
	}
	if( nCount ) pOut[ nPos < nCount ? nPos : nCount - 1 ] = 0;
	return nPos;
}

extern "C" {

int port_vsnprintf_ms( char *pszBuf, size_t nCount, const char *pszFormat, va_list Args )
{
	va_list Copy;
	va_copy( Copy, Args );
	size_t n = _Format<char, char, false>( pszBuf, nCount, pszFormat, Copy );
	va_end( Copy );
	if( !nCount || n >= nCount ) return -1;		// truncated: MSVC returns -1
	return (int)n;
}

int port_snprintf_ms( char *pszBuf, size_t nCount, const char *pszFormat, ... )
{
	va_list Args;
	va_start( Args, pszFormat );
	int n = port_vsnprintf_ms( pszBuf, nCount, pszFormat, Args );
	va_end( Args );
	return n;
}

int port_vsnwprintf16( wc16 *pBuf, size_t nCount, const wc16 *pFormat, va_list Args )
{
	va_list Copy;
	va_copy( Copy, Args );
	size_t n = _Format<wc16, wc16, true>( pBuf, nCount, pFormat, Copy );
	va_end( Copy );
	if( n >= nCount ) return -1;			// MSVC: truncated (the buffer still holds a terminated prefix)
	return (int)n;
}

int port_snwprintf16( wc16 *pBuf, size_t nCount, const wc16 *pFormat, ... )
{
	va_list Args;
	va_start( Args, pFormat );
	int n = port_vsnwprintf16( pBuf, nCount, pFormat, Args );
	va_end( Args );
	return n;
}

int port_swprintf16( wc16 *pBuf, size_t nCount, const wc16 *pFormat, ... )
{
	va_list Args;
	va_start( Args, pFormat );
	int n = port_vsnwprintf16( pBuf, nCount, pFormat, Args );
	va_end( Args );
	return n;
}

} // extern "C"
