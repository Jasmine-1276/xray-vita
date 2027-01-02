#!/bin/bash
# Fetches vitaGL and the libraries it needs at fixed versions, and builds them into
# third_party/out. The installed VitaSDK is not changed.
set -euo pipefail
: "${VITASDK:?set VITASDK first}"
export PATH="$VITASDK/bin:$PATH"
here="$(cd "$(dirname "$0")" && pwd)"
out="$here/out"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$out/lib" "$out/include" "$out/licenses"

fetch() {  # repository, commit, folder
    git init -q "$work/$3"
    git -C "$work/$3" fetch -q --depth 1 "https://github.com/$1" "$2"
    git -C "$work/$3" checkout -q FETCH_HEAD
    for f in "$work/$3"/{COPYING*,LICENSE*}; do
        if [ -f "$f" ]; then cp "$f" "$out/licenses/$3-$(basename "$f")"; fi
    done
}

fetch Rinnegatamante/math-neon 0faab814782c071ff4015527f1ca955ab1ccc470 math-neon
cp "$work/math-neon/README" "$out/licenses/math-neon-README"  # it has the licence
fetch bythos14/SceShaccCgExt d3c83efceedeca3be863d0c1f19bb145daf1685f SceShaccCgExt
fetch Rinnegatamante/vitaShaRK df24065e65098b2d1ac533760109ad4367573f28 vitaShaRK
fetch Rinnegatamante/vitaGL 0346b5fb3c2dbaef4cc8ab55073a4bf8dbdd2c9c vitaGL

# GCC finds the headers below through this instead of through the SDK.
export CPATH="$out/include"

make -s -j"$(nproc)" -C "$work/math-neon"
cp "$work"/math-neon/*.a "$out/lib/libmathneon.a"
cp "$(find "$work/math-neon" -name math_neon.h | head -1)" "$out/include/"

cmake -S "$work/SceShaccCgExt" -B "$work/ext" -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS=-std=gnu17 >/dev/null
cmake --build "$work/ext" -j >/dev/null
cp "$(find "$work/ext" -name '*.a' | head -1)" "$out/lib/libSceShaccCgExt.a"
cp -r "$work"/SceShaccCgExt/include/* "$out/include/"

make -s -j"$(nproc)" -C "$work/vitaShaRK"
cp "$work"/vitaShaRK/*.a "$out/lib/libvitashark.a"
cp "$(find "$work/vitaShaRK" -name vitashark.h | head -1)" "$out/include/"

cat "$here/vitaGL-again.c" >> "$work/vitaGL/source/custom_shaders.c"
cat "$here/vitaGL-scene.c" >> "$work/vitaGL/source/gxm.c"
sed -i '/^void \*vglReserveUniformCircularPoolBuffer(uint32_t size) {/,/^}/d' "$work/vitaGL/source/utils/gxm_utils.c"
sed -i 's/#define UNIFORM_CIRCULAR_POOL_SIZE (2 \* 1024 \* 1024)/#define UNIFORM_CIRCULAR_POOL_SIZE (4 * 1024 * 1024)/' "$work/vitaGL/source/utils/gxm_utils.c"
cat "$here/vitaGL-ring.c" >> "$work/vitaGL/source/utils/gxm_utils.c"
[ "$(grep -c '^void \*vglReserveUniformCircularPoolBuffer' "$work/vitaGL/source/utils/gxm_utils.c")" = 1 ]
sed -i -e '/CustomShadersIMPL(src, count, 0, baseVertex, type == GL_UNSIGNED_SHORT/s/type == GL_UNSIGNED_SHORT/type == GL_UNSIGNED_SHORT \&\& !vgl_wide_vertices/' \
    -e '/^void glDrawElementsBaseVertex/i extern GLboolean vgl_wide_vertices;' "$work/vitaGL/source/draw.c"
sed -i 's/#define MAX_QUERIES_NUM (128)/#define MAX_QUERIES_NUM (1024)/' "$work/vitaGL/source/shared.h"
sed -i 's/^CFLAGS  = -g /CFLAGS  = -marm -g /' "$work/vitaGL/Makefile"  # ARM, not Thumb, instructions, as the game
# The GPU copies DXT3 and DXT5 textures only from addresses that 16 divides. A DXT1 level of 8 bytes before them in the pool made theirs others:
# the copy failed without a word and the texture stayed black.
sed -i 's/^\tcircular_data_pool_ptr\[vgl_circular_idx\] += size;/\tcircular_data_pool_ptr[vgl_circular_idx] += VGL_ALIGN(size, 16);/' "$work/vitaGL/source/vgl.c"
grep -q '+= VGL_ALIGN(size, 16)' "$work/vitaGL/source/vgl.c"
grep -q '&& !vgl_wide_vertices' "$work/vitaGL/source/draw.c"
# Error checks stay on. Compiled shaders are kept on the memory card.
make -s -j"$(nproc)" -C "$work/vitaGL" HAVE_SHADER_CACHE=1 HAVE_SHARK_LOG=1 LOG_ERRORS=1 HAVE_CUSTOM_HEAP=1 NO_SPLASHSCREEN=1 HAVE_ACCURATE_MSAA=1
cp "$work/vitaGL/libvitaGL.a" "$out/lib/"
cp "$work/vitaGL/source/vitaGL.h" "$out/include/"
ls -l "$out/lib"
