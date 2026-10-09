// vo_probe: who holds the PS5's video out? Prints the running BigApp and tries sceVideoOutOpen for
// the system user and the foreground user (closing any handle it gets). Changes nothing.
#include <stdio.h>
#include <errno.h>
#include <string.h>
int sceSystemServiceGetAppIdOfRunningBigApp( void );
int sceUserServiceGetForegroundUser( int *pUser );
int sceUserServiceInitialize( void *p );
int sceVideoOutOpen( int user, int bus, int index, const void *param );
int sceVideoOutClose( int handle );
int main( void )
{
	setvbuf( stdout, NULL, _IONBF, 0 );
	printf( "vo_probe: running BigApp id: 0x%x\n", sceSystemServiceGetAppIdOfRunningBigApp() );
	int user = -1;
	sceUserServiceInitialize( NULL );
	int e = sceUserServiceGetForegroundUser( &user );
	printf( "foreground user: 0x%x (err 0x%x)\n", user, e );
	int users[2] = { 0xff, user };
	for( int i = 0; i < 2; i++ )
		for( int bus = 0; bus < 2; bus++ )
		{
			errno = 0;
			int h = sceVideoOutOpen( users[i], bus, 0, NULL );
			printf( "sceVideoOutOpen(user 0x%x, bus %d) -> 0x%x (errno %d %s)\n", users[i], bus, h, errno, h < 0 ? strerror( errno ) : "" );
			if( h >= 0 ) sceVideoOutClose( h );
		}
	printf( "vo_probe: done\n" );
	return 0;
}
