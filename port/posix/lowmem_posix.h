// lowmem_posix.h - see lowmem_posix.cpp.
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Runs pfn(pArg) on a new thread whose stack (nStackBytes) comes from the low arena; waits for it.
// Returns 0 on success (pfn's return value in *pnResult), or an errno value.
int port_RunOnLowStack( int (*pfn)( void * ), void *pArg, size_t nStackBytes, int *pnResult );

// A thread stack below 4 GB (nBytes a multiple of 16 KB), or NULL. On the PS5 app it is anonymous
// memory: the arena is direct memory, and a thread on a direct-memory stack crashes as it starts.
void *port_AllocLowStack( size_t nBytes );
void port_FreeLowStack( void *p, size_t nBytes );

#ifdef __cplusplus
}
#endif
