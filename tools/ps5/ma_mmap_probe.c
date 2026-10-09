// ma_mmap_probe: can a PS5 homebrew payload get memory below 4 GB?
// (Metal Arms console-port branch, strategy A test.) Allocates, touches and frees
// only its own memory; prints to stdout (elfldr returns it over the socket) and
// also writes /data/ma_mmap_probe.txt.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>

#ifndef MAP_32BIT
#define MAP_32BIT 0x00080000
#endif
#ifndef MAP_EXCL
#define MAP_EXCL 0x00004000
#endif

static FILE *g_f;
static int g_data = 1;

#define OUT(...) do { printf(__VA_ARGS__); if (g_f) fprintf(g_f, __VA_ARGS__); } while (0)

static const char *low(void *p) { return ((uintptr_t)p + 0) < 0x100000000ull ? "LOW(<4GB)" : "high"; }

static int touch(void *p, size_t n) {
  volatile unsigned char *b = (volatile unsigned char *)p;
  b[0] = 0xA5; b[n / 2] = 0x5A; b[n - 1] = 0xC3;
  return b[0] == 0xA5 && b[n / 2] == 0x5A && b[n - 1] == 0xC3;
}

static void try_map(const char *what, void *hint, size_t n, int flags) {
  void *p = mmap(hint, n, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | flags, -1, 0);
  if (p == MAP_FAILED) { OUT("  %-34s hint=%#014lx size=%4zuMB -> FAILED errno=%d (%s)\n", what, (unsigned long)(uintptr_t)hint, n >> 20, errno, strerror(errno)); return; }
  int ok = touch(p, n);
  OUT("  %-34s hint=%#014lx size=%4zuMB -> %#014lx %s %s\n", what, (unsigned long)(uintptr_t)hint, n >> 20, (unsigned long)(uintptr_t)p, low(p), ok ? "rw-ok" : "RW-FAIL");
  munmap(p, n);
}

int main(void) {
  int stackvar = 0;
  g_f = fopen("/data/ma_mmap_probe.txt", "w");
  OUT("=== ma_mmap_probe pid=%d ===\n", getpid());
  OUT("sizeof(void*)=%zu\n", sizeof(void *));
  OUT("text  main()    %#014lx %s\n", (unsigned long)(uintptr_t)&main, low((void *)&main));
  OUT("data  global    %#014lx %s\n", (unsigned long)(uintptr_t)&g_data, low(&g_data));
  OUT("stack local     %#014lx %s\n", (unsigned long)(uintptr_t)&stackvar, low(&stackvar));
  void *m1 = malloc(16), *m2 = malloc(64u << 20);
  OUT("malloc(16)      %#014lx %s\n", (unsigned long)(uintptr_t)m1, low(m1));
  OUT("malloc(64MB)    %#014lx %s\n", (unsigned long)(uintptr_t)m2, low(m2));
  free(m1); free(m2);

  OUT("\n[1] default placement\n");
  try_map("mmap(NULL)", NULL, 64u << 20, 0);

  OUT("\n[2] MAP_32BIT\n");
  try_map("MAP_32BIT", NULL, 64u << 20, MAP_32BIT);
  try_map("MAP_32BIT", NULL, 256u << 20, MAP_32BIT);
  try_map("MAP_32BIT", NULL, 512u << 20, MAP_32BIT);

  OUT("\n[3] hint only (no MAP_FIXED)\n");
  uintptr_t hints[] = { 0x10000000, 0x40000000, 0x80000000, 0xC0000000 };
  for (unsigned i = 0; i < sizeof(hints) / sizeof(hints[0]); i++)
    try_map("hint", (void *)hints[i], 256u << 20, 0);

  OUT("\n[4] MAP_FIXED|MAP_EXCL at low addresses (256MB)\n");
  for (uintptr_t a = 0x01000000; a < 0x100000000ull; a += 0x10000000)
    try_map("FIXED|EXCL", (void *)a, 256u << 20, MAP_FIXED | MAP_EXCL);

  OUT("\n[5] large low reservations (FIXED|EXCL)\n");
  try_map("FIXED|EXCL 512MB", (void *)0x20000000, 512u << 20, MAP_FIXED | MAP_EXCL);
  try_map("FIXED|EXCL 1GB", (void *)0x40000000, 1024u << 20, MAP_FIXED | MAP_EXCL);
  try_map("FIXED|EXCL 1GB @2GB", (void *)0x80000000, 1024u << 20, MAP_FIXED | MAP_EXCL);

  OUT("=== done ===\n");
  if (g_f) fclose(g_f);
  fflush(stdout);
  return 0;
}
