// lowmem_posix.h - see lowmem_posix.cpp.
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Runs pfn(pArg) on a new thread whose stack (nStackBytes) comes from the low arena; waits for it.
// Returns 0 on success (pfn's return value in *pnResult), or an errno value.
int port_RunOnLowStack( int (*pfn)( void * ), void *pArg, size_t nStackBytes, int *pnResult );

#ifdef __cplusplus
}
#endif
