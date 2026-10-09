# PS5 low-memory probe (2026-10-09)

Payload: `tools/ps5/ma_mmap_probe.c`, built with ps5-payload-sdk (latest release) using `prospero-clang -O1`,
sent to the console's ELF loader (port 9021) on firmware 13.60. The output came back over the loader socket:

```text
=== ma_mmap_probe pid=736 ===
sizeof(void*)=8
text  main()    0x000200000000 high
data  global    0x000200014000 high
stack local     0x0007eeffbce4 high
malloc(16)      0x000880000500 high
malloc(64MB)    0x000880070020 high

[1] default placement
  mmap(NULL)                         hint=00000000000000 size=  64MB -> 0x00020001c000 high rw-ok

[2] MAP_32BIT
  MAP_32BIT                          hint=00000000000000 size=  64MB -> 0x00020001c000 high rw-ok
  MAP_32BIT                          hint=00000000000000 size= 256MB -> 0x00020001c000 high rw-ok
  MAP_32BIT                          hint=00000000000000 size= 512MB -> 0x00020001c000 high rw-ok

[3] hint only (no MAP_FIXED)
  hint                               hint=0x000010000000 size= 256MB -> 0x000010000000 LOW(<4GB) rw-ok
  hint                               hint=0x000040000000 size= 256MB -> 0x000040000000 LOW(<4GB) rw-ok
  hint                               hint=0x000080000000 size= 256MB -> 0x000080000000 LOW(<4GB) rw-ok
  hint                               hint=0x0000c0000000 size= 256MB -> 0x0000c0000000 LOW(<4GB) rw-ok

[4] MAP_FIXED|MAP_EXCL at low addresses (256MB)
  FIXED|EXCL                         hint=0x000001000000 size= 256MB -> 0x000001000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000011000000 size= 256MB -> 0x000011000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000021000000 size= 256MB -> 0x000021000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000031000000 size= 256MB -> 0x000031000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000041000000 size= 256MB -> 0x000041000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000051000000 size= 256MB -> 0x000051000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000061000000 size= 256MB -> 0x000061000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000071000000 size= 256MB -> 0x000071000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000081000000 size= 256MB -> 0x000081000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x000091000000 size= 256MB -> 0x000091000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x0000a1000000 size= 256MB -> 0x0000a1000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x0000b1000000 size= 256MB -> 0x0000b1000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x0000c1000000 size= 256MB -> 0x0000c1000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x0000d1000000 size= 256MB -> 0x0000d1000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x0000e1000000 size= 256MB -> 0x0000e1000000 LOW(<4GB) rw-ok
  FIXED|EXCL                         hint=0x0000f1000000 size= 256MB -> 0x0000f1000000 LOW(<4GB) rw-ok

[5] large low reservations (FIXED|EXCL)
  FIXED|EXCL 512MB                   hint=0x000020000000 size= 512MB -> 0x000020000000 LOW(<4GB) rw-ok
  FIXED|EXCL 1GB                     hint=0x000040000000 size=1024MB -> 0x000040000000 LOW(<4GB) rw-ok
  FIXED|EXCL 1GB @2GB                hint=0x000080000000 size=1024MB -> 0x000080000000 LOW(<4GB) rw-ok
=== done ===
```

## Conclusions

- Anonymous memory below 4 GB is available and usable: address hints are honoured exactly, and `MAP_FIXED|MAP_EXCL` works across 0x01000000-0xFFFFFFFF, including 1 GB blocks.
- `MAP_32BIT` is silently ignored (returns a high address). Request an explicit low address instead.
- Payload code/data load at 0x200000000, the stack is high, and libc `malloc` returns ~0x880000000.
  Only memory the engine deliberately places low is 32-bit addressable. Pointers to static data
  (string literals, global tables, vtables) are 64-bit unless the ELF itself can be loaded low.


## Follow-up: running the whole payload image below 4 GB

The ELF loader's `ET_EXEC` path adds the base address twice (`base_mirror + p_vaddr`,
`base_addr + p_vaddr`, `base_addr + e_entry` with `base_addr = min_vaddr`). A payload linked at a
low address would make the loader write past its own buffer, so we never send one. Instead
`tools/ps5/ma_lowimg_stub.c` embeds an ordinary SDK payload (`tools/ps5/ma_lowimg_inner.c`)
and does the loader's ET_DYN steps itself, inside its own process, with a base we choose
(0x10000000):
it copies the PT_LOADs, applies R_X86_64_RELATIVE, sets protections (`kernel_mprotect` for the
executable segment) and calls `e_entry` with `payload_get_args()`. The SDK runtime in the inner
image then resolves its own imports as usual. Result on the 13.60 console:

```text
=== ma_lowimg_stub: inner.elf 110920 bytes, type 3 ===
image mapped at 0x10000000 size 0x18000
applied 142 RELATIVE relocations
segment 0 at 0x10000000 len 0xc000 flags 7 -> ok
segment 1 at 0x1000c000 len 0x8000 flags 6 -> ok
segment 2 at 0x10014000 len 0x4000 flags 6 -> ok
calling inner entry 0x10000194
=== ma_lowimg_inner pid=742 ===
text  main()     0x000010000000 LOW(<4GB)
data  global     0x000010014000 LOW(<4GB) (value 42)
rodata literal   0x00001000e805 LOW(<4GB) ("literal-in-rodata")
fn ptr table     0x000010014010 LOW(<4GB)
stack local      0x0007eeffbc4c high
libc malloc(1MB) 0x000880090020 high
indirect calls   OK (got 35)
strlen via libc  17
=== inner done ===
```

So code, globals, string literals and function-pointer tables can all live below 4 GB. Only
the stack and libc `malloc` stay high; the engine's heap comes from its own arena, and a game
thread can be given a low stack (`pthread_attr_setstack`). The loader stayed up afterwards.

## Test 3: the low-memory runtime (2026-10-09)

`tools/ps5/ma_lowmem_probe.cpp` built with `port/portable/low_arena.cpp` and `port/posix/lowmem_posix.cpp`
(`--wrap` malloc family, global new/delete, `port_RunOnLowStack`), loaded at 0x10000000 by
`ma_lowimg_stub`. **Passed:** every allocation the program makes (malloc, aligned_alloc, new, std::string /
vector / map / shared_ptr, 4 threads x 200,000 malloc/free) lands in the arena at 0x40000000; blocks
libc allocates internally (strdup) stay in its own heap and are still freed and realloc'd correctly; a
function run with `port_RunOnLowStack` has its stack in the arena, recurses 2,000 frames deep, and can
call printf and malloc.

```n=== ma_lowimg_stub: inner.elf 662080 bytes, type 3 ===
image mapped at 0x10000000 size 0x78000
applied 1940 RELATIVE relocations
segment 0 at 0x10000000 len 0x44000 flags 7 -> ok
segment 1 at 0x10044000 len 0x30000 flags 6 -> ok
segment 2 at 0x10074000 len 0x4000 flags 6 -> ok
calling inner entry 0x10037044
=== ma_lowmem_probe ===
  main stack local                   0x0007eeffbc20 (expected high)
  malloc(100)                        0x000040000010 LOW
  malloc(64 MB)                      0x000040000090 LOW
  calloc                             0x0000440000a0 LOW
  aligned_alloc(4096)                0x000044001000 LOW
  new int[1000]                      0x000044003010 LOW
  std::string(500)                   0x000044000120 LOW
  std::vector<double>(100000)        0x000044003fc0 LOW
  std::map node                      0x000044000350 LOW
  make_shared                        0x0000440c8128 LOW
  strdup (libc's own malloc)         0x000880009cc0 libc heap
  realloc(strdup block)              0x0000440c8230 LOW
  realloc kept contents: yes
  free(strdup block) via wrapper: OK
  4 threads x 200000 malloc/free: all low
  low-stack thread: local            0x000040103f74 LOW
  low-stack recursion 2000 deep: OK
  low-stack thread: malloc           0x000040000010 LOW
  printf from low stack 5
  port_RunOnLowStack rc=0 result=42
  arena 0x40000000 + 768 MB, check=0, live blocks 104, peak 64 MB
=== PASS (0 failures) ===

```n