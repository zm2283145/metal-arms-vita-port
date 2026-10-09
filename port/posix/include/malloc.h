// malloc.h for POSIX builds: the PS5 SDK has no <malloc.h> (it is <stdlib.h> there).
#pragma once
#if defined(__PROSPERO__)
#include <stdlib.h>
#else
#include_next <malloc.h>
#endif
