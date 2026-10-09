// win32_posix_platform.h - the seam between the Win32 emulation (win32_posix.cpp) and the POSIX
// platform backend (headless now; SDL2 or the console APIs later).
#pragma once
#include "windows.h"
#include "Xinput.h"
#include <string>

// Implemented by win32_posix.cpp, called by the backend:
void port_PosixSetDisplaySize( int nWidth, int nHeight );		// what GetSystemMetrics / fake windows report
void port_PosixSetKeyDown( int nVirtualKey, bool bDown );		// GetAsyncKeyState
void port_PosixSetCursorPos( int x, int y );					// GetCursorPos (screen = client coordinates)
void port_PosixPostWindowMessage( UINT nMsg, WPARAM w, LPARAM l );	// to the main (first) window
HWND port_PosixMainWindow( void );
// Raw mouse input: the backend enables it once it can deliver relative motion, then queues packets
// and posts WM_INPUT with the returned handle as lParam.
void port_PosixEnableRawMouse( bool bEnable );
LPARAM port_PosixPushRawMouse( LONG nDX, LONG nDY, USHORT nButtonFlags, SHORT nWheel );
std::string port_PosixResolvePath( const char *pszPath, bool bForCreate );	// '\\' and case fixes

// Implemented by the backend, called by win32_posix.cpp:
void port_PosixPumpEvents( void );								// translate native events into messages
void port_PosixWarpMouse( int x, int y );						// SetCursorPos
void port_PosixCaptureMouse( bool bCapture );					// ClipCursor(rect) / ClipCursor(NULL): relative mode
void port_PosixShowCursor( bool bShow );						// ShowCursor
bool port_PosixGetPadState( DWORD nIndex, XINPUT_STATE *pState );	// XInputGetState; false = not connected
