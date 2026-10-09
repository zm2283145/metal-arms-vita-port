# POSIX build (Linux, PS5 and PS Vita)

The same engine and game as the Windows build, compiled with clang for 64-bit POSIX targets. It has the
PS5 toolchain's data model (LP64: 8-byte `long`; 4-byte `wchar_t` unless `-fshort-wchar`), the same
compiler family and the same "strategy A" memory model, and Linux can debug it with gdb and sanitizers.

Three executables differ only in their platform backend:

| Executable | Backend | Use |
|---|---|---|
| `ma_port` | `port/posix/platform_null.cpp` | headless: no window, GPU or sound device; sweeps and log comparisons |
| `ma_port_sdl` | `port/sdl/platform_sdl.cpp` | the playable build: SDL2 window, OpenGL, keyboard / mouse / controllers, sound (Linux, PS5) |
| `ma_port_osmesa` | `port/gl/platform_osmesa.cpp` | renders off-screen with Mesa's OSMesa: renderer tests and screenshots without a display (Linux) |

## Build

Needs clang, CMake and Ninja, plus the shader headers the Windows build generates
(`build-base/shaders`; the assembler behind `tools/build_shaders.py` is Windows-only). `ma_port_sdl`
is built when CMake finds SDL2 (`libsdl2-dev`), `ma_port_osmesa` when it finds OSMesa (`libosmesa6-dev`):

    cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
          -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DMA_SHADER_HEADERS=<build-base/shaders>
    ninja -C build-linux

## Run

The command line is the Windows one (`port/main_win.cpp`):

    build-linux/ma_port_sdl -data gamedata/files
    build-linux/ma_port -data gamedata/files -no-audio -world-only we01multi01
    build-linux/ma_port_osmesa -data gamedata/files -no-audio -res 640x480 -mission wecdsneak01 -shots shots -shot-every 120

Test switches: `MA_PORT_ASSERTS=log` (never stop on an assertion), `MA_PORT_VOCAB_CHECK=1`,
`MA_PORT_FRAME_LOG=N` (a line every N presented frames), `MA_PORT_DISPLAY=WxH` (the headless desktop),
`MA_PORT_THREAD_LOG=1` (thread creation), `-exit-after S` (end the run after S seconds),
`MA_PORT_FIXED_FPS=N` (every frame advances the game exactly 1/N s, on every build including Windows:
frame N is then the same moment everywhere, for screenshot comparisons), `MA_PORT_D3D_CENSUS=N` (write
every distinct render state, format and draw configuration the engine uses to `d3d_census.txt` every
N frames), `MA_PORT_GL_TRACE=1` (report OpenGL errors), `MA_PORT_VSYNC=0` (SDL build: no vsync).

## How it is put together

The engine keeps its DX backend (`ma/Lib/Fang2/dx`, `_FANGDEF_PLATFORM_WIN`) and the port's D3D8-on-D3D9
layer (`port/compat`). Underneath, `port/posix` supplies what Windows supplied:

| Piece | File | Notes |
|---|---|---|
| Win32 / DirectX headers | `port/posix/include` | base types and COM from DXVK's native headers (zlib), D3D9 headers from mingw-w64; the rest written for the engine |
| C runtime names | `include/posix_prefix.h`, `crt_posix.cpp` | forced include; `_stricmp`, MSVC `_snprintf` semantics, 16-bit `wcs*` and a printf that formats 16-bit `%ls` / `%s` |
| Win32 subset | `win32_posix.cpp` | files (paths with `\\` and any case are resolved), overlapped / `ReadFileEx` reads with per-thread completion queues, events, semaphores, mutexes, threads, ini files, fake windows with message queues |
| DirectSound | `dsound_soft.cpp` | software mixer (volume, pan, frequency, looping, head-relative 3D); real-time play cursors with or without an output device |
| Direct3D 9 core | `d3d9_state.h`, `d3d9_null.cpp` (+ generated `d3d9_null_base.h`) | resources in memory with versions, all state with Direct3D 9's defaults; the headless device draws nothing |
| Direct3D 9 on OpenGL | `port/gl/d3d9_gl.cpp`, `sm1_glsl.cpp`, `gl_api.cpp` | see below |
| Memory | `port/portable/low_arena.cpp`, `lowmem_posix.cpp` | the image is linked non-PIE (low), every malloc/new comes from the low arena, every thread (including the main one) runs on an arena stack |
| Platform backends | `platform_null.cpp`, `port/sdl/platform_sdl.cpp`, `port/gl/platform_osmesa.cpp` | see the table above; SDL feeds Win32 key / mouse messages, raw mouse motion (WM_INPUT, for mouse look), XInput pads and the audio device |
| Entry point | `main_posix.cpp` | the Windows boot sequence and command line; signal-safe log, backtraces on crashes |

### The OpenGL device

`port/gl/d3d9_gl.cpp` is a Direct3D 9 device on OpenGL 2.1 + framebuffer objects (the feature set of
OpenGL ES 2.0, so the Vita can follow). It builds on the shared core: resources stay in memory and are
mirrored into GL objects when a draw needs them (textures and buffers by version, buffers by dirty
range), and render targets live in GL (locks read them back).

- Every render target, the back buffer included, is a texture drawn into through a framebuffer object
  in D3D's row order (row 0 = top). Each vertex program ends by flipping y, mapping D3D's 0..1 depth
  to GL's -1..1 and applying D3D9's half-pixel offset; Present draws the back buffer into the window,
  letterboxed, the right way up.
- Shaders: `sm1_glsl.cpp` translates the game's vs_1_1 / ps_1_1 bytecode (all 123 shaders, including
  texbem, texm3x2 / texm3x3 and co-issue) to GLSL that compiles as GLSL 1.20 and GLSL ES 1.00.
- Fixed function is generated from the texture stage state (every D3DTOP except bump mapping and
  premodulate), with texture coordinate generation and texture matrices; the game uses it only for 2D
  and a few effects (`MA_PORT_D3D_CENSUS` shows exactly what it uses: no fog, stencil or fixed-function
  lighting).
- Alpha test runs in the pixel program (OpenGL ES has none); D3DCOLOR vertex data stays BGRA and the
  vertex program swizzles it; textures are uploaded as RGBA8 (RGB565 as is), bump formats with a bias
  the pixel program removes, DXT decompressed on upload.

Against the Windows build at a fixed frame rate the images match (same geometry, lighting and HUD;
the remaining differences are animation timing).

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
    $PS5_PAYLOAD_SDK/bin/llvm-strip -o ma_port.elf build-ps5/ma_port_sdl      # or ma_port (headless)

`ma_port_sdl` needs the SDK's homebrew sysroot with the ps5-payload-dev SDL port (`libSDL2.a`): the
`ps5-payload-dev.tar.gz` release of ps5-payload-dev/pacbrew-repo is a complete SDK with it. Its
OpenGL is Mesa's OSMesa (llvmpipe, on the CPU), which SDL loads at run time: copy that release's
`target/user/homebrew/lib/libOSMesa.so.8.0.0` to `/user/homebrew/lib/libOSMesa.so.8` on the console
(`ma_put.py` can). Pads (DualSense), sound and video out come through SDL.

Running it (`tools/ps5/README.md` has the details): the ELF loader would put the 30 MB image high,
so `tools/ps5/ma_run.c` loads `/data/metalarms/ma_port.elf` at 0x10000000 (relocations applied) and
the low arena sits at 0x40000000, which keeps every pointer below 4 GB as strategy A needs. There is
no command line: `/data/metalarms/args.txt` holds the arguments (`NAME=VALUE` entries become
environment variables), the master file, log and saves live in `/data/metalarms`, and assertions are
logged rather than prompted. `tools/ps5/ma_put.c` / `ma_put.py` copy files to the console and
`tools/ps5/ps5_sweep.py` runs the level sweep there.

## PS Vita (vitasdk)

The Vita build compiles the same tree with clang (the MSVC-era code needs clang's
`-fms-extensions` / `-fdelayed-template-parsing`) against vitasdk's newlib and libstdc++, and links
with vitasdk's GCC driver (`cmake/vita-clang.cmake`). It is 32-bit, so there is no low arena and no
malloc wrapping (`low_arena.cpp` forwards to the C heap); structure layouts match the 32-bit Windows
build. `port/vita/platform_vita.cpp` gives the OpenGL device a vitaGL context (OpenGL ES; the
generated GLSL goes through vitaGL's GLSL translator), maps buttons, sticks and both touch panels to
an XInput pad and plays sound through `sceAudioOut`.

    vdpm vitaGL vitaShaRK libmathneon SceShaccCgExt taihen kubridge       # vitasdk packages
    cmake -S . -B build-vita -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/vita-clang.cmake \
          -DVITASDK=$VITASDK -DMA_SHADER_HEADERS=<build-base/shaders>
    ninja -C build-vita            # -> build-vita/MetalArms.vpk

On the Vita: install the .vpk; copy `mettlearms_gc.mst` to `ux0:data/metalarms/` (log and saves go
there too; `ux0:data/metalarms/args.txt` takes command-line arguments); vitaGL needs the system shader
compiler at `ur0:data/libshacccg.suprx` (installed with ShaRKBR33D, as for other vitaGL ports).

Controls: cross/circle/square/triangle = A/B/X/Y, L/R = left/right trigger, rear touch left/right
half = White/Black, front touch left/right half = left/right stick click, start/select = Start/Back
(a PS TV's DualShock adds the real L1/R1/L3/R3).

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
- Rendering: the OpenGL device draws every level, the menus and multiplayer like the Windows build
  (Mesa llvmpipe on Linux; checked against Windows screenshots at a fixed frame rate). The SDL2 build
  runs in a Linux window with sound, keyboard, mouse look and controllers.
- PS Vita: the whole tree builds and packs `MetalArms.vpk`; not yet run on hardware.
- Next: the SDL build on the PS5 (OSMesa: Mesa on the CPU, so speed is the open question; the console's
  own GL, libSceGLSlimVSH, would be the faster route if homebrew can use it), then the Vita.
