// direct.h for POSIX builds.
#pragma once
#include <sys/stat.h>
#include <unistd.h>
#define _mkdir(p) mkdir((p), 0777)
#define _getcwd getcwd
#define _chdir chdir
