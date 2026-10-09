# posix.cmake - the non-Windows build of the port (console-port branch).
#
# Builds the same engine (Fang2 with its DX backend) and game as the Windows build, for 64-bit
# POSIX targets: first a Linux x86-64 test build, then the PS5 (ps5-payload-sdk, clang) and the Vita.
# The Win32 and Direct3D APIs the backend calls come from port/posix: Win32 and DirectX headers
# (port/posix/include), a Win32 subset over POSIX (win32_posix.cpp), a software DirectSound mixer
# (dsound_soft.cpp) and a Direct3D 9 device (d3d9_null.cpp: headless for now) under the existing
# D3D8-on-D3D9 layer (port/compat). Everything keeps the GameCube data layout and the "strategy A"
# memory model: all game memory below 4 GB (MA_LOW_ARENA), FPtr32 slots for on-disk pointers.
#
#   cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMA_SHADER_HEADERS=<dir>
#
# MA_SHADER_HEADERS: a directory of CompiledVShader*/CompiledPShader*.h as the Windows build
# generates them (tools/build_shaders.py needs the Windows D3D assembler). The headless device
# ignores the bytecode; the OpenGL backend will translate the shader sources instead.

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "The POSIX build needs clang (it uses -fms-extensions and -fdelayed-template-parsing).")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT PS5)
    message(FATAL_ERROR "The POSIX build targets 64-bit hosts.")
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
        MA_NO_BINK __RADINEXE__ MA_LOW_ARENA MA_PC_INPUT
        $<$<BOOL:${PS5}>:MA_PS5>
        $<$<CONFIG:Debug>:_DEBUG>
        $<$<NOT:$<CONFIG:Debug>>:NDEBUG _FANGDEF_TEST_BUILD>)
    target_compile_options(${tgt} PRIVATE
        -include ${CMAKE_SOURCE_DIR}/port/posix/include/posix_prefix.h
        -fshort-wchar -fms-extensions -fdelayed-template-parsing -fno-strict-aliasing -fwrapv
        -fno-omit-frame-pointer $<$<NOT:$<BOOL:${PS5}>>:-fno-pie>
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

add_library(fang2 STATIC ${FANG2_SOURCES}
    port/portable/fptr32.cpp port/portable/low_arena.cpp port/portable/bink_null.cpp
    port/compat/d3d8_compat.cpp port/gcaudio.cpp port/gcdata.cpp port/gcmesh.cpp
    port/pc_input.cpp port/pc_display.cpp)
ma_posix_settings(fang2)
# RAD's headers only know Windows/Mac; the null Bink layer and the movie code see the Win32 branch.
set_source_files_properties(port/portable/bink_null.cpp ma/Lib/Fang2/dx/fdx8movie2.cpp PROPERTIES COMPILE_DEFINITIONS "WIN32;__stdcall=")
target_link_libraries(fang2 PUBLIC smallamx)

set(MA_GAME_SOURCES ${MA_SOURCES})
list(FILTER MA_GAME_SOURCES EXCLUDE REGEX "^ma/App/ma/win/")
add_library(ma_game STATIC ${MA_GAME_SOURCES} port/coop_regression.cpp port/pc_cheats.cpp)
ma_posix_settings(ma_game)
target_link_libraries(ma_game PUBLIC fang2)

# The POSIX platform layer.
add_library(ma_posix STATIC
    port/posix/win32_posix.cpp port/posix/crt_posix.cpp port/posix/lowmem_posix.cpp port/posix/dsound_soft.cpp
    port/posix/d3d9_null.cpp port/posix/platform_null.cpp)
ma_posix_settings(ma_posix)
target_compile_options(ma_posix PRIVATE -Wall -Wno-unused-parameter -Wno-everything)

add_executable(ma_port port/posix/main_posix.cpp port/screenshot_port.cpp)
ma_posix_settings(ma_port)
if(PS5)
    # ps5-payload-sdk: a position-independent payload that tools/ps5/ma_run.c loads at
    # 0x10000000 (the low arena sits at 0x40000000).
    target_link_libraries(ma_port PRIVATE
        -Wl,--start-group ma_game fang2 smallamx ma_posix -Wl,--end-group)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(ma_port PRIVATE
        -Wl,--start-group ma_game fang2 smallamx ma_posix -Wl,--end-group
        Threads::Threads ${CMAKE_DL_LIBS} m)
endif()
# Strategy A, as on the PS5: the image is linked at a fixed low address (non-PIE), every malloc /
# new goes to the low arena (port/posix/lowmem_posix.cpp), and the engine's threads run on stacks
# from the arena (win32_posix.cpp CreateThread, main_posix.cpp), so every pointer fits in 32 bits.
target_link_options(ma_port PRIVATE $<$<NOT:$<BOOL:${PS5}>>:-no-pie>
    -Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc,--wrap=memalign,--wrap=posix_memalign,--wrap=aligned_alloc,--wrap=malloc_usable_size)
