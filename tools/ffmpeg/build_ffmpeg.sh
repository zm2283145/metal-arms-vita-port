#!/usr/bin/env bash
# build_ffmpeg.sh - the minimal static FFmpeg the POSIX builds use for Bink movies
# (port/portable/bink_ffmpeg.cpp; pass the install prefix as -DMA_FFMPEG_PREFIX).
#
#   build_ffmpeg.sh <ffmpeg-src (n7.1)> <build-dir> <prefix> linux|ps5|vita
#
# ps5 needs PS5_PAYLOAD_SDK (the ps5-payload-sdk inside the native-app template's .deps);
# vita needs VITASDK. Only the bink demuxer and the bink / binkaudio decoders are built.
set -euo pipefail
src=$(realpath "$1"); build=$(realpath -m "$2"); prefix=$(realpath -m "$3"); target=$4
common=(--disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect
    --disable-avdevice --disable-swscale --disable-swresample --disable-avfilter
    --disable-pthreads --disable-w32threads --disable-os2threads
    --enable-decoder=bink --enable-decoder=binkaudio_rdft --enable-decoder=binkaudio_dct --enable-demuxer=bink
    --disable-iconv --disable-zlib --disable-bzlib --disable-lzma --enable-static --disable-shared
    --disable-debug --disable-asm --disable-x86asm --disable-inline-asm --disable-runtime-cpudetect)
mkdir -p "$build"; cd "$build"
case $target in
linux) "$src/configure" --prefix="$prefix" "${common[@]}" --enable-pic ;;
ps5)
    sdk=${PS5_PAYLOAD_SDK:?}
    flags="-target x86_64-sie-ps5 -fvisibility-nodllstorageclass=default -isysroot $sdk -isystem $sdk/target/include -fno-stack-protector -fno-plt -femulated-tls -fPIC -march=znver2"
    "$src/configure" --prefix="$prefix" "${common[@]}" --enable-cross-compile --target-os=none --arch=x86_64 \
        --cc=clang-18 --ar="$sdk/bin/llvm-ar" --ranlib="$sdk/bin/llvm-ranlib" --nm="$sdk/bin/llvm-nm" \
        --extra-cflags="$flags" --disable-stripping ;;
vita)
    v=${VITASDK:?}
    "$src/configure" --prefix="$prefix" "${common[@]}" --enable-cross-compile --target-os=none --arch=arm \
        --cpu=cortex-a9 --cross-prefix="$v/bin/arm-vita-eabi-" \
        --extra-cflags="-mfpu=neon -mfloat-abi=hard -mthumb -O2 -Wno-incompatible-pointer-types -Wno-int-conversion" --disable-stripping ;;
*) echo "unknown target $target"; exit 1 ;;
esac
make -j"$(nproc)"
make install
