#!/usr/bin/env bash
# mkapp.sh - link the PS5 app (eboot.bin) and assemble its folder title.
#
#   mkapp.sh <out-dir> <title-id> <title-name> <object-or-archive>...
#
# Follows ps5-opengl's native-app consumer path (tools/build-native-test-app.sh), as the Smash
# Melee PS5 port does: the ps5-native-app-boilerplate (PS5_NATIVE_APP_TEMPLATE, pinned 4f531c4 with
# its .deps prepared) builds, links and signs; the ps5-opengl SDK (PS5_OPENGL_PREFIX) supplies the
# OpenGL runtime and its source tree (PS5_OPENGL_SRC) the link script, symbol map and import stubs.
# Differences: the low arena (port/posix/lowmem_posix.cpp) is the program's malloc, so
# native-app/app_heap.c is not linked and memalign / aligned_alloc are wrapped as well; and
# ps5app_libc.c replaces native-app/runtime_shims.c (no stdout redirection of its own).
# Output: <out-dir>/dist/<title-id>/ (eboot.bin, sce_sys, sce_module).
set -euo pipefail

out=$(realpath -m "$1"); title_id=$2; title_name=$3; shift 3
objects=("$@")
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
template=${PS5_NATIVE_APP_TEMPLATE:?}
glsrc=${PS5_OPENGL_SRC:?}
prefix=${PS5_OPENGL_PREFIX:?}
sdk="$template/.deps/native/ps5-payload-sdk"
presentation=${PS5_APP_SCE_SYS:-}

for o in "${objects[@]}"; do test -s "$o"; done
compiler_runtime=$(clang-18 --print-resource-dir)/lib/linux/libclang_rt.builtins-x86_64.a
static_libraries=(
    "$prefix/lib/libPS5OpenGLCore33.a"
    "$sdk/target/lib/libunwind.a"
    "$sdk/target/lib/libc++abi.a"
    "$sdk/target/lib/libc++.a"
    "$compiler_runtime"
)
for l in "${static_libraries[@]}"; do test -s "$l"; done

app="$out"
rm -rf "$app/src" "$app/include" "$app/vendor" "$app/dist" "$app/build"
mkdir -p "$app"
cp "$template/Makefile" "$app/Makefile"
for d in assets runtime sce_sys tooling tools; do
    mkdir -p "$app/$d"; cp -a "$template/$d/." "$app/$d/"
done
# The libc heap (libc's own allocations: stdio buffers, strdup, ...): 256 MB instead of unlimited.
heap_source="$app/tooling/native/sce_module_writer.cpp"
heap_default='write_u64(result.data, result.heap_size, std::numeric_limits<std::uint64_t>::max());'
test "$(grep -Fc "$heap_default" "$heap_source")" = 1
sed -i "s/$heap_default/write_u64(result.data, result.heap_size, 0x10000000ULL);/" "$heap_source"
link_script="$app/tools/build.sh"
test "$(grep -Fc -- '--eh-frame-hdr \' "$link_script")" = 1
sed -i 's/--eh-frame-hdr \\/--eh-frame-hdr --wrap=malloc --wrap=calloc --wrap=realloc --wrap=free --wrap=posix_memalign --wrap=memalign --wrap=aligned_alloc --wrap=malloc_usable_size --wrap=pthread_create \\/' "$link_script"
cp "$template/tooling/native/ps5-pie.ld" "$app/tooling/native/ps5-pie-base.ld"
cp "$glsrc/native-app/ps5-pie.ld" "$app/tooling/native/ps5-pie.ld"
cp "$glsrc/native-app/app-symbols.map" "$app/tooling/native/app-symbols.map"
mkdir -p "$app/src" "$app/include" "$app/vendor"
rm -f "$app"/src/*
cp "$here/ps5app_libc.c" "$app/src/ps5app_libc.c"
for h in EGL GL KHR; do cp -a "$prefix/include/$h" "$app/include/"; done

# Identity: ps5-opengl's native-app param.json (the memory and page-table settings the driver
# needs) with this title's id and name.
python3 - "$glsrc/native-app/param.json" "$app/sce_sys/param.json" "$title_id" "$title_name" <<'PY'
import json, sys
src, dst, tid, name = sys.argv[1:5]
m = json.load(open(src))
m["titleId"] = tid
m["conceptId"] = tid[4:]
m["contentId"] = f"UP9000-{tid}_00-METALARMSDEV0001"
m["localizedParameters"]["en-US"]["titleName"] = name
open(dst, "w").write(json.dumps(m, indent=2) + "\n")
PY
python3 "$glsrc/tools/native-display-metadata.py" "$app/sce_sys/param.json" --fps 60
if [[ -n $presentation && -d $presentation ]]; then
    for a in icon0.png pic0.dds pic1.dds snd0.at9; do
        [[ -f $presentation/$a ]] && install -m 0644 "$presentation/$a" "$app/sce_sys/$a"
    done
fi

{
    printf 'SEARCH_DIR("%s")\n' "$sdk/target/lib"
    printf 'SEARCH_DIR("%s")\n' "$prefix/lib"
    printf 'EXTERN(ps5_agc_gate2_run)\n'
    printf 'GROUP (\n'
    for o in "${objects[@]}"; do printf '  "%s"\n' "$(realpath "$o")"; done
    for l in "${static_libraries[@]}" ${PS5_APP_EXTRA_LIBS:-}; do printf '  "%s"\n' "$l"; done
    printf ')\n'
} > "$app/vendor/libma_ps5app_group.a"
printf 'APP_INCLUDE_PATHS = include\nAPP_STATIC_ARCHIVES = vendor/libma_ps5app_group.a\n' > "$app/.env"

if [[ ! -x "$app/.deps/native/ps5-payload-sdk/bin/prospero-lld" ]]; then
    mkdir -p "$app/.deps"; cp -a "$template/.deps/native" "$app/.deps/native"
fi
app_sdk="$app/.deps/native/ps5-payload-sdk"
mkdir -p "$app/build/native-imports"
cp "$sdk/target/lib/libSceVideoOut.so" "$app_sdk/target/lib/libSceVideoOut.so"
for stub in agc_link_stub:libSceAgc agc_driver_link_stub:libSceAgcDriver; do
    src=${stub%%:*}; lib=${stub##*:}
    PS5_PAYLOAD_SDK="$app_sdk" sh "$app/tooling/prospero-clang18" -std=c11 -O2 -fPIC \
        -ffunction-sections -fdata-sections -c "$glsrc/native-app/$src.c" \
        -o "$app/build/native-imports/$src.o"
    "$app_sdk/bin/prospero-lld" --shared -soname "$lib.prx" -o "$app_sdk/target/lib/$lib.so" \
        "$app/build/native-imports/$src.o"
done

USE_CCACHE=0 make -C "$app" --no-print-directory -j"$(nproc)" app
dist="$app/dist/$title_id"
test -s "$dist/eboot.bin"
printf 'PS5 app: %s\n' "$dist"
