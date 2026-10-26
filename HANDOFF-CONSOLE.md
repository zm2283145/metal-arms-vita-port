# HANDOFF-CONSOLE: Metal Arms PS5 / PS Vita port (read this first for console work)

This handoff is for any assistant or developer continuing the **console** work: the PS5 home-screen app,
PS Vita, and the shared POSIX/OpenGL layer. It assumes no prior context. `HANDOFF.md` covers the Windows
PC port (campaign, co-op, gameplay fixes). `docs/posix-build.md` covers the POSIX architecture in depth.
Keep this file current: update **Status** and **Open issues** whenever something changes.

Last updated: 2026-10-26 (branch `portable`, after the upstream 1.0.9 merge).

---

## 1. What exists

- **Source**: the original Fang engine (`ma/Lib/Fang2`) and game (`ma/App/ma`).
  - The renderer is the Xbox/PC Direct3D 8 path (`ma/Lib/Fang2/dx/`).
  - The port layer is in `port/`.
- **Data**: the game runs on **GameCube retail data** (`mettlearms_gc.mst`, big-endian). `port/gcdata.cpp`,
  `port/gcmesh.cpp` and `port/gcaudio.cpp` convert it at load time. Builds use the GC struct layout
  (`_FANGDEF_WINGC`).
- **Xbox data**: `port/xbaudio.cpp` uses it when present. Wave banks and music/speech streams come from the
  Xbox disc (better quality). See `claude/xbox-ps2-data-survey.md` in the claude.ai project, or section 6.
- **Renderer on POSIX**:
  - D3D9 calls go to OpenGL through `port/gl/d3d9_gl.cpp`, a D3D9 device on GL 2.1/ES 2/GL core.
  - `port/gl/sm1_glsl.cpp` translates D3D shader model 1 assembly to GLSL.
  - `port/compat/d3d8_compat.cpp` maps D3D8 to D3D9.
- **Audio on POSIX**: `port/posix/dsound_soft.cpp` is a software DirectSound mixer at 48 kHz stereo. Each
  platform has a sink.
- **Movies on POSIX**:
  - `port/portable/bink_ffmpeg.cpp` implements RAD's Bink API on a minimal static FFmpeg (built with
    `tools/ffmpeg/build_ffmpeg.sh`) and is enabled with `-DMA_FFMPEG_PREFIX`.
  - Without it, `bink_null.cpp` makes every movie fail and the game skips them.
- **Targets**:
  - **PS5 app** (`cmake/ps5app.cmake`, title `PPSA99710`): hardware GL via ps5-opengl (Mesa AGC), ScePad,
    SceAudioOut. This is the main target the user tests.
  - **PS Vita** (`cmake/vita-clang.cmake`, title `MTLA00001`): vitaGL.
  - **Linux OSMesa** (`ma_port_osmesa`): headless renderer test with screenshots. This is the main
    debugging tool in the cloud.
  - Linux SDL (`ma_port_sdl`): playable desktop build.

## 2. People, machines, conventions

- The user is Zach. He tests on real hardware and reports by message and screenshot. Expect short,
  informal bug reports.
- **The user's PC** (Windows) holds the repo at `D:\Claude\Metal Arms\metal-arms-vita-port` (branch `portable`).
  - Use git at `C:\msys64\usr\bin\git.exe`. For fetch, bundle or pack work, run it inside msys bash
    (`C:\msys64\usr\bin\bash.exe -lc "cd '/d/Claude/Metal Arms/metal-arms-vita-port' && git ..."`): called directly
    from PowerShell, `index-pack` and `bundle create` die. Its https fetch also fails; move commits with `git bundle`.
  - Commit locally as `user.name=Zach`, `user.email=zm1868179@gmail.com`. **Do not push.**
  - End commit messages with the attribution lines the tool requires.
- **PS5**: 10.1.1.93 (was .94 before 2026-10-26), an offline homebrew console.
  - The ELF loader listens on port 9021.
  - The app folder is `/data/homebrew/PPSA99710` (mounted read-only as `/app0`).
  - Writable storage is `/download0` (saves, args, Mesa shader cache).
- **Vita**: was 10.1.1.93 (that address is now the PS5; check the Vita's current IP), VitaShell FTP on port 1337. The game folder is `ux0:data/...`. Screenshots are taken
  with PS+START and land under `ux0:picture/SCREENSHOT/`.
- **Logs and screenshots from the PS5 app** stream to the PC. Keep both listeners running on the PC:
  - `build-logs\ps5\log_listener.ps1` receives the log on TCP 18200 and writes `build-logs\ps5\app_live.log`.
  - `build-logs\ps5\shot_listener.ps1` (also `tools/ps5/shot_listener.ps1`) receives screenshots on TCP
    18201. **L3+R3** in game sends a screenshot, saved to `build-logs\ps5\shots\`.
  - The log host is baked in at build time (`-DMA_PS5_LOG_HOST=10.1.1.146`).
- Game data on the PC: `gamedata\files\` (GC disc files, `Movies\`), and `D:\Claude\Metal Arms\extracted\xbox\`
  (Xbox `mettlearms_xb.mst` plus 160+ `.wvs` streams).
- Disc images are in `D:\Claude\Metal Arms\` (GameCube `.rvz`, Xbox `.iso`, PS2 `.iso`).
- Working style:
  - Deploy unique filenames each time (`ps5app_<MMDD><letter>.zip`) and check the MD5 after copying. A file
    tool once kept stale content when a name was reused.
  - Respond to the user's test reports quickly.
  - Don't run long jobs while the user is mid-test without saying so.

## 3. Build

`MA_SHADER_HEADERS` is the Windows build's generated `Compiled*Shader*.h` directory (`build-base/shaders` on
the PC). Copy it for Linux builds.

```bash
# FFmpeg (once per target): bink demuxer + bink/binkaudio decoders only
tools/ffmpeg/build_ffmpeg.sh <ffmpeg-src n7.1> <build-dir> <prefix> linux|ps5|vita
#   ps5 needs PS5_PAYLOAD_SDK=<native-app template>/.deps/native/ps5-payload-sdk, vita needs VITASDK

# Linux test build (OSMesa)
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DMA_SHADER_HEADERS=<shaders> -DMA_FFMPEG_PREFIX=<ffmpeg linux prefix>
cmake --build build-linux --target ma_port_osmesa

# PS5 app (clang-18; ps5-native-app-boilerplate template pinned 4f531c4 + ps5-opengl SDK 1.0.1)
cmake -S . -B build-ps5app -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/ps5app.cmake -DCMAKE_BUILD_TYPE=Release \
  -DPS5_NATIVE_APP_TEMPLATE=<bp> -DPS5_OPENGL_PREFIX=<ps5-opengl-sdk-1.0.1/sdk> -DPS5_OPENGL_SRC=<ps5-opengl src> \
  -DMA_SHADER_HEADERS=<shaders> -DMA_PS5_LOG_HOST=10.1.1.146 -DMA_FFMPEG_PREFIX=<ffmpeg ps5 prefix>
cmake --build build-ps5app --target ps5app     # -> build-ps5app/app/dist/PPSA99710.zip

# Vita (vitasdk; vitaGL rebuilt with UNIFORM_CIRCULAR_POOL_SIZE = 8 MB in source/utils/gxm_utils.c)
cmake -S . -B build-vita -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/vita-clang.cmake -DCMAKE_BUILD_TYPE=Release \
  -DVITASDK=<vitasdk> -DMA_SHADER_HEADERS=<shaders> [-DMA_FFMPEG_PREFIX=<ffmpeg vita prefix>]
cmake --build build-vita     # -> MetalArms.vpk / eboot.bin
```

In the cloud sandbox these trees live under the session scratchpad: `build-linux`, `build-ps5app`,
`build-vita2`, `ffmpeg/out-{linux,ps5,vita}` and `shaders`.

## 4. Deploy and run

- **PS5**:
  - `build-logs\ps5\deploy_app.ps1 -Zip <zip> -EbootOnly` sends `ma_put3.elf` to port 9021, then uploads with
    `ma_put.py`. It creates directories as needed.
  - One-off deploy scripts live next to it (`deploy_x1.ps1` copies the Xbox audio, `deploy_x2.ps1` copies the
    eboot and `Movies\`). Data goes to `/data/homebrew/PPSA99710/`:
    - `mettlearms_gc.mst` and the GC `.wvs` files at the root
    - `Movies/*.bik`
    - `xbox/mettlearms_xb.mst` and `xbox/*.wvs`
- **Vita**: FTP the `eboot.bin` (unique name, then rename) and data to `ux0:`. Arguments go in `args.txt`.
- **Linux test**: point `-data` at a directory with the GC files, a `Movies/` folder and an optional
  `xbox/` folder. Flags:
  - `-res WxH`, `-mission <world>` (for example `wedmmines01` = level 2, the Droid Mines), `-shots <dir> -shot-every N`
  - `-exit-after S`, `-no-audio`, `-save-dir <dir>`

### Diagnostic environment variables

| Variable | Effect |
|---|---|
| `MA_PORT_GL_CORE` / `MA_PORT_GL_ES` | Choose the GL profile on OSMesa |
| `MA_PORT_GL_DEBUGCOLOR` / `MA_PORT_GL_DEBUGID` / `MA_PORT_GL_DEBUGTC` | Flat colour per stage or per program (logged), or texcoords as colour |
| `MA_PORT_GL_SKIP=a;b` | Skip draws whose program key contains a token (`;`-separated, keys logged) |
| `MA_PORT_GL_DUMP=<dir>` | Write every translated GLSL stage to a file |
| `MA_PORT_GL_NORING` / `MA_PORT_GL_NOUCACHE` / `MA_PORT_GL_FULLVC` | Disable ring buffers or the uniform cache; full `vc[96]` |
| `MA_PORT_NOSHADOW=1` | Skip the cast-shadow render pass |
| `MA_PORT_DUMPLIGHTTEX=<dir>` | Dump spot-light projection textures |
| `MA_PORT_AUDIO_RAW=<file>` | Write the 48 kHz s16 stereo mix |
| `MA_PORT_BINK_DUMP=<dir>` | Write every 30th movie frame as `.ppm` |
| `MA_PORT_FRAME_LOG` | Per-frame present stats |
| `MA_PORT_SFX_DB` / `MA_PORT_PLAYER_SFX_DB` | Effect trims (defaults -11 / -6 dB) |

## 5. Status (2026-10-26)

### Working on PS5 (user-verified)

- Boot, profiles and saves.
- Menus: the highlight scales at 1080p.
- HUD.
- Flashlight pool, via the projective texture divide.
- Checkpoint text.
- L3+R3 screenshots.
- Xbox audio is loading on the console (`xbaudio: using the Xbox sound banks` in the log, build `1011x2`).

### Upstream merge (2026-10-26)

`portable` now includes upstream `cobblecorn/metal-arms-pc-port` x86-port releases 1.0.2 to 1.0.9 (merge
commit on top of `725585e`).

- Relevant upstream fixes: verlet wire rebuild after a checkpoint restore (`CFVerlet::PortRefreshWires`, which
  should fix the level 2 pipe ropes), cutout stencil for extra light passes ("lit fence holes", which needs
  the GL stencil support added in this merge), weapon swap queueing, projected spotlights, and liquids at a
  fixed 60 Hz.
- Merge notes are in the merge commit message.
- When merging upstream again, normalise line endings first: upstream files are CRLF.
  `git fetch upstream` with msys git over https fails on the PC, so fetch in a Linux checkout and move the
  result across with `git bundle`.

### Built, waiting for a PS5 test

PS5 build from the merge (`ps5app_1026a.zip`, MD5 9270bfc7...) is installed on the PS5 (2026-10-26). It needs the user to check the fence pattern, the level 2 pipe,
weapon switching, and the `[ FAUDIO ] repeat` log lines for the looping explosion.

### Vita

- The level, Glitch and water textures are missing. A texcoord diagnostic build (`vita_eboot_0045`,
  `MA_PORT_GL_DEBUGTC=1` in `args.txt`) is on the device, waiting for a screenshot.
- The game runs at 8–10 fps after a CPU/GPU clock boost (444/222/222/166).
- The Vita build doesn't include the latest GL fixes or FFmpeg yet.

## 6. Open issues (most important first)

1. **Stray grate/fence pattern**: still there after the merge and the stencil support (user, 2026-10-26).
   The PS5 screenshots `build-logs/ps5/shots/ps5_20261026_1222*.png` show the level 1 lift: a large, soft
   lattice projected on the shaft walls. This may be the cast shadow of the lift's grate from the headlamp,
   which retail might also draw. A Dolphin screenshot of the same spot is needed to decide. Earlier notes:
   a pattern on walls when a character's flashlight points at a fence or grate (menu rocks,
   level 2 caves). The GameCube shows a clean, round, soft pool.
   - Ruled out:
     - The cast-shadow pass: the pattern persists with `MA_PORT_NOSHADOW=1`.
     - The spot-light cookie: `tf_1spotlt1` is a plain blob.
   - Bisecting with `MA_PORT_GL_SKIP` on the menu narrowed it to one of 7 programs: `v31|p103`, `v33|p105`,
     `v45|p115`, `v47|p117`, `v49|p119`, `v64|p139`, `v6|p90`. The next run was going to split these as
     {v31,v33} / {v45,v47,v49} / {v64,v6}. Use `glrun/hd1` style runs: menu, 1280x720, `-exit-after 110`,
     compare `shot_004`.
   - The border-addressed stages are now excluded from the projective divide (`d3d9_gl.cpp`, around "border-addressed").
2. **Looping debris sounds** (user, 2026-10-26: "once the explosion plays it loops over and over"). The repeat
   log named `SRZclatter1`-`7`: the `srmdparts` / `zompartclatter` impact sound groups, played by debris
   (`CFDebris`, `fdebris.cpp`) at each bounce faster than 15 units/s, about 40 per second across pieces.
   Debris group values parse correctly: they live 20-30 s, which the `[debris] group` log confirms.
   Build `1026b` caps each piece at 4 impact sounds and logs `[debris] piece ... keeps bouncing` with the
   position and speed, to find out why pieces don't settle. Waiting for a PS5 test. The cave music doesn't
   play either; the PS2 version does play music there.
3. **PS5 performance**: about 29.7 fps in game, a vsync-locked 30. The menu runs at 7–13 fps with 1800–3000
   draws. That's about 45 µs per draw. Suspects:
   - `GetProgram` key strings
   - `GetElems` vectors
   - uniform uploads
   - the Mesa AGC driver
   The target is 60.
4. **Weapon switching** (Circle/Square hold) does nothing on PS5. A focus fix (`fdx8vid_HaveFocus`) and
   `Port: weapon select` logging are in. Needs re-testing.
5. **Level 2 pipe ropes**: fixed by the upstream merge (`PortRefreshWires`); user-verified 2026-10-26.
6. **Brightness**: the port is darker than the GameCube and PS2. Windows matches the PS5, so this isn't a PS5
   bug. The game never calls `fvid_SetGamma`, so the present-time gamma LUT has no effect.
7. **Water texture** on the menu looks wrong.
8. **Vita**: missing textures and performance (section 5).

## 7. Xbox / PS2 data (decided 2026-10-11)

- Use the **Xbox** disc as the improvement source.
  - Its data matches the engine's dx path: ape 0x45 vs 0x44 in the source; GC is 0x39 vs 0x37.
  - Plan: (1) audio (done), (2) loading movie (done via FFmpeg, GC movies), (3) Xbox textures, (4) Xbox
    meshes and worlds.
- Steps 3 and 4 need care:
  - Xbox textures can be pre-swizzled (`FTEX_FLAG_LOAD_IN_PLACE`).
  - Xbox structures use 16-byte class alignment while the build uses GC layout (8). They need a relayout
    converter like the GC ones, minus the byte swapping.
  - Don't flip `_FANGDEF_WINGC`: about 600 port changes depend on it.
- The PS2 disc is reference only. `SLUS_207.86` is stripped, and its data uses PS2-specific formats.
- Extract disc files with the XDVDFS/ISO9660 listers. The parser is easy to rewrite; the session copy was
  `isotools/isols.py`.

## 8. Gotchas (all learned the hard way)

- **PS5 app**:
  - `/app0` is read-only, so write under `/download0`.
  - The clean-room `libc.prx` has a `struct dirent` mismatch, so use `getdents`.
  - It also crashes on thread exit, so finished threads are parked.
  - Thread stacks must come from anonymous mmap below 4 GB (`port_AllocLowStack`).
  - The arena is direct memory at 0x40000000, falling back from 1536 MB.
  - Every game pointer must stay below 4 GB; the engine stores pointers in 32-bit slots (`FPtr32`).
- **GLSL** reserves the `gl_` prefix (a blit shader once failed with a black screen).
- **Files tagged `WIN32`** (`fdx8movie2.cpp`, `bink_*.cpp`): don't include C++ standard headers such as
  `<chrono>` or `<string>`. libc++ then believes it's on Windows (`__thiscall` errors on PS5).
- **Posix file paths**:
  - The game uses `\` and inconsistent letter case. Go through the port's `CreateFileA` or
    `port_PosixResolvePath` instead of raw `fopen`.
  - Xbox `.wvs` names don't match the case the game asks for.
- **FFmpeg for Vita**: needs `-Wno-incompatible-pointer-types` on GCC 15. Enums are 4 bytes, so this is safe.
- **D3D shader semantics in `sm1_glsl`**: projective divides use the `nSigned` bit fields:
  - bits 8+N, 12+N, 16+N divide stage N by w, z or y
  - a vertex shader writing `oTn.w` alone sets `nTexQMask`
