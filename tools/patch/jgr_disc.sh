#!/bin/sh
# The title MK-51058's FPS Unlock on its disc: the game's own pace at
# every rate.
#
#   PDC_JGR_DISC=/path/to/disc.gdi PDC_SYSTEM_DIR=/path/with/dc/dc_boot.bin \
#      sh tools/patch/jgr_disc.sh [path/to/parallel_dc_libretro.so]
#
# Skipped (and passes) when PDC_JGR_DISC is not set: the disc is not in
# the repository. With it, the game is booted to its title, where it
# plays itself, with the option off and at 60, 90 and 120, twice each for
# two lengths of emulated time ten seconds apart, and the game's count of
# its steps (0x8C2C380C, one a thirtieth) is read with headless.c's
# HEADLESS_PEEK: it has to have gone on by 300 in the ten seconds
# whatever the rate, as it does with the option off. The same again
# with Code Optimizations alone.
set -e
if [ -z "$PDC_JGR_DISC" ]; then
   echo "jgr_disc: no disc (PDC_JGR_DISC), skipped"
   exit 0
fi
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CORE=${1:-$ROOT/parallel_dc_libretro.so}
T=$ROOT/tools/threads
WORK=${TMPDIR:-/tmp}/jgr_disc.$$
mkdir -p "$WORK/sys"
trap 'rm -rf "$WORK"' EXIT
# (the core writes its memory cards beside the BIOS: a copy)
cp -r "${PDC_SYSTEM_DIR:?the directory that has dc/dc_boot.bin}"/. "$WORK/sys/"

"${CC:-cc}" -O1 -o "$WORK/headless" "$T/headless.c" -ldl
"${NM:-nm}" -D --undefined-only "$CORE" | awk '{print $NF}' | sed 's/@.*//' \
   | grep '^gl' | python3 "$T/headless_gl.py" > "$WORK/nogl.c"
"${CC:-cc}" -O1 -shared -fPIC -Wl,-soname,libGL.so.1 -o "$WORK/libGL.so.1" "$WORK/nogl.c"

# steps SECONDS RATE [option=value]: the count of steps after that long
steps()
{
   SECONDS_=$1; RATE=$2; shift 2
   HEADLESS_DIR="$WORK/sys" HEADLESS_PEEK=0x8C2C380C LD_LIBRARY_PATH="$WORK" \
      "$WORK/headless" "$CORE" "$PDC_JGR_DISC" $((SECONDS_ * RATE)) "$@" 2>/dev/null \
      | sed -n 's/^peek [0-9a-f]* = //p'
}

FAIL=0
# pace NAME RATE [option=value]
pace()
{
   NAME=$1; RATE=$2; shift 2
   A=$(steps 70 "$RATE" "$@")
   B=$(steps 80 "$RATE" "$@")
   WENT=$((0x$B - 0x$A))
   if [ "$WENT" -ge 298 ] && [ "$WENT" -le 302 ]; then
      echo "jgr_disc: $NAME: $WENT steps in ten seconds"
   else
      echo "jgr_disc: $NAME: $WENT steps in ten seconds, 300 wanted"
      FAIL=1
   fi
}
pace "off" 60
pace "Code Optimizations" 60 reicast_patch_jgr_code_opt=enabled
pace "60" 60 reicast_patch_jgr_fps_unlock=60
pace "90" 90 reicast_patch_jgr_fps_unlock=90
pace "120" 120 reicast_patch_jgr_fps_unlock=120
[ "$FAIL" = 0 ] && echo "jgr_disc: ok"
exit $FAIL
