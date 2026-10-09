// ma_put: a tiny file receiver for getting the port's files onto the PS5 (console-port branch).
//
// Send it to the ELF loader; it listens on TCP port 9045 and serves one connection at a time:
//   "PUT <bytes> <path>\n" followed by exactly <bytes> bytes  -> writes <path> (creating its directories)
//                                                              replies "OK <bytes>\n" or "ERR <reason>\n"
//   "MKDIR <path>\n"                                         -> "OK\n"
//   "QUIT\n"                                                 -> replies "BYE\n" and exits the payload
// Paths must be under /data/ or /user/homebrew/ (shared libraries the payloads load, such as
// libOSMesa.so.8). tools/ps5/ma_put.py is the PC side.
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define PORT 9045

static int _PathAllowed( const char *p )
{
	if( strstr( p, "/../" ) ) return 0;
	return !strncmp( p, "/data/", 6 ) || !strncmp( p, "/user/homebrew/", 15 );
}

static int _ReadLine( int fd, char *buf, int max )
{
	int n = 0;
	while( n < max - 1 )
	{
		char c;
		int r = (int)read( fd, &c, 1 );
		if( r <= 0 ) return -1;
		if( c == '\n' ) break;
		buf[n++] = c;
	}
	buf[n] = 0;
	return n;
}

static void _Reply( int fd, const char *s ) { (void)write( fd, s, strlen( s ) ); }

static void _MkDirs( const char *path )
{
	char tmp[1024];
	snprintf( tmp, sizeof(tmp), "%s", path );
	for( char *p = tmp + 1; *p; p++ )
		if( *p == '/' ) { *p = 0; mkdir( tmp, 0777 ); *p = '/'; }
}

static int _Serve( int c )
{
	static char buf[1 << 20];
	char line[1200];
	while( _ReadLine( c, line, sizeof(line) ) >= 0 )
	{
		if( !strcmp( line, "QUIT" ) ) { _Reply( c, "BYE\n" ); return 1; }
		if( !strncmp( line, "MKDIR ", 6 ) )
		{
			if( !_PathAllowed( line + 6 ) ) { _Reply( c, "ERR path must be under /data/ or /user/homebrew/\n" ); continue; }
			_MkDirs( line + 6 ); mkdir( line + 6, 0777 ); _Reply( c, "OK\n" ); continue;
		}
		long long size = 0;
		char path[1024];
		if( sscanf( line, "PUT %lld %1023[^\n]", &size, path ) != 2 ) { _Reply( c, "ERR syntax\n" ); return 0; }
		if( !_PathAllowed( path ) ) { _Reply( c, "ERR path must be under /data/ or /user/homebrew/\n" ); return 0; }
		_MkDirs( path );
		char tmp[1100];
		snprintf( tmp, sizeof(tmp), "%s.part", path );
		int fd = open( tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666 );
		if( fd < 0 ) { char e[128]; snprintf( e, sizeof(e), "ERR open %d\n", errno ); _Reply( c, e ); return 0; }
		long long left = size;
		int ok = 1;
		while( left > 0 )
		{
			int want = left > (long long)sizeof(buf) ? (int)sizeof(buf) : (int)left;
			int r = (int)read( c, buf, want );
			if( r <= 0 ) { ok = 0; break; }
			if( write( fd, buf, r ) != r ) { ok = 0; break; }
			left -= r;
		}
		close( fd );
		if( !ok ) { unlink( tmp ); _Reply( c, "ERR transfer\n" ); return 0; }
		rename( tmp, path );
		char r[64];
		snprintf( r, sizeof(r), "OK %lld\n", size );
		_Reply( c, r );
		printf( "ma_put: wrote %s (%lld bytes)\n", path, size );
		fflush( stdout );
	}
	return 0;
}

int main( void )
{
	// Its stdout is the ELF loader's socket, which the sender may close: keep running regardless.
	signal( SIGPIPE, SIG_IGN );
	int s = socket( AF_INET, SOCK_STREAM, 0 );
	int one = 1;
	setsockopt( s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one) );
	struct sockaddr_in a;
	memset( &a, 0, sizeof(a) );
	a.sin_family = AF_INET;
	a.sin_port = htons( PORT );
	a.sin_addr.s_addr = htonl( INADDR_ANY );
	if( bind( s, (struct sockaddr *)&a, sizeof(a) ) || listen( s, 1 ) ) { printf( "ma_put: cannot listen on %d (errno %d)\n", PORT, errno ); return 1; }
	printf( "ma_put: listening on port %d\n", PORT );
	fflush( stdout );
	for( ;; )
	{
		int c = accept( s, NULL, NULL );
		if( c < 0 ) continue;
		int quit = _Serve( c );
		close( c );
		if( quit ) break;
	}
	close( s );
	printf( "ma_put: done\n" );
	return 0;
}
