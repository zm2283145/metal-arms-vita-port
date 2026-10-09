// windows.h for the POSIX (Linux / PS5 / Vita) builds of the port.
//
// The Fang2 DX backend and the game are written against Win32 + Direct3D 8. On non-Windows
// targets the port keeps that backend and supplies the pieces of the Win32 API it uses: base
// types and COM plumbing from DXVK's native headers (port/posix/include/native, zlib licence),
// the rest below, implemented in port/posix/win32_posix.cpp. Only what the engine uses.
#pragma once
#include "native/windows_base.h"
#include "native/unknwn.h"
#include "win32_posix.h"
