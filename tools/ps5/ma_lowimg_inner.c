// ma_lowimg_inner: an ordinary SDK payload. The stub (ma_lowimg_stub.c) loads it below 4 GB.
// It reports where its code, globals, string literals and vtable-like tables ended up, and
// checks that libc calls, function pointers and C++-style indirect calls work from there.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

static int g_data = 42;
static const char *g_str = "literal-in-rodata";
static int add(int a, int b) { return a + b; }
static int (*g_fn)(int, int) = add;            // needs a RELATIVE relocation
static int (*g_table[2])(int, int) = { add, add };

static const char *lo(const void *p) { return (uintptr_t)p < 0x100000000ull ? "LOW(<4GB)" : "high"; }

int main(void) {
  int s = 0;
  void *m = malloc(1 << 20);
  printf("=== ma_lowimg_inner pid=%d ===\n", getpid());
  printf("text  main()     %#014lx %s\n", (unsigned long)(uintptr_t)&main, lo((void *)&main));
  printf("data  global     %#014lx %s (value %d)\n", (unsigned long)(uintptr_t)&g_data, lo(&g_data), g_data);
  printf("rodata literal   %#014lx %s (\"%s\")\n", (unsigned long)(uintptr_t)g_str, lo(g_str), g_str);
  printf("fn ptr table     %#014lx %s\n", (unsigned long)(uintptr_t)g_table, lo(g_table));
  printf("stack local      %#014lx %s\n", (unsigned long)(uintptr_t)&s, lo(&s));
  printf("libc malloc(1MB) %#014lx %s\n", (unsigned long)(uintptr_t)m, lo(m));
  int r = g_fn(2, 3) + g_table[1](10, 20);
  printf("indirect calls   %s (got %d)\n", r == 35 ? "OK" : "WRONG", r);
  printf("strlen via libc  %zu\n", strlen(g_str));
  free(m);
  printf("=== inner done ===\n");
  fflush(stdout);
  return 0;
}
