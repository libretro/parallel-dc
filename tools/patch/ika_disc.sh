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
# the presses given at the same times of the game's clock. Each run ends
# on the vertical blank that leaves the game a given number of steps in
# (its count of them, 0x8C15C524), and has to be where the game is at
# its own rate, to the bit: the state of its random numbers (0x8C1CB8D0),
# which every enemy, shot and draw takes from, and all of its variables
# (0x8C15C4F0 to 0x8C1EA4F8: the score, the lists of tasks, the tables
# its draws leave), less the sound channels' status, which follows the
# sound chip's clock. Then, at 90 and 120:
#
# - a state is saved at each of six vertical blanks one after the other
#   (every place between two steps a state can be saved at), and each is
#   loaded in another run with the option off and with it on;
# - every frame is run twice from a state saved before it, as a frontend
#   that runs ahead does (HEADLESS_AHEAD, headless.c), with other presses
#   on the frame that is thrown away (HEADLESS_AHEAD_OTHER): what the
#   title keeps on the host of a time that is given up must not reach
#   the game;
# - two tasks' draw functions are made the game's own wait for the
#   vertical blank, so that a frame outlasts its vertical blank and one
#   comes in the middle of a picture's own draw; a state saved there
#   (the word at 0x8C037070 says so) is loaded in other runs, at each
#   setting.;
# - in play, a state is saved and the run goes on; a new process loads
#   the state and runs as far: the two end in the same bytes.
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

FRAMES=0x8C15C524
RANDOM_AT=0x8C1CB8D0
VARS=0x8C15C4F0:0x6ED3C,0x8C1CB800:0x1ECF8
OPT=reicast_patch_ika_fps_unlock

# The play, in sixtieths: fire held, the ship moved about, the polarity
# changed, a pause and out of it
PLAY="0:0:100000,30:6:40,100:8:2,150:7:60,250:8:2,300:4:30,400:6:25,500:8:3,520:5:40,600:7:30,700:8:2,800:3:3,860:3:3,900:8:2,1000:7:45,1100:4:20"
# the same to its 280th sixtieth, fire held from there on
PLAY_SHORT="0:0:100000,30:6:40,100:8:2,150:7:60,250:8:2"
presses() {
   echo "$2" | tr ',' '\n' | awk -F: -v k="$1" '{ n = int($3 * k / 60); if (n < 1) n = 1;
      printf "%s%d:%s:%d", sep, int($1 * k / 60), $2, n; sep = "," }'
}
# where a run is when the game has counted $1 steps: its random numbers
# and the sum of its variables
where() {
   HEADLESS_UNTIL=$FRAMES:$1 HEADLESS_HASH=$VARS HEADLESS_PEEK=$RANDOM_AT run 100000 $2 \
      | sed -n 's/^peek [0-9a-f]* = //p; s/^hash //p' | tr '\n' ' '
}
hex() { printf "0x%X" "$1"; }

fail=0
F0=$(HEADLESS_UNDUMP=0:$WORK/game.state HEADLESS_PEEK=$FRAMES run 1 | sed -n 's/^peek [0-9a-f]* = //p')
[ -n "$F0" ] || { echo "ika_disc: FAIL: the game did not start"; exit 1; }
F0=$((0x$F0))

# 20 seconds of play at each setting
want=
for SET in "off 60" "code 60 reicast_patch_ika_code_opt=enabled" "60 60 $OPT=60" "90 90 $OPT=90" "120 120 $OPT=120"; do
   set -- $SET
   got=$(HEADLESS_PRESS=$(presses $2 "$PLAY") HEADLESS_UNDUMP=0:$WORK/game.state where $(hex $((F0 + 1200))) $3)
   echo "ika_disc: $1: random, variables after 1200 steps: $got"
   [ -n "$want" ] || want=$got
   if [ "$got" != "$want" ] || [ -z "$(echo $got)" ]; then
      echo "ika_disc: FAIL: at $1 the game is not where it is at its own rate"
      fail=1
   fi
done

# ---- Code Optimizations' models ----
# (docs/patch-ika.md, "The models' geometry") The routines ika_test.c runs
# against their traps are the boot file's own (1ST_READ.BIN, loaded at
# 0x8C010000). And the game keeps its pace with them: 600 vertical blanks
# of play are 600 steps with the option alone, and at 120 with FPS Unlock
# 1200 vertical blanks are 600 steps, as with the option off.
python3 - "$ROOT/tools/patch" "$DISC" "$WORK/boot.bin" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import sc_lz_blobs
disc = sc_lz_blobs.Disc(sc_lz_blobs.track(sys.argv[2]))
lba, size = disc.files()['/1ST_READ.BIN']
open(sys.argv[3], 'wb').write(disc.read(lba, size))
PY
if IKA_BOOT="$WORK/boot.bin" TMPDIR="$WORK" sh "$ROOT/tools/patch/ika_run.sh" | grep -q "are the disc's"; then
   echo "ika_disc: the models' routines are the boot file's"
else
   echo "ika_disc: FAIL: the models' routines are NOT the boot file's"
   fail=1
fi
for SET in "off 60" "code 60 reicast_patch_ika_code_opt=enabled" "120 120 $OPT=120" \
      "120+code 120 $OPT=120 reicast_patch_ika_code_opt=enabled"; do
   set -- $SET
   NAME=$1; HZ=$2; shift 2
   got=$(HEADLESS_PRESS=$(presses $HZ "$PLAY") HEADLESS_UNDUMP=0:$WORK/game.state HEADLESS_PEEK=$FRAMES \
      run $((600 * HZ / 60 + 1)) "$@" | sed -n 's/^peek [0-9a-f]* = //p')
   steps=$(( 0x${got:-0} - F0 ))
   echo "ika_disc: $NAME: $((600 * HZ / 60)) vertical blanks, $steps steps"
   if [ "$steps" -lt 599 ] || [ "$steps" -gt 601 ]; then
      echo "ika_disc: FAIL: at $NAME the game is not at its pace"
      fail=1
   fi
done

# A state at every vertical blank between two steps, loaded with the
# option off and on: 600 steps on, the game is where it is at its own rate
want=$(HEADLESS_PRESS=$(presses 60 "$PLAY_SHORT") HEADLESS_UNDUMP=0:$WORK/game.state where $(hex $((F0 + 900))))
for HZ in 90 120; do
   AT=$((300 * HZ / 60))
   for N in 0 2 4; do
      HEADLESS_PRESS=$(presses $HZ "$PLAY_SHORT") HEADLESS_UNDUMP=0:$WORK/game.state \
         HEADLESS_DUMP=$((AT + N)):$WORK/at$N.state HEADLESS_DUMP2=$((AT + N + 1)):$WORK/at$((N + 1)).state \
         run $((AT + N + 2)) $OPT=$HZ > /dev/null
   done
   for N in 0 1 2 3 4 5; do
      for TO in "" $OPT=$HZ; do
         got=$(HEADLESS_PRESS=0:0:100000 HEADLESS_UNDUMP=0:$WORK/at$N.state where $(hex $((F0 + 900))) $TO)
         if [ "$got" != "$want" ] || [ -z "$(echo $got)" ]; then
            echo "ika_disc: FAIL: a state saved at $HZ, vertical blank $((AT + N)), loaded with '${TO:-the option off}': $got, not $want"
            fail=1
         fi
      done
   done
   echo "ika_disc: $HZ: six states one vertical blank apart, loaded off and on: $want"
done

# Every frame run twice from a state saved before it, the states after
# the two compared byte for byte: at 60, where the game is as it is. (At
# 90 and 120 what is kept of the steps before is dropped at a load, so a
# frame run from a state loaded draws its step's own picture where the
# same frame run on from the frame before draws one between two steps:
# the states differ in what a picture leaves - Ninja's vertex buffer,
# the graphics chip's lists - and the game is compared below.)
if ! HEADLESS_UNDUMP=0:$WORK/game.state HEADLESS_AHEAD=30 run 300 $OPT=60 > /dev/null; then
   echo "ika_disc: FAIL: at 60 a frame run again from a state is not the frame it was"
   fail=1
fi

# Run-ahead with other presses on the frame thrown away (every button
# that plays: the ship flies elsewhere and shoots in that time)
want=$(HEADLESS_PRESS=$(presses 60 "$PLAY_SHORT") HEADLESS_UNDUMP=0:$WORK/game.state where $(hex $((F0 + 600))))
for HZ in 90 120; do
   got=$(HEADLESS_PRESS=$(presses $HZ "$PLAY_SHORT") HEADLESS_UNDUMP=0:$WORK/game.state \
      HEADLESS_AHEAD=10 HEADLESS_AHEAD_OTHER=0x3F3 where $(hex $((F0 + 600))) $OPT=$HZ)
   echo "ika_disc: $HZ: run ahead with other presses: $got"
   if [ "$got" != "$want" ] || [ -z "$(echo $got)" ]; then
      echo "ika_disc: FAIL: at $HZ the frames thrown away changed the game: not $want"
      fail=1
   fi
done

# A frame that outlasts its vertical blank. Two tasks that live through
# the stage - one drawn first (its draw takes random numbers), the score's
# - have their draw functions made the game's wait for the vertical blank
# once the game is 300 steps in, in every run at the same step; the
# second gets its own back 300 steps later. A vertical blank then comes
# in the middle of each draw, the pictures' own too.
TASK_A=0x8CA1EFE8
TASK_B=0x8CA20068
WAIT=0x8C037080
a=$(HEADLESS_UNDUMP=0:$WORK/game.state HEADLESS_PEEK=$TASK_A run 1 | sed -n 's/^peek [0-9a-f]* = //p')
b=$(HEADLESS_UNDUMP=0:$WORK/game.state HEADLESS_PEEK=$TASK_B run 1 | sed -n 's/^peek [0-9a-f]* = //p')
if [ "$a" != 8c079744 ] || [ "$b" != 8c0740d4 ]; then
   echo "ika_disc: FAIL: the two tasks are not where this test has them ($a, $b)"
   fail=1
else
   S1=$(hex $((F0 + 300)))
   S2=$(hex $((F0 + 600)))
   LATE="$FRAMES:$S1:$TASK_A:$WAIT,$FRAMES:$S1:$TASK_B:$WAIT,$FRAMES:$S2:$TASK_B:0x8C0740D4"
   want=
   for SET in "off 60" "60 60 $OPT=60" "90 90 $OPT=90" "120 120 $OPT=120"; do
      set -- $SET
      got=$(HEADLESS_PRESS=$(presses $2 "$PLAY_SHORT") HEADLESS_POKE_WHEN=$LATE \
         HEADLESS_UNDUMP=0:$WORK/game.state where $(hex $((F0 + 900))) $3)
      echo "ika_disc: $1: frames that outlast their vertical blank: $got"
      [ -n "$want" ] || want=$got
      if [ "$got" != "$want" ] || [ -z "$(echo $got)" ]; then
         echo "ika_disc: FAIL: at $1 the game with late frames is not where it is at its own rate"
         fail=1
      fi
   done
   for HZ in 90 120; do
      # (from the vertical blank the game is some 330 steps in at)
      saved=$(HEADLESS_PRESS=$(presses $HZ "$PLAY_SHORT") HEADLESS_POKE_WHEN=$LATE \
         HEADLESS_DUMP_WHEN=$((340 * HZ / 60)):0x8C037070:0x494B4101:0xFFFFFF01:$WORK/flight.state \
         HEADLESS_UNDUMP=0:$WORK/game.state run $((600 * HZ / 60)) $OPT=$HZ | grep -c '^state saved')
      if [ "$saved" != 1 ]; then
         echo "ika_disc: FAIL: at $HZ no vertical blank came in the middle of a picture's own draw"
         fail=1
         continue
      fi
      for TO in "" $OPT=90 $OPT=120; do
         got=$(HEADLESS_PRESS=0:0:100000 HEADLESS_POKE_WHEN=$LATE \
            HEADLESS_UNDUMP=0:$WORK/flight.state where $(hex $((F0 + 900))) $TO)
         if [ "$got" != "$want" ] || [ -z "$(echo $got)" ]; then
            echo "ika_disc: FAIL: a state saved at $HZ in the middle of a picture's own draw, loaded with '${TO:-the option off}': $got, not $want"
            fail=1
         fi
      done
      echo "ika_disc: $HZ: a state saved in the middle of a picture's own draw, loaded off, at 90 and at 120: $want"
   done
fi

# A core that has just loaded a state goes on as the core that saved it:
# in play, a state is saved, the run goes on and saves another; a new
# process loads the first and runs as far. The two last states are the
# same byte for byte (what the title keeps on the host of the steps
# before is given up when a state is saved as when one is loaded, and
# the slowdown's count is in the game's memory).
for HZ in 90 120; do
   K=$((301 * HZ / 60))
   N=$((200 * HZ / 60))
   rm -f $WORK/at.state $WORK/went.state $WORK/fresh.state
   HEADLESS_PRESS=$(presses $HZ "$PLAY") HEADLESS_UNDUMP=0:$WORK/game.state \
      HEADLESS_DUMP=$K:$WORK/at.state HEADLESS_DUMP2=$((K + N)):$WORK/went.state \
      run $((K + N + 1)) $OPT=$HZ > /dev/null
   # (the same presses, from the frame the state is loaded before)
   REST=$(presses $HZ "$PLAY" | tr ',' '\n' | awk -F: -v k=$K '{ s = $1 - k + 1; n = $3;
      if (s < 1) { n = n + s - 1; s = 1 } if (n > 0) { printf "%s%d:%s:%d", sep, s, $2, n; sep = "," } }')
   HEADLESS_PRESS=$REST HEADLESS_UNDUMP=1:$WORK/at.state HEADLESS_DUMP2=$((N + 1)):$WORK/fresh.state \
      run $((N + 2)) $OPT=$HZ > /dev/null
   if [ -s $WORK/went.state ] && cmp -s $WORK/went.state $WORK/fresh.state; then
      echo "ika_disc: $HZ: a state loaded in a new process goes on as the run that saved it, to the byte"
   else
      echo "ika_disc: FAIL: at $HZ a state loaded in a new process did not go on as the run that saved it"
      fail=1
   fi
done

[ $fail = 0 ] && echo "ika_disc: ok"
exit $fail
