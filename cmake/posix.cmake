# posix.cmake - the non-Windows build of the port (console-port branch).
#
# Builds the same engine (Fang2 with its DX backend) and game as the Windows build for POSIX targets:
# Linux x86-64, the PS5 (ps5-payload-sdk, clang) and the PS Vita (vitasdk, cmake/vita-clang.cmake).
# The Win32 and Direct3D APIs the backend calls come from port/posix: Win32 and DirectX headers
# (port/posix/include), a Win32 subset over POSIX (win32_posix.cpp), a software DirectSound mixer
# (dsound_soft.cpp) and Direct3D 9 devices (headless, OpenGL) under the existing D3D8-on-D3D9 layer
# (port/compat). Everything keeps the GameCube data layout; the 64-bit targets add the "strategy A"
# memory model (all game memory below 4 GB, MA_LOW_ARENA) for the FPtr32 slots of on-disk pointers.
#
#   cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMA_SHADER_HEADERS=<dir>
#
# MA_SHADER_HEADERS: a directory of CompiledVShader*/CompiledPShader*.h as the Windows build
# generates them (tools/build_shaders.py needs the Windows D3D assembler). The headless device
# ignores the bytecode; the OpenGL backend will translate the shader sources instead.

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "The POSIX build needs clang (it uses -fms-extensions and -fdelayed-template-parsing).")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT PS5 AND NOT VITA)
    message(FATAL_ERROR "The POSIX build targets 64-bit hosts (or the PS5 / the Vita through their toolchain files).")
endif()
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(MA_SHADER_HEADERS "" CACHE PATH "Directory of the Windows build's generated Compiled*Shader*.h files")
if(NOT MA_SHADER_HEADERS OR NOT EXISTS "${MA_SHADER_HEADERS}/CompiledVShaderfdx8PassThru_1tc.h")
    message(FATAL_ERROR "Set MA_SHADER_HEADERS to the Windows build's shaders directory (build-base/shaders).")
endif()

set(MA_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/ma)
include(cmake/sources_fang2.cmake)
include(cmake/sources_ma.cmake)
list(FILTER FANG2_SOURCES EXCLUDE REGEX "\\.asm$")

function(ma_posix_settings tgt)
    target_compile_definitions(${tgt} PRIVATE
        MA_POSIX NOMINMAX
        _FANGDEF_PLATFORM_WIN _FANGDEF_ENABLE_DEV_FEATURES _FANGDEF_WINGC _FANGDEF_NO_ASM
        MA_NO_BINK __RADINEXE__ MA_PC_INPUT
        $<$<NOT:$<BOOL:${VITA}>>:MA_LOW_ARENA>
        $<$<BOOL:${PS5}>:MA_PS5>
        $<$<BOOL:${VITA}>:MA_VITA>
        $<$<CONFIG:Debug>:_DEBUG>
        $<$<NOT:$<CONFIG:Debug>>:NDEBUG _FANGDEF_TEST_BUILD>)
    target_compile_options(${tgt} PRIVATE
        -include ${CMAKE_SOURCE_DIR}/port/posix/include/posix_prefix.h
        -fshort-wchar -fms-extensions -fdelayed-template-parsing -fno-strict-aliasing -fwrapv
        -fno-omit-frame-pointer $<$<NOT:$<OR:$<BOOL:${PS5}>,$<BOOL:${VITA}>>>:-fno-pie>
        -Wno-everything)
    target_include_directories(${tgt} PRIVATE
        ${CMAKE_SOURCE_DIR}/port/posix/include
        ${CMAKE_SOURCE_DIR}/port/posix/include/directx
        ${CMAKE_SOURCE_DIR}/port/compat
        ${CMAKE_SOURCE_DIR}/port
        ${MA_ROOT}/Lib/SmallAMX
        ${MA_ROOT}/Lib/Fang2
        ${MA_ROOT}/Lib/Fang2/dx
        ${MA_ROOT}/Lib/Fang2/dx/win
        ${MA_ROOT}/Lib/Bink
        ${MA_SHADER_HEADERS}
        ${MA_ROOT}/App/ma
        ${MA_ROOT}/App/ma/win
        ${CMAKE_SOURCE_DIR}/port/posix/include/native)
endfunction()

add_library(smallamx STATIC ma/Lib/SmallAMX/amx.c ma/Lib/SmallAMX/amxcons.c ma/Lib/SmallAMX/amxcore.c)
ma_posix_settings(smallamx)

# Movies: with MA_FFMPEG_PREFIX (a minimal static FFmpeg from tools/ffmpeg/build_ffmpeg.sh) the Bink
# calls play through FFmpeg's Bink decoder (port/portable/bink_ffmpeg.cpp); without it they fail and
# the game skips its movies (bink_null.cpp).
set(MA_FFMPEG_PREFIX "" CACHE PATH "Static FFmpeg (bink demuxer and decoders) for movie playback")
if(MA_FFMPEG_PREFIX)
    set(MA_BINK_SOURCE port/portable/bink_ffmpeg.cpp)
    set(MA_FFMPEG_LIBS ${MA_FFMPEG_PREFIX}/lib/libavformat.a ${MA_FFMPEG_PREFIX}/lib/libavcodec.a ${MA_FFMPEG_PREFIX}/lib/libavutil.a)
else()
    set(MA_BINK_SOURCE port/portable/bink_null.cpp)
    set(MA_FFMPEG_LIBS)
endif()
add_library(fang2 STATIC ${FANG2_SOURCES}
    port/portable/fptr32.cpp port/portable/low_arena.cpp ${MA_BINK_SOURCE}
    port/compat/d3d8_compat.cpp port/gcaudio.cpp port/xbaudio.cpp port/gcdata.cpp port/gcmesh.cpp
    port/pc_input.cpp port/pc_display.cpp port/portable/pc_textures_null.cpp)
ma_posix_settings(fang2)
# RAD's headers only know Windows/Mac; the Bink layer and the movie code see the Win32 branch.
set_source_files_properties(${MA_BINK_SOURCE} ma/Lib/Fang2/dx/fdx8movie2.cpp PROPERTIES COMPILE_DEFINITIONS "WIN32;__stdcall=")
if(MA_FFMPEG_PREFIX)
    set_source_files_properties(port/portable/bink_ffmpeg.cpp PROPERTIES INCLUDE_DIRECTORIES ${MA_FFMPEG_PREFIX}/include)
endif()
target_link_libraries(fang2 PUBLIC smallamx ${MA_FFMPEG_LIBS})

set(MA_GAME_SOURCES ${MA_SOURCES})
list(FILTER MA_GAME_SOURCES EXCLUDE REGEX "^ma/App/ma/win/")
add_library(ma_game STATIC ${MA_GAME_SOURCES} port/coop_regression.cpp port/pc_cheats.cpp)
ma_posix_settings(ma_game)
target_link_libraries(ma_game PUBLIC fang2)

# The POSIX platform layer (the platform backend is linked per executable below).
add_library(ma_posix STATIC
    port/posix/win32_posix.cpp port/posix/crt_posix.cpp port/posix/lowmem_posix.cpp port/posix/dsound_soft.cpp
    port/posix/d3d9_null.cpp port/posix/present_tools.cpp port/posix/discord_null.cpp)
ma_posix_settings(ma_posix)
target_compile_options(ma_posix PRIVATE -Wall -Wno-unused-parameter -Wno-everything)

# The OpenGL device under the Direct3D 9 interface (shared by the GL backends).
add_library(ma_gl STATIC port/gl/d3d9_gl.cpp port/gl/sm1_glsl.cpp port/gl/gl_api.cpp)
ma_posix_settings(ma_gl)

# ma_posix_executable(<name> <backend sources> [LIBS <libraries>]): the game with one platform backend.
function(ma_posix_executable name)
    cmake_parse_arguments(ARG "" "" "LIBS" ${ARGN})
    add_executable(${name} port/posix/main_posix.cpp port/screenshot_port.cpp ${ARG_UNPARSED_ARGUMENTS})
    ma_posix_settings(${name})
    if(VITA)
        # 32-bit: no low arena, no malloc wrapping. vita-elf-create / vita-make-fself / vita-pack-vpk
        # turn the ELF into an installable .vpk (port/vita/sce_sys has the LiveArea images).
        target_link_libraries(${name} PRIVATE
            -Wl,--start-group ma_game fang2 smallamx ma_posix ma_gl -Wl,--end-group ${ARG_LIBS})
        return()
    elseif(PS5)
        # ps5-payload-sdk: a position-independent payload that tools/ps5/ma_run.c loads at
        # 0x10000000 (the low arena sits at 0x40000000).
        target_link_libraries(${name} PRIVATE
            -Wl,--start-group ma_game fang2 smallamx ma_posix ma_gl -Wl,--end-group ${ARG_LIBS})
    else()
        find_package(Threads REQUIRED)
        target_link_libraries(${name} PRIVATE
            -Wl,--start-group ma_game fang2 smallamx ma_posix ma_gl -Wl,--end-group
            ${ARG_LIBS} Threads::Threads ${CMAKE_DL_LIBS} m)
    endif()
    # Strategy A, as on the PS5: the image is linked at a fixed low address (non-PIE), every malloc /
    # new goes to the low arena (port/posix/lowmem_posix.cpp), and the engine's threads run on stacks
    # from the arena (win32_posix.cpp CreateThread, main_posix.cpp), so every pointer fits in 32 bits.
    # (Libraries loaded at run time - the GL driver, SDL - keep the system allocator: the engine
    # never stores their pointers in 32-bit fields.)
    target_link_options(${name} PRIVATE $<$<NOT:$<BOOL:${PS5}>>:-no-pie>
        -Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc,--wrap=memalign,--wrap=posix_memalign,--wrap=aligned_alloc,--wrap=malloc_usable_size)
endfunction()

if(PS5APP)
    # The PS5 home-screen app (cmake/ps5app.cmake): the hardware OpenGL device on ps5-opengl's
    # EGL, ScePad, SceAudioOut (port/ps5app/platform_ps5app.cpp). port/ps5app/mkapp.sh links the
    # objects with the OpenGL runtime and packages the folder title.
    set(MA_PS5_TITLE_ID "PPSA99710" CACHE STRING "PS5 folder title ID")
    set(MA_PS5_LOG_HOST "" CACHE STRING "PC address the app streams its log to (TCP 18200)")
    add_library(ma_ps5app_main OBJECT port/posix/main_posix.cpp port/screenshot_port.cpp
        port/ps5app/platform_ps5app.cpp)
    ma_posix_settings(ma_ps5app_main)
    target_compile_definitions(ma_ps5app_main PRIVATE MA_PS5_APP
        $<$<BOOL:${MA_PS5_LOG_HOST}>:MA_PS5_LOG_HOST="${MA_PS5_LOG_HOST}">)
    target_include_directories(ma_ps5app_main PRIVATE ${PS5_OPENGL_PREFIX}/include)
    foreach(t smallamx fang2 ma_game ma_posix ma_gl)
        target_compile_definitions(${t} PRIVATE MA_PS5_APP)
    endforeach()
    add_custom_target(ps5app ALL
        COMMAND ${CMAKE_COMMAND} -E env PS5_NATIVE_APP_TEMPLATE=${PS5_NATIVE_APP_TEMPLATE}
            PS5_OPENGL_PREFIX=${PS5_OPENGL_PREFIX} PS5_OPENGL_SRC=${PS5_OPENGL_SRC}
            PS5_APP_SCE_SYS=${CMAKE_SOURCE_DIR}/port/ps5app/sce_sys
            bash ${CMAKE_SOURCE_DIR}/port/ps5app/mkapp.sh ${CMAKE_BINARY_DIR}/app ${MA_PS5_TITLE_ID}
            "Metal Arms: Glitch in the System"
            $<TARGET_OBJECTS:ma_ps5app_main>
            $<TARGET_FILE:ma_game> $<TARGET_FILE:fang2> $<TARGET_FILE:smallamx>
            $<TARGET_FILE:ma_posix> $<TARGET_FILE:ma_gl> ${MA_FFMPEG_LIBS}
        COMMAND_EXPAND_LISTS
        DEPENDS ma_ps5app_main ma_game fang2 smallamx ma_posix ma_gl
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Linking and packaging the PS5 app")
    return()
endif()

if(VITA)
    # The PS Vita: vitaGL, sceCtrl / touch, sceAudioOut (port/vita/platform_vita.cpp).
    set(MA_VITA_TITLE_ID "MTLA00001" CACHE STRING "Vita title ID (9 characters)")
    ma_posix_executable(ma_port_vita port/vita/platform_vita.cpp
        LIBS vitaGL vitashark SceShaccCgExt mathneon taihen_stub kubridge_stub SceShaccCg_stub
             SceGxm_stub SceDisplay_stub SceCtrl_stub SceTouch_stub SceAudio_stub SceAppMgr_stub
             SceAppUtil_stub SceCommonDialog_stub SceSysmodule_stub SceKernelDmacMgr_stub SceIme_stub
             SceLibKernel_stub SceRtc_stub SceIofilemgr_stub ScePower_stub
             # The whole pthread archive: libstdc++ decides whether threads exist from weak pthread
             # symbols, and without them std::mutex is a no-op and std::thread throws.
             -Wl,--whole-archive pthread -Wl,--no-whole-archive stdc++ m c)
    set(_VB ${VITASDK}/bin)
    add_custom_command(TARGET ma_port_vita POST_BUILD
        COMMAND ${_VB}/vita-elf-create ma_port_vita ma_port_vita.velf
        COMMAND ${_VB}/vita-make-fself -c -s ma_port_vita.velf eboot.bin
        COMMAND ${_VB}/vita-mksfoex -s TITLE_ID=${MA_VITA_TITLE_ID} -d ATTRIBUTE2=12 "Metal Arms" param.sfo
        COMMAND ${_VB}/vita-pack-vpk -s param.sfo -b eboot.bin
            -a ${CMAKE_SOURCE_DIR}/port/vita/sce_sys/icon0.png=sce_sys/icon0.png
            -a ${CMAKE_SOURCE_DIR}/port/vita/sce_sys/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png
            -a ${CMAKE_SOURCE_DIR}/port/vita/sce_sys/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png
            -a ${CMAKE_SOURCE_DIR}/port/vita/sce_sys/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml
            MetalArms.vpk
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Packing MetalArms.vpk")
    return()
endif()

# Headless (no window, no GPU, no sound): the test build and the PS5's first target.
ma_posix_executable(ma_port port/posix/platform_null.cpp)

# SDL2 (window, OpenGL, input, controllers, audio): the playable build. On the PS5 it links the
# ps5-payload-dev SDL port (static) from the SDK's homebrew sysroot; its OpenGL is OSMesa, which the
# console loads at run time from /user/homebrew/lib/libOSMesa.so.8.
if(PS5)
    set(_HB ${PS5_PAYLOAD_SDK}/target/user/homebrew)
    if(EXISTS ${_HB}/lib/libSDL2.a)
        # The SDL video driver with a framebuffer allocation a payload can get (tools/ps5/patch_sdl_video.py).
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/SDL_ps5video_32m.o
            COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/ps5/patch_sdl_video.py ${_HB}/lib/libSDL2.a
                ${PS5_PAYLOAD_SDK}/bin/llvm-ar ${CMAKE_BINARY_DIR}/SDL_ps5video_32m.o
            DEPENDS ${_HB}/lib/libSDL2.a ${CMAKE_SOURCE_DIR}/tools/ps5/patch_sdl_video.py)
        set_source_files_properties(${CMAKE_BINARY_DIR}/SDL_ps5video_32m.o PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
        ma_posix_executable(ma_port_sdl port/sdl/platform_sdl.cpp ${CMAKE_BINARY_DIR}/SDL_ps5video_32m.o
            LIBS ${_HB}/lib/libSDL2.a ${_HB}/lib/libsamplerate.a ${_HB}/lib/libiconv.a
                 -lSceSystemService -lSceUserService -lScePad -lSceAudioOut -lSceVideoOut -lSceKeyboard -lSceImeDialog)
        target_include_directories(ma_port_sdl PRIVATE ${_HB}/include/SDL2)
        target_compile_definitions(ma_port_sdl PRIVATE MA_PORT_SDL)
    endif()
else()
    find_package(SDL2 QUIET)
    if(SDL2_FOUND)
        ma_posix_executable(ma_port_sdl port/sdl/platform_sdl.cpp LIBS SDL2::SDL2)
        target_compile_definitions(ma_port_sdl PRIVATE MA_PORT_SDL)
    endif()
endif()

# Off-screen OpenGL through OSMesa: renderer tests with screenshots (Linux).
if(NOT PS5)
    find_library(OSMESA_LIBRARY OSMesa)
    if(OSMESA_LIBRARY)
        ma_posix_executable(ma_port_osmesa port/gl/platform_osmesa.cpp LIBS ${OSMESA_LIBRARY})
    endif()
endif()
