/* ps5app_libc.c - C runtime pieces the PS5 folder title needs next to the OpenGL runtime.
 *
 * port/ps5app/mkapp.sh compiles this into the app instead of ps5-opengl's
 * native-app/runtime_shims.c, whose constructor would point stdout/stderr at its own log file
 * (platform_ps5app.cpp sends them to /download0/ma_ps5.log and the PC). The rest matches it, plus
 * the libc functions a folder title only sees through libScePosixForWebKit (not loaded for
 * folder titles: an import would resolve to garbage). */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int sceKernelUsleep(uint32_t microseconds);

/* app_crt: main() returned. The shell treats a title that exits as a crash; stay until closed. */
__attribute__((noreturn)) void catchReturnFromMain(int status)
{
    printf("[ps5] main returned %d\n", status);
    fflush(NULL);
    for (;;) sceKernelUsleep(100000);
}

void ps5_opengl_glapi_tls_context_init(void) __asm__("_ZTH23_mesa_glapi_tls_Context");
void ps5_opengl_glapi_tls_context_init(void) {}

__attribute__((noreturn)) void __assert(const char *function, const char *file, int line,
                                        const char *expression)
{
    fprintf(stderr, "assertion failed: %s (%s:%d, %s)\n", expression, file, line, function);
    abort();
}

int mkstemp(char *name)
{
    static uint32_t counter;
    const size_t length = name != NULL ? strlen(name) : 0;
    if (length < 6 || memcmp(name + length - 6, "XXXXXX", 6) != 0) { errno = EINVAL; return -1; }
    for (int attempt = 0; attempt < 64; ++attempt) {
        static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
        uint32_t v = (uint32_t)getpid() * 2654435761u + ++counter * 40503u;
        for (int i = 0; i < 6; ++i, v /= 36u) name[length - 6 + i] = digits[v % 36u];
        const int fd = open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0 || errno != EEXIST) return fd;
    }
    errno = EEXIST;
    return -1;
}

int mkstemps(char *name, int suffix_length) { (void)name; (void)suffix_length; errno = ENOSYS; return -1; }
int isatty(int fd) { (void)fd; errno = ENOTTY; return 0; }
void openlog(const char *identifier, int option, int facility) { (void)identifier; (void)option; (void)facility; }
FILE *popen(const char *command, const char *mode) { (void)command; (void)mode; errno = ENOSYS; return NULL; }
int pclose(FILE *stream) { (void)stream; errno = ENOSYS; return -1; }

/* Missing from the boilerplate's clean-room libc.prx. Times are UTC (save-file timestamps). */
#include <time.h>

static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

time_t timegm(struct tm *tm)
{
    int64_t y = tm->tm_year + 1900, mo = tm->tm_mon;
    y += mo / 12; mo %= 12; if (mo < 0) { mo += 12; --y; }
    return (time_t)(days_from_civil(y, (unsigned)mo + 1, 1) + tm->tm_mday - 1) * 86400 +
           tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec;
}

struct tm *gmtime_r(const time_t *t, struct tm *tm)
{
    int64_t s = (int64_t)*t, z = s >= 0 ? s / 86400 : (s - 86399) / 86400;
    int64_t sod = s - z * 86400;
    tm->tm_hour = (int)(sod / 3600); tm->tm_min = (int)(sod / 60 % 60); tm->tm_sec = (int)(sod % 60);
    tm->tm_wday = (int)((z + 4) % 7 + 7) % 7;
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    const int64_t y = (int64_t)yoe + era * 400 + (m <= 2);
    tm->tm_year = (int)(y - 1900); tm->tm_mon = (int)m - 1; tm->tm_mday = (int)d;
    tm->tm_yday = (int)(days_from_civil(y, m, d) - days_from_civil(y, 1, 1));
    tm->tm_isdst = 0;
    return tm;
}

struct tm *localtime_r(const time_t *t, struct tm *tm) { return gmtime_r(t, tm); }

char *strsignal(int sig)
{
    static char text[32];
    snprintf(text, sizeof(text), "signal %d", sig);
    return text;
}

/* No unwinder symbol table here: crash reports print raw addresses only. */
int backtrace(void **frames, int size) { (void)frames; (void)size; return 0; }
char **backtrace_symbols(void *const *frames, int size) { (void)frames; (void)size; return NULL; }

/* libc++abi's thread_local destructor registration: the game's threads live until the process
 * ends, so their thread_local destructors are not needed. */
int __cxa_thread_atexit_impl(void (*dtor)(void *), void *object, void *dso)
{
    (void)dtor; (void)object; (void)dso;
    return 0;
}

/* readlink lives in libkernel_sys, which a sandboxed folder title cannot load (the title then
 * fails to start); nothing here needs symbolic links. */
#include <sys/types.h>
ssize_t readlink(const char *path, char *buffer, size_t size)
{
    (void)path; (void)buffer; (void)size;
    errno = ENOSYS;
    return -1;
}

/* Diagnostics: every thread the process starts is logged (start routine and creator). */
#include <pthread.h>
#include <stdio.h>
void port_ConsoleLogHook(const char *psz) __attribute__((weak));
int __real_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg);
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg)
{
    if (port_ConsoleLogHook) {
        char sz[160];
        snprintf(sz, sizeof(sz), "[thread] start %p arg %p from %p\n", (void *)fn, arg, __builtin_return_address(0));
        port_ConsoleLogHook(sz);
    }
    return __real_pthread_create(t, a, fn, arg);
}
