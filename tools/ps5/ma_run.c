// ma_run: load the Metal Arms port (an SDK payload ELF on the console's storage) at a fixed address
// below 4 GB inside this process, then run it. Same loading as ma_lowimg_stub.c (copy PT_LOADs, apply
// R_X86_64_RELATIVE, set protections, call e_entry with the payload args); the ELF comes from a file
// so the 30 MB game image does not have to go through the ELF loader's socket every time.
// Usage: send ma_run.elf to the ELF loader; it runs /data/metalarms/ma_port.elf (MA_RUN_ELF overrides
// at build time). The game's stdout comes back on the same socket.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <elf.h>
#include <sys/mman.h>
#include <ps5/kernel.h>
#include <ps5/payload.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/stat.h>

#ifndef MA_RUN_ELF
#define MA_RUN_ELF "/data/metalarms/ma_port.elf"
#endif

#ifndef MAP_EXCL
#define MAP_EXCL 0x00004000
#endif
#define LOW_BASE 0x10000000ul
#define PG 0x4000ul
#define TRUNC(x) ((x) & ~(PG - 1))
#define ROUND(x) (((x) + PG - 1) & ~(PG - 1))

static int pflags(int f) { return ((f & PF_R) ? PROT_READ : 0) | ((f & PF_W) ? PROT_WRITE : 0) | ((f & PF_X) ? PROT_EXEC : 0); }

int main(void) {
  int fd = open(MA_RUN_ELF, O_RDONLY);
  struct stat st;
  if (fd < 0 || fstat(fd, &st)) { printf("ma_run: cannot open %s (errno %d)\n", MA_RUN_ELF, errno); return 1; }
  uint8_t *elf = malloc(st.st_size);
  size_t got = 0;
  while (elf && got < (size_t)st.st_size) { ssize_t n = read(fd, elf + got, st.st_size - got); if (n <= 0) break; got += n; }
  close(fd);
  if (!elf || got != (size_t)st.st_size) { printf("ma_run: cannot read %s\n", MA_RUN_ELF); return 1; }
  const Elf64_Ehdr *eh = (const Elf64_Ehdr *)elf;
  const Elf64_Phdr *ph = (const Elf64_Phdr *)(elf + eh->e_phoff);
  const Elf64_Shdr *sh = (const Elf64_Shdr *)(elf + eh->e_shoff);
  printf("=== ma_run: %s %ld bytes, type %d ===\n", MA_RUN_ELF, (long)st.st_size, eh->e_type);
  if (memcmp(eh->e_ident, ELFMAG, SELFMAG) || eh->e_type != ET_DYN) { printf("ma_run: not an ET_DYN ELF\n"); return 1; }

  uint64_t lo = ~0ul, hi = 0;
  for (int i = 0; i < eh->e_phnum; i++) if (ph[i].p_type == PT_LOAD) {
    if (ph[i].p_vaddr < lo) lo = ph[i].p_vaddr;
    if (ph[i].p_vaddr + ph[i].p_memsz > hi) hi = ph[i].p_vaddr + ph[i].p_memsz;
  }
  lo = TRUNC(lo); hi = ROUND(hi);
  if (lo != 0) { printf("unexpected min vaddr %#lx\n", (unsigned long)lo); return 1; }
  uint8_t *base = mmap((void *)LOW_BASE, hi, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED | MAP_EXCL, -1, 0);
  if (base == MAP_FAILED) { printf("mmap low failed errno=%d\n", errno); return 1; }
  printf("image mapped at %#lx size %#lx\n", (unsigned long)base, (unsigned long)hi);

  for (int i = 0; i < eh->e_phnum; i++)
    if (ph[i].p_type == PT_LOAD && ph[i].p_filesz)
      memcpy(base + ph[i].p_vaddr, elf + ph[i].p_offset, ph[i].p_filesz);

  int nrel = 0;
  for (int i = 0; i < eh->e_shnum; i++) {
    if (sh[i].sh_type != SHT_RELA) continue;
    const Elf64_Rela *r = (const Elf64_Rela *)(elf + sh[i].sh_offset);
    for (unsigned j = 0; j < sh[i].sh_size / sizeof(Elf64_Rela); j++)
      if ((r[j].r_info & 0xffffffff) == R_X86_64_RELATIVE) { *(uint64_t *)(base + r[j].r_offset) = (uint64_t)base + r[j].r_addend; nrel++; }
  }
  printf("applied %d RELATIVE relocations\n", nrel);

  for (int i = 0; i < eh->e_phnum; i++) {
    if (ph[i].p_type != PT_LOAD || !ph[i].p_memsz) continue;
    intptr_t a = (intptr_t)(base + TRUNC(ph[i].p_vaddr));
    size_t n = ROUND(ph[i].p_vaddr + ph[i].p_memsz) - TRUNC(ph[i].p_vaddr);
    int rc = (ph[i].p_flags & PF_X) ? kernel_mprotect(getpid(), a, n, pflags(ph[i].p_flags)) : mprotect((void *)a, n, pflags(ph[i].p_flags));
    printf("segment %d at %#lx len %#zx flags %d -> %s\n", i, (unsigned long)a, n, ph[i].p_flags, rc ? "PROTECT FAILED" : "ok");
    if (rc) return 1;
  }

  int (*entry)(payload_args_t *) = (int (*)(payload_args_t *))(base + eh->e_entry);
  printf("calling game entry %#lx\n", (unsigned long)(uintptr_t)entry);
  fflush(stdout);
  int rc = entry(payload_get_args());
  printf("game returned %d\n", rc);
  return rc;
}
