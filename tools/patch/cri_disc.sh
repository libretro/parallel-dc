#!/bin/sh
# The Fast I/O Enhancements of the titles whose files CRI's library reads,
# Crazy Taxi (MK-51035 V1.004) and Dead or Alive 2 (T3601N V1.100), on
# their discs: each skipped without its own.
#
#   sh tools/patch/cri_disc.sh [CORE [CT_DISC [DOA2_DISC [BIOS_DIR]]]]
#
# The discs are a .gdi or a .cue ($PDC_CT_DISC, $PDC_DOA2_DISC), BIOS_DIR
# a directory with dc/dc_boot.bin and dc/dc_flash.bin ($PDC_SYSTEM_DIR).
# For each:
# - cri_test.c's code is the disc's boot file's;
# - from power on, with the clock fixed, to a state before a load: the
#   mode's menu of Crazy Taxi, the end of the players' choice of Dead or
#   Alive 2. From that state the load, with the option off and on: how
#   many frames to the first picture after it, at most a seventh of
#   the option off's;
# - the game after it: its memory at that picture (Crazy Taxi) and 600
#   frames of the game's later, the same but for what goes by the time
#   the load took (cri_words.py), and the same vertices drawn between.
#   Dead or Alive 2 draws its random numbers a turn, so the load's turns
#   leave another: the word they come from is made one value at the first
#   picture, in both;
# - the sound after the load within 50 ms of the option off's;
# - run-ahead through the load: every frame from a state loaded the frame
#   it was, byte for byte of the state;
# - a state saved in the middle of the load, with the option off and on,
#   loaded in a new process at the other setting: the game after it as
#   above.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CORE=${1:-$ROOT/parallel_dc_libretro.so}
CT=${2:-$PDC_CT_DISC}
DOA2=${3:-$PDC_DOA2_DISC}
DIR=${4:-$PDC_SYSTEM_DIR}
if { [ ! -f "$CT" ] && [ ! -f "$DOA2" ]; } || [ ! -f "$DIR/dc/dc_boot.bin" ]; then
   echo "cri_disc: skipped (no disc or no BIOS)"
   exit 0
fi
CORE=$(cd "$(dirname "$CORE")" && pwd)/$(basename "$CORE")
T=$ROOT/tools/threads
P=$ROOT/tools/patch
WORK=${TMPDIR:-/tmp}/cri_disc.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
"${CC:-cc}" -O1 -o "$WORK/headless" "$T/headless.c" -ldl
"${NM:-nm}" -D --undefined-only "$CORE" | awk '{print $NF}' | sed 's/@.*//' \
   | grep '^gl' | python3 "$T/headless_gl.py" > "$WORK/nogl.c"
"${CC:-cc}" -O1 -shared -fPIC -Wl,-soname,libGL.so.1 -o "$WORK/libGL.so.1" "$WORK/nogl.c"
printf '#include <time.h>\ntime_t time(time_t *t) { if (t) *t = 1000000000; return 1000000000; }\n' > "$WORK/fixtime.c"
"${CC:-cc}" -O1 -shared -fPIC -o "$WORK/fixtime.so" "$WORK/fixtime.c"

FAIL=0
check()
{
   if [ "$1" = 0 ]; then echo "cri_disc: $G: $2"; else echo "cri_disc: $G: $2: FAILED"; FAIL=1; fi
}
# run FRAMES OPTION [VAR=value ...]: the game run, its lines on the output
run()
{
   F_=$1; O_=$2; shift 2
   rm -rf "$WORK/sys"
   mkdir -p "$WORK/sys/dc"
   cp "$DIR/dc/dc_boot.bin" "$DIR/dc/dc_flash.bin" "$WORK/sys/dc/"
   env HEADLESS_DIR="$WORK/sys" LD_LIBRARY_PATH="$WORK" LD_PRELOAD="$WORK/fixtime.so" "$@" \
      "$WORK/headless" "$CORE" "$DISC" "$F_" "reicast_patch_${G}_fast_io=$O_" 2>/dev/null
}
# first FILE: the frame of the first picture after the load
first()
{
   awk -v min="$LEAST" '/^drawn/ { if ($3 < min) gone = 1; else if (gone) { print $2; exit } }' "$1"
}
# after STATE OPTION TAG [VAR=value ...]: from the state, the load, and the
# game's 600 frames after it; FIRST is the first picture's frame
after()
{
   S_=$1; O_=$2; N_=$3; shift 3
   run 1000 "$O_" HEADLESS_UNDUMP=0:"$S_" HEADLESS_DRAWN=1 HEADLESS_PRESS="$PRESS" "$@" > "$WORK/look.txt" || true
   FIRST=$(first "$WORK/look.txt")
   [ -n "$FIRST" ] || { FIRST=0; return; }
   run $((FIRST + 602)) "$O_" HEADLESS_UNDUMP=0:"$S_" HEADLESS_DRAWN=1 HEADLESS_PRESS="$PRESS" \
      HEADLESS_POKE="$([ -z "$SEED" ] || echo "$((FIRST + 1)):$SEED:0x12345678")" HEADLESS_SOUND="$WORK/$N_.pcm" \
      HEADLESS_RAM="$FIRST:$WORK/$N_.first,$((FIRST + 600)):$WORK/$N_.ram" "$@" \
      | awk -v from="$FIRST" '/^drawn/ && $2 >= from { print $3 }' > "$WORK/$N_.drawn"
}
# same TAG WHAT: the run TAG's game is the option off's
same()
{
   R_=0
   W_=$(python3 "$P/cri_words.py" $G "$WORK/off.ram" "$WORK/$1.ram") || R_=1
   check $R_ "$2: 600 frames after the load, $W_"
   # (a few of a frame's strips go by the clock)
   N_=$(paste "$WORK/off.drawn" "$WORK/$1.drawn" | awk '$1 != $2 { n++ } END { print n + 0 }')
   R_=0; [ "$N_" -le 6 ] || R_=1
   check $R_ "$2: the vertices drawn in $N_ of 600 frames are not the same"
}
title()
{
   G=$1; DISC=$2; LEAST=$3; SEED=$4; BOOT_FRAMES=$5; BOOT_PRESS=$6; PRESS=$7
   [ -f "$DISC" ] || { echo "cri_disc: $G: skipped (no disc)"; return; }
   python3 - "$P" "$DISC" "$WORK/$G.bin" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import sc_lz_blobs
disc = sc_lz_blobs.Disc(sc_lz_blobs.track(sys.argv[2]))
lba, size = disc.files()['/1ST_READ.BIN']
open(sys.argv[3], 'wb').write(disc.read(lba, size))
PY
   R_=0
   if [ $G = ct ]; then CRI_CT="$WORK/ct.bin" sh "$P/cri_run.sh" > "$WORK/words.txt" 2>&1 || R_=1
   else CRI_DOA2="$WORK/doa2.bin" sh "$P/cri_run.sh" > "$WORK/words.txt" 2>&1 || R_=1; fi
   grep -q "code is the disc's" "$WORK/words.txt" || R_=1
   check $R_ "cri_test's code is the boot file's"

   run $((BOOT_FRAMES + 1)) disabled HEADLESS_PRESS="$BOOT_PRESS" HEADLESS_DUMP="$BOOT_FRAMES:$WORK/first.st" > /dev/null || true
   if [ ! -s "$WORK/first.st" ]; then check 1 "a state before the load"; return; fi
   after "$WORK/first.st" disabled off; OFF=$FIRST
   # (the load begins where the picture goes)
   START=$(awk -v min="$DARK" '/^drawn/ && $3 < min { print $2; exit }' "$WORK/look.txt")
   after "$WORK/first.st" enabled on; ON=$FIRST
   R_=0; { [ "$ON" -gt 0 ] && [ $((ON - START)) -le $(((OFF - START) / 7)) ]; } || R_=1
   check $R_ "the load: $((ON - START)) frames to the first picture, $((OFF - START)) with the option off"
   [ "$ON" -gt 0 ] && [ "$OFF" -gt 0 ] || return
   if [ $G = ct ]; then
      R_=0; W_=$(python3 "$P/cri_words.py" $G "$WORK/off.first" "$WORK/on.first") || R_=1
      check $R_ "at the first picture, $W_"
   fi
   same on "on"
   SOUND=$(python3 "$P/jgr_sound.py" "$WORK/off.pcm" $((OFF + 602)) $((OFF + SOUND_AT)) "$WORK/on.pcm" $((ON + 602)) $((ON + SOUND_AT)) 6)
   R_=0; echo "$SOUND" | awk '{ d = $1 < 0 ? -$1 : $1; exit !(d <= 50 && $2 >= 0.5) }' || R_=1
   check $R_ "the sound after the load: ms later than with the option off, and how alike: $SOUND"
   rm -f "$WORK"/*.pcm

   R_=0; run $((ON + 40)) enabled HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_PRESS="$PRESS" HEADLESS_AHEAD=1 HEADLESS_AHEAD_PRESS=same > /dev/null || R_=1
   check $R_ "run-ahead through the load, every state back as it was"

   # in the middle of the load, at each setting, and on at the other
   # (the button that began it is not pressed again)
   BEGIN=$PRESS PRESS=
   for M in "enabled $((START + (ON - START) / 2)) disabled" "disabled $((START + (OFF - START) / 3)) enabled" \
         "disabled $((START + (OFF - START) * 2 / 3)) enabled"; do
      set -- $M
      run $(($2 + 1)) $1 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_PRESS="$BEGIN" HEADLESS_DUMP="$2:$WORK/mid.st" > /dev/null || true
      after "$WORK/mid.st" $3 mid
      R_=0; [ "$FIRST" -gt 0 ] || R_=1
      check $R_ "a state saved $1 in the load, loaded $3: the first picture $FIRST frames on"
      [ "$FIRST" -gt 0 ] && same mid "saved $1, loaded $3"
      rm -f "$WORK/mid.st"
   done
   rm -f "$WORK"/*.st "$WORK"/*.ram "$WORK"/*.first
}
# START every OTHER frames from FIRST to LAST: START and A in turn
turns() { awk -v a=$1 -v b=$2 'BEGIN { for (f = a; f < b; f += 60) { printf "%s%d:%d:5", (f > a ? "," : ""), f, (int(f / 60) % 2) == 0 ? 3 : 0 } }'; }

DARK=1000 SOUND_AT=60
title ct "$CT" 1000 "" 2110 "$(turns 1200 2100)" "10:0:5"
DARK=500 SOUND_AT=60
title doa2 "$DOA2" 5000 0x8C1CA760 1760 "$(turns 900 1760)" ""
exit $FAIL
