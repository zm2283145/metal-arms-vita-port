# Console port plan: PS Vita and PS5 homebrew

Branch: `portable` (from `x86-port`). Started 2026-10-09.

This file is the roadmap and status for taking the Windows port to **PS Vita** (VitaSDK + vitaGL)
and **PS5 homebrew on firmware 13.60** (ps5-payload-sdk + ps5-opengl). The Windows build stays the
reference: every phase has to keep `ma_port.exe` building and behaving the same.

## Why the two targets differ

| | PS Vita | PS5 (13.60 homebrew) |
|---|---|---|
| CPU | 4x Cortex-A9, 333-444 MHz, **32-bit ARM** | 8x Zen 2, **x86-64 only** |
| Pointer size | 4 bytes (same as today) | 8 bytes (engine assumes 4) |
| GPU API | vitaGL: GLES2-like, fixed-function emulation, Cg/GXP shaders | ps5-opengl: OpenGL 3.3 / 4.6 **Core** over AGC (no fixed function) |
| Memory | ~365 MB app + 128 MB CDRAM (plenty: the data was built for GC's 24+16 MB) | plenty |
| Hard part | frame rate on a slow CPU; load-time conversion cost | 64-bit pointer cleanup of on-disk structures and the AMX VM |
| Movies | no Bink library for ARM: FFmpeg's Bink decoder, or pre-transcode to MP4 + `sceAvPlayer` | same choice |

Both are little-endian, so `port/gcdata.cpp` / `gcmesh.cpp` / `gcaudio.cpp` (GC big-endian to host)
carry over unchanged.

## Phases

### Phase 1 - platform-neutral engine (on Windows)

1. **No x86 assembly** - *done in this branch.* `MA_NO_ASM` (CMake) sets `_FANGDEF_NO_ASM`, so
   `FANG_X86_ASM` is 0:
   - `dx/fdx8math.inl`: the 13 active blocks (rsqrtss/rcpss approximations, x87 fistp/fsqrt/fsin/fcos)
     use `sqrtf`/`sinf`/`cosf`/`lrintf`. The fistp conversions keep round-to-nearest; the engine never
     changes the FPU rounding mode.
   - `dx/fdx8gcmath_quat.inl`: the 8 active SSE blocks (`CFQuatA::MulPoint`/`InvMulPoint`,
     `CFTQuatA::Mul`/`MulPoint`) are translated one instruction at a time by
     `tools/asm_to_sse_emu.py` onto `port/portable/sse_emu.h`. Same operations in the same order,
     so the results should be bit-identical.
   - `dx/fdx8cpu.cpp`, `dx/fdx8timer.cpp`: CPUID/RDTSC are replaced by
     `port/portable/platform_clock.h` (QPC / `sceKernelGetProcessTimeWide` / `clock_gettime`).
   - `dx/fdx8collasm.asm` is not built: nothing in the engine or game calls it.
   - `fmath_vec.h` includes `xmmintrin.h` only on x86/x64.
   - All other inline asm (fdx8math_vec/mtx/quat, the rest of fdx8gcmath_*) is already compiled
     out by the GC data layout (`FANG_WINGC`). The SSE intrinsics in `fdx8math_mtx.cpp` are too.
   - Verification: `portable_math_test` built in both trees + `tools/compare_portable_math.py`
     (see "Checking" below).
2. **Platform layer** - next. Put the Win32/DirectX-specific services behind small interfaces,
   with SDL2 as the first non-Windows implementation (SDL2 exists for both Vita and the PS5 SDK):
   - window / video mode / present: `port/pc_display.cpp`, `dx/fdx8vid.cpp`
   - input: `port/pc_input.cpp` (XInput/RawInput) -> SDL game controller + Vita `SceCtrl` (touch later)
   - audio output: `dx/fdx8audio.cpp` (DirectSound) -> SDL audio / `sceAudioOut`; `port/gcaudio.cpp`
     already decodes MusyX/DSP-ADPCM to PCM
   - threads: the Win32 thread class in `dx/fdx8loop.cpp` -> SDL threads / pthreads
   - files and saves: `dx/fdx8file.cpp`, `dx/fdx8storage.cpp` -> `ux0:data/MetalArms/` on Vita,
     `/data/MetalArms/` on PS5
   - timer: the QueryPerformanceCounter path in `dx/fdx8timer.cpp` -> `platform_clock.h`
   - movies: `dx/fdx8movie2.cpp` (Bink 1) -> FFmpeg `libavcodec` Bink decoder, or offline MP4
3. **Renderer on OpenGL** - the biggest single job. The engine talks to D3D8 through
   `port/compat/d3d8.h`. That layer currently forwards to D3D9; add a second implementation that
   forwards to OpenGL. The engine uses 57 device methods. Its shaders are 243 D3D8 assembly
   programs (`.nvv`/`.nvp`) that need translating to GLSL with a script, in the spirit of
   `tools/build_shaders.py`. Target a subset that runs on both vitaGL (GLES2-class) and GL 3.3 Core.
   Fixed-function D3D state becomes a small set of generated "uber" shaders, since ps5-opengl has
   no fixed function.
4. **Linux/x86 build** as the proving ground: once 2 and 3 exist, an SDL2 + GL build can be
   debugged with normal desktop tools before any console work.

### Phase 2 - PS Vita

- VitaSDK CMake toolchain target, `vitaGL`, SDL2-Vita; package as VPK; data in `ux0:data/MetalArms/`.
- Precompile shaders to GXP. Runtime Cg compiles cost seconds per scene, and vitaGL's binary
  cache is fragile, so avoid both.
- Offline asset cache: convert GC textures/meshes once on PC and keep CMPR as DXT1 (the Vita GPU
  samples DXT1 directly) rather than expanding to ARGB at every load as the PC build does.
- Watch unaligned access: VFP/NEON loads fault on misaligned addresses that x86 accepts. Packed GC
  records must be read with `memcpy`-style accessors.
- Expect frame-rate work: solo campaign is the realistic goal; 2-player split-screen maybe, 4 no.

### Phase 3 - PS5 (13.60)

- 64-bit cleanup first, done and tested as a **Windows x64** build (ASan available) before any
  console build. `MA_X64_SCAN` gives the inventory (see below).
- The resource loader pointerizes offsets inside structures read from disk. Every such structure
  needs either a 64-bit in-memory twin built at load time, or a fixed 32-bit offset/handle
  representation. AMX (SmallAMX) uses 32-bit cells and needs its 64-bit build mode or an
  address-translation layer for natives.
- Then ps5-payload-sdk + ps5-opengl (GL 3.3 Core), SDL2 bridge; package as a homebrew title folder.

## Checking

Portable math equivalence (Windows, Visual Studio 2026 generator shown):

    cmake -S . -B build-base  -G "Visual Studio 18 2026" -A Win32
    cmake -S . -B build-noasm -G "Visual Studio 18 2026" -A Win32 -DMA_NO_ASM=ON
    cmake --build build-base  --config Release --target ma_port portable_math_test
    cmake --build build-noasm --config Release --target ma_port portable_math_test
    build-base\Release\portable_math_test.exe  asm.txt
    build-noasm\Release\portable_math_test.exe noasm.txt
    python tools\compare_portable_math.py asm.txt noasm.txt

64-bit inventory:

    cmake -S . -B build-x64scan -G "Visual Studio 18 2026" -A x64 -DMA_X64_SCAN=ON
    cmake --build build-x64scan --config Release --target fang2 ma_game -- /p:BuildProjectReferences=false
    python tools\x64_scan_report.py build-logs\x64scan-build.log > docs\x64-scan.md

## Status log

- 2026-10-09: branch created; upstream `x86-port` merged (2 doc commits). Phase 1.1 implemented.
