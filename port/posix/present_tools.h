// present_tools.h - test aids shared by the POSIX platform backends (present_tools.cpp):
//   MA_PORT_FRAME_LOG=N   a line on stderr every N presented frames
// (Screenshots: -shots <dir> [-shot-every N], written by port/compat/d3d8_compat.cpp as on Windows.)
#pragma once
void port_PosixInstallPresentTools( void );

// On demand: the next presented frame's back buffer (32-bit BGRA, top-down) goes to pfnSink once.
typedef void (*PortShotSinkFn)( const void *pPixels, unsigned w, unsigned h, unsigned nPitch );
void port_PosixRequestShot( PortShotSinkFn pfnSink );
