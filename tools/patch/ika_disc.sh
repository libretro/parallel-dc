#!/bin/sh
# Ikaruga's FPS Unlock and Code Optimizations, on the disc.
#
#   sh tools/patch/ika_disc.sh CORE DISC [BIOS_DIR]
#
# DISC is Ikaruga (Japan), T38706M V1.002 (a .cue, .gdi or .chd);
# BIOS_DIR, a directory with dc/dc_boot.bin and dc/dc_flash.bin (default:
# $HEADLESS_DIR). Without the disc or the BIOS there is nothing to run,
# and the test is skipped (the workflow gives it $PDC_IKA_DISC and
# $PDC_SYSTEM_DIR, which no runner of the repository's has).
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
#
# Fast I/O Enhancements (IKA_PART=fastio: this part alone). The game is
# taken from power on through its notice, its title and its menu into the
# first stage, with the option off and on, the pad's presses on the same
# steps of the game's own count in each. After each load (the start, the
# title's, the menu's, the stage's) the game is where it is with the
# option off, to the word: its random numbers, its variables, every block
# of its heap - what the files were read into - and the library's handle
# of the file read last. Then: the attract demo, a replay of the first
# stage, plays the same steps; the game keeps its pace; every frame run
# twice from a state through a load is the frame it was; a state saved in
# the middle of a load, with the option off and with it on, is loaded in
# a new process at each setting and ends where the game is with it off;
# and the same at 120 with FPS Unlock.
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

# ---- Fast I/O Enhancements ----
FAST=reicast_patch_ika_fast_io=enabled
# The heap, from its first block to the end of main memory, less the two
# copies of the console's record of the time it keeps there (which is
# the host's clock: two runs differ in it), and the handle of a file
HEAP=0x8C1EA520:0x1A49C,0x8C2049C0:0x38,0x8C2049FC:0xFBDD4,0x8C3007D4:0x38,0x8C300810:0xCFF7F0
HANDLE=0x8C135DD4:84
SCREEN=0x8C15C564
# START at the notice and at the title, A through the menu: the steps
# of the game's count the presses are made on
ROUTE="476:3:10,1676:3:10,1876:0:10,2121:0:10,2371:0:10"
# The frame of a run that begins with the game's count at $1 ($2: the
# presses, the rest: options): the frame after the one that left it there
frame_of() {
   s=$1; p=$2; shift 2
   f=$(HEADLESS_PRESS=$p HEADLESS_UNTIL=$FRAMES:$(hex $s) run 30000 "$@" | sed -n 's/^until frame //p')
   [ -n "$f" ] && echo $((f + 1))
}
# The presses of $1 ("step:button:frames,...") as frames of a run with
# these options
route() {
   r=$1; shift
   P=
   for e in $(echo "$r" | tr ',' ' '); do
      f=$(frame_of ${e%%:*} "$P" "$@")
      [ -n "$f" ] || { echo "none"; return; }
      P="$P${P:+,}$f:${e#*:}"
   done
   echo "$P"
}
# where a run with presses $2 is when the game has counted $1 steps: the
# frame, then to the word its random numbers, and its variables, heap
# and the file's handle
all_at() {
   s=$1; p=$2; shift 2
   HEADLESS_PRESS=$p HEADLESS_UNTIL=$FRAMES:$(hex $s) HEADLESS_HASH=$VARS,$HEAP,$HANDLE HEADLESS_PEEK=$RANDOM_AT \
      run 30000 "$@" | sed -n 's/^until frame //p; s/^peek [0-9a-f]* = //p; s/^hash //p' | tr '\n' ' '
}
fastio() {
   P_OFF=$(route "$ROUTE")
   P_ON=$(route "$ROUTE" $FAST)
   echo "ika_disc: fast I/O: presses (frames) off: $P_OFF"
   echo "ika_disc: fast I/O: presses (frames) on:  $P_ON"
   if [ "$P_OFF" = none ] || [ "$P_ON" = none ]; then
      echo "ika_disc: FAIL: the game did not come to its first stage"
      fail=1
      return
   fi
   # After each load: the notice (300), the title (1300), the menu
   # (2100) and the first stage after its first pieces have come (2700,
   # 3000)
   sooner=0
   for S in 300 1300 2100 2700 3000; do
      off=$(all_at $S "$P_OFF")
      on=$(all_at $S "$P_ON" $FAST)
      echo "ika_disc: fast I/O: at step $S: off: $off on: $on"
      if [ "${off#* }" != "${on#* }" ] || [ -z "${off#* }" ]; then
         echo "ika_disc: FAIL: with Fast I/O the game's memory at step $S is not what it is with it off"
         fail=1
      fi
      a=${off%% *}; b=${on%% *}
      sooner=$((a - b))
   done
   # (and the loads are shorter: the stage is come to sooner)
   echo "ika_disc: fast I/O: the first stage's step 3000 is $sooner vertical blanks sooner"
   if [ "$sooner" -lt 200 ]; then
      echo "ika_disc: FAIL: with Fast I/O the loads are not shorter"
      fail=1
   fi
   # at 120 with FPS Unlock, against 120 with the option off
   P_120=$(route "$ROUTE" $OPT=120)
   P_120F=$(route "$ROUTE" $OPT=120 $FAST)
   off=$(all_at 3000 "$P_120" $OPT=120)
   on=$(all_at 3000 "$P_120F" $OPT=120 $FAST)
   echo "ika_disc: fast I/O: at 120, step 3000: off: $off on: $on"
   if [ "${off#* }" != "${on#* }" ] || [ -z "${off#* }" ]; then
      echo "ika_disc: FAIL: at 120 with Fast I/O the game's memory is not what it is with it off"
      fail=1
   fi

   # The attract demo, a replay: START at the notice and nothing more.
   # It begins at step 1889, plays to 5790 and the title is back.
   D_OFF=$(route "476:3:10")
   D_ON=$(route "476:3:10" $FAST)
   for S in 2400 4000 5700 6000; do
      off=$(all_at $S "$D_OFF")
      on=$(all_at $S "$D_ON" $FAST)
      echo "ika_disc: fast I/O: the demo at step $S: off: $off on: $on"
      if [ "${off#* }" != "${on#* }" ] || [ -z "${off#* }" ]; then
         echo "ika_disc: FAIL: with Fast I/O the demo at step $S is not the demo with it off"
         fail=1
      fi
   done

   # The pace: 600 vertical blanks of play are 600 steps, 1200 at 120
   for SET in "fast 60 $FAST" "120+fast 120 $OPT=120 $FAST"; do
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

   # States. From the menu, 40 steps before the press that starts the
   # game, a state with the option off and one with it on; and one saved
   # in the middle of the stage's load (the first frame that begins with
   # the change of screen on its way, the SH4 in the library's read with
   # the option off), with it off and with it on. Each is loaded in a new
   # process with the option off and with it on, and at 120 with it on:
   # at step 3000 all are where the game is with the option off.
   want=$(all_at 3000 "$P_OFF")
   want=${want#* }
   M_OFF=$(frame_of 2331 "$P_OFF")
   M_ON=$(frame_of 2331 "$P_ON" $FAST)
   HEADLESS_PRESS=$P_OFF HEADLESS_DUMP=$M_OFF:$WORK/menu_off.state run $((M_OFF + 1)) > /dev/null
   HEADLESS_PRESS=$P_ON HEADLESS_DUMP=$M_ON:$WORK/menu_on.state run $((M_ON + 1)) $FAST > /dev/null
   s1=$(HEADLESS_PRESS=$P_OFF HEADLESS_DUMP_WHEN=$M_OFF:$SCREEN:6:0xFF:$WORK/load_off.state \
      run $((M_OFF + 400)) | sed -n 's/^state saved before frame //p')
   s2=$(HEADLESS_PRESS=$P_ON HEADLESS_DUMP_WHEN=$M_ON:$SCREEN:6:0xFF:$WORK/load_on.state \
      run $((M_ON + 400)) $FAST | sed -n 's/^state saved before frame //p')
   if [ -z "$s1" ] || [ -z "$s2" ]; then
      echo "ika_disc: FAIL: no state was saved in the middle of the stage's load ($s1, $s2)"
      fail=1
      return
   fi
   for ST in menu_off menu_on load_off load_on; do
      # (the press that starts the game, 40 steps from the menu's state)
      case $ST in menu*) PR=40:0:10; PR2=80:0:20;; *) PR=; PR2=;; esac
      for TO in "" "$FAST"; do
         got=$(HEADLESS_UNDUMP=0:$WORK/$ST.state all_at 3000 "$PR" $TO)
         if [ "${got#* }" != "$want" ] || [ -z "$want" ]; then
            echo "ika_disc: FAIL: the state $ST loaded with '${TO:-the option off}': ${got#* }, not $want"
            fail=1
         fi
      done
      # (at 120 the game's heap is not the heap at its own rate: the two
      # settings of this option against each other)
      off=$(HEADLESS_UNDUMP=0:$WORK/$ST.state all_at 3000 "$PR2" $OPT=120)
      on=$(HEADLESS_UNDUMP=0:$WORK/$ST.state all_at 3000 "$PR2" $OPT=120 $FAST)
      if [ "${off#* }" != "${on#* }" ] || [ -z "${off#* }" ]; then
         echo "ika_disc: FAIL: the state $ST loaded at 120: with Fast I/O ${on#* }, without ${off#* }"
         fail=1
      fi
   done
   echo "ika_disc: fast I/O: states of the menu and of the middle of a load (frames $s1, $s2), saved off and on, loaded off, on and at 120: $want"

   # Run-ahead through the load: every frame run twice from a state, the
   # states after the two the same bytes; and with other presses on the
   # frames thrown away, the game ends where it does without
   if ! HEADLESS_UNDUMP=0:$WORK/menu_on.state HEADLESS_PRESS=40:0:10 HEADLESS_AHEAD_PRESS=same HEADLESS_AHEAD=30 \
         run 400 $FAST > /dev/null; then
      echo "ika_disc: FAIL: with Fast I/O a frame run again from a state is not the frame it was"
      fail=1
   else
      echo "ika_disc: fast I/O: 370 frames through the stage's load each run twice from a state: the same bytes"
   fi
   got=$(HEADLESS_UNDUMP=0:$WORK/menu_on.state HEADLESS_AHEAD=5 HEADLESS_AHEAD_OTHER=0x3F2 all_at 3000 40:0:10 $FAST)
   if [ "${got#* }" != "$want" ]; then
      echo "ika_disc: FAIL: with Fast I/O the frames a run-ahead throws away changed the game: ${got#* }, not $want"
      fail=1
   fi
}

# ---- The memory card, with Fast I/O Enhancements ----
#
# The game makes its file on a blank card as it starts, and reads it back
# at every start after that. With the option the cards answer at the bus's
# speed, so every command of the library's is one vertical blank instead of
# two wherever four cards' answers outlast one; the commands themselves, and
# so the bytes the card is given, are the game's own either way. What is
# held here: the card's file the same bytes at both settings but for the
# second the console's clock stamps it with (a start that ends sooner
# stamps an earlier one); the file read back and not made again; a state
# saved in the middle of the write finishing it in another process, at
# either setting; and run-ahead over the write.
CARD_RUN=$WORK/card
card_run() {
   HEADLESS_DIR="$CARD_RUN/dir" LD_LIBRARY_PATH="$WORK" "$WORK/headless" "$CORE" "$DISC" "$@" 2>/dev/null
}
# a blank card in every port, as a console with nothing saved has
card_blank() {
   rm -rf "$CARD_RUN"; mkdir -p "$CARD_RUN/dir"
   cp -r "$DIR/dc" "$CARD_RUN/dir/"
   for P in A1 B1 C1 D1; do
      [ -f "$CARD_RUN/dir/dc/vmu_save_$P.bin" ] && rm -f "$CARD_RUN/dir/dc/vmu_save_$P.bin"
   done
   : # (the core makes a formatted card where there is no file)
}
CARD_A=$CARD_RUN/dir/dc/vmu_save_A1.bin
# The bytes of two cards that differ, less the eight the console's clock
# stamps the first file of the directory with (block 0xFD, 0x10 to 0x17:
# 129553 to 129560 counted from one)
card_same() {
   cmp -l "$1" "$2" 2>/dev/null | awk '$1 < 129553 || $1 > 129560 { n++ } END { print n + 0 }'
}
card() {
   # the file made on a blank card, at each setting
   for SET in off on; do
      if [ "$SET" = on ]; then WITH=$FAST; else WITH=; fi
      card_blank
      card_run 1400 $WITH > /dev/null
      [ -s "$CARD_A" ] || { echo "ika_disc: FAIL: the card was not written ($SET)"; fail=1; return; }
      cp "$CARD_A" "$WORK/card_$SET.bin"
      # the file is there, and the game read it back at the next start
      # without making it again
      card_run 1400 $WITH > /dev/null
      if [ "$(card_same "$WORK/card_$SET.bin" "$CARD_A")" != 0 ]; then
         echo "ika_disc: FAIL: the card written again at the next start ($SET)"
         fail=1
      fi
   done
   n=$(card_same "$WORK/card_off.bin" "$WORK/card_on.bin")
   echo "ika_disc: card: the file made at both settings differs in $n bytes beside the clock's stamp"
   if [ "$n" != 0 ]; then
      echo "ika_disc: FAIL: with Fast I/O the card is not written what it is written with it off"
      fail=1
   fi
   # A state saved in the middle of the write, loaded in a new process at
   # either setting: the card ends the same bytes. (The write is phased,
   # a command a vertical blank; the state holds the card as it is then
   # and the file as it was, and what the two differ in goes out with the
   # next thing the game writes: core/hw/maple/maple_devs.c.)
   for SET in off on; do
      for TO in off on; do
         if [ "$SET" = on ]; then WITH=$FAST; else WITH=; fi
         if [ "$TO" = on ]; then BACK=$FAST; else BACK=; fi
         card_blank
         HEADLESS_DUMP=1060:$WORK/card_mid.state card_run 1061 $WITH > /dev/null
         [ -s "$WORK/card_mid.state" ] || { echo "ika_disc: FAIL: no state in the middle of the write"; fail=1; return; }
         HEADLESS_UNDUMP=0:$WORK/card_mid.state card_run 1400 $BACK > /dev/null
         if [ "$(card_same "$WORK/card_$SET.bin" "$CARD_A")" != 0 ]; then
            echo "ika_disc: FAIL: a state saved in the write ($SET) and loaded ($TO) left another card"
            fail=1
         fi
      done
   done
   echo "ika_disc: card: a state saved in the middle of the write, loaded in a new process at either setting: the same card"
   # Run-ahead over the write: every frame run twice from a state before
   # it. The card is the frontend's to keep as it is while a frame is run
   # again, and the game writes it once.
   card_blank
   if ! HEADLESS_AHEAD=1000 HEADLESS_AHEAD_PRESS=same card_run 1400 $FAST > /dev/null; then
      echo "ika_disc: FAIL: with Fast I/O a frame of the write run again from a state is not the frame it was"
      fail=1
   elif [ "$(card_same "$WORK/card_on.bin" "$CARD_A")" != 0 ]; then
      echo "ika_disc: FAIL: run-ahead over the write left another card"
      fail=1
   else
      echo "ika_disc: card: run-ahead over the write: the same bytes, and the same card"
   fi
}
if [ "$IKA_PART" = card ]; then
   card
   [ $fail = 0 ] && echo "ika_disc: ok"
   exit $fail
fi
if [ "$IKA_PART" = fastio ]; then
   fastio
   card
   [ $fail = 0 ] && echo "ika_disc: ok"
   exit $fail
fi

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

fastio
card

[ $fail = 0 ] && echo "ika_disc: ok"
exit $fail
