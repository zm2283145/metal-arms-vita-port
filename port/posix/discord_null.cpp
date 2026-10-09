// discord_null.cpp - Discord Rich Presence is off on POSIX (port/discord_rpc.cpp talks to Discord's
// Windows named pipe).
#include "discord_rpc.h"
void discord_SetLog( void (*)( const char * ) ) {}
bool discord_Start( const char *, const char *, const char * ) { return false; }
void discord_SetActivity( const char *, const char *, bool ) {}
void discord_Stop() {}
