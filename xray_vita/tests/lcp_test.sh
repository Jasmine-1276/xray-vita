#!/bin/sh
# Compares the quick method of the exact solver with the old one, on the PC. Files with recorded problems are optional.
cd "$(dirname "$0")/.." || exit 1
D=$(mktemp -d); O=engine/xrODE/ode/src
I="-O2 -fno-strict-aliasing -w -DXR_PORT -DdSINGLE -DdNODEBUG -D__cdecl= -D_cdecl= -Iengine/xrODE/include -I$O -Iengine/xrODE"
echo 'extern "C" { void dDebug(int,const char*,...){__builtin_trap();} void dError(int,const char*,...){__builtin_trap();} void dMessage(int,const char*,...){} }' > "$D/stub.cpp"
for f in fastdot fastlsolve fastltsolve fastldlt; do gcc -x c $I -c $O/$f.c -o "$D/$f.o" || exit 1; done
for f in $O/lcp.cpp $O/matrix.cpp "$D/stub.cpp" tests/lcp_test.cpp; do g++ $I -c "$f" -o "$D/$(basename "$f" .cpp).o" || exit 1; done
g++ "$D"/*.o -o "$D/lcp_test" && "$D/lcp_test" "$@"; r=$?
rm -r "$D"; exit $r
