# POSIX build (Linux test build and PS5; Vita next)

The same engine and game as the Windows build, compiled with clang for 64-bit POSIX targets. The Linux
x86-64 build is headless (no window, no GPU, no sound device) and is the test vehicle for the consoles:
it has the PS5 toolchain's data model (LP64: 8-byte `long`; 4-byte `wchar_t` unless `-fshort-wchar`),
the same compiler family, and the same "strategy A" memory model, and it can be debugged with gdb and
sanitizers.

## Build

Needs clang, CMake and Ninja, plus the shader headers the Windows build generates
(`build-base/shaders`; the assembler behind `tools/build_shaders.py` is Windows-only):

    cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
          -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DMA_SHADER_HEADERS=<build-base/shaders>
    ninja -C build-linux

## Run

The command line is the Windows one (`port/main_win.cpp`):

    build-linux/ma_port -data gamedata/files -no-audio -world-only we01multi01
    build-linux/ma_port -data gamedata/files -no-audio -mission wecdsneak01

Test switches: `MA_PORT_ASSERTS=log` (never stop on an assertion), `MA_PORT_VOCAB_CHECK=1`,
`MA_PORT_FRAME_LOG=N` (a line every N presented frames), `MA_PORT_DISPLAY=WxH` (the fake desktop),
`MA_PORT_THREAD_LOG=1` (thread creation).

## How it is put together

The engine keeps its DX backend (`ma/Lib/Fang2/dx`, `_FANGDEF_PLATFORM_WIN`) and the port's D3D8-on-D3D9
layer (`port/compat`). Underneath, `port/posix` supplies what Windows supplied:

| Piece | File | Notes |
|---|---|---|
| Win32 / DirectX headers | `port/posix/include` | base types and COM from DXVK's native headers (zlib), D3D9 headers from mingw-w64; the rest written for the engine |
| C runtime names | `include/posix_prefix.h`, `crt_posix.cpp` | forced include; `_stricmp`, MSVC `_snprintf` semantics, 16-bit `wcs*` and a printf that formats 16-bit `%ls` / `%s` |
| Win32 subset | `win32_posix.cpp` | files (paths with `\\` and any case are resolved), overlapped / `ReadFileEx` reads with per-thread completion queues, events, semaphores, mutexes, threads, ini files, fake windows with message queues |
| DirectSound | `dsound_soft.cpp` | software mixer (volume, pan, frequency, looping, head-relative 3D); real-time play cursors with or without an output device |
| Direct3D 9 | `d3d9_null.cpp` (+ generated `d3d9_null_base.h`) | headless device: resources are memory, state is recorded, draws do nothing |
| Memory | `port/portable/low_arena.cpp`, `lowmem_posix.cpp` | the image is linked non-PIE (low), every malloc/new comes from the low arena, every thread (including the main one) runs on an arena stack |
| Platform backend | `platform_null.cpp` | headless: no events, no pads, no audio sink |
| Entry point | `main_posix.cpp` | the Windows boot sequence and command line; signal-safe log, backtraces on crashes |

Source changes this needed in shared code (all neutral for Windows): exact-case `#include`s
(`tools/fix_include_case.py`), `= 0` pure virtuals, `template<>` on explicit specializations,
initializers moved off declarations that a `goto` jumps over, forward declarations MSVC did not need,
`noexcept` on Fang's placement `operator new` (its destructor probe returns NULL on purpose), a real
`va_list` for Fang's printf helpers, `wchar` = `wchar_t` with `-fshort-wchar`, `s32` instead of `long`
where a 32-bit value is shared, two functions no longer `FINLINE` because other files call them, and the
SmallAMX script VM using its portable interpreter (its GNU C one stores code addresses in 32-bit cells).

## PS5 (homebrew, ps5-payload-sdk)

The same tree builds as a PS5 payload with the ps5-payload-sdk toolchain (its clang targets
x86_64 FreeBSD with the PS5's libc; `wchar_t` is already 2 bytes there). `cmake/posix.cmake` sees
`PS5` (set by the SDK's toolchain file) and defines `MA_PS5`, builds position-independent code and
links without pthread/libm/libdl.

    cmake -S . -B build-ps5 -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
          -DCMAKE_TOOLCHAIN_FILE=$PS5_PAYLOAD_SDK/toolchain/prospero.cmake -DMA_SHADER_HEADERS=<build-base/shaders>
    ninja -C build-ps5
    $PS5_PAYLOAD_SDK/bin/llvm-strip -o ma_port.elf build-ps5/ma_port

Running it (`tools/ps5/README.md` has the details): the ELF loader would put the 30 MB image high,
so `tools/ps5/ma_run.c` loads `/data/metalarms/ma_port.elf` at 0x10000000 (relocations applied) and
the low arena sits at 0x40000000, which keeps every pointer below 4 GB as strategy A needs. There is
no command line: `/data/metalarms/args.txt` holds the arguments (`NAME=VALUE` entries become
environment variables), the master file, log and saves live in `/data/metalarms`, and assertions are
logged rather than prompted. `tools/ps5/ma_put.c` / `ma_put.py` copy files to the console and
`tools/ps5/ps5_sweep.py` runs the level sweep there.

## Status (2026-10-09)

- All 57 levels load with `-world-only`; every log is identical to the Windows x64 build's
  (we13multi13 fails on every build).
- `-mission wecdsneak01` plays (about 1,000 frames a second headless); its log matches the Windows
  x64 log except for one memory-use figure (the debris system's objects are 16 bytes smaller).
- PS5 (headless, `tools/ps5/ps5_sweep.py`): all 57 levels load with `-world-only` (1-4 s each from
  the console's storage; we13multi13 fails as on every build), and all 41 campaign missions run for
  25 s with no crash or assertion, at several hundred frames a second, with logs matching Linux and
  Windows. In the first mission sweep three runs (webccolis04, wesccorros1, wesrrepair1) ended about
  a second before their timer without a message; nine reruns of them with a frame log all completed,
  so that is not understood yet. The PS5 run exposed an original bug in level.cpp's music code: a failed music stream start
  stored its volume at index -1, 4 bytes in front of the stream table. On the PS5 that is level.cpp's
  system flag (every frame then asserted); elsewhere it hit padding. The store now comes after the check.
- Next: an SDL2 backend (window, input, audio sink) and the OpenGL device under the D3D9 interface
  (on the PS5: video out, pads and audio through the console's libraries).
