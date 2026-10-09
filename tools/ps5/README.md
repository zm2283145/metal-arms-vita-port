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
