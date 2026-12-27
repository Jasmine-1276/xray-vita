#!/bin/bash
# Syntax-checks every engine source for the Vita and prints the first errors of each.
cd "$(dirname "$0")/.."; V=/usr/local/vitasdk/bin
F="-fsyntax-only -std=gnu++14 -fpermissive -fms-extensions -fno-operator-names -w -O1 -mcpu=cortex-a9 -mfpu=neon -fno-exceptions -fno-strict-aliasing -D__vita__ -DXRCORE_EXPORTS -DXRCDB_EXPORTS -DNO_XRNEW -DXR_PORT -DM_VISUAL -D_MT -DNDEBUG -Iplatform/include -Iengine/xrCore -Iengine"
probe() { e=$($V/arm-vita-eabi-g++ $F -fmax-errors=${M:-4} "$1" 2>&1 | grep -E 'error' | cut -c1-${C:-210}); if [ -z "$e" ]; then echo "OK   $1"; else echo "FAIL $1"; echo "$e" | sed 's/^/       /'; fi; }
export -f probe; export F V M C
ls ${@:-engine/xrCore/*.cpp engine/xrCDB/*.cpp} | xargs -P 16 -I{} bash -c 'probe {}' 
