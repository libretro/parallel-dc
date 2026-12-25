#!/bin/sh
# HLE Emulation and the Code Optimizations of the titles with nothing else
# (MK-51035, MK-51049, T3601N) on their discs: skipped without them.
#
#   PDC_SYSTEM_DIR=/path/with/dc/dc_boot.bin PDC_KATANA_DISCS="ct=/path/a.gdi;doa2=/path/b c.cue;..." \
#      sh tools/hle/katana_disc.sh [path/to/parallel_dc_libretro.so]
#
# Entries are separated by ";" (a path may have spaces). Names: jgr, sc,
# ika, ct, chu, doa2. Each disc is booted from power on with the clock
# fixed and its own buttons pressed (play() below) to a state in its play:
# a ride with the traffic (ct), a fight (doa2, sc), a stage (jgr, ika), a
# battle (chu). From it, with HLE Emulation on against off, and (ct, chu,
# doa2) with Code Optimizations on against off (and for chu from its
# attract play too, power on with nothing pressed to frame 3000):
#  - it is play: the game's own clock (the time left of a ride or a stage,
#    a round's, ...), which stands still in the menus and with the game
#    paused, goes on through the 1200 frames. A game that does not get
#    there, or stops, fails here (a menu has next to nothing for the
#    options to do, and holds none of what they are for);
#  - pace: the 1200 frames have as many pictures drawn on as off (and,
#    Code Optimizations, the same vertices drawn in each frame);
#  - ct and doa2: after 600 frames main memory is the option off's but
#    for the words that go by the time (tools/patch/cri_words.py), and the
#    sound comes when it did;
#  - run-ahead (HEADLESS_AHEAD) with it on: every frame from a loaded state
#    the frame it was from, byte for byte of the state;
#  - a state saved with it on, loaded with it off: the game goes on, and
#    the title's words are the game's own again.
# The routines the traps of ct and chu stand for (ct_test.c, chu_test.c)
# are held to the boot file's. HLE Emulation is held in Ikaruga's menu too,
# where the routines it does are called the most (docs/hle.md).
# The game is not held word for word to the option off's elsewhere: what
# it does in a frame takes the SH4 less time with either, and a game that
# reads the time (its randomness, its timings) reads another time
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
# presses FROM TO STEP BUTTONS: the buttons pressed in turn
presses()
{
   awk -v a="$1" -v b="$2" -v n="$3" -v t="$4" 'BEGIN { k = split(t, x, " "); s = ""
      for (f = a; f < b; f += n) s = s (s == "" ? "" : ",") f ":" x[i++ % k + 1] ":5"; print s }'
}
# (RETRO_DEVICE_ID_JOYPAD_: 0 the console's A, 8 its B, 1 X, 9 Y, 3 START,
# 13 the right trigger, 4 to 7 up, down, left and right)
#
# play GAME: BOOT the buttons from power on, AT the state's frame, PLAY
# the buttons from the state; the game's clock: CLOCK its word, LO to HI
# what it is in play, STEP what a frame adds, MOVES in how many frames of
# the 1200 at the least
play()
{
   PLAY=; STEP=1; MOVES=1150
   case $1 in
      ct)   # Arcade, a ride: the gas, and left and right; the time left
         BOOT=$(presses 1200 2700 60 "3 0"),2740:0:5; AT=3240
         PLAY=0:13:1200,100:7:20,200:6:30,320:7:15,500:6:25,700:7:40,900:6:20
         CLOCK=0x8C1EC4B4; LO=1; HI=36000; STEP=-1; MOVES=1100;;
      doa2) # the story, its first fight; a round's frames
         BOOT=$(presses 900 2000 60 "0 3"); AT=2700
         PLAY=$(presses 20 1200 40 "1 9 0 7")
         CLOCK=0x8C219660; LO=1; HI=5940;;
      chu)  # a battle of four, three of them the game's; its frames
         BOOT=$(presses 1000 1790 60 "0 3"); AT=2400
         PLAY=$(presses 20 1200 50 "7 5 0 6")
         CLOCK=0x8C22D698; LO=1; HI=36000;;
      ika)  # the first stage; its frames, the stage in the upper half
         BOOT=$(presses 1000 2100 60 "0 3"); AT=2700
         PLAY=$(presses 20 1200 12 "0")
         CLOCK=0x8C1CB330; LO=65537; HI=131071;;
      jgr)  # the first street; the time left, 30 a second
         BOOT=$(presses 600 6000 45 "8 8 3"); AT=6000
         CLOCK=0x8C2E2E18; LO=1; HI=36000; STEP=-1; MOVES=570;;
      sc)   # the first fight; its frames
         BOOT=$(presses 600 6000 45 "8 8 3"); AT=6600
         CLOCK=0x8C25B790; LO=1; HI=36000;;
      *) return 1;;
   esac
}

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
# option KEY VALUE FILE [VAR=value ...]: the 1200 frames from the state with
# KEY at VALUE, the vertices of each into FILE
option()
{
   K_=$1=$2; O_=$3; shift 3
   run $G 1200 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DRAWN=1 HEADLESS_PRESS="$PLAY" HEADLESS_WATCH="$CLOCK" "$@" \
      -- $K_ 2>/dev/null > "$WORK/lines.txt" || true
   grep '^drawn' "$WORK/lines.txt" | awk '{print $3}' > "$O_"
}
# moved: how many frames of the last option() the game's clock went on in
moved()
{
   python3 - "$WORK/lines.txt" $LO $HI $STEP <<'PY'
import sys
low, high, step = (int(v) for v in sys.argv[2:5])
clock = [int(line.split()[2], 16) for line in open(sys.argv[1]) if line.startswith('w ')]
print(sum(low <= b <= high and b - a == step for a, b in zip(clock, clock[1:])))
PY
}
# opt NAME KEY [same]: pace, run-ahead and states with KEY on against off
opt()
{
   NAME=$1; KEY=$2; KEEP=
   case $G in ct|doa2) KEEP=1;; esac
   option $KEY disabled "$WORK/off.txt" ${KEEP:+HEADLESS_RAM=600:"$WORK/off.ram"} ${KEEP:+HEADLESS_SOUND="$WORK/off.pcm"}
   if [ -n "$CLOCK" ]; then
      N_=$(moved); R_=0; [ "$N_" -ge $MOVES ] || R_=1
      check $R_ "$NAME: in play: the game's clock goes on in $N_ of 1200 frames"
   fi
   option $KEY enabled "$WORK/on.txt" ${KEEP:+HEADLESS_RAM=600:"$WORK/on.ram"} ${KEEP:+HEADLESS_SOUND="$WORK/on.pcm"}
   P_OFF=$(grep -vc '^0$' "$WORK/off.txt" || true); P_ON=$(grep -vc '^0$' "$WORK/on.txt" || true)
   R_=0; { [ "$P_OFF" = "$P_ON" ] && [ "$P_ON" -ge 300 ] && [ "$(wc -l < "$WORK/on.txt")" = 1200 ]; } || R_=1
   check $R_ "$NAME: $P_ON pictures in 1200 frames, $P_OFF off"
   if [ "$3" = same ]; then R_=0; cmp -s "$WORK/off.txt" "$WORK/on.txt" || R_=1; check $R_ "$NAME: the same vertices drawn in every frame"; fi
   if [ -n "$KEEP" ]; then
      R_=0; W_=$(python3 "$ROOT/tools/patch/cri_words.py" $G "$WORK/off.ram" "$WORK/on.ram") || R_=1
      check $R_ "$NAME: after 600 frames, $W_"
      W_=$(python3 "$ROOT/tools/patch/jgr_sound.py" "$WORK/off.pcm" 1200 60 "$WORK/on.pcm" 1200 60 18)
      R_=0; echo "$W_" | awk '{ d = $1 < 0 ? -$1 : $1; exit !(d <= 2 && $2 >= 0.95) }' || R_=1
      check $R_ "$NAME: the sound: ms later than with the option off, and how alike: $W_"
      rm -f "${WORK:?}/off.ram" "${WORK:?}/on.ram" "${WORK:?}/off.pcm" "${WORK:?}/on.pcm"
   fi
   R_=0; run $G 300 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_AHEAD=1 HEADLESS_PRESS="$PLAY" HEADLESS_AHEAD_PRESS=same \
      -- $KEY=enabled > /dev/null 2>&1 || R_=1
   check $R_ "$NAME: run-ahead, every state back as it was"
   run $G 101 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=100:"$WORK/on.st" -- $KEY=enabled > /dev/null 2>&1
   N_=$(run $G 300 HEADLESS_UNDUMP=0:"$WORK/on.st" HEADLESS_DRAWN=1 -- $KEY=disabled 2>/dev/null | grep -c '^drawn [0-9]* [1-9]' || true)
   # (as many as the option off draws in a quarter of its 1200, less a tenth)
   R_=0; [ "$N_" -ge $((P_OFF * 9 / 40)) ] || R_=1
   check $R_ "$NAME: a state saved on, loaded off: $N_ pictures in 300 frames"
}
# routines: the disc's boot file (1ST_READ.BIN, loaded at 0x8C010000) has
# the routines the title's test runs against its traps
routines()
{
   python3 - "$ROOT/tools/patch" "$DISC" "$WORK/boot.bin" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import sc_lz_blobs
disc = sc_lz_blobs.Disc(sc_lz_blobs.tracks(sys.argv[2]))
lba, size = disc.files()['/1ST_READ.BIN']
open(sys.argv[3], 'wb').write(disc.read(lba, size))
PY
   R_=0
   if [ $G = ct ]; then CT_BOOT="$WORK/boot.bin" TMPDIR="$WORK" sh "$ROOT/tools/patch/ct_run.sh" > /dev/null || R_=1
   else CHU_BOOT="$WORK/boot.bin" TMPDIR="$WORK" sh "$ROOT/tools/patch/chu_run.sh" > /dev/null || R_=1; fi
   check $R_ "Code Optimizations: the models' routines are the boot file's"
}
REST=$PDC_KATANA_DISCS
while [ -n "$REST" ]; do
   ENTRY=${REST%%;*}
   case $REST in *\;*) REST=${REST#*;};; *) REST="";; esac
   [ -n "$ENTRY" ] || continue
   G=${ENTRY%%=*}; DISC=${ENTRY#*=}
   rm -rf "$WORK/sys_$G"; mkdir -p "$WORK/sys_$G"
   cp -r "${PDC_SYSTEM_DIR:?the directory that has dc/dc_boot.bin}"/. "$WORK/sys_$G/"
   if ! play $G; then check 1 "a game this script knows"; continue; fi
   run $G $((AT + 1)) HEADLESS_PRESS="$BOOT" HEADLESS_DUMP=$AT:"$WORK/first.st" > /dev/null 2>&1 || true
   if [ ! -s "$WORK/first.st" ]; then check 1 "the disc booted ($DISC)"; continue; fi
   opt "HLE Emulation" reicast_hle_emulation
   case $G in ct|chu|doa2) opt "Code Optimizations" reicast_patch_${G}_code_opt same;; esac
   case $G in ct|chu) routines;; esac
   # another scene, not the player's: nothing pressed in it, no clock
   rm -f "${WORK:?}/first.st"; PLAY=; CLOCK=
   case $G in
      chu) # the attract play (the board, the mice and the cats, drawn by the traps)
         run $G 3001 HEADLESS_DUMP=3000:"$WORK/first.st" > /dev/null 2>&1 || true
         if [ -s "$WORK/first.st" ]; then opt "Code Optimizations, the attract play" reicast_patch_chu_code_opt same
         else check 1 "the attract play at frame 3000"; fi;;
      ika) # the menu, which divides the most
         run $G 4001 HEADLESS_PRESS="$(presses 600 4000 45 "8 8 3")" HEADLESS_DUMP=4000:"$WORK/first.st" > /dev/null 2>&1 || true
         if [ -s "$WORK/first.st" ]; then opt "HLE Emulation, the menu" reicast_hle_emulation
         else check 1 "the menu at frame 4000"; fi;;
   esac
   rm -f "${WORK:?}/first.st" "${WORK:?}/on.st"
done
exit $FAIL
