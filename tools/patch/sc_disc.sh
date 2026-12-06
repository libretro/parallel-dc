#!/bin/sh
# T1401N's FPS Unlock on the disc itself: the fight's steps and the
# pictures a second, with the option off and at each rate.
#
#   SC_DISC=/path/to/the.cue SC_SYSTEM=/dir/holding/dc/dc_boot.bin \
#      sh tools/patch/sc_disc.sh [CORE]
#
# The disc is not the repository's to have: with SC_DISC unset, or no
# file there, the test is skipped. tools/patch/sc_run.sh is the part
# that needs no disc.
#
# The disc is run with no screen (tools/threads/headless.c) from its
# start into the first fight of its arcade mode, pressing START and A at
# the same moments of real time at every rate, and the word the game
# counts its steps in and the one its display library counts the scenes
# it has shown in are read 50 and 60 seconds in.
# Over those ten seconds the fight has to have made 600 steps whatever
# the rate, and as many pictures as the rate has vertical blanks: none
# missed, and no step made twice or left out.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
T=$ROOT/tools/threads
CORE=${1:-$ROOT/parallel_dc_libretro.so}
if [ -z "$SC_DISC" ] || [ ! -f "$SC_DISC" ]; then
   echo "sc_disc: no disc (SC_DISC), skipped"
   exit 0
fi
[ -d "$SC_SYSTEM/dc" ] || { echo "sc_disc: SC_SYSTEM has no dc directory" >&2; exit 1; }
WORK=${TMPDIR:-/tmp}/sc_disc.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

"${CC:-cc}" -O1 -o "$WORK/headless" "$T/headless.c" -ldl
${NM:-nm} -D --undefined-only "$CORE" | awk '{print $NF}' | sed 's/@.*//' \
   | grep '^gl' | python3 "$T/headless_gl.py" > "$WORK/nogl.c" || true
"${CC:-cc}" -O1 -shared -fPIC -o "$WORK/libGL.so.1" "$WORK/nogl.c"

STEPS=0x8c24a3d4
PICTURES=0x8c33dd14
KEY=$(grep -o 'define CORE_OPTION_NAME "[a-z_]*"' "$ROOT/core/libretro/libretro_core_option_defines.h" | cut -d'"' -f2)_patch_sc_fps_unlock

# peek <rate> <seconds> <address> [option]: the word after that long
peek() {
   RATE=$1; FRAMES=$(($2 * $1)); ADDR=$3; shift 3
   # START six times from 8.3 s every 3.3 s, then A four times
   PRESS=""
   for S in 500 700 900 1100 1300 1500; do PRESS="$PRESS$((S * RATE / 60)):3:$((5 * RATE / 60)),"; done
   for S in 1700 1800 1900 2000; do PRESS="$PRESS$((S * RATE / 60)):0:$((5 * RATE / 60)),"; done
   # (each run from the same memory cards and flash: what a run writes there moves the next one's loading)
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$SC_SYSTEM/dc" "$WORK/dir/dc"
   HEADLESS_DIR=$WORK/dir HEADLESS_PRESS=${PRESS%,} HEADLESS_PEEK=$ADDR \
      LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" "$FRAMES" "$@" 2>/dev/null \
      | sed -n 's/^peek .* = /0x/p' | tail -n 1
}

FAIL=0
for RATE in 0 60 90 120; do
   if [ "$RATE" = 0 ]; then HZ=60; OPTION=""; else HZ=$RATE; OPTION="$KEY=$RATE"; fi
   S50=$(peek $HZ 50 $STEPS $OPTION); S60=$(peek $HZ 60 $STEPS $OPTION)
   P50=$(peek $HZ 50 $PICTURES $OPTION); P60=$(peek $HZ 60 $PICTURES $OPTION)
   DS=$((S60 - S50)); DP=$((P60 - P50))
   echo "rate $RATE: $DS steps and $DP pictures in ten seconds"
   [ "$DS" -ge 599 ] && [ "$DS" -le 601 ] || { echo "FAIL: the fight made $DS steps, not 600" >&2; FAIL=1; }
   [ "$DP" -ge $((HZ * 10 - 1)) ] && [ "$DP" -le $((HZ * 10 + 1)) ] \
      || { echo "FAIL: $DP pictures, not $((HZ * 10))" >&2; FAIL=1; }
done
[ "$FAIL" = 0 ] && echo "sc_disc: ok"
exit $FAIL
