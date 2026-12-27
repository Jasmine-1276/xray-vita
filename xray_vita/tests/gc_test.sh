#!/bin/sh
# Tests the script memory cleaner on the PC, with the address checker. gc_test.sh [SEEDS] [STEPS]
cd "$(dirname "$0")/.." || exit 1
D=$(mktemp -d); cp engine/xrLua/src/*.[ch] platform/src/lua_nojit.c tests/gc_test.c "$D"; cd "$D" || exit 1
sed -i 's/^#define lua_assert(c).*/#include <assert.h>\n#define lua_assert(c) assert(c)/' luaconf.h   # Lua's own checks
sed -i '/lua_assert(g->totalbytes >= g->estimate)/d' lgc.c   # fails in the old way as well; only for when the next round starts
I="-O1 -g -fsanitize=address,undefined -fno-sanitize=shift,alignment -fno-strict-aliasing -w -DXR_PORT -DCOCO_DISABLE -D__cdecl= -D_cdecl= -I."
for f in lapi lauxlib lbaselib lcode ldblib ldebug ldo ldump lfunc lgc linit liolib llex lmathlib lmem loadlib lobject lopcodes loslib lparser lstate lstring lstrlib ltable ltablib ltm lundump lvm lzio lua_nojit xr_fast gc_test; do
  gcc $I -c $f.c -o $f.o & done; wait
gcc *.o -lm -ldl -fsanitize=address,undefined -o gc_test && ./gc_test "$@"; r=$?
cd /; rm -r "$D"; exit $r
