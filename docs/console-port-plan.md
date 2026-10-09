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
     (see "Checking" below). Result 2026-10-09: **PASS**. The SSE translations of all 10 quaternion
     entry points are bit-identical to the asm over 20,000 random inputs each, including aliasing
     cases. The x87 Acu* functions match exactly, fistp conversions are bit-identical (including
     the original's 0x80000000 for out-of-range values), and the rsqrtss/rcpss approximations are
     within their documented precision. Both `ma_port.exe` variants build.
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

**x64 compile status (2026-10-09, `MA_X64_SCAN`):** the engine (Fang2), the AMX VM and all game code
compile as x64 with **one** compile error: the port's own layout assertion in
`ma/App/ma/Ai/AIGraph.cpp` (`sizeof(CAIGraph) == 40`). The `.gt` graph file is read directly into a
`CAIGraph` whose pointer members hold 32-bit offsets. That is the general 64-bit pattern, caught at
one place by a check. Pointer-size warnings before the macro fixes: **2,494 unique sites**.
About 1,200 of them came from three macros (`FCLASS_STACKMEM_ALIGN`/`NOALIGN` debug asserts,
`FANG_OFFSETOF`), now fixed. The remainder (see `docs/x64-scan.md`) falls into:

| Pattern | Sites (approx.) | Fix |
|---|---|---|
| AMX script `cell` <-> object pointer (`MAScriptTypes.cpp`, natives in game code) | 361 | none under strategy A (all game pointers < 4 GB); handle table under B |
| Opaque `u32` handle typedefs holding pointers (`FGameData*Handle_t`, `FAudio_*Handle_t`, ...) | ~90 | none under A; `uintptr_t` under B |
| Offset-to-pointer fixups / pointer arithmetic through `u32` (resource loaders, `fvis`, `fworld`, `fanim`, `fsndfx`, `fgamedata`) | ~130 + structs | A: casts fine, on-disk structs get `FPtr32<T>`; B: 64-bit in-memory twins |
| Pointers stored in 32-bit fields (e.g. BotTalk `m_uData2`) | ~50 | none under A; widen under B |
| Alignment math on `(u32)ptr` | dozens | `uintptr_t` (cheap either way) |

Two strategies. **A is chosen**, after two hardware tests on the 13.60 console
(`docs/ps5-lowmem-probe.md`):

- **A - run the game in the low 4 GB ("x32-style").**
  1. *Low memory is available:* a payload can reserve and use memory anywhere in
     0x01000000-0xFFFFFFFF with an address hint or `MAP_FIXED|MAP_EXCL` (1 GB blocks tested).
     `MAP_32BIT` is ignored, so ask for an explicit address.
  2. *The whole image can live there too:* the ELF loader always places payloads at 0x200000000
     (and its `ET_EXEC` path is broken), but a small stub payload (`tools/ps5/ma_lowimg_stub.c`)
     can load the real image at a fixed low base itself. Tested: code, globals, string literals
     and function-pointer tables at 0x10000000; libc imports and indirect calls work.
  3. Only the stack and libc `malloc` stay high. Route `fang.cpp` `_Malloc` (all engine memory)
     and C++ `new`/`malloc` through a low arena, and run the game loop on a thread with a low
     stack (`pthread_attr_setstack`).

  Then **every pointer the game stores fits in 32 bits**: `(u32)ptr` casts, `u32` handle typedefs
  and AMX script cells holding pointers keep working unchanged. What still needs work:
  structures read straight from disk, whose pointer members are 8 bytes in memory but 4 in the
  file. They get a 4-byte `FPtr32<T>` member type, starting with `CAIGraph` (the scan's one
  compile error), plus anything that keeps a pointer to the stack in a 32-bit slot.
- **B - full 64-bit** (fallback). Every file structure with pointer members gets a separate 64-bit
  in-memory form built at load time. Correct everywhere, but it touches every resource type.

**Things the Windows x64 build cannot catch** (MSVC is LLP64 with a 2-byte `wchar_t`; the PS5 and Vita
compilers are not):

- `wchar_t` is 4 bytes there. Fang's `wchar` is `u16` and the code has ~570 `L"..."` literals assigned
  to `cwchar *`, plus ~11 files calling libc `wcs*`/`swprintf`. Plan: build with `-fshort-wchar` and
  give the port its own 16-bit `wcs*` helpers (libc's assume 4 bytes). The GameCube path already has a
  16-bit `_vsnwprintf` (`ftext.cpp`) and `fclib_wcs*`, which covers most uses.
- `long` is 8 bytes on the PS5 (LP64). About 130 uses in Fang/game code to audit, mostly locals;
  any in on-disk or saved structures must become `s32`/`u32`.
- The profile save (`GameSave_ProfileData_t`) is written raw but holds no pointers: 26,724 bytes on both
  Win32 and x64, now enforced by a `static_assert` in `gamesave.cpp` so a console build that changes it
  fails to compile. In-memory checkpoint data does differ (x64 saves 202,848 bytes vs 200,384 for
  wecdsneak01: whole structs with pointer members), which is fine because it never leaves the process.

Either way, do the work on a **Windows x64** build first (ASan, debugger) using the retail
data, then move to ps5-payload-sdk + ps5-opengl (GL 3.3 Core) + SDL2, packaged as a homebrew title
folder.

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
    cmake --build build-x64scan --config Release --target ma_shaders
    cmake --build build-x64scan --config Release --target smallamx -- /t:Rebuild /p:BuildProjectReferences=false
    cmake --build build-x64scan --config Release --target fang2    -- /t:Rebuild /p:BuildProjectReferences=false
    cmake --build build-x64scan --config Release --target ma_game  -- /t:Rebuild /p:BuildProjectReferences=false
    python tools\x64_scan_report.py build-logs\x64scan-build.log > docs\x64-scan.md

Build each library separately with `/t:Rebuild` so a failure in one doesn't hide the others' warnings.

## Status log

- 2026-10-09: branch created; upstream `x86-port` merged (2 doc commits). Phase 1.1 (no x86 asm)
  implemented and verified. x64 scan tooling added; Fang macros and Win64 window APIs made
  pointer-safe; whole codebase compiles as x64 except the AIGraph layout assert.
- 2026-10-09: PS5 probes on the 13.60 console: low (<4 GB) memory is available to payloads
  (MAP_32BIT ignored), and a stub ran a full SDK payload image at 0x10000000. Strategy A chosen.

- 2026-10-09: **x64 build runs the first mission.** With the retail GameCube data (GM5E7D rev 0,
  extracted to `gamedata/files`), the MA_X64 build completes `-world-only we01multi01` with a log
  matching Win32 line for line, and runs `-mission wecdsneak01` for a timed minute with no crash or
  assertion; the screenshots match. Win32 output is byte-identical to its pre-change baseline.
  Done to get there: FPtr32 on ~90 on-disk pointer members; fgamedata pointer-sized stores, compiler
  padding emulation and FGAMEDATA_FLAGS_ALIGN_STRUCT64 for nested structs; MA_PORT_VOCAB_CHECK to
  compare Win32 and x64 table layouts; MA_PORT_ASSERTS for unattended runs
  (`tools/run_game_test.py`).
- 2026-10-09: **all 42 campaign missions run on x64.** `tools/run_level_sweep.py --mission` plays each
  mission for 25 s on both builds (`--world` does the -world-only load of every level). Fixed on the
  way: mesh-shape lightmap names (an FPtr32 array passed on as `cchar **`), the detpack sound-group
  vocab entries (`sizeof(u32)` for pointers), and a crash on both builds where liquid surfaces asked
  for the `X8L8V8U8` bump format that current drivers lack (now falls back to `Q8W8V8U8`, or skips
  the effect). The x64 build now takes all engine memory (`fang_Malloc`) from the low arena
  (`port/portable/low_arena.cpp`, enabled by `MA_LOW_ARENA`), the allocator the PS5 build will use;
  `low_arena_test` stress-tests it (also clean under ASan/UBSan/TSan on Linux).
- 2026-10-09: x64 also matches Win32 on all 15 multiplayer maps (`--level`; we13multi13 exits on both)
  and in 2-player campaign co-op (`--mission --coop 2`) on four missions. `port/posix/lowmem_posix.cpp`
  adds the rest of the PS5 low-memory runtime: `--wrap`ped malloc family, global `new`/`delete`, and
  `port_RunOnLowStack` (game thread on an arena stack); `tools/ps5/ma_lowmem_probe.cpp` checks it and
  passes on Linux x86-64 and on the PS5 (13.60).

- 2026-10-09: **the engine and game build and run on Linux x86-64** (clang, LP64, `-fshort-wchar`),
  headless, with the PS5 memory model (non-PIE image, low arena for every allocation and thread stack).
  All 57 `-world-only` logs are identical to the Windows x64 build's and the first mission plays. See
  `docs/posix-build.md`: Win32/DirectX headers and a Win32 subset over POSIX, a software DirectSound, a
  headless D3D9 device, and portability fixes in shared code that are neutral for Windows.

## Next steps

1. POSIX platform backend on SDL2 (window, keyboard/mouse/pads as Win32 messages and XInput state,
   the DirectSound mixer's output) for a playable Linux build.
2. OpenGL device under the D3D9 interface (`port/posix/d3d9_null.cpp` is the template): translate the
   `.nvv`/`.nvp` shader sources to GLSL, textures, buffers and fixed-function state.
3. PS5 build of the same tree with ps5-payload-sdk (clang): image loaded low by the stub, the low arena
   (proven on the console), ps5-opengl + SDL2, game data on the console's storage.
4. Vita: the same POSIX layer with vitasdk (GCC: replace the clang-only `-fms-extensions` /
   `-fdelayed-template-parsing` reliance), vitaGL.
