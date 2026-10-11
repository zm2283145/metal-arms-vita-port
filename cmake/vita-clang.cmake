# vita-clang.cmake - CMake toolchain for the PS Vita build: clang compiles (the engine's MSVC-era
# code needs clang's -fms-extensions / -fdelayed-template-parsing, which GCC lacks) against vitasdk's
# newlib / libstdc++ headers, and vitasdk's GCC driver links (its startup files, specs and libraries).
#
#   cmake -S . -B build-vita -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/vita-clang.cmake \
#         -DVITASDK=<vitasdk> -DMA_SHADER_HEADERS=<build-base/shaders> -DCMAKE_BUILD_TYPE=Release
#
# Needs a host clang with the ARM target, vitasdk (with the vitaGL, vitaShaRK, libmathneon,
# SceShaccCgExt, taihen and kubridge packages: vdpm installs them).
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR armv7-a)
set(VITA TRUE)

if(NOT VITASDK)
    set(VITASDK $ENV{VITASDK})
endif()
if(NOT VITASDK)
    message(FATAL_ERROR "Set VITASDK (-DVITASDK=<dir> or the environment variable).")
endif()
set(VITASDK ${VITASDK} CACHE PATH "vitasdk root")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES VITASDK)		# compiler checks reload this file

# Find the GCC version directory for libstdc++'s headers.
file(GLOB _VITA_CXX_DIRS LIST_DIRECTORIES true ${VITASDK}/arm-vita-eabi/include/c++/*)
list(GET _VITA_CXX_DIRS 0 _VITA_CXX)

set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_AR ${VITASDK}/bin/arm-vita-eabi-ar CACHE FILEPATH "")
set(CMAKE_RANLIB ${VITASDK}/bin/arm-vita-eabi-ranlib CACHE FILEPATH "")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(_VITA_TARGET "--target=armv7a-none-eabihf -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -mthumb -femulated-tls -fsigned-char --sysroot=${VITASDK}/arm-vita-eabi -D__vita__ -D__arm__ -isystem ${VITASDK}/arm-vita-eabi/include")
set(CMAKE_C_FLAGS_INIT "${_VITA_TARGET}")
set(CMAKE_CXX_FLAGS_INIT "-isystem ${_VITA_CXX} -isystem ${_VITA_CXX}/arm-vita-eabi ${_VITA_TARGET}")

# -fsigned-char: plain char (and MSVC's __int8, which clang maps to char) is signed, as on x86; ARM
# defaults to unsigned, which turned the engine's s8 "-1 = none" markers into 255.
# -femulated-tls: thread_local goes through libgcc's __emutls (the Vita runtime has no __aeabi_read_tp).
# The game keeps MSVC's 2-byte wchar_t and 4-byte enums, so the linker's notes about vitasdk's
# 4-byte wchar_t / short enums are expected (no wchar_t or enum-typed field crosses into its libraries).

# Link with vitasdk's GCC driver (it knows the Vita's crt0, linker script and default libraries);
# -Wl,-q keeps the relocations vita-elf-create needs.
set(CMAKE_C_LINK_EXECUTABLE "${VITASDK}/bin/arm-vita-eabi-gcc -Wl,-q <LINK_FLAGS> <OBJECTS> -o <TARGET> <LINK_LIBRARIES>")
set(CMAKE_CXX_LINK_EXECUTABLE "${VITASDK}/bin/arm-vita-eabi-g++ -Wl,-q <LINK_FLAGS> <OBJECTS> -o <TARGET> <LINK_LIBRARIES>")

set(CMAKE_FIND_ROOT_PATH ${VITASDK}/arm-vita-eabi)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
