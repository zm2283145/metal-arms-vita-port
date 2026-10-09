// tchar.h for POSIX builds (narrow characters only).
#pragma once
#include "windows.h"
#define _tcslen strlen
#define _tcscpy strcpy
#define _vsntprintf _vsnprintf
#define _stprintf sprintf
