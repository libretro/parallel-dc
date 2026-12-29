#!/bin/sh
# The Direct3D 12 renderer's pipelines made ahead, on a device
# (tools/rend/dx12_pipelines_ahead_test.c): built with mingw-w64
# (CC_WIN, default x86_64-w64-mingw32-gcc) from the renderer's own
# rend/dx12/dx12_pso.c and its shaders, run under wine (WINE, default
# wine64, or /usr/lib/wine/wine64 where only that is there; "" on Windows)
# and xvfb-run where this is not Windows: wine's own vkd3d, with its
# virtual heaps (VKD3D_CONFIG=virtual_heaps: the renderer's root signature
# wants more descriptor sets than lavapipe's 8 otherwise), or vkd3d-proton's
# d3d12.dll and d3d12core.dll from $D3D12_DLLS where that is given.
#
#   sh tools/rend/dx12_pipelines_ahead_test.sh     PASS when it passes
#
# Made in $WORK (default: a new directory in $TMPDIR).
set -e
cd "$(dirname "$0")/../.."
if [ -z "$WORK" ]; then
   WORK=${TMPDIR:-/tmp}/dx12_pipelines_ahead_test.$$
   trap 'rm -rf "$WORK"' EXIT
fi
mkdir -p "$WORK/data"
CC_WIN=${CC_WIN:-x86_64-w64-mingw32-gcc}
if [ -z "${WINE+x}" ]; then
   if command -v wine64 > /dev/null; then WINE=wine64
   elif [ -x /usr/lib/wine/wine64 ]; then WINE=/usr/lib/wine/wine64
   else WINE=wine
   fi
fi
if [ -n "$D3D12_DLLS" ]; then
   cp "$D3D12_DLLS/d3d12.dll" "$D3D12_DLLS/d3d12core.dll" "$WORK/"
   export WINEDLLOVERRIDES="d3d12,d3d12core=n"
fi
LRC=core/libretro-common
INC="-Icore -Icore/deps -I$LRC/include -Icore/libretro"
DEFS="-D__LIBRETRO__ -DHAVE_THREADS -DHAVE_D3D12 -DNDEBUG"
for f in core/rend/dx12/dx12_pso.c core/rend/dx12/dx12_shaders.c core/rend/d3d_warm.c $LRC/encodings/encoding_xxh32.c $LRC/queues/retro_spsc.c $LRC/rthreads/rthreads.c $LRC/rthreads/retro_eventcount.c; do
   $CC_WIN -O1 $DEFS $INC -c -o "$WORK/$(basename "$f" .c).o" "$f"
done
$CC_WIN -O1 $DEFS $INC -Itools/rend -o "$WORK/dx12_pipelines_ahead_test.exe" \
   tools/rend/dx12_pipelines_ahead_test.c \
   "$WORK"/*.o -ld3d12 -ldxguid -static
ARGS="Z:$(echo "$WORK/data/" | tr / '\\')"
cd "$WORK"
if [ -n "$WINE" ]; then
   # (wine wants the TMPDIR it was set up with)
   # (no debugger to wait for, should it crash)
   # (into a file: wine's services keep what they were started with open, and a
   # pipe would be waited on for as long as they run)
   env -u TMPDIR WINEDEBUG=-all VKD3D_CONFIG=virtual_heaps WINEDLLOVERRIDES="${WINEDLLOVERRIDES:+$WINEDLLOVERRIDES;}winedbg.exe=d" xvfb-run -a "$WINE" ./dx12_pipelines_ahead_test.exe $ARGS > wine.txt || true
   tr -d '\r' < wine.txt | tee log.txt
else
   ./dx12_pipelines_ahead_test.exe $ARGS | tee log.txt
fi
grep -q "dx12_pipelines_ahead_test: PASS" log.txt
