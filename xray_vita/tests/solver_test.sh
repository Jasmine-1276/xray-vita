cd "$(dirname "$0")/.."
D=$(mktemp -d); mkdir -p $D; I="-O2 -fno-strict-aliasing -w -DdSINGLE -D__cdecl= -D_cdecl= -Iengine/xrODE/include -Iengine/xrODE/ode/src -Iengine/xrODE"
for v in old new; do [ $v = old ] && X= || X=-DXR_PORT; for f in fastdot fastlsolve fastltsolve fastldlt; do gcc -x c $I $X -DdDot=${v}_dDot -DdSolveL1=${v}_dSolveL1 -DdSolveL1T=${v}_dSolveL1T -DdFactorLDLT=${v}_dFactorLDLT -c engine/xrODE/ode/src/$f.c -o $D/$v$f.o || exit; done; done
g++ -O2 tests/solver_test.cpp $D/*.o -o $D/t && $D/t
