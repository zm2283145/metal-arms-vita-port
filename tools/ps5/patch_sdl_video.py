#!/usr/bin/env python3
"""patch_sdl_video.py - the ps5-payload-dev SDL2 video driver with a 32 MB framebuffer allocation.

SDL_ps5video.c asks for 64 MB of main direct memory in one piece for its two 1080p scan-out
buffers; a payload process gets at most 32 MB (sceKernelAllocateMainDirectMemory: EAGAIN), and
SDL_Init then fails. 32 MB still holds two tiled 1920x1080 buffers. This extracts SDL_ps5video.c.o
from libSDL2.a and changes its two 0x4000000 immediates to 0x2000000; posix.cmake links the result
ahead of the archive.

  patch_sdl_video.py <libSDL2.a> <llvm-ar> <out.o>
"""
import os, subprocess, sys, tempfile

lib, ar, out = sys.argv[1:4]
with tempfile.TemporaryDirectory() as d:
    subprocess.run([ar, "x", os.path.abspath(lib), "SDL_ps5video.c.o"], cwd=d, check=True)
    data = bytearray(open(os.path.join(d, "SDL_ps5video.c.o"), "rb").read())
size_arg = bytes.fromhex("bf00000004be00000200")   # mov edi, 0x4000000 ; mov esi, 0x20000
size_store = bytes.fromhex("49c7475800000004")     # mov qword [r15+0x58], 0x4000000 (memsize)
for pattern, at in ((size_arg, 4), (size_store, 7)):
    if data.count(pattern) != 1:
        sys.exit(f"patch_sdl_video.py: pattern {pattern.hex()} not found exactly once (SDL changed?)")
    data[data.index(pattern) + at] = 0x02
open(out, "wb").write(data)
