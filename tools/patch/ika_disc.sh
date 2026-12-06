#!/bin/sh
# Ikaruga's FPS Unlock and Code Optimizations, on the disc.
#
#   sh tools/patch/ika_disc.sh CORE DISC [BIOS_DIR]
#
# DISC is Ikaruga (Japan), T38706M V1.002 (a .cue, .gdi or .chd);
# BIOS_DIR, a directory with dc/dc_boot.bin and dc/dc_flash.bin (default:
# $HEADLESS_DIR). Without the disc or the BIOS there is nothing to run,
# and the test is skipped.
#
# The game is started and played from the pad by a script, at its own
# rate, with Code Optimizations, and with FPS Unlock at 60, 90 and 120,
# the presses given at the same times of the game's clock. After 20
# seconds of play the game has to be where it is at its own rate, to the
# bit: the frames it has counted (0x8C15C524), its score (0x8C1D144C)
# and the state of its random numbers (0x8C1CB8D0), which every enemy,
# shot and draw takes from. Then, at 90 and 120, every frame is run
# twice from a state saved before it (HEADLESS_AHEAD, headless.c): the
# pictures' own draws must leave nothing behind that a state does not
# carry.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CORE=$1
DISC=$2
DIR=${3:-$HEADLESS_DIR}
[ -n "$CORE" ] || { echo "usage: $0 CORE DISC [BIOS_DIR]" >&2; exit 2; }
if [ ! -f "$DISC" ] || [ ! -f "$DIR/dc/dc_boot.bin" ]; then
   echo "ika_disc: skipped (no disc or no BIOS)"
   exit 0
fi
CORE=$(cd "$(dirname "$CORE")" && pwd)/$(basename "$CORE")
WORK=${WORK:-${TMPDIR:-/tmp}/ika_disc.$$}
T=$ROOT/tools/threads
mkdir -p "$WORK/dir"
trap 'rm -rf "$WORK"' EXIT
cp -r "$DIR/dc" "$WORK/dir/"

"${CC:-cc}" -O1 -o "$WORK/headless" "$T/headless.c" -ldl
GL=$("${OBJDUMP:-objdump}" -p "$CORE" | awk '$1=="NEEDED" && $2 ~ /GL/ {print $2; exit}')
"${NM:-nm}" -D --undefined-only "$CORE" | awk '{print $NF}' | sed 's/@.*//' \
   | grep '^gl' | python3 "$T/headless_gl.py" > "$WORK/nogl.c" || true
"${CC:-cc}" -O1 -shared -fPIC -Wl,-soname,${GL:-libGL.so.1} -o "$WORK/${GL:-libGL.so.1}" "$WORK/nogl.c"

run() {
   HEADLESS_DIR="$WORK/dir" LD_LIBRARY_PATH="$WORK" "$WORK/headless" "$CORE" "$DISC" "$@" 2>/dev/null
}

# From the start to the first stage, at the game's own rate: START at the
# notice and at the title, A through the menus. The state there is where
# every run begins.
HEADLESS_PRESS=1500:3:10,2700:3:10,2900:0:10,3200:0:10,3450:0:10 \
   HEADLESS_DUMP=3900:$WORK/game.state run 3901 > /dev/null

# The play, in sixtieths: fire held, the ship moved about, the polarity
# changed, a pause and out of it
PLAY="0:0:1200,30:6:40,100:8:2,150:7:60,250:8:2,300:4:30,400:6:25,500:8:3,520:5:40,600:7:30,700:8:2,800:3:3,860:3:3,900:8:2,1000:7:45,1100:4:20"
presses() {
   echo "$PLAY" | tr ',' '\n' | awk -F: -v k="$1" '{ n = int($3 * k / 60); if (n < 1) n = 1;
      printf "%s%d:%s:%d", sep, int($1 * k / 60), $2, n; sep = "," }'
}
peek() {
   HEADLESS_PRESS=$(presses $HZ) HEADLESS_UNDUMP=0:$WORK/game.state HEADLESS_PEEK=$1 \
      run $2 $OPT | sed -n 's/^peek [0-9a-f]* = //p'
}

fail=0
want=
for SET in "off 60" "code 60 reicast_patch_ika_code_opt=enabled" "60 60 reicast_patch_ika_fps_unlock=60" \
      "90 90 reicast_patch_ika_fps_unlock=90" "120 120 reicast_patch_ika_fps_unlock=120"; do
   set -- $SET
   NAME=$1; HZ=$2; OPT=$3
   # (20 seconds: at 90 and 120, to the vertical blank the game has made
   # as many steps on as in 20 seconds at its own rate)
   for MORE in 0 -1 1 -2 2; do
      N=$((20 * HZ + MORE))
      got=$(peek 0x8C15C524 $N)
      [ -z "$want" ] || [ "$got" = "${want%% *}" ] && break
   done
   got="$got $(peek 0x8C1D144C $N) $(peek 0x8C1CB8D0 $N)"
   echo "ika_disc: $NAME: frames, score, random: $got"
   [ -n "$want" ] || want=$got
   if [ "$got" != "$want" ] || [ -z "$(echo $got)" ]; then
      echo "ika_disc: FAIL: at $NAME the game is not where it is at its own rate"
      fail=1
   fi
done
for HZ in 90 120; do
   # (the pad let go: a press that changes between a frame and its second
   # run is a difference of the frontend's making)
   if ! HEADLESS_UNDUMP=0:$WORK/game.state HEADLESS_AHEAD=30 \
         run $((5 * HZ)) reicast_patch_ika_fps_unlock=$HZ > /dev/null; then
      echo "ika_disc: FAIL: at $HZ a frame run again from a state is not the frame it was"
      fail=1
   fi
done
[ $fail = 0 ] && echo "ika_disc: ok"
exit $fail
