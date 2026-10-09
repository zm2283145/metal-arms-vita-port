# PS5 probes (console-port branch)

Small ps5-payload-sdk payloads used to choose the PS5 memory strategy. Results:
`docs/ps5-lowmem-probe.md`.

Build (Linux or WSL, with the SDK release unpacked at `$SDK`):

    $SDK/bin/prospero-clang -Wall -O1 -o ma_mmap_probe.elf ma_mmap_probe.c

    $SDK/bin/prospero-clang -Wall -O1 -o inner.elf ma_lowimg_inner.c
    python3 -c "b=open('inner.elf','rb').read();open('inner_elf.h','w').write('unsigned char inner_elf[]={'+','.join(map(str,b))+'};\nunsigned int inner_elf_len=%d;\n'%len(b))"
    $SDK/bin/prospero-clang -Wall -O1 -I. -o ma_lowimg_stub.elf ma_lowimg_stub.c

Run: send the ELF to the console's ELF loader (TCP port 9021). The payload's stdout comes back on
the same socket. `ma_mmap_probe` also writes `/data/ma_mmap_probe.txt` on the console (delete it
afterwards). Both only allocate and free their own memory.

Do not send an `ET_EXEC` (non-PIE) image to the loader: its fixed-address path counts the base
twice and writes out of bounds. Load low images through `ma_lowimg_stub` instead.

Low-memory runtime test (`port/portable/low_arena.cpp` + `port/ps5/lowmem_posix.cpp`): every heap
pointer (malloc, new, std containers, threads) below 4 GB, libc-internal blocks freed correctly, and a
function run by `port_RunOnLowStack` sees its stack below 4 GB. Loaded low through the stub:

    W=-Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc,--wrap=memalign,--wrap=posix_memalign,--wrap=aligned_alloc,--wrap=malloc_usable_size
    $SDK/bin/prospero-clang++ -std=c++17 -O1 -DMA_PS5 -I../../port/portable -I../../port/ps5 -o inner.elf \
        ../../port/portable/low_arena.cpp ../../port/ps5/lowmem_posix.cpp ma_lowmem_probe.cpp $W
    (then inner_elf.h and ma_lowimg_stub.elf as above)

The same probe builds and passes on Linux x86-64 with g++ and the same `--wrap` flags.
