# ps5app.cmake - CMake toolchain for the PS5 home-screen app (a native folder title, like the
# ps5-opengl test apps): clang 18 with the ps5-native-app-boilerplate's target settings
# (tooling/prospero-clang18) against its pinned ps5-payload-sdk. The engine and game build into
# static libraries and objects that port/ps5app/mkapp.sh links into eboot.bin with the hardware
# OpenGL runtime (ps5-opengl, Mesa over AGC).
#
#   cmake -S . -B build-ps5app -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/ps5app.cmake \
#         -DPS5_NATIVE_APP_TEMPLATE=<bp> -DPS5_OPENGL_PREFIX=<sdk> -DPS5_OPENGL_SRC=<ps5-opengl> \
#         -DMA_SHADER_HEADERS=<build-base/shaders> -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-ps5app --target ps5app        (-> build-ps5app/app/dist/<title id>/)
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(PS5 TRUE)
set(PS5APP TRUE)

foreach(v PS5_NATIVE_APP_TEMPLATE PS5_OPENGL_PREFIX PS5_OPENGL_SRC)
    if(NOT ${v})
        set(${v} $ENV{${v}})
    endif()
    if(NOT ${v})
        message(FATAL_ERROR "Set ${v} (-D${v}=<dir> or the environment variable).")
    endif()
    set(${v} ${${v}} CACHE PATH "")
    list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ${v})
endforeach()
set(PS5_PAYLOAD_SDK ${PS5_NATIVE_APP_TEMPLATE}/.deps/native/ps5-payload-sdk CACHE PATH "")

find_program(_CLANG18 clang-18 REQUIRED)
find_program(_CLANGXX18 clang++-18)
if(NOT _CLANGXX18)
    set(_CLANGXX18 ${_CLANG18})
endif()
set(CMAKE_C_COMPILER ${_CLANG18})
set(CMAKE_CXX_COMPILER ${_CLANGXX18})
set(CMAKE_AR ${PS5_PAYLOAD_SDK}/bin/llvm-ar CACHE FILEPATH "")
set(CMAKE_RANLIB ${PS5_PAYLOAD_SDK}/bin/llvm-ranlib CACHE FILEPATH "")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(_PS5APP_TARGET "-target x86_64-sie-ps5 -fvisibility-nodllstorageclass=default -isysroot ${PS5_PAYLOAD_SDK} -isystem ${PS5_PAYLOAD_SDK}/target/include -fno-stack-protector -fno-plt -femulated-tls -fPIC -march=znver2")
set(CMAKE_C_FLAGS_INIT "${_PS5APP_TARGET}")
set(CMAKE_CXX_FLAGS_INIT "-isystem ${PS5_PAYLOAD_SDK}/target/include/c++/v1 ${_PS5APP_TARGET}")
set(CMAKE_FIND_ROOT_PATH ${PS5_PAYLOAD_SDK}/target)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
