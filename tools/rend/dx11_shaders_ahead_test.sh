#!/bin/sh
# The Direct3D 11 renderers' shaders made ahead and kept on disk, on a
# device (tools/rend/dx11_shaders_ahead_test.c): built with mingw-w64
# (CC_WIN, default x86_64-w64-mingw32-gcc) from the renderers' own
# rend/dx11/dx11_shaders.c and rend/dx11/oit/dx11_oitshaders.c, run
# under wine (WINE, default wine64, or /usr/lib/wine/wine64 where only that
# is there; "" on Windows) and xvfb-run where this is not Windows.
#
#   sh tools/rend/dx11_shaders_ahead_test.sh     PASS when it passes
#
# D3DCOMPILER=/path/to/a/compiler.dll takes another compiler than the
# system's d3dcompiler_47.dll. A renderer whose shaders the compiler does
# not compile is not tested, and said so: wine's own compiles the
# per-triangle renderer's and not the per-pixel one's. Made in $WORK
# (default: a new directory in $TMPDIR).
set -e
cd "$(dirname "$0")/../.."
if [ -z "$WORK" ]; then
   WORK=${TMPDIR:-/tmp}/dx11_shaders_ahead_test.$$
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
LRC=core/libretro-common
INC="-Icore -Icore/deps -I$LRC/include -Icore/libretro"
DEFS="-D__LIBRETRO__ -DHAVE_THREADS -DHAVE_D3D11 -DNDEBUG"
for f in core/rend/d3d_warm.c core/rend/d3d_shader_cache.c core/rend/tex_map.c $LRC/queues/retro_spsc.c $LRC/rthreads/rthreads.c $LRC/rthreads/retro_eventcount.c; do
   $CC_WIN -O1 $DEFS $INC -c -o "$WORK/$(basename "$f" .c).o" "$f"
done
$CC_WIN -O1 -Wall $DEFS $INC -Itools/rend -o "$WORK/dx11_shaders_ahead_test.exe" \
   tools/rend/dx11_shaders_ahead_test.c core/rend/dx11/dx11_shaders.c core/rend/dx11/oit/dx11_oitshaders.c \
   "$WORK"/*.o -ld3d11 -static
ARGS="Z:$(echo "$WORK/data/" | tr / '\\')"
if [ -n "$D3DCOMPILER" ]; then
   cp "$D3DCOMPILER" "$WORK/compiler.dll"
   ARGS="$ARGS compiler.dll"
fi
cd "$WORK"
if [ -n "$WINE" ]; then
   # (wine wants the TMPDIR it was set up with)
   # (no debugger to wait for, should it crash)
   # (into a file: wine's services keep what they were started with open, and a
   # pipe would be waited on for as long as they run)
   env -u TMPDIR WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d" xvfb-run -a "$WINE" ./dx11_shaders_ahead_test.exe $ARGS > wine.txt || true
   tr -d '\r' < wine.txt | tee log.txt
else
   ./dx11_shaders_ahead_test.exe $ARGS | tee log.txt
fi
grep -q "dx11_shaders_ahead_test: PASS" log.txt
