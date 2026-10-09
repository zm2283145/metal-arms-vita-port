# PS5 tools (console-port branch)

## Running the port

Build `ma_port.elf` as in `docs/posix-build.md`, then build the two helpers:

    $SDK/bin/prospero-clang -Wall -O2 -o ma_put.elf ma_put.c
    $SDK/bin/prospero-clang -Wall -O2 -o ma_run.elf ma_run.c

1. Send `ma_put.elf` to the ELF loader (port 9021); it stays resident and receives files on port 9045.
2. Copy the game over (paths must be under `/data/`):

       python3 ma_put.py <ps5-ip> ma_port.elf /data/metalarms/ma_port.elf \
           <gamedata>/mettlearms_gc.mst /data/metalarms/mettlearms_gc.mst args.txt /data/metalarms/args.txt

   `args.txt` is the command line, for example
   `-mission wecdsneak01 -no-audio -save-dir /data/metalarms/saves -exit-after 25`
   (`NAME=VALUE` entries become environment variables, such as `MA_PORT_VOCAB_CHECK=1`).
3. Send `ma_run.elf` to the ELF loader for each run. It maps `/data/metalarms/ma_port.elf` at
   0x10000000 and calls it; the game's output comes back on the loader socket and the log is written
   to `/data/metalarms/ma_port.log`.

`ps5_sweep.py <ps5-ip> [--world|--mission|--level] [--coop N] [--env NAME=VALUE]... [--tag T] [levels]`
repeats steps 2-3 for every level (with ma_put still listening) and writes
`build-logs/ps5/sweep/summary-<mode>.txt`, comparing assertions with the Windows x64 sweep logs from
`tools/run_level_sweep.py`.

The playable build (`ma_port_sdl`, see `docs/posix-build.md`) also needs Mesa's OSMesa on the console:

    python3 ma_put.py <ps5-ip> <sdk>/target/user/homebrew/lib/libOSMesa.so.8.0.0 /user/homebrew/lib/libOSMesa.so.8

(ma_put accepts paths under `/data/` and `/user/homebrew/`.)

## Memory probes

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

Low-memory runtime test (`port/portable/low_arena.cpp` + `port/posix/lowmem_posix.cpp`): every heap
pointer (malloc, new, std containers, threads) below 4 GB, libc-internal blocks freed correctly, and a
function run by `port_RunOnLowStack` sees its stack below 4 GB. Loaded low through the stub:

    W=-Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc,--wrap=memalign,--wrap=posix_memalign,--wrap=aligned_alloc,--wrap=malloc_usable_size
    $SDK/bin/prospero-clang++ -std=c++17 -O1 -DMA_PS5 -I../../port -o inner.elf \
        ../../port/portable/low_arena.cpp ../../port/posix/lowmem_posix.cpp ma_lowmem_probe.cpp $W
    (then inner_elf.h and ma_lowimg_stub.elf as above)

The same probe builds and passes on Linux x86-64 with g++ and the same `--wrap` flags.
