#!/bin/sh
# The quick solver of physics: the same result with any number of threads, and a pile that behaves like the original's. On the PC.
# OLD=file takes another quickstep.cpp to compare with.
cd "$(dirname "$0")/.." || exit 1
D=$(mktemp -d); O=engine/xrODE/ode/src
I="-O2 -fno-strict-aliasing -w -DdSINGLE -DdNODEBUG -DPC_TEST -D__cdecl= -D_cdecl= -Iengine/xrODE/include -I$O -Iengine/xrODE -Iplatform/include"
W="-include platform/include/windows.h"
for f in fastdot fastlsolve fastltsolve fastldlt; do gcc -x c $I -DXR_PORT -c $O/$f.c -o "$D/$f.o" || exit 1; done
cat > "$D/stub.cpp" <<'C'
#include <pthread.h>
#include <stdint.h>
struct S { void (*f)(void*); void* a; };
static void* go(void* p) { S s = *(S*)p; delete (S*)p; s.f(s.a); return 0; }
// the test has no collision shapes
struct dxGeom; struct dxBody;
extern "C" {
dxGeom* dGeomGetBodyNext(dxGeom*) { return 0; }
void dGeomMoved(dxGeom*) {}
void dGeomSetBody(dxGeom*, dxBody*) {}
}
uintptr_t _beginthread(void (*f)(void*), unsigned stack, void* a) { pthread_attr_t t; pthread_attr_init(&t); pthread_attr_setstacksize(&t, stack); pthread_t h; return pthread_create(&h, &t, go, new S{f, a}) ? uintptr_t(-1) : 1; }
C
g++ $I $W $OLDFLAGS -DdxQuickStepper=old_dxQuickStepper -c "${OLD:-$O/quickstep.cpp}" -o "$D/old.o" || exit 1
for f in quickstep lcp matrix joint ode mass misc odemath rotation memory error util obstack array step mat timer; do g++ $I $W -DXR_PORT -c $O/$f.cpp -o "$D/$f.o" & done; wait
for f in platform/src/xr_pool.cpp tests/pile_test.cpp "$D/stub.cpp"; do g++ -std=gnu++14 $I $W -DXR_PORT -c "$f" -o "$D/$(basename "$f" .cpp).o" || exit 1; done
g++ "$D"/*.o -o "$D/t" -lpthread 2>"$D/err" || { grep undefined "$D/err" | sort -u | head -20; exit 1; }
"$D/t"; r=$?; rm -r "$D"; exit $r
