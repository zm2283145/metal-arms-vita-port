// platform_posix.h - the POSIX platform backend selected at build time (headless for the Linux test
// build: no window, no input devices, silent audio that still keeps real time).
#pragma once
void posix_PlatformInit( void );
void posix_PlatformShutdown( void );
