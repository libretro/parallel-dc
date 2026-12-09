#!/bin/sh
# HLE Emulation and the Code Optimizations of the titles with nothing else
# (MK-51035, MK-51049, T3601N) on their discs: skipped without them.
#
#   PDC_SYSTEM_DIR=/path/with/dc/dc_boot.bin PDC_KATANA_DISCS="ct=/path/a.gdi;doa2=/path/b c.cue;..." \
#      sh tools/hle/katana_disc.sh [path/to/parallel_dc_libretro.so]
#
# Entries are separated by ";" (a path may have spaces). Names: jgr, sc,
# ika, ct, chu, doa2. Each disc is booted from power on with
# the clock fixed, START and A pressed in turn, to a state at frame 6000.
# From it, with HLE Emulation on against off, and (ct, chu, doa2) with
# Code Optimizations on against off (and for chu from its own play too,
# power on with nothing pressed to frame 3000, where its models are drawn,
# and its boot file held to chu_test.c's routines):
#  - pace: 1200 frames have as many pictures drawn on as off (and, for the
#    titles' waits, the same vertices drawn in each frame);
#  - run-ahead (HEADLESS_AHEAD) with it on: every frame from a loaded state
#    the frame it was from, byte for byte of the state;
#  - a state saved with it on, loaded with it off: the game goes on, and
#    the title's words are the game's own again.
# The game is not held word for word to the option off's: what it does
# in a frame takes the SH4 less time with either, and a game that reads
# the time (its randomness, its timings) reads another time
# (docs/hle.md, docs/patch-ct.md).
set -e
if [ -z "$PDC_KATANA_DISCS" ]; then
   echo "katana_disc: no discs (PDC_KATANA_DISCS), skipped"
   exit 0
fi
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CORE=${1:-$ROOT/parallel_dc_libretro.so}
T=$ROOT/tools/threads
WORK=${TMPDIR:-/tmp}/katana_disc.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
"${CC:-cc}" -O1 -o "$WORK/headless" "$T/headless.c" -ldl
"${NM:-nm}" -D --undefined-only "$CORE" | awk '{print $NF}' | sed 's/@.*//' \
   | grep '^gl' | python3 "$T/headless_gl.py" > "$WORK/nogl.c"
"${CC:-cc}" -O1 -shared -fPIC -Wl,-soname,libGL.so.1 -o "$WORK/libGL.so.1" "$WORK/nogl.c"
printf '#include <time.h>\ntime_t time(time_t *t) { if (t) *t = 1000000000; return 1000000000; }\n' > "$WORK/fixtime.c"
"${CC:-cc}" -O1 -shared -fPIC -o "$WORK/fixtime.so" "$WORK/fixtime.c"
PRESS=$(awk 'BEGIN { s = ""; for (f = 600; f < 6000; f += 45) s = s (s == "" ? "" : ",") f ":" ((int(f / 45) % 3) == 0 ? 3 : 8) ":5"; print s }')

FAIL=0
# run GAME FRAMES [VAR=value ...] -- [option=value ...]
run()
{
   G_=$1; F_=$2; shift 2
   V_=""; while [ $# -gt 0 ] && [ "$1" != "--" ]; do V_="$V_ $1"; shift; done; [ "$1" = "--" ] && shift
   env HEADLESS_DIR="$WORK/sys_$G_" LD_LIBRARY_PATH="$WORK" LD_PRELOAD="$WORK/fixtime.so" $V_ \
      "$WORK/headless" "$CORE" "$DISC" "$F_" "$@"
}
check()
{
   if [ "$1" = 0 ]; then echo "katana_disc: $G: $2"; else echo "katana_disc: $G: $2: FAILED"; FAIL=1; fi
}
# opt NAME KEY: pace, run-ahead and states with KEY on against off
opt()
{
   NAME=$1; KEY=$2
   run $G 1200 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DRAWN=1 -- $KEY=disabled 2>/dev/null | grep '^drawn' | awk '{print $3}' > "$WORK/off.txt"
   run $G 1200 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DRAWN=1 -- $KEY=enabled 2>/dev/null | grep '^drawn' | awk '{print $3}' > "$WORK/on.txt"
   P_OFF=$(grep -vc '^0$' "$WORK/off.txt" || true); P_ON=$(grep -vc '^0$' "$WORK/on.txt" || true)
   R_=0; { [ "$P_OFF" = "$P_ON" ] && [ "$(wc -l < "$WORK/on.txt")" = 1200 ]; } || R_=1
   check $R_ "$NAME: $P_ON pictures in 1200 frames, $P_OFF off"
   if [ "$3" = same ]; then R_=0; cmp -s "$WORK/off.txt" "$WORK/on.txt" || R_=1; check $R_ "$NAME: the same vertices drawn in every frame"; fi
   R_=0; run $G 300 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_AHEAD=1 -- $KEY=enabled > /dev/null 2>&1 || R_=1
   check $R_ "$NAME: run-ahead, every state back as it was"
   run $G 101 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=100:"$WORK/on.st" -- $KEY=enabled > /dev/null 2>&1
   N_=$(run $G 300 HEADLESS_UNDUMP=0:"$WORK/on.st" HEADLESS_DRAWN=1 -- $KEY=disabled 2>/dev/null | grep -c '^drawn [0-9]* [1-9]' || true)
   # (as many as the option off draws in a quarter of its 1200, less a tenth)
   R_=0; [ "$N_" -ge $((P_OFF * 9 / 40)) ] || R_=1
   check $R_ "$NAME: a state saved on, loaded off: $N_ pictures in 300 frames"
}
REST=$PDC_KATANA_DISCS
while [ -n "$REST" ]; do
   ENTRY=${REST%%;*}
   case $REST in *\;*) REST=${REST#*;};; *) REST="";; esac
   [ -n "$ENTRY" ] || continue
   G=${ENTRY%%=*}; DISC=${ENTRY#*=}
   rm -rf "$WORK/sys_$G"; mkdir -p "$WORK/sys_$G"
   cp -r "${PDC_SYSTEM_DIR:?the directory that has dc/dc_boot.bin}"/. "$WORK/sys_$G/"
   run $G 6001 HEADLESS_PRESS="$PRESS" HEADLESS_DUMP=6000:"$WORK/first.st" > /dev/null 2>&1 || true
   if [ ! -s "$WORK/first.st" ]; then check 1 "the disc booted ($DISC)"; continue; fi
   opt "HLE Emulation" reicast_hle_emulation
   case $G in ct|chu|doa2) opt "Code Optimizations" reicast_patch_${G}_code_opt same;; esac
   if [ "$G" = chu ]; then
      # ChuChu Rocket!'s models (docs/patch-chu.md): the routines chu_test.c
      # runs against their traps are the boot file's own (1ST_READ.BIN,
      # loaded at 0x8C010000); and its own play from power on, nothing
      # pressed, at frame 3000 (the board, the mice and the cats, drawn by
      # the traps) with Code Optimizations against off
      python3 - "$ROOT/tools/patch" "$DISC" "$WORK/boot.bin" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import sc_lz_blobs
disc = sc_lz_blobs.Disc(sc_lz_blobs.track(sys.argv[2]))
lba, size = disc.files()['/1ST_READ.BIN']
open(sys.argv[3], 'wb').write(disc.read(lba, size))
PY
      R_=0; CHU_BOOT="$WORK/boot.bin" TMPDIR="$WORK" sh "$ROOT/tools/patch/chu_run.sh" | grep -q "are the disc's" || R_=1
      check $R_ "Code Optimizations: the models' routines are the boot file's"
      rm -f "$WORK/first.st"
      run $G 3001 HEADLESS_DUMP=3000:"$WORK/first.st" > /dev/null 2>&1 || true
      if [ -s "$WORK/first.st" ]; then
         opt "Code Optimizations, its own play" reicast_patch_chu_code_opt same
      else
         check 1 "its own play at frame 3000"
      fi
   fi
   rm -f "$WORK"/*.st
done
exit $FAIL
