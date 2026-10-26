cmake_minimum_required(VERSION 3.20)
project(metal_arms_port C CXX)

# Console-port branch: non-Windows hosts (the Linux test build; later PS5 and Vita) use their own
# build description. The Windows build below is unchanged.
if(NOT WIN32)
    include(cmake/posix.cmake)
    return()
endif()

# MA_X64_SCAN (console-port branch): configure an x64 tree only to compile the engine/game
# libraries with pointer-truncation warnings enabled, as an inventory for the 64-bit (PS5)
# work. It implies MA_NO_ASM and does not link a runnable game:
#   cmake -S . -B build-x64scan -A x64 -DMA_X64_SCAN=ON
#   cmake --build build-x64scan --config Release --target ma_game
option(MA_X64_SCAN "x64 compile-only scan for 64-bit porting issues" OFF)
# MA_X64 (console-port branch): a real, runnable x64 Windows build, used to prove the PS5 plan
# ("strategy A": every game pointer below 4 GB) with a debugger. /LARGEADDRESSAWARE:NO keeps the
# whole process below 2 GB, so pointers still fit the engine's 32-bit slots. Movies are skipped
# (port/portable/bink_null.cpp) because only a 32-bit Bink library exists.
#   cmake -S . -B build-x64 -A x64 -DMA_X64=ON
option(MA_X64 "Runnable x64 build with all addresses below 2 GB" OFF)
if(MA_X64_SCAN OR MA_X64)
    set(MA_NO_ASM ON CACHE BOOL "" FORCE)
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "MA_X64 / MA_X64_SCAN need an x64 configure (-A x64).")
    endif()
elseif(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Metal Arms port is 32-bit only for now. Configure with -A Win32.")
endif()


# The original code base relies on 32-bit pointers (data-file fixups, inline
# x86 asm, Bink x86 import lib), so this is x86-only for now.
#   cmake -S . -B build -G "Visual Studio 17 2022" -A Win32
# MA_NO_ASM builds the engine without any x86 inline asm or MASM (FANG_X86_ASM = 0),
# using the portable C/C++ paths the console ports (Vita: ARM, PS5: x64) need. On a
# Win32 build it is a test mode: same game, portable math/timer code. (Console-port branch.)
option(MA_NO_ASM "Build without x86 inline asm / MASM (portable code paths)" OFF)
if(NOT MA_NO_ASM)
    enable_language(ASM_MASM)
endif()

# Build the runtime with the GameCube struct layout (FANG_WINGC: GC alignment,
# no SSE) so structures read from the retail GC data files match in memory.
option(MA_GC_DATA_LAYOUT "Use the GameCube struct layout (FANG_WINGC)" ON)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CONFIGURATION_TYPES "Debug;Release" CACHE STRING "" FORCE)

set(MA_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/ma)
set(MA_SHADER_DIR ${CMAKE_BINARY_DIR}/shaders)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
include(cmake/sources_fang2.cmake)
include(cmake/sources_ma.cmake)
if(MA_NO_ASM)
    # fdx8collasm.asm has no callers anywhere in the engine or game; portable builds drop it.
    list(FILTER FANG2_SOURCES EXCLUDE REGEX "\\.asm$")
endif()

# ---------------------------------------------------------------------------
# Common flags. The original project used: conformant for-scope, no C++
# exceptions, static-analysis-free /W3.
# ---------------------------------------------------------------------------
function(ma_common_settings tgt)
    target_compile_definitions(${tgt} PRIVATE
        WIN32 _WINDOWS _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS
        NOMINMAX
        _FANGDEF_PLATFORM_WIN
        _FANGDEF_ENABLE_DEV_FEATURES
        $<$<BOOL:${MA_GC_DATA_LAYOUT}>:_FANGDEF_WINGC>
        $<$<BOOL:${MA_NO_ASM}>:_FANGDEF_NO_ASM>
        $<$<BOOL:${MA_X64}>:__RADINEXE__>
        $<$<BOOL:${MA_X64}>:MA_NO_BINK>
    $<$<BOOL:${MA_X64}>:MA_LOW_ARENA>
        $<$<CONFIG:Debug>:_DEBUG>
        $<$<CONFIG:Release>:NDEBUG _FANGDEF_TEST_BUILD>
    )
    target_compile_options(${tgt} PRIVATE
        $<$<COMPILE_LANGUAGE:C,CXX>:/W3 /MP /permissive /Zc:strictStrings- /Zc:wchar_t->
        # Release keeps symbols and frame pointers: crash logs and the -port-diag stall sampler
        # (port/main_win.cpp) name functions and walk the stack there too.
        $<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:/Zi /Oy->
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4996 /wd4244 /wd4267 /wd4305 /wd4018 /wd4101 /wd4102 /wd4800 /wd4390 /wd5208 /wd4091>
        # x64 scan: pointer truncation / sign-extension / int-to-pointer diagnostics at level 1.
        $<$<AND:$<BOOL:${MA_X64_SCAN}>,$<COMPILE_LANGUAGE:C,CXX>>:/w14311 /w14312 /w14302 /w14826 /w14267>
    )
    target_include_directories(${tgt} PRIVATE
        ${CMAKE_SOURCE_DIR}/port/compat            # d3d8/d3dx8 shims (D3D9 backend)
        ${CMAKE_SOURCE_DIR}/port
        ${MA_ROOT}/Lib/SmallAMX
        ${MA_ROOT}/Lib/Fang2
        ${MA_ROOT}/Lib/Fang2/dx
        ${MA_ROOT}/Lib/Fang2/dx/win
        ${MA_ROOT}/Lib/Bink
        ${MA_SHADER_DIR}                          # generated CompiledVShader*/PShader*.h
    )
endfunction()

# ---------------------------------------------------------------------------
# SmallAMX: the scripting VM
# ---------------------------------------------------------------------------
add_library(smallamx STATIC
    ma/Lib/SmallAMX/amx.c
    ma/Lib/SmallAMX/amxcons.c
    ma/Lib/SmallAMX/amxcore.c)
ma_common_settings(smallamx)

# ---------------------------------------------------------------------------
# Fang2: the engine (DX backend)
# ---------------------------------------------------------------------------
# The D3D8 shader sources (.nvv/.nvp) are assembled to C headers at build time.
file(GLOB MA_SHADER_SRCS
    ${MA_ROOT}/Lib/Fang2/dx/*.nvv
    ${MA_ROOT}/Lib/Fang2/dx/*.nvp
    ${MA_ROOT}/Lib/Fang2/dx/fdxsh_psprite.vsh
    ${MA_ROOT}/Lib/Fang2/dx/fdx8vshader_const.h)
add_custom_command(
    OUTPUT ${MA_SHADER_DIR}/shaders.stamp
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/build_shaders.py ${MA_ROOT}/Lib/Fang2/dx ${MA_SHADER_DIR}
    COMMAND ${CMAKE_COMMAND} -E touch ${MA_SHADER_DIR}/shaders.stamp
    DEPENDS ${MA_SHADER_SRCS} ${CMAKE_SOURCE_DIR}/tools/build_shaders.py
    COMMENT "Assembling Fang shaders"
    VERBATIM)
add_custom_target(ma_shaders DEPENDS ${MA_SHADER_DIR}/shaders.stamp)

set(MA_BINK_NULL)
if(MA_X64)
    set(MA_BINK_NULL port/portable/bink_null.cpp)
endif()
add_library(fang2 STATIC ${FANG2_SOURCES} ${MA_BINK_NULL} port/portable/fptr32.cpp port/portable/low_arena.cpp port/compat/d3d8_compat.cpp port/gcaudio.cpp port/xbaudio.cpp port/gcdata.cpp port/gcmesh.cpp port/pc_input.cpp port/pc_display.cpp port/pc_textures.cpp port/discord_rpc.cpp)
target_compile_definitions(fang2 PRIVATE MA_PC_INPUT)
add_dependencies(fang2 ma_shaders)
ma_common_settings(fang2)
target_link_libraries(fang2 PUBLIC smallamx)

# ---------------------------------------------------------------------------
# The game (compile check first; the MFC launcher gets replaced later)
# ---------------------------------------------------------------------------
set(MA_GAME_SOURCES ${MA_SOURCES})
# ma/App/ma/win is the MFC launcher/tools shell; it is replaced rather than ported.
list(FILTER MA_GAME_SOURCES EXCLUDE REGEX "^ma/App/ma/win/")
add_library(ma_game STATIC ${MA_GAME_SOURCES} port/coop_regression.cpp port/pc_cheats.cpp)
target_compile_definitions(ma_game PRIVATE MA_PC_INPUT)
ma_common_settings(ma_game)
target_include_directories(ma_game PRIVATE ${MA_ROOT}/App/ma ${MA_ROOT}/App/ma/win)
target_link_libraries(ma_game PUBLIC fang2)

# ---------------------------------------------------------------------------
# The executable: plain Win32 entry point (replaces the MFC launcher)
# ---------------------------------------------------------------------------
add_executable(ma_port port/main_win.cpp port/screenshot_port.cpp port/res/ma_port.rc)
ma_common_settings(ma_port)
# A windowed app: no console window (main_win.cpp's -console opens one). main() stays the entry point.
target_link_options(ma_port PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup
    $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
target_include_directories(ma_port PRIVATE ${MA_ROOT}/App/ma ${MA_ROOT}/App/ma/win)
target_link_libraries(ma_port PRIVATE
    ma_game fang2 smallamx
    $<$<NOT:$<BOOL:${MA_X64}>>:${MA_ROOT}/Lib/Bink/binkw32.lib>
    d3d9 dinput8 dxguid dsound winmm ws2_32 msacm32
    user32 gdi32 advapi32 ole32 shell32 comdlg32 dbghelp)
if(MA_X64)
    target_link_options(ma_port PRIVATE /LARGEADDRESSAWARE:NO)
endif()
if(NOT MA_X64)
add_custom_command(TARGET ma_port POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${MA_ROOT}/App/ma/win/binkw32.dll $<TARGET_FILE_DIR:ma_port>
    COMMENT "Copying binkw32.dll")
endif()

# Release setup tool: extracts and checks the game files from the player's own disc image.
add_executable(ma_setup WIN32 port/setup/ma_setup.cpp port/setup/ma_setup.rc)
target_compile_definitions(ma_setup PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(ma_setup PRIVATE comctl32 comdlg32 shell32 user32 gdi32)

# Focus/deadzone/button mapping checks; no game data or controller required.
add_executable(ma_input_tests EXCLUDE_FROM_ALL tools/test_pc_input.cpp port/pc_input.cpp)
ma_common_settings(ma_input_tests)
target_link_libraries(ma_input_tests PRIVATE user32)

# ---------------------------------------------------------------------------
# Console-port branch: equivalence check for the portable (MA_NO_ASM) math paths.
# Build in a normal and a MA_NO_ASM tree, run both, compare with
# tools/compare_portable_math.py. Not part of ALL.
# ---------------------------------------------------------------------------
add_executable(portable_math_test EXCLUDE_FROM_ALL tools/test_portable_math.cpp)
ma_common_settings(portable_math_test)
target_link_options(portable_math_test PRIVATE /SUBSYSTEM:CONSOLE)
target_link_libraries(portable_math_test PRIVATE fang2 smallamx
    $<$<NOT:$<BOOL:${MA_X64}>>:${MA_ROOT}/Lib/Bink/binkw32.lib>
    d3d9 dinput8 dxguid dsound winmm ws2_32 msacm32
    user32 gdi32 advapi32 ole32 shell32 comdlg32 dbghelp)

# Stress test for the below-4GB engine heap (port/portable/low_arena.cpp).
add_executable(low_arena_test EXCLUDE_FROM_ALL tools/test_low_arena.cpp port/portable/low_arena.cpp)
target_include_directories(low_arena_test PRIVATE port/portable)
target_link_options(low_arena_test PRIVATE /SUBSYSTEM:CONSOLE)
