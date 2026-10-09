// process.h for POSIX builds.
#pragma once
#include <unistd.h>
#define _getpid getpid
#include "windows.h"
#ifdef __cplusplus
extern "C" {
#endif
uintptr_t _beginthreadex( void *pSecurity, unsigned nStack, unsigned (*pfn)( void * ), void *pArg, unsigned nFlags, unsigned *pnId );
void _endthreadex( unsigned nCode );
#ifdef __cplusplus
}
#endif
