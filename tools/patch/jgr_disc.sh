#!/bin/sh
# The title MK-51058's FPS Unlock on its disc: the game's own pace at
# every rate, and the game's own state whatever is done with save states.
#
#   PDC_JGR_DISC=/path/to/disc.gdi PDC_SYSTEM_DIR=/path/with/dc/dc_boot.bin \
#      sh tools/patch/jgr_disc.sh [path/to/parallel_dc_libretro.so]
#
# Skipped (and passes) when PDC_JGR_DISC is not set: the disc is not in
# the repository. With it:
#
# Code Optimizations' models: the routines its traps stand for are the
# boot file's (jgr_test.c's boot), and a street goes on at the game's pace
# with them, alone and at 120 (below).
#
# Pace. The game is booted to its title, where it plays itself, with the
# option off and at 60, 90 and 120, twice each for two lengths of emulated
# time ten seconds apart, and the game's count of its steps (0x8C2C380C,
# one a thirtieth) is read with headless.c's HEADLESS_PEEK: it has to have
# gone on by 300 in the ten seconds whatever the rate, as it does with the
# option off. The same again with Code Optimizations alone.
#
# States. From a state of the title's own play saved with the option off
# (70 seconds from power-on), at 90 and at 120:
#  - a state is saved before each vertical blank of a step, so at every
#    place between two steps, after two seconds in which the pictures
#    between steps are drawn from moved words. Each is loaded with the
#    option off and run on; and each is loaded with the option on, run on
#    three steps, saved, and that state loaded with the option off and run
#    on. Every one of them has to be, word for word of the game's
#    variables and heap (jgr_words.py), the state the option off gives at
#    the same step from the first state.
#  - run-ahead (HEADLESS_AHEAD: every frame run, a state saved, the frame
#    after it run and thrown away by loading the state): the game's
#    variables and heap after four seconds have to be the plain run's (in
#    which a state is saved one frame earlier), with the frame run
#    ahead given the pad of the frame itself (and then every frame from a
#    loaded state has to be, byte for byte of the whole state, the frame
#    it was from the machine: headless.c ends badly otherwise) and with it
#    given START and three buttons the frame itself does not have
#    (HEADLESS_AHEAD_OTHER; START would end the title's play).
#  - a state saved after two seconds, loaded by a new process and run
#    three seconds, against the first process's own state three seconds
#    on: the same byte for byte, at 90 and 120.
#
# Graphics Enhancements (reicast_patch_jgr_gfx): the pace with it, alone
# and with FPS Unlock at 120; more vertices drawn a picture at each of
# its values; the game the option off's after ten seconds; a state saved
# with it on loaded off; run-ahead; and, with EGL, pictures drawn by a
# real OpenGL with no texture missing (no more magenta or black than
# with it off) in the title's play, the character select and the
# states in PDC_JGR_SCENES (a space-separated list of states); and, with
# PDC_JGR_AREA, a state on Benten-cho's railway, and walking it and the
# states in PDC_JGR_WALKS, nothing hanging in the sky (tools/patch/
# jgr_float.py); with PDC_JGR_AREA the blocks its block's
# list leaves out drawn twice as far; and, walking the title's play, the
# railway and the states in PDC_JGR_WALKS (the maintainer's: 26, 28, 30,
# 42, Gum's second and Tab's third runs, and 50 and 51, Shibuya-cho's
# elevated highway), no model changes, no extra block taken away and
# back, and no block near and in view left out and drawn later, at "2x
# draw distance + no LOD pop-in".
#
# Widescreen (reicast_patch_jgr_widescreen): the pace at 32:9, alone and
# at 120 with Graphics Enhancements and Code Optimizations; more vertices
# drawn a picture at each wider shape; the game the option off's after ten
# seconds in the title's play (at 32:9 with Graphics Enhancements, off
# and at 120) and from every state given (held up and left); a state saved
# with it on loaded off; run-ahead; and, with EGL, every shape's picture
# of the scenes its width, with no texture missing and its sides drawn.
#
# The character select (with PDC_JGR_SELECT, a state saved with the option
# off on that screen: the garage's map, A on a stage; skipped without it,
# since the screen is reached from power-on only after the six runs that
# open a new game). Its three figures' animation frames (0x8C105D84,
# 0x8C105D88, 0x8C105D8C), which the drawing advances, have to be after
# 150 steps (five seconds) what they are with the option off, at 60, 90
# and 120; and the game's state, loaded with the option off and run on
# until its turn is over, the option off's own, word for word (the frames,
# the figures' animations and the random numbers' seed included).
# A city's sections kept (Expansion RAM Enhancements, with
# PDC_JGR_SECTIONS: below).
# Text the logic draws (PDC_JGR_TEXT) and a cut of the camera
# (PDC_JGR_CUT): below.
# The game's replay (with PDC_JGR_REPLAY, a state saved while one plays:
# a trick shown again, letterboxed, from a camera of its own; skipped
# without it). Its camera and what it draws are blocks recorded when the
# trick was made, an index of them a step, which no step changes: the
# pictures between two steps were the step's own, 30 a second. Drawn with
# a real OpenGL (GLF_EVERY, a checksum a frame), at 60, 90 and 120 every
# picture of the replay's first second and a half has to be another than
# the one before it (but those of the first two steps after the load,
# which are the steps' own); and the game, at 90 and 120 after 45 steps
# of the replay, loaded with the option off and run on, the option off's
# own, word for word (later a sound's object ends at another step, as in
# the title's play: docs/patch-jgr.md, "Where the oracle ends").
set -e
if [ -z "$PDC_JGR_DISC" ]; then
   echo "jgr_disc: no disc (PDC_JGR_DISC), skipped"
   exit 0
fi
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CORE=${1:-$ROOT/parallel_dc_libretro.so}
T=$ROOT/tools/threads
WORDS="python3 $ROOT/tools/patch/jgr_words.py"
WORK=${TMPDIR:-/tmp}/jgr_disc.$$
mkdir -p "$WORK/sys"
trap 'rm -rf "$WORK"' EXIT
# (the core writes its memory cards beside the BIOS: a copy)
cp -r "${PDC_SYSTEM_DIR:?the directory that has dc/dc_boot.bin}"/. "$WORK/sys/"

"${CC:-cc}" -O1 -o "$WORK/headless" "$T/headless.c" -ldl
"${NM:-nm}" -D --undefined-only "$CORE" | awk '{print $NF}' | sed 's/@.*//' \
   | grep '^gl' | python3 "$T/headless_gl.py" > "$WORK/nogl.c"
"${CC:-cc}" -O1 -shared -fPIC -Wl,-soname,libGL.so.1 -o "$WORK/libGL.so.1" "$WORK/nogl.c"
# (the clock the machine's is set from at power-on, the same in every run:
# runs from power-on are compared)
printf '#include <time.h>\ntime_t time(time_t *t) { if (t) *t = 1000000000; return 1000000000; }\n' > "$WORK/fixtime.c"
"${CC:-cc}" -O1 -shared -fPIC -o "$WORK/fixtime.so" "$WORK/fixtime.c"
NOW=LD_PRELOAD="$WORK/fixtime.so"

# run FRAMES RATE [VAR=value ...]: the disc for that many frames with FPS
# Unlock at RATE (off, 60, 90, 120), headless.c's variables as given
run()
{
   FRAMES_=$1; RATE_=$2; shift 2
   case "$RATE_" in off) OPT_=disabled;; *) OPT_=$RATE_;; esac
   env HEADLESS_DIR="$WORK/sys" LD_LIBRARY_PATH="$WORK" "$@" \
      "$WORK/headless" "$CORE" "$PDC_JGR_DISC" "$FRAMES_" reicast_patch_jgr_fps_unlock=$OPT_ \
      reicast_patch_jgr_gfx=${GFX:-disabled} reicast_patch_jgr_widescreen=${WIDE:-disabled} \
      reicast_patch_jgr_xram=${XRAM:-disabled}
}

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
pace "Graphics Enhancements" 60 reicast_patch_jgr_gfx=2x_nolod
pace "120 and Graphics Enhancements" 120 reicast_patch_jgr_fps_unlock=120 reicast_patch_jgr_gfx=2x_nolod
pace "Widescreen 32:9" 60 reicast_patch_jgr_widescreen=32:9
pace "120, Widescreen 32:9, Graphics Enhancements and Code Optimizations" 120 reicast_patch_jgr_fps_unlock=120 \
   reicast_patch_jgr_widescreen=32:9 reicast_patch_jgr_gfx=2x_nolod reicast_patch_jgr_code_opt=enabled

# ---- states ----

# The title's own play, with the option off: where everything below begins
run 4201 off HEADLESS_DUMP=4200:"$WORK/first.st" >/dev/null 2>&1
FIRST=$($WORDS step "$WORK/first.st" | cut -d' ' -f1)

# ---- Code Optimizations' models ----
# (docs/patch-jgr.md, "The models' geometry") The routines jgr_test.c runs
# against their traps are the boot file's own (1ST_READ.BIN, loaded at
# 0x8C010000). And with the option alone, and at 120 with Graphics
# Enhancements and Widescreen, a street (PDC_JGR_AREA's, else the title's
# play), its skaters cel-shaded and their shadows' volumes, goes on at the
# game's pace: 300 steps in ten seconds and a picture every second
# vertical blank (the library's count of them, 0x8C32E190), at 120 one
# every vertical blank; as it does with the option off.
python3 - "$ROOT/tools/patch" "$PDC_JGR_DISC" "$WORK/boot.bin" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import sc_lz_blobs
disc = sc_lz_blobs.Disc(sc_lz_blobs.track(sys.argv[2]))
lba, size = disc.files()['/1ST_READ.BIN']
open(sys.argv[3], 'wb').write(disc.read(lba, size))
PY
# (and the cities' tests of a part, which Expansion RAM Enhancements'
# traps answer for the drawing)
if JGR_BOOT="$WORK/boot.bin" TMPDIR="$WORK" sh "$ROOT/tools/patch/jgr_run.sh" > "$WORK/boot.out" \
      && grep -q "are the disc's" "$WORK/boot.out" && ! grep -q "NOT" "$WORK/boot.out"; then
   echo "jgr_disc: the models' routines and the cities' tests are the boot file's"
else
   echo "jgr_disc: the models' routines or the cities' tests are NOT the boot file's"
   FAIL=1
fi
# peek_from STATE FRAMES ADDRESS [option=value]: the word there after that
# many frames from the state
peek_from()
{
   STATE_=$1; FRAMES_=$2; AT_=$3; shift 3
   HEADLESS_DIR="$WORK/sys" HEADLESS_UNDUMP=0:"$STATE_" HEADLESS_PEEK=$AT_ LD_LIBRARY_PATH="$WORK" \
      "$WORK/headless" "$CORE" "$PDC_JGR_DISC" "$FRAMES_" "$@" 2>/dev/null \
      | sed -n 's/^peek [0-9a-f]* = //p'
}
STREET=${PDC_JGR_AREA:-$WORK/first.st}
# models_pace RATE NAME [option=value]
models_pace()
{
   RATE_=$1; NAME_=$2; shift 2
   S1_=$(peek_from "$STREET" "$RATE_" 0x8C2C380C "$@")
   S2_=$(peek_from "$STREET" $((11 * RATE_)) 0x8C2C380C "$@")
   P1_=$(peek_from "$STREET" "$RATE_" 0x8C32E190 "$@")
   P2_=$(peek_from "$STREET" $((11 * RATE_)) 0x8C32E190 "$@")
   WENT_=$((0x${S2_:-0} - 0x${S1_:-0})); PICS_=$((0x${P2_:-0} - 0x${P1_:-0}))
   WANT_=$((RATE_ == 60 ? 300 : 1200))
   if [ "$WENT_" -ge 298 ] && [ "$WENT_" -le 302 ] && [ "$PICS_" -ge $((WANT_ - 2)) ] && [ "$PICS_" -le $((WANT_ + 2)) ]; then
      echo "jgr_disc: the models, $NAME_: $WENT_ steps and $PICS_ pictures in ten seconds"
   else
      echo "jgr_disc: the models, $NAME_: $WENT_ steps and $PICS_ pictures in ten seconds, 300 and $WANT_ wanted"
      FAIL=1
   fi
}
models_pace 60 off
models_pace 60 "Code Optimizations" reicast_patch_jgr_code_opt=enabled
models_pace 120 "120, Code Optimizations, Graphics Enhancements and Widescreen" reicast_patch_jgr_fps_unlock=120 \
   reicast_patch_jgr_code_opt=enabled reicast_patch_jgr_gfx=2x_nolod reicast_patch_jgr_widescreen=32:9
# And the same vertices drawn in every one of 600 frames with Code
# Optimizations as with it off: on the street, and on the garage's map
# (PDC_JGR_SELECT), whose figures are drawn near the eye (the chunk strips
# near it and the cut of their triangles through the near plane, 13 % of
# the game's work there)
for SCENE in "$STREET" $PDC_JGR_SELECT; do
   for CO in disabled enabled; do
      HEADLESS_DIR="$WORK/sys" HEADLESS_UNDUMP=0:"$SCENE" HEADLESS_DRAWN=1 LD_LIBRARY_PATH="$WORK" \
         "$WORK/headless" "$CORE" "$PDC_JGR_DISC" 600 reicast_patch_jgr_code_opt=$CO 2>/dev/null \
         | grep '^drawn' | awk '{print $3}' > "$WORK/drawn_$CO.txt"
   done
   if [ "$(wc -l < "$WORK/drawn_enabled.txt")" = 600 ] && [ "$(grep -vc '^0$' "$WORK/drawn_enabled.txt")" -gt 0 ] \
         && cmp -s "$WORK/drawn_disabled.txt" "$WORK/drawn_enabled.txt"; then
      echo "jgr_disc: the models, $(basename "$SCENE"): the same vertices drawn in 600 frames with Code Optimizations"
   else
      echo "jgr_disc: the models, $(basename "$SCENE"): NOT the same vertices drawn in 600 frames with Code Optimizations"
      FAIL=1
   fi
done

# off_from STATE OUT: STATE loaded with the option off and run on until a
# turn is over, some steps later; that state is OUT
off_from()
{
   run 10 off HEADLESS_UNDUMP=0:"$1" HEADLESS_DUMP=8:"$WORK/a.st" HEADLESS_DUMP2=9:"$WORK/b.st" >/dev/null 2>&1
   cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$2"
}

# reference STEP: the first state run on with the option off to that step,
# its turn over: $WORK/ref_STEP.st (made once)
reference()
{
   [ -f "$WORK/ref_$1.st" ] && return 0
   AT_=$((2 * ($1 - FIRST)))
   run $((AT_ + 3)) off HEADLESS_UNDUMP=0:"$WORK/first.st" \
      HEADLESS_DUMP=$((AT_ + 1)):"$WORK/a.st" HEADLESS_DUMP2=$((AT_ + 2)):"$WORK/b.st" >/dev/null 2>&1
   cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$WORK/ref_$1.st"
   [ "$($WORDS step "$WORK/ref_$1.st" | cut -d' ' -f1)" = "$1" ]
}

# as_off NAME STATE: STATE, loaded with the option off, is the option off's
# own state at its step
as_off()
{
   off_from "$2" "$WORK/got.st"
   STEP_=$($WORDS step "$WORK/got.st" | cut -d' ' -f1)
   if reference "$STEP_" && $WORDS same "$WORK/got.st" "$WORK/ref_$STEP_.st"; then
      return 0
   fi
   echo "jgr_disc: $1: not the option off's state at step $STEP_"
   FAIL=1
}

for RATE in 90 120; do
   TURNS=$((RATE / 30))
   WARM=$((RATE * 2))
   WAS=$FAIL
   FAIL=0
   # a state before each vertical blank of a step (two a run)
   P=0
   while [ $P -lt $TURNS ]; do
      run $((WARM + P + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" \
         HEADLESS_DUMP=$((WARM + P)):"$WORK/p$P.st" HEADLESS_DUMP2=$((WARM + P + 1)):"$WORK/p$((P + 1)).st" >/dev/null 2>&1
      P=$((P + 2))
   done
   P=0
   while [ $P -lt $TURNS ]; do
      as_off "$RATE, state $P of $TURNS between two steps, loaded off" "$WORK/p$P.st"
      run $((3 * TURNS + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/p$P.st" \
         HEADLESS_DUMP=$((3 * TURNS + 1)):"$WORK/q.st" >/dev/null 2>&1
      as_off "$RATE, state $P of $TURNS between two steps, loaded at $RATE and run on" "$WORK/q.st"
      P=$((P + 1))
   done
   [ "$FAIL" = 0 ] && echo "jgr_disc: $RATE: a state saved anywhere between two steps is the option off's game, loaded off or on"
   [ "$WAS" = 0 ] || FAIL=1
done

for RATE in 60 90 120; do
   # (a state is saved a frame before the one that is compared: that
   # frame's picture is then the step's own in the plain run too, and what
   # the drawing leaves in its own variables is the same)
   N=$((RATE * 4))
   GOOD=1
   run $((N + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=$N:"$WORK/x.st" \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/plain.st" >/dev/null 2>&1
   if ! run $((N + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_AHEAD=1 \
         HEADLESS_DUMP2=$((N + 1)):"$WORK/ahead.st" >/dev/null 2>"$WORK/ahead.log"; then
      echo "jgr_disc: $RATE: run-ahead: $(grep -m 1 'not the frame it was' "$WORK/ahead.log")"
      GOOD=0
   fi
   run $((N + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_AHEAD=1 HEADLESS_AHEAD_OTHER=0x030B \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/other.st" >/dev/null 2>&1
   if ! $WORDS same "$WORK/plain.st" "$WORK/ahead.st"; then
      echo "jgr_disc: $RATE: run-ahead is not the plain run's game"
      GOOD=0
   fi
   if ! $WORDS same "$WORK/plain.st" "$WORK/other.st"; then
      echo "jgr_disc: $RATE: run-ahead with another pad in the frame run ahead is not the plain run's game"
      GOOD=0
   fi
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: $RATE: run-ahead is the plain run's game, whatever the pad of the frame run ahead"
   else
      FAIL=1
   fi
done

# A core that has just loaded a state runs as the core that saved it: at
# 90 and 120, in the title's play with moved pictures, a state is saved
# after two seconds and another three seconds on; a new process loads the
# first and runs the three seconds; the two last states have to be the
# same byte for byte.
for RATE in 90 120; do
   A=$((RATE * 2)); N=$((RATE * 3))
   run $((A + N + 1)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=$A:"$WORK/fa.st" \
      HEADLESS_DUMP2=$((A + N)):"$WORK/fb.st" >/dev/null 2>&1
   run $((N + 1)) $RATE HEADLESS_UNDUMP=0:"$WORK/fa.st" HEADLESS_DUMP=$N:"$WORK/fc.st" >/dev/null 2>&1
   if cmp -s "$WORK/fb.st" "$WORK/fc.st"; then
      echo "jgr_disc: $RATE: a state loaded in a new process runs as the process that saved it"
   else
      echo "jgr_disc: $RATE: a state loaded in a new process does not run as the process that saved it"
      FAIL=1
   fi
done

# Graphics Enhancements, in the title's own play from the state above:
# more is drawn (the vertices the core draws a picture, over ten seconds,
# against the option off's at the same rate); the game is the option
# off's (its variables and heap at the end of the ten seconds, a turn
# over, with the option at "2x draw distance + no LOD pop-in", at the
# option off and at 120); and a state saved with it on at 120 is, loaded
# with both off, the option off's game; and run ahead it is the plain
# run's.
# vertices RATE VALUE: the mean of the vertices drawn a picture
vertices()
{
   case $1 in off) F_=600;; *) F_=$(($1 * 10));; esac
   GFX=$2 WIDE=${3:-disabled} run $F_ $1 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DRAWN=1 2>/dev/null \
      | awk '/^drawn/ { if ($3 > 0) { s += $3; n++ } } END { if (n) printf "%d", s / n; else printf "0" }'
}
GOOD=1
for RATE in off 120; do
   BASE=$(vertices $RATE disabled)
   for VALUE in 2x 2x_nolod nolod; do
      MORE=$(vertices $RATE $VALUE)
      if [ "$MORE" -le "$BASE" ]; then
         echo "jgr_disc: Graphics Enhancements $VALUE at $RATE: $MORE vertices a picture, the option off's $BASE"
         GOOD=0
      fi
   done
done
for RATE in off 120; do
   case $RATE in off) N=600;; *) N=1200;; esac
   run $((N + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=$N:"$WORK/a.st" \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/b.st" >/dev/null 2>&1
   cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$WORK/g0.st"
   GFX=2x_nolod run $((N + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=$N:"$WORK/a.st" \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/b.st" >/dev/null 2>&1
   cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$WORK/g1.st"
   # (both run on a turn with the option off: the drawing's own scratch,
   # the matrix it last pushed at 0x8C2FCF80, is the last object drawn's,
   # and the game writes it before it reads it)
   off_from "$WORK/g0.st" "$WORK/h0.st"
   off_from "$WORK/g1.st" "$WORK/h1.st"
   if [ "$($WORDS step "$WORK/g0.st")" != "$($WORDS step "$WORK/g1.st")" ] \
         || ! $WORDS same "$WORK/h0.st" "$WORK/h1.st"; then
      echo "jgr_disc: Graphics Enhancements at $RATE: the game is not the option off's after ten seconds"
      GOOD=0
   fi
done
GFX=2x_nolod run 242 120 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=241:"$WORK/gs.st" >/dev/null 2>&1
WAS=$FAIL
FAIL=0
as_off "Graphics Enhancements, a state saved with it on at 120, loaded off" "$WORK/gs.st"
[ "$FAIL" = 0 ] || GOOD=0
FAIL=$WAS
N=480
GFX=2x_nolod run $((N + 2)) 120 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=$N:"$WORK/x.st" \
   HEADLESS_DUMP2=$((N + 1)):"$WORK/plain.st" >/dev/null 2>&1
if ! GFX=2x_nolod run $((N + 2)) 120 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_AHEAD=1 HEADLESS_AHEAD_OTHER=0x030B \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/ahead.st" >/dev/null 2>&1 \
      || ! $WORDS same "$WORK/plain.st" "$WORK/ahead.st"; then
   echo "jgr_disc: Graphics Enhancements at 120: run-ahead is not the plain run's game"
   GOOD=0
fi
if [ $GOOD = 1 ]; then
   echo "jgr_disc: Graphics Enhancements: more drawn, the game the option off's, states and run-ahead as ever"
else
   FAIL=1
fi

# Widescreen (reicast_patch_jgr_widescreen), in the title's own play from
# the state above: more drawn at each shape than at the shape before it
# (the vertices a picture over ten seconds, the option off and at 120);
# the game the option off's after ten seconds at 32:9 with Graphics
# Enhancements, at the option off and at 120, and from each state given;
# a state saved with it on at 120 the option off's game loaded off; and
# run ahead, the plain run's.
GOOD=1
for RATE in off 120; do
   LAST=$(vertices $RATE disabled)
   for SHAPE in 16:9 21:9 32:9; do
      MORE=$(vertices $RATE disabled $SHAPE)
      if [ "$MORE" -le "$LAST" ]; then
         echo "jgr_disc: Widescreen $SHAPE at $RATE: $MORE vertices a picture, the shape before's $LAST"
         GOOD=0
      fi
      LAST=$MORE
   done
done
for RATE in off 120; do
   case $RATE in off) N=600;; *) N=1200;; esac
   run $((N + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=$N:"$WORK/a.st" \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/b.st" >/dev/null 2>&1
   cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$WORK/g0.st"
   GFX=2x_nolod WIDE=32:9 run $((N + 2)) $RATE HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=$N:"$WORK/a.st" \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/b.st" >/dev/null 2>&1
   cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$WORK/g1.st"
   off_from "$WORK/g0.st" "$WORK/h0.st"
   off_from "$WORK/g1.st" "$WORK/h1.st"
   if [ "$($WORDS step "$WORK/g0.st")" != "$($WORDS step "$WORK/g1.st")" ] \
         || ! $WORDS same "$WORK/h0.st" "$WORK/h1.st"; then
      echo "jgr_disc: Widescreen at $RATE: the game is not the option off's after ten seconds"
      GOOD=0
   fi
done
# (and from each state of PDC_JGR_SELECT, PDC_JGR_SCENES, PDC_JGR_AREA and
# PDC_JGR_WALKS, the stick held up and left for ten seconds: the game's
# drawing keeps some of what it saw, a walker's "out of view" bit, a
# model, a label's sprites, which the option has to leave as the game's)
for SCENE in $PDC_JGR_SELECT $PDC_JGR_SCENES $PDC_JGR_AREA $PDC_JGR_WALKS; do
   for VALUE in disabled 32:9; do
      WIDE=$VALUE run 602 off HEADLESS_STICK=-32767:-32767 HEADLESS_UNDUMP=0:"$SCENE" \
         HEADLESS_DUMP=600:"$WORK/a.st" HEADLESS_DUMP2=601:"$WORK/b.st" >/dev/null 2>&1
      cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$WORK/w_$VALUE.st"
   done
   off_from "$WORK/w_disabled.st" "$WORK/h0.st"
   off_from "$WORK/w_32:9.st" "$WORK/h1.st"
   if [ "$($WORDS step "$WORK/w_disabled.st")" != "$($WORDS step "$WORK/w_32:9.st")" ] \
         || ! $WORDS same "$WORK/h0.st" "$WORK/h1.st"; then
      echo "jgr_disc: Widescreen: $(basename "$SCENE"): the game is not the option off's after ten seconds"
      GOOD=0
   fi
done
WIDE=32:9 run 242 120 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=241:"$WORK/gs.st" >/dev/null 2>&1
WAS=$FAIL
FAIL=0
as_off "Widescreen, a state saved with it on at 120, loaded off" "$WORK/gs.st"
[ "$FAIL" = 0 ] || GOOD=0
FAIL=$WAS
N=480
WIDE=32:9 run $((N + 2)) 120 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=$N:"$WORK/x.st" \
   HEADLESS_DUMP2=$((N + 1)):"$WORK/plain.st" >/dev/null 2>&1
if ! WIDE=32:9 run $((N + 2)) 120 HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_AHEAD=1 HEADLESS_AHEAD_OTHER=0x030B \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/ahead.st" >/dev/null 2>&1 \
      || ! $WORDS same "$WORK/plain.st" "$WORK/ahead.st"; then
   echo "jgr_disc: Widescreen at 120: run-ahead is not the plain run's game"
   GOOD=0
fi
if [ $GOOD = 1 ]; then
   echo "jgr_disc: Widescreen: more drawn at each shape, the game the option off's, states and run-ahead as ever"
else
   FAIL=1
fi

# The pictures, drawn with a real OpenGL (tools/gl/gl_frames.c; skipped
# without EGL): the title's play, the character select (PDC_JGR_SELECT)
# and the states in PDC_JGR_SCENES (a list), each a second on, at the
# option off and at 120, with each value. The core has no colour of its
# own for a texture that is not there: it reads video memory wherever the
# texture's address points. A model drawn farther or finer with its
# texture not loaded would show the game's placeholder, magenta, or video
# memory never written, black (or nothing, which drawing farther does not
# hide). Magenta pixels may be no more with the option on than with it
# off (the game's own pinks are in both); black ones no more than a two
# hundredth of the picture more (the finer models' own dark windows).
if "${CC:-cc}" -O1 -rdynamic -o "$WORK/gl_frames" "$ROOT/tools/gl/gl_frames.c" -lEGL -lGL -ldl 2>/dev/null; then
   GOOD=1
   SCENES="$WORK/first.st $PDC_JGR_SELECT $PDC_JGR_SCENES $PDC_JGR_AREA"
   for SCENE in $SCENES; do
      for RATE in off 120; do
         case $RATE in off) OPT=disabled; F=31;; *) OPT=120; F=61;; esac
         for VALUE in disabled 2x 2x_nolod nolod; do
            if ! GLF_DIR="$WORK/sys" GLF_STATE="$SCENE" "$WORK/gl_frames" "$CORE" "$PDC_JGR_DISC" \
                  "$WORK/pic_$VALUE.raw" $F reicast_patch_jgr_fps_unlock=$OPT \
                  reicast_patch_jgr_gfx=$VALUE >/dev/null 2>&1; then
               echo "jgr_disc: Graphics Enhancements $VALUE at $RATE: no picture of $(basename "$SCENE")"
               GOOD=0
            fi
         done
         if ! python3 - "$WORK"/pic_disabled.raw "$WORK"/pic_2x.raw "$WORK"/pic_2x_nolod.raw "$WORK"/pic_nolod.raw <<'PY'
import struct, sys
def look(path):
    data = open(path, 'rb').read()
    w, h = struct.unpack_from('<II', data, 8)
    px = data[16:16 + w * h * 4]
    magenta = black = 0
    for i in range(0, len(px), 4):
        r, g, b = px[i], px[i + 1], px[i + 2]
        if r >= 200 and b >= 200 and g <= 64:
            magenta += 1
        elif r < 12 and g < 12 and b < 12:
            black += 1
    return magenta, black, w * h
off = look(sys.argv[1])
bad = 0
for path in sys.argv[2:]:
    on = look(path)
    if on[0] > off[0] or on[1] > off[1] + on[2] // 200:
        print('%s: %d magenta pixels, %d black; the option off: %d, %d' % (path, on[0], on[1], off[0], off[1]))
        bad = 1
sys.exit(bad)
PY
         then
            echo "jgr_disc: Graphics Enhancements at $RATE: $(basename "$SCENE"): a texture not there"
            GOOD=0
         fi
      done
   done
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: Graphics Enhancements: no picture has a texture missing ($(echo $SCENES | wc -w) scenes, off and 120)"
   else
      FAIL=1
   fi
   # Widescreen: the same scenes a second on at each shape, the option off
   # else. The picture is the shape's width (853, 1120 and 1707 for 480
   # lines); no more of it magenta, as a share, than with the option off
   # (no texture missing); and its sides no darker than its 4:3 middle
   # but by a twentieth (nothing left out at the sides: where the game
   # leaves its ground out of view, the sides are the clear colour, black).
   GOOD=1
   for SCENE in $SCENES; do
      for SHAPE in disabled 16:9 21:9 32:9; do
         if ! GLF_DIR="$WORK/sys" GLF_STATE="$SCENE" "$WORK/gl_frames" "$CORE" "$PDC_JGR_DISC" \
               "$WORK/wide_$(echo $SHAPE | tr -d :).raw" 31 reicast_patch_jgr_widescreen=$SHAPE >/dev/null 2>&1; then
            echo "jgr_disc: Widescreen $SHAPE: no picture of $(basename "$SCENE")"
            GOOD=0
         fi
      done
      # (the character select's stage is dark to its edges: its sides are
      # not held to its middle)
      DARK=1
      [ "$SCENE" = "$PDC_JGR_SELECT" ] && DARK=0
      if ! python3 - $DARK "$WORK"/wide_disabled.raw "$WORK"/wide_169.raw "$WORK"/wide_219.raw "$WORK"/wide_329.raw <<'PY'
import struct, sys
def look(path):
    data = open(path, 'rb').read()
    w, h = struct.unpack_from('<II', data, 8)
    px = data[16:16 + w * h * 4]
    inner = (h * 4 + 1) // 3
    left = (w - inner) // 2
    magenta = side = side_dark = mid_dark = 0
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 4
            r, g, b = px[i], px[i + 1], px[i + 2]
            if r >= 200 and b >= 200 and g <= 64:
                magenta += 1
            dark = r < 12 and g < 12 and b < 12
            if left <= x < left + inner:
                mid_dark += dark
            else:
                side += 1
                side_dark += dark
    return w, h, magenta / float(w * h), side_dark / float(side or 1), mid_dark / float(inner * h)
dark = sys.argv[1] == '1'
off = look(sys.argv[2])
bad = 0
for path, width in zip(sys.argv[3:], (853, 1120, 1707)):
    w, h, magenta, side, mid = look(path)
    if w * 480 != width * h or magenta > off[2] + 0.001 or (dark and side > mid + 0.05):
        print('%s: %dx%d, magenta %.4f (off %.4f), sides dark %.4f, middle %.4f' % (path, w, h, magenta, off[2], side, mid))
        bad = 1
sys.exit(bad)
PY
      then
         echo "jgr_disc: Widescreen: $(basename "$SCENE"): a picture not the shape's, a texture not there or its sides left out"
         GOOD=0
      fi
   done
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: Widescreen: every shape's picture its width, its sides drawn, no texture missing ($(echo $SCENES | wc -w) scenes)"
   else
      FAIL=1
   fi
   # A block the camera's block does not name, behind a wall: Benten-cho's
   # railway (PDC_JGR_AREA, a state saved there with the option off, at
   # the edge of a block whose list does not name the buildings beyond
   # the wall). Twice as far, at 120 with Code Optimizations, they are
   # drawn: a twentieth of the picture changes, where the option off and
   # "no LOD pop-in" alone change nothing.
   if [ -n "$PDC_JGR_AREA" ]; then
      for VALUE in disabled 2x nolod; do
         GLF_DIR="$WORK/sys" GLF_STATE="$PDC_JGR_AREA" "$WORK/gl_frames" "$CORE" "$PDC_JGR_DISC" \
            "$WORK/area_$VALUE.raw" 5 reicast_patch_jgr_fps_unlock=120 reicast_patch_jgr_code_opt=enabled \
            reicast_patch_jgr_gfx=$VALUE >/dev/null 2>&1
      done
      if python3 - "$WORK/area_disabled.raw" "$WORK/area_2x.raw" "$WORK/area_nolod.raw" <<'PY'
import struct, sys
def px(path):
    data = open(path, 'rb').read()
    w, h = struct.unpack_from('<II', data, 8)
    return data[16:16 + w * h * 4], w * h
def changed(a, b):
    return sum(1 for i in range(0, len(a), 4)
               if abs(a[i] - b[i]) + abs(a[i + 1] - b[i + 1]) + abs(a[i + 2] - b[i + 2]) > 24)
off, n = px(sys.argv[1])
far = changed(off, px(sys.argv[2])[0])
lod = changed(off, px(sys.argv[3])[0])
print('jgr_disc: Graphics Enhancements: the railway: %d pixels of %d drawn beyond the wall, %d with no LOD pop-in alone' % (far, n, lod))
sys.exit(0 if far * 20 >= n and lod == 0 else 1)
PY
      then :; else
         echo "jgr_disc: Graphics Enhancements: the blocks beyond the camera's block's list are not drawn"
         FAIL=1
      fi
   else
      echo "jgr_disc: Graphics Enhancements: no state of the railway (PDC_JGR_AREA), skipped"
   fi
   # Nothing hanging in the sky: walking ahead from the railway and the
   # states in PDC_JGR_WALKS, pictures after 10 and 1570 frames with the
   # option off and at "2x draw distance + no LOD pop-in" (the same
   # moments: the option writes nothing of the game's); the pixels the
   # option draws over the sky with the sky right below them
   # (tools/patch/jgr_float.py) at most 500 a walk. (Shibuya-cho's
   # elevated road, blocks 54, 56 and 58 seen from the highway of state
   # 50, hung there; it was 23,071 over 30 of that walk's pictures.)
   GOOD=1
   for SCENE in $PDC_JGR_AREA $PDC_JGR_WALKS; do
      HUNG_=0
      for AT_ in 10 1570; do
         for VALUE in disabled 2x_nolod; do
            GLF_STICK=0:-32767 GLF_DIR="$WORK/sys" GLF_STATE="$SCENE" "$WORK/gl_frames" "$CORE" "$PDC_JGR_DISC" \
               "$WORK/hung_$VALUE.raw" $AT_ reicast_patch_jgr_gfx=$VALUE >/dev/null 2>&1 || true
         done
         N_=$(python3 "$ROOT/tools/patch/jgr_float.py" "$WORK/hung_disabled.raw" "$WORK/hung_2x_nolod.raw" | cut -d' ' -f1)
         HUNG_=$((HUNG_ + ${N_:-100000}))
      done
      if [ $HUNG_ -gt 500 ]; then
         echo "jgr_disc: Graphics Enhancements: $(basename "$SCENE"): $HUNG_ pixels drawn hanging in the sky"
         GOOD=0
      fi
   done
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: Graphics Enhancements: nothing drawn hanging in the sky ($(echo $PDC_JGR_AREA $PDC_JGR_WALKS | wc -w) walks)"
   else
      FAIL=1
   fi
else
   echo "jgr_disc: Graphics Enhancements: no EGL, the pictures not looked at"
fi

# Model changes as the camera moves (tools/patch/jgr_models.py: the game
# made to log every model its library draws, and where): the title's own
# play (Shibuya-cho) for a minute, and, held ahead, the states in
# PDC_JGR_AREA and PDC_JGR_WALKS (Benten-cho's railway and streets,
# Shibuya-cho's runs and its elevated highway). With the option off the
# game switches models (the title's play: about 100 in a minute); at "2x
# draw distance + no LOD pop-in" no object may change model, no block
# the camera's block's lists still reach may be left out and drawn again,
# and no block whose models are in view, within twice the distance of
# what the camera's block and its list draw, may be left out and drawn
# later, whatever the lists name (but where the graphics library's buffer
# was short, or the count of extra blocks held for want of room).
MODELS="python3 $ROOT/tools/patch/jgr_models.py"
eval "$($MODELS log)"
# walk STATE VALUE STICK OUT
walk()
{
   GFX=$2 run 1800 off HEADLESS_POKE="$($MODELS poke)" HEADLESS_LOG="$HEADLESS_LOG" \
      HEADLESS_WATCH="$HEADLESS_WATCH" HEADLESS_STICK="$3" HEADLESS_UNDUMP=0:"$1" \
      HEADLESS_RAM=2:"$4.ram" > "$4" 2>/dev/null
}
GOOD=1
walk "$WORK/first.st" disabled "" "$WORK/walk.txt"
OFF_=$($MODELS count "$WORK/walk.txt" | head -n 1)
case "$OFF_" in *" 0 model changes"*|"")
   echo "jgr_disc: Graphics Enhancements: the title's play, the option off: $OFF_ (model changes wanted)"
   GOOD=0;;
esac
for SCENE in "$WORK/first.st" $PDC_JGR_AREA $PDC_JGR_WALKS; do
   STICK_=0:0:-32767:100000
   [ "$SCENE" = "$WORK/first.st" ] && STICK_=
   walk "$SCENE" 2x_nolod "$STICK_" "$WORK/walk.txt"
   if ! $MODELS count "$WORK/walk.txt" --ram "$WORK/walk.txt.ram" --zero > "$WORK/models.txt"; then
      echo "jgr_disc: Graphics Enhancements: $(basename "$SCENE"): $(head -n 1 "$WORK/models.txt")"
      sed -n '2,4p' "$WORK/models.txt"
      GOOD=0
   fi
done
if [ $GOOD = 1 ]; then
   echo "jgr_disc: Graphics Enhancements: no model changes, no block taken away and back, none near left out ($(echo "$WORK/first.st" $PDC_JGR_AREA $PDC_JGR_WALKS | wc -w) walks); off: $OFF_"
else
   FAIL=1
fi

if [ -n "$PDC_JGR_SELECT" ]; then
   GOOD=1
   # (with the option off a step is two vertical blanks; the state's
   # first turn at the other rates steps before it draws)
   for ADDR in 0x8C105D84 0x8C105D88 0x8C105D8C; do
      OFF_=$(run 300 off HEADLESS_UNDUMP=0:"$PDC_JGR_SELECT" HEADLESS_PEEK=$ADDR 2>/dev/null | sed -n 's/^peek [0-9a-f]* = //p')
      for RATE in 60 90 120; do
         AT_=$(run $((RATE * 5)) $RATE HEADLESS_UNDUMP=0:"$PDC_JGR_SELECT" HEADLESS_PEEK=$ADDR 2>/dev/null | sed -n 's/^peek [0-9a-f]* = //p')
         if [ -z "$OFF_" ] || [ "$AT_" != "$OFF_" ]; then
            echo "jgr_disc: character select: the figure's frame at $ADDR after 150 steps is $AT_ at $RATE, $OFF_ with the option off"
            GOOD=0
         fi
      done
   done
   run 309 off HEADLESS_UNDUMP=0:"$PDC_JGR_SELECT" HEADLESS_DUMP=307:"$WORK/a.st" HEADLESS_DUMP2=308:"$WORK/b.st" >/dev/null 2>&1
   cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$WORK/sel_ref.st"
   for RATE in 90 120; do
      run $((RATE * 5 + 1)) $RATE HEADLESS_UNDUMP=0:"$PDC_JGR_SELECT" HEADLESS_DUMP=$((RATE * 5)):"$WORK/sel.st" >/dev/null 2>&1
      off_from "$WORK/sel.st" "$WORK/sel_off.st"
      if ! $WORDS same "$WORK/sel_off.st" "$WORK/sel_ref.st"; then
         echo "jgr_disc: character select: at $RATE the game is not the option off's after 150 steps"
         GOOD=0
      fi
   done
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: character select: the figures' frames and the game are the option off's at every rate"
   else
      FAIL=1
   fi
else
   echo "jgr_disc: character select: no state (PDC_JGR_SELECT), skipped"
fi

if [ -n "$PDC_JGR_REPLAY" ]; then
   GOOD=1
   if [ -x "$WORK/gl_frames" ] || "${CC:-cc}" -O1 -rdynamic -o "$WORK/gl_frames" "$ROOT/tools/gl/gl_frames.c" -lEGL -lGL -ldl 2>/dev/null; then
      for RATE in 60 90 120; do
         SAME_=$(GLF_EVERY=1 GLF_DIR="$WORK/sys" GLF_STATE="$PDC_JGR_REPLAY" "$WORK/gl_frames" "$CORE" "$PDC_JGR_DISC" \
               "$WORK/replay.raw" $((RATE * 3 / 2)) reicast_patch_jgr_fps_unlock=$RATE 2>/dev/null \
            | awk -v from=$((RATE / 15)) '/^frame/ { n++; if (n > from && $4 == last) same++; last = $4 } END { print n + 0, same + 0 }')
         if [ "${SAME_%% *}" != $((RATE * 3 / 2)) ] || [ "${SAME_#* }" != 0 ]; then
            echo "jgr_disc: replay: at $RATE, of $((RATE * 3 / 2)) pictures (frames, the same as the one before): $SAME_"
            GOOD=0
         fi
      done
   else
      echo "jgr_disc: replay: no EGL, its pictures not looked at"
   fi
   run 99 off HEADLESS_UNDUMP=0:"$PDC_JGR_REPLAY" HEADLESS_DUMP=97:"$WORK/a.st" HEADLESS_DUMP2=98:"$WORK/b.st" >/dev/null 2>&1
   cp "$($WORDS pick "$WORK/a.st" "$WORK/b.st")" "$WORK/replay_ref.st"
   for RATE in 90 120; do
      run $((RATE * 3 / 2 + 1)) $RATE HEADLESS_UNDUMP=0:"$PDC_JGR_REPLAY" HEADLESS_DUMP=$((RATE * 3 / 2)):"$WORK/replay.st" >/dev/null 2>&1
      off_from "$WORK/replay.st" "$WORK/replay_off.st"
      if ! $WORDS same "$WORK/replay_off.st" "$WORK/replay_ref.st"; then
         echo "jgr_disc: replay: at $RATE the game is not the option off's after 45 steps"
         GOOD=0
      fi
   done
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: replay: every picture between two steps moved, the game the option off's"
   else
      FAIL=1
   fi
else
   echo "jgr_disc: replay: no state (PDC_JGR_REPLAY), skipped"
fi

# Text the logic draws (with PDC_JGR_TEXT, a state at the garage's SAVE?
# YES NO, saved with Expansion RAM Enhancements: the maintainer's 97).
# With EGL, at 60, 90 and 120 every picture from the fifth frame on is
# one of the option off's own (black three in four at 120 before).
if [ -n "$PDC_JGR_TEXT" ]; then
   GOOD=1
   if [ -x "$WORK/gl_frames" ] || "${CC:-cc}" -O1 -rdynamic -o "$WORK/gl_frames" "$ROOT/tools/gl/gl_frames.c" -lEGL -lGL -ldl 2>/dev/null; then
      for RATE in off 60 90 120; do
         case $RATE in off) OPT_=disabled;; *) OPT_=$RATE;; esac
         GLF_EVERY=1 GLF_DIR="$WORK/sys" GLF_STATE="$PDC_JGR_TEXT" "$WORK/gl_frames" "$CORE" "$PDC_JGR_DISC" \
               "$WORK/text.raw" 40 reicast_patch_jgr_fps_unlock=$OPT_ reicast_patch_jgr_xram=enabled 2>/dev/null \
            | awk '/^frame/ && $2 >= 4 { print $4 }' | sort -u > "$WORK/text_$RATE.txt"
         if [ $RATE != off ] && [ -n "$(comm -23 "$WORK/text_$RATE.txt" "$WORK/text_off.txt")" ]; then
            echo "jgr_disc: text: at $RATE a picture the option off never shows"
            GOOD=0
         fi
      done
      [ -s "$WORK/text_off.txt" ] || GOOD=0
      [ $GOOD = 1 ] && echo "jgr_disc: text: the logic's text in every picture, as the option off's"
   else
      echo "jgr_disc: text: no EGL, its pictures not looked at"
   fi
   [ $GOOD = 1 ] || FAIL=1
else
   echo "jgr_disc: text: no state (PDC_JGR_TEXT), skipped"
fi

# A cut of the camera (with PDC_JGR_CUT, the maintainer's state 94, the
# title's opening, saved with Expansion RAM Enhancements: its camera's eye
# at 0x8C41A670 is cut at 10.9 s and its x went on by chance while y and
# z jumped). At 90 and 120, in every picture between two steps the eye's
# changed numbers are all moved or all as after the step.
if [ -n "$PDC_JGR_CUT" ]; then
   GOOD=1
   for RATE in 90 120; do
      BAD_=$(XRAM=enabled run $((RATE * 12)) $RATE HEADLESS_UNDUMP=0:"$PDC_JGR_CUT" \
            HEADLESS_WATCH=0x8C004204,0x8C41A670,0x8C41A674,0x8C41A678 2>/dev/null \
         | awk -v turns=$((RATE / 30)) '/^w / {
               n++; ph[n] = $3; x[n] = $4; y[n] = $5; z[n] = $6 }
            END {
               bad = 0; a = 0
               for (i = 1; i <= n; i++) {
                  if (ph[i] + 0 != turns - 1) continue
                  if (a && i - a == turns)
                     for (j = a + 1; j < i; j++) {
                        m = 0; s = 0
                        if (x[a] != x[i]) { if (x[j] == x[i]) s++; else m++ }
                        if (y[a] != y[i]) { if (y[j] == y[i]) s++; else m++ }
                        if (z[a] != z[i]) { if (z[j] == z[i]) s++; else m++ }
                        if (m && s) bad++
                     }
                  a = i
               }
               print bad + 0 }')
      if [ "$BAD_" != 0 ]; then
         echo "jgr_disc: cut: at $RATE $BAD_ pictures with the eye moved on some axes and not others"
         GOOD=0
      fi
   done
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: cut: the camera's eye moved whole or not at all"
   else
      FAIL=1
   fi
else
   echo "jgr_disc: cut: no state (PDC_JGR_CUT), skipped"
fi

# ---- Expansion RAM Enhancements (reicast_patch_jgr_xram) ----
# The machine with a NAOMI's memory: the pace; the game the option off's
# after the title's own play from power-on (the graphics library's
# polygons in the upper 16 MB, its own allocation kept), word for word
# without the disc cache, and with it at the same step but for the music
# its loads waited for; a state of the
# machine without it loaded and played as without it; a state of the
# machine with it refused by the machine without it; run-ahead; the
# library's opaque list four times as large and at 0xAD000000; the time
# the library measures its pictures take to draw halved (the NAOMI's
# PowerVR2, two ISP cores); and, with Graphics Enhancements from
# power-on through the title's play, the blocks it held back for want of
# room in the list drawn: never short, and never fewer vertices a
# picture than without the option, more in some.
GOOD=1
pace "Expansion RAM" 60 reicast_patch_jgr_xram=enabled
pace "Expansion RAM, 120 and Graphics Enhancements" 120 reicast_patch_jgr_xram=enabled \
   reicast_patch_jgr_fps_unlock=120 reicast_patch_jgr_gfx=2x_nolod
# (GFX and WIDE given: an assignment before a call of a function stays
# set after it in some shells, the dash that runs this one among them)
GFX=disabled WIDE=disabled run 4201 off "$NOW" HEADLESS_DUMP=4200:"$WORK/xram_off.st" >/dev/null 2>&1
# (without the disc cache - the tests' own value, no_cache - nothing
# loads sooner: the game word for word the option off's, at the frame)
XRAM=no_cache GFX=disabled WIDE=disabled run 4201 off "$NOW" HEADLESS_DUMP=4200:"$WORK/xram_strict.st" >/dev/null 2>&1
if ! $WORDS same "$WORK/xram_off.st" "$WORK/xram_strict.st"; then
   echo "jgr_disc: Expansion RAM: the title's play is not the option off's game"
   GOOD=0
fi
XRAM=enabled GFX=disabled WIDE=disabled run 4201 off "$NOW" HEADLESS_DUMP=4200:"$WORK/xram_first.st" \
   HEADLESS_PEEK=0x8C32DBBC >"$WORK/xram.out" 2>/dev/null
# (with it, power-on's repeated reads are served from what is kept, and
# what goes on while the game waits for them goes on less: the music's
# order, drawn with the random numbers while it waits, and the music's
# place. The game at the same step of the title's play, its heap and the
# rest of its words, is the option off's)
for X in disabled enabled; do
   # (each with the system's files as given: what earlier runs left in the
   # memory cards and the flash is not this comparison's)
   rm -rf "$WORK/sys_$X"
   mkdir -p "$WORK/sys_$X"
   cp -r "$PDC_SYSTEM_DIR"/. "$WORK/sys_$X/"
   XRAM=$X GFX=disabled WIDE=disabled run 5000 off "$NOW" HEADLESS_DIR="$WORK/sys_$X" HEADLESS_DUMP_WHEN=2000:0x8C2C380C:0x2D0:0xFFFFFFFF:"$WORK/step_$X.st" \
      HEADLESS_PEEK=0x8D8000F0 >"$WORK/step_$X.out" 2>/dev/null
done
SERVED=$(sed -n 's/^peek [0-9a-f]* = //p' "$WORK/step_enabled.out")
if [ "$((0x${SERVED:-0}))" -lt 1 ] || ! $WORDS same_loaded "$WORK/step_disabled.st" "$WORK/step_enabled.st"; then
   echo "jgr_disc: Expansion RAM: the title's play, at the same step, is not the option off's game but for what its loads waited for ($((0x${SERVED:-0})) reads served)"
   GOOD=0
fi
if ! grep -q '^peek 8c32dbbc = ad000000' "$WORK/xram.out"; then
   echo "jgr_disc: Expansion RAM: the opaque polygons are not in the upper 16 MB"
   GOOD=0
fi
run 301 off HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=300:"$WORK/xo.st" >/dev/null 2>&1
XRAM=enabled run 301 off HEADLESS_UNDUMP=0:"$WORK/first.st" HEADLESS_DUMP=300:"$WORK/xn.st" >"$WORK/xram.out" 2>/dev/null
if ! grep -q '^state loaded' "$WORK/xram.out" || ! $WORDS same "$WORK/xo.st" "$WORK/xn.st"; then
   echo "jgr_disc: Expansion RAM: a state of the machine without it does not play as without it"
   GOOD=0
fi
run 10 off HEADLESS_UNDUMP=0:"$WORK/xram_first.st" >"$WORK/xram.out" 2>/dev/null
if ! grep -q '^state refused' "$WORK/xram.out"; then
   echo "jgr_disc: Expansion RAM: a state of the machine with it is not refused without it"
   GOOD=0
fi
N=240
XRAM=enabled GFX=2x_nolod run $((N + 2)) 120 HEADLESS_UNDUMP=0:"$WORK/xram_first.st" \
   HEADLESS_DUMP=$N:"$WORK/x.st" HEADLESS_DUMP2=$((N + 1)):"$WORK/xplain.st" >/dev/null 2>&1
if ! XRAM=enabled GFX=2x_nolod run $((N + 2)) 120 HEADLESS_UNDUMP=0:"$WORK/xram_first.st" HEADLESS_AHEAD=1 \
      HEADLESS_DUMP2=$((N + 1)):"$WORK/xahead.st" >/dev/null 2>"$WORK/ahead.log" \
      || ! $WORDS same "$WORK/xplain.st" "$WORK/xahead.st"; then
   echo "jgr_disc: Expansion RAM: run-ahead is not the plain run's game"
   GOOD=0
fi
# the library's last measure of a picture's drawing, without and with
D0=$(run 4200 off "$NOW" HEADLESS_PEEK=0x8C32DD88 2>/dev/null | sed -n 's/^peek [0-9a-f]* = //p')
D1=$(XRAM=enabled run 4200 off "$NOW" HEADLESS_PEEK=0x8C32DD88 2>/dev/null | sed -n 's/^peek [0-9a-f]* = //p')
D0=$((0x${D0:-0} & 0xFFFF)); D1=$((0x${D1:-0} & 0xFFFF))
if [ "$D0" -gt 0 ] && [ $((D1 * 200)) -ge $((D0 * 99)) ] && [ $((D1 * 200)) -le $((D0 * 101)) ]; then
   echo "jgr_disc: Expansion RAM: a picture draws in $D1 of the library's units, $D0 without"
else
   echo "jgr_disc: Expansion RAM: a picture draws in $D1 of the library's units, half of $D0 wanted"
   GOOD=0
fi
# the title's play with Graphics Enhancements, without and with
# (the polygons' room alone: the disc cache would have the title's play
# go its own way, as above)
for X in disabled no_cache; do
   XRAM=$X GFX=2x_nolod WIDE=disabled run 24000 off "$NOW" HEADLESS_DRAWN=1 HEADLESS_PEEK=0x8C172820 >"$WORK/blocks_$X.out" 2>/dev/null
done
if ! python3 - "$WORK/blocks_disabled.out" "$WORK/blocks_no_cache.out" <<'PY'
import sys
def drawn(path):
    out, short = {}, None
    for line in open(path):
        p = line.split()
        if p[0] == 'drawn':
            out[int(p[1])] = int(p[2])
        elif p[0] == 'peek':
            short = int(p[3], 16)
    return out, short
a, sa = drawn(sys.argv[1])
b, sb = drawn(sys.argv[2])
fewer = sum(1 for f in a if f in b and b[f] < a[f])
more = [b[f] - a[f] for f in a if f in b and b[f] > a[f]]
print('jgr_disc: Expansion RAM: Graphics Enhancements short of room %s times without, %s with; '
      '%d pictures with more vertices (up to %d more), %d with fewer'
      % (sa, sb, len(more), max(more or [0]), fewer))
sys.exit(0 if sb == 0 and fewer == 0 and more and sa else 1)
PY
then
   GOOD=0
fi
if [ $GOOD = 1 ]; then
   echo "jgr_disc: Expansion RAM: the game the option off's, states across the memory sizes, run-ahead, the room"
else
   FAIL=1
fi

# The disc cache (with PDC_JGR_GARAGE, a state of the garage's map with
# the option off, A taking it to Benten-cho's first stage, as the
# maintainer's state 4; skipped without it). A stage from the map, played,
# left for the garage and the next stage started (Kogane-cho's), twice:
# each part from a state saved at the event that ended the one before
# (the level's clock set), the presses so many frames after it. With the
# option the first stage loads in as many frames as without, and the game
# is the option off's (nothing was kept to be served yet); leaving the
# second time, the garage and the stage the game loaded before are served
# from what was kept: some hundreds of frames sooner, under 1000 sectors
# of files read from the disc (some 7500 without) and none by the core.
# Run-ahead in that load, and a state saved in it loaded by a new
# process, as ever.
if [ -n "$PDC_JGR_GARAGE" ]; then
   GOOD=1
   mash()
   {
      M_=""; F_=$1
      while [ "$F_" -le "$2" ]; do M_="$M_,$F_:0:4"; F_=$((F_ + 20)); done
      echo "${M_#,}"
   }
   LEAVE="$(mash 0 600),700:3:6,900:3:6,930:7:6,960:0:6,1020:7:6,1050:0:6,$(mash 1080 3600)"
   # trip X: the three parts with the option at X; their frames in $WORK/trip_X
   trip()
   {
      env HEADLESS_DIR="$WORK/sys" LD_LIBRARY_PATH="$WORK" HEADLESS_UNDUMP=0:"$PDC_JGR_GARAGE" \
         HEADLESS_PRESS="$(mash 30 1200)" HEADLESS_DUMP_WHEN=0:0x8C2E2E18:0x5DC0:0xFFFF:"$WORK/t_$1_a.st" \
         "$WORK/headless" "$CORE" "$PDC_JGR_DISC" 1300 reicast_patch_jgr_xram=$1 2>/dev/null \
         | sed -n 's/^state saved before frame //p' > "$WORK/trip_$1"
      for P_ in b c; do
         IN_=$([ $P_ = b ] && echo a || echo b)
         env HEADLESS_DIR="$WORK/sys" LD_LIBRARY_PATH="$WORK" HEADLESS_UNDUMP=0:"$WORK/t_$1_$IN_.st" \
            HEADLESS_PRESS="$LEAVE" HEADLESS_DUMP_WHEN=1100:0x8C2E2E18:0x4650:0xFFFF:"$WORK/t_$1_$P_.st" \
            HEADLESS_RAM=0:"$WORK/r_$1_${P_}0.ram",3699:"$WORK/r_$1_${P_}1.ram" \
            "$WORK/headless" "$CORE" "$PDC_JGR_DISC" 3700 reicast_patch_jgr_xram=$1 2>/dev/null \
            | sed -n 's/^state saved before frame //p' >> "$WORK/trip_$1"
      done
   }
   trip disabled
   trip enabled
   set -- $(cat "$WORK/trip_disabled") x x x
   A0=$1; B0=$2; C0=$3
   set -- $(cat "$WORK/trip_enabled") x x x
   A1=$1; B1=$2; C1=$3
   echo "jgr_disc: disc cache: the first stage $A0 and $A1 frames, leaving it for the next $B0 and $B1, leaving that again $C0 and $C1 (without and with)"
   if [ "$A0" != "$A1" ] || ! $WORDS same "$WORK/t_disabled_a.st" "$WORK/t_enabled_a.st"; then
      echo "jgr_disc: disc cache: the first load is not the option off's"
      GOOD=0
   fi
   case "$B0$B1$C0$C1" in *x*) GOOD=0;; esac
   if [ "$GOOD" = 1 ] && { [ "$B1" -gt "$B0" ] || [ $((C1 + 300)) -gt "$C0" ]; }; then
      echo "jgr_disc: disc cache: a load the game made before is not some hundreds of frames sooner"
      GOOD=0
   fi
   # the sectors the game had the drive read (the files', the music's) in
   # each departure with the option: the second, the garage and the stage
   # the game loaded before, not read again
   if ! python3 - "$WORK"/r_enabled_b0.ram "$WORK"/r_enabled_b1.ram "$WORK"/r_enabled_c0.ram "$WORK"/r_enabled_c1.ram <<'PY'
import struct, sys
def word(path, a):
    with open(path, 'rb') as f:
        f.seek(a & 0x1FFFFFF)
        return struct.unpack('<I', f.read(4))[0]
DISC = 0x8D80F000
def read(a, b):
    bios = word(b, DISC + 32) - word(a, DISC + 32)
    music = word(b, DISC + 44) - word(a, DISC + 44)
    return bios - music, music, word(b, DISC + 28) - word(a, DISC + 28)
b, c = read(sys.argv[1], sys.argv[2]), read(sys.argv[3], sys.argv[4])
print('jgr_disc: disc cache: sectors read leaving the first stage: %d of files, %d of music, %d by the core; '
      'leaving the second: %d, %d, %d' % (b + c))
sys.exit(0 if c[0] < 1000 and c[2] == 0 else 1)
PY
   then
      echo "jgr_disc: disc cache: the second departure read the files again"
      GOOD=0
   fi
   rm -f "$WORK"/r_*.ram
   # run-ahead from the second departure on, through the load served from what is kept
   if ! env HEADLESS_DIR="$WORK/sys" LD_LIBRARY_PATH="$WORK" HEADLESS_UNDUMP=0:"$WORK/t_enabled_b.st" \
         HEADLESS_PRESS="$LEAVE" HEADLESS_AHEAD=1040 HEADLESS_AHEAD_PRESS=same \
         "$WORK/headless" "$CORE" "$PDC_JGR_DISC" 1400 reicast_patch_jgr_xram=enabled >/dev/null 2>"$WORK/ahead.log"; then
      echo "jgr_disc: disc cache: run-ahead: $(grep -m 1 'not the frame it was' "$WORK/ahead.log")"
      GOOD=0
   fi
   # a state saved in that load, loaded by a new process
   env HEADLESS_DIR="$WORK/sys" LD_LIBRARY_PATH="$WORK" HEADLESS_UNDUMP=0:"$WORK/t_enabled_b.st" \
      HEADLESS_PRESS="$LEAVE" HEADLESS_DUMP=1200:"$WORK/mid.st" HEADLESS_DUMP2=1500:"$WORK/end1.st" \
      "$WORK/headless" "$CORE" "$PDC_JGR_DISC" 1501 reicast_patch_jgr_xram=enabled >/dev/null 2>&1
   LATER=$(echo "$LEAVE" | tr ',' '\n' | awk -F: '$1 + $3 > 1200 { f = $1 - 1200; n = $3; if (f < 0) { n += f; f = 0 } printf "%s%d:%s:%d", s, f, $2, n; s = "," }')
   env HEADLESS_DIR="$WORK/sys" LD_LIBRARY_PATH="$WORK" HEADLESS_UNDUMP=0:"$WORK/mid.st" HEADLESS_PRESS="$LATER" \
      HEADLESS_DUMP=300:"$WORK/end2.st" "$WORK/headless" "$CORE" "$PDC_JGR_DISC" 301 reicast_patch_jgr_xram=enabled >/dev/null 2>&1
   if ! cmp -s "$WORK/end1.st" "$WORK/end2.st"; then
      echo "jgr_disc: disc cache: a state saved in a load loaded in a new process does not run as the process that saved it"
      GOOD=0
   fi
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: disc cache: the first load the option off's, a load made before $((C0 - C1)) frames sooner, run-ahead and states in it"
   else
      FAIL=1
   fi
else
   echo "jgr_disc: disc cache: no state of the garage's map (PDC_JGR_GARAGE), skipped"
fi

# A city's sections kept (Expansion RAM Enhancements; with
# PDC_JGR_SECTIONS, a state on Benten-cho's railway where the game has one
# section of the city in and the buildings beyond the wall are of the
# other - the maintainer's state 80; skipped without it). Held ahead 900
# frames with the option and Graphics Enhancements, against the tests' own
# value no_sections (the option without their drawing: their units kept
# and served all the same): the disc's directory read, the city's units
# read once (the core's reads no more than their sectors, the directory's
# and the archives' tables) and the section not in set; the walk, from
# two seconds on (the units read), with no model changes, no block taken
# away and back and none near left out, and more objects a picture (the
# buildings); the game at a step its turn is over word for word the
# game's without them but for the library's matrix stack; once the game
# has loaded that section itself, every entry it made for a texture the
# kept one's (the texture, its size and format; the copy's data the
# same); run-ahead through the game's swap; a state saved in it loaded by
# a new process runs as the process that saved it.
if [ -n "$PDC_JGR_SECTIONS" ]; then
   GOOD=1
   AHEAD_=0:0:-32767:100000
   # (the walk from the state two seconds on, standing: the units read
   # by then, as they are when a stage has been loaded)
   XRAM=enabled GFX=2x_nolod run 121 off HEADLESS_UNDUMP=0:"$PDC_JGR_SECTIONS" \
      HEADLESS_DUMP=120:"$WORK/sec_in.st" >/dev/null 2>&1
   for X in enabled no_sections; do
      XRAM=$X GFX=2x_nolod run 900 off HEADLESS_POKE="$($MODELS poke)" HEADLESS_LOG="$HEADLESS_LOG" \
         HEADLESS_WATCH="$HEADLESS_WATCH" HEADLESS_STICK="$AHEAD_" HEADLESS_UNDUMP=0:"$WORK/sec_in.st" \
         HEADLESS_RAM=2:"$WORK/sec_$X.txt.ram" > "$WORK/sec_$X.txt" 2>/dev/null
      XRAM=$X GFX=2x_nolod run 903 off HEADLESS_STICK="$AHEAD_" HEADLESS_UNDUMP=0:"$PDC_JGR_SECTIONS" \
         HEADLESS_DUMP=900:"$WORK/sec_${X}_a.st" HEADLESS_DUMP2=901:"$WORK/sec_${X}_b.st" \
         HEADLESS_RAM=30:"$WORK/sec_${X}_30.ram",300:"$WORK/sec_${X}_300.ram" >/dev/null 2>&1
   done
   if ! $MODELS count "$WORK/sec_enabled.txt" --ram "$WORK/sec_enabled.txt.ram" --zero > "$WORK/models.txt"; then
      echo "jgr_disc: sections: the walk: $(head -n 1 "$WORK/models.txt")"
      GOOD=0
   fi
   ON_=$($MODELS count "$WORK/sec_enabled.txt" | head -n 1 | sed -n 's/.*, \([0-9]*\) objects a picture.*/\1/p')
   OUT_=$($MODELS count "$WORK/sec_no_sections.txt" | head -n 1 | sed -n 's/.*, \([0-9]*\) objects a picture.*/\1/p')
   if [ "${ON_:-0}" -le "${OUT_:-0}" ]; then
      echo "jgr_disc: sections: ${ON_:-?} objects a picture with them, ${OUT_:-?} without"
      GOOD=0
   fi
   A_=$($WORDS pick "$WORK/sec_enabled_a.st" "$WORK/sec_enabled_b.st" || true)
   B_=$($WORDS pick "$WORK/sec_no_sections_a.st" "$WORK/sec_no_sections_b.st" || true)
   if [ -z "$A_" ] || [ -z "$B_" ] || [ "$($WORDS step "$A_")" != "$($WORDS step "$B_")" ] \
         || ! $WORDS same_drawn "$A_" "$B_"; then
      echo "jgr_disc: sections: the game is not the game without them"
      GOOD=0
   fi
   if ! python3 - "$WORK/sec_enabled_30.ram" "$WORK/sec_enabled_300.ram" <<'PY'
import struct, sys
HEAD, ENTRY, DISC = 0x8D808800, 0x8D809000, 0x8D80F000
def ram(path):
    return open(path, 'rb').read()
def word(d, a):
    return struct.unpack_from('<I', d, a & 0x1FFFFFF)[0]
later = ram(sys.argv[2])
# (the disc's directory read, Benten-cho's units kept and the section not
# in set; the core's reads of the disc no more than the units' sectors,
# the directory's and the archives' tables: each read once)
units = word(later, HEAD + 4) if word(later, HEAD) == 0x4A475255 else 0
city = [HEAD + 64 + 64 * u for u in range(min(units, 24)) if word(later, HEAD + 64 + 64 * u + 16) == 2]
kept = sum(word(later, p + 28) for p in city if word(later, p + 40) == 2)
ok = word(later, DISC) == 0x4A475244 and word(later, DISC + 4) == 4 and city \
    and all(word(later, p + 40) == 2 for p in city) and word(later, HEAD + 20) != 0 \
    and word(later, DISC + 28) <= kept + 64
# (the units the registry has later: the game's entries for their textures)
active = set(word(later, 0x8C2C2A44 + 12 * i + 4) for i in range(20) if word(later, 0x8C2C2A44 + 12 * i + 8))
same = differ = 0
for p in city:
    if word(later, p) not in active:
        continue
    pair, e = word(later, p), word(later, p + 44)
    while word(later, pair) and e < word(later, p + 44) + word(later, p + 48):
        d = word(later, pair)
        if word(later, d):
            slot = word(later, word(later, d)) + 12 * word(later, d + 4) + 8
            g = [word(later, word(later, slot) + 4 * k) for k in range(17)]
            o = [word(later, ENTRY + 68 * e + 4 * k) for k in range(17)]
            if g[:3] == o[:3] and g[3] >> 21 == o[3] >> 21 and g[6] >> 16 == o[6] >> 16 and g[9:12] == o[9:12]:
                same += 1
            else:
                differ += 1
        pair += 8
        e += 1
print('jgr_disc: sections: the units read %s (%d sectors read, %d kept); the game\'s entries of a section it loaded: %d the kept ones, %d not'
      % ('once and set' if ok else 'NOT', word(later, DISC + 28), kept, same, differ))
sys.exit(0 if ok and same and not differ else 1)
PY
   then
      GOOD=0
   fi
   if ! XRAM=enabled GFX=2x_nolod run 260 off HEADLESS_STICK="$AHEAD_" HEADLESS_UNDUMP=0:"$PDC_JGR_SECTIONS" \
         HEADLESS_AHEAD=1 >/dev/null 2>"$WORK/ahead.log"; then
      echo "jgr_disc: sections: run-ahead: $(grep -m 1 'not the frame it was' "$WORK/ahead.log")"
      GOOD=0
   fi
   XRAM=enabled GFX=2x_nolod run 401 off HEADLESS_STICK="$AHEAD_" HEADLESS_UNDUMP=0:"$PDC_JGR_SECTIONS" \
      HEADLESS_DUMP=100:"$WORK/sec_mid.st" HEADLESS_DUMP2=400:"$WORK/sec_end1.st" >/dev/null 2>&1
   XRAM=enabled GFX=2x_nolod run 301 off HEADLESS_STICK="$AHEAD_" HEADLESS_UNDUMP=0:"$WORK/sec_mid.st" \
      HEADLESS_DUMP=300:"$WORK/sec_end2.st" >/dev/null 2>&1
   if ! cmp -s "$WORK/sec_end1.st" "$WORK/sec_end2.st"; then
      echo "jgr_disc: sections: a state saved in the swap loaded in a new process does not run as the process that saved it"
      GOOD=0
   fi
   if [ $GOOD = 1 ]; then
      echo "jgr_disc: sections: the far section drawn ($ON_ objects a picture, $OUT_ without), the game the game without them, run-ahead and states"
   else
      FAIL=1
   fi
else
   echo "jgr_disc: sections: no state on Benten-cho's railway (PDC_JGR_SECTIONS), skipped"
fi

# ---- Fast I/O Enhancements (reicast_patch_jgr_fast_io) ----
# (docs/patch-jgr.md, "Fast I/O Enhancements") The pace with it, alone and
# at 120 with everything else. From power-on to the title's play: with
# the tests' own value "verify" (each read made at once and then by the
# drive as well, the two compared when the drive has done) no read differs
# from the drive's, the title's play begins at the frame it does with the
# option off, and all of main memory there is the option off's word for
# word but for the option's own words; with the option the title's play
# begins sooner.
# Under a loading screen a read is ended in the call (CRI's servers'
# steps called there): the title's and the stage's loads count them, the
# stage comes in at most half the option off's frames, the game's words
# at the stage's start are the option off's but for what time moves (the
# title's own play draws its random numbers by how long the loads were,
# so it is not compared), and the sound of the eight seconds after the
# stage's start comes within 50 ms of where it does with the option off
# (tools/patch/jgr_sound.py).
# With PDC_JGR_GARAGE (the character select, A taking it to Benten-cho's
# first stage): the stage's load, and from where it ends the stage left
# for the garage, the map, the character select and Kogane-cho's stage.
# With "verify" each ends at the option off's frame with all of main
# memory the option off's, every read the drive's bytes; with the option
# each ends sooner (the first some 200 frames, the trip some 350), by 20
# and more reads done at once, and after the stage's load the game's
# variables and heap are the option off's but for the few words the time
# a load takes moves (its random numbers, the figures' animations: as
# many differ between two loads with the option off begun seven frames
# apart). Run-ahead through
# the loading screen, every frame's state compared; a state saved in the
# loading screen loaded by a new process runs as the process that saved
# it; one saved there with the option on and loaded with it off, and one
# saved with it off and loaded with it on, goes on to the stage, with the
# game's words as near the option off's.
GOOD=1
pace "Fast I/O" 60 reicast_patch_jgr_fast_io=enabled
pace "Fast I/O, 120, Widescreen 32:9, Graphics Enhancements and Code Optimizations" 120 \
   reicast_patch_jgr_fast_io=enabled reicast_patch_jgr_fps_unlock=120 \
   reicast_patch_jgr_widescreen=32:9 reicast_patch_jgr_gfx=2x_nolod reicast_patch_jgr_code_opt=enabled
# fio VALUE FRAMES [VAR=value ...]: the disc with the option at VALUE
fio()
{
   V_=$1; FRAMES_=$2; shift 2
   env HEADLESS_DIR="$WORK/sys" LD_LIBRARY_PATH="$WORK" "$NOW" "$@" \
      "$WORK/headless" "$CORE" "$PDC_JGR_DISC" "$FRAMES_" reicast_patch_jgr_fast_io=$V_
}
# counts FILE.ram: the option's counts in main memory - reads done at
# once, reads compared with the drive's, those that differed
counts()
{
   python3 - "$1" <<'PY'
import struct, sys
ram = open(sys.argv[1], 'rb').read()
head = struct.unpack_from('<13I', ram, 0x171000)
print('%d %d %d %d' % ((head[1], head[5], head[6], head[12]) if head[0] == 0x4A475246 else (0, 0, 0, 0)))
PY
}
for X in disabled verify enabled; do
   fio $X 3300 HEADLESS_DUMP_WHEN=0:0x8C2E2E18:0x7512:0xFFFF:"$WORK/fio_boot_$X.st" \
      HEADLESS_RAM=3299:"$WORK/fio_boot_$X.ram" 2>/dev/null \
      | sed -n 's/^state saved before frame //p' > "$WORK/fio_boot_$X"
done
B0=$(cat "$WORK/fio_boot_disabled"); B1=$(cat "$WORK/fio_boot_verify"); B2=$(cat "$WORK/fio_boot_enabled")
set -- $(counts "$WORK/fio_boot_verify.ram"); CHECKED=$2; WRONG=$3
set -- $(counts "$WORK/fio_boot_enabled.ram"); DONE=$1; ENDED=$4
echo "jgr_disc: Fast I/O: power-on to the title's play ${B0:-?} frames, ${B2:-?} with it ($DONE reads at once, $ENDED ended in the call); $CHECKED reads compared with the drive's, $WRONG not the same"
if [ -z "$B0" ] || [ "$B0" != "$B1" ] || [ "$CHECKED" -lt 20 ] || [ "$WRONG" != 0 ] \
      || ! $WORDS same_ram "$WORK/fio_boot_disabled.st" "$WORK/fio_boot_verify.st"; then
   echo "jgr_disc: Fast I/O: from power-on, a read made at once is not the drive's read"
   GOOD=0
fi
if [ -z "$B2" ] || [ "$DONE" -lt 20 ] || [ "$ENDED" -lt 5 ] || [ $((B2 + 140)) -gt "${B0:-0}" ]; then
   echo "jgr_disc: Fast I/O: the title's play does not begin sooner"
   GOOD=0
fi
rm -f "$WORK"/fio_boot_*
if [ -n "$PDC_JGR_GARAGE" ]; then
   mash()
   {
      M_=""; F_=$1
      while [ "$F_" -le "$2" ]; do M_="$M_,$F_:0:4"; F_=$((F_ + 20)); done
      echo "${M_#,}"
   }
   LEAVE="$(mash 0 600),700:3:6,900:3:6,930:7:6,960:0:6,1020:7:6,1050:0:6,$(mash 1080 3600)"
   # trip X: the stage's load and the trip from where it ends, with the
   # option at X; their frames in $WORK/fio_X
   trip()
   {
      fio $1 900 HEADLESS_UNDUMP=0:"$PDC_JGR_GARAGE" HEADLESS_PRESS="$(mash 30 1200)" \
         HEADLESS_DUMP_WHEN=0:0x8C2E2E18:0x5DC0:0xFFFF:"$WORK/fio_$1_a.st" HEADLESS_RAM=899:"$WORK/fio_$1_a.ram" \
         2>/dev/null | sed -n 's/^state saved before frame //p' > "$WORK/fio_$1"
      # (from the option off's stage, so that the trips begin as one)
      fio $1 2400 HEADLESS_UNDUMP=0:"$WORK/fio_disabled_a.st" HEADLESS_PRESS="$LEAVE" \
         HEADLESS_DUMP_WHEN=1100:0x8C2E2E18:0x4650:0xFFFF:"$WORK/fio_$1_b.st" HEADLESS_RAM=2399:"$WORK/fio_$1_b.ram" \
         2>/dev/null | sed -n 's/^state saved before frame //p' >> "$WORK/fio_$1"
   }
   trip disabled
   trip verify
   trip enabled
   set -- $(cat "$WORK/fio_disabled") x x; A0=$1; T0=$2
   set -- $(cat "$WORK/fio_verify") x x; A1=$1; T1=$2
   set -- $(cat "$WORK/fio_enabled") x x; A2=$1; T2=$2
   set -- $(counts "$WORK/fio_verify_a.ram"); CA=$2; WA=$3
   set -- $(counts "$WORK/fio_verify_b.ram"); CB=$2; WB=$3
   set -- $(counts "$WORK/fio_enabled_a.ram"); DA=$1; EA=$4
   set -- $(counts "$WORK/fio_enabled_b.ram"); DB=$1; EB=$4
   echo "jgr_disc: Fast I/O: the stage's load $A0 frames and $A2 with it ($DA reads at once, $EA ended in the call), the trip to the next $T0 and $T2 ($DB, $EB); $((CA + CB)) reads compared with the drive's, $((WA + WB)) not the same"
   case "$A0$A1$A2$T0$T1$T2" in *x*) echo "jgr_disc: Fast I/O: a load did not end"; GOOD=0; A0=0; A2=0; T0=0; T2=0;; esac
   if [ "$A0" != "$A1" ] || [ "$T0" != "$T1" ] || [ "$CA" -lt 20 ] || [ "$CB" -lt 30 ] || [ "$WA$WB" != 00 ] \
         || ! $WORDS same_ram "$WORK/fio_disabled_a.st" "$WORK/fio_verify_a.st" \
         || ! $WORDS same_ram "$WORK/fio_disabled_b.st" "$WORK/fio_verify_b.st"; then
      echo "jgr_disc: Fast I/O: a read made at once is not the drive's read: memory after a load is not the option off's"
      GOOD=0
   fi
   if [ $((A2 * 2)) -gt "$A0" ] || [ $((T2 + 400)) -gt "$T0" ] || [ "$DA" -lt 20 ] || [ "$DB" -lt 30 ] \
         || [ "$EA" -lt 10 ] || [ "$EB" -lt 15 ]; then
      echo "jgr_disc: Fast I/O: the loads are not sooner"
      GOOD=0
   fi
   # (what the time a load takes moves: a load with the option off begun
   # seven frames later differs in as few words)
   fio disabled 900 HEADLESS_UNDUMP=0:"$PDC_JGR_GARAGE" HEADLESS_PRESS="$(mash 37 1200)" \
      HEADLESS_DUMP_WHEN=0:0x8C2E2E18:0x5DC0:0xFFFF:"$WORK/fio_later_a.st" >/dev/null 2>&1
   # (the stage's load alone: the trip's presses come at their frames, and
   # with the loads sooner they find the garage's menus further on)
   NEAR=$($WORDS near "$WORK/fio_disabled_a.st" "$WORK/fio_enabled_a.st" 48) || GOOD=0
   LATER=$($WORDS near "$WORK/fio_disabled_a.st" "$WORK/fio_later_a.st" 48) || GOOD=0
   echo "jgr_disc: Fast I/O: the game's variables and heap after the stage's load: $NEAR from the option off's (of 880,640; $LATER between two loads with it off)"
   # the sound after the stage's start, against the option off's
   for X in disabled enabled; do
      E_=$([ $X = enabled ] && echo "$A2" || echo "$A0")
      fio $X $((E_ + 520)) HEADLESS_UNDUMP=0:"$PDC_JGR_GARAGE" HEADLESS_PRESS="$(mash 30 60)" \
         HEADLESS_SOUND="$WORK/fio_$X.raw" >/dev/null 2>&1
   done
   set -- $(python3 "$ROOT/tools/patch/jgr_sound.py" "$WORK/fio_disabled.raw" $((A0 + 520)) $((A0 - 1)) \
      "$WORK/fio_enabled.raw" $((A2 + 520)) $((A2 - 1)) 8) 999 0
   echo "jgr_disc: Fast I/O: the sound after the stage's start: $1 ms from the option off's (alike $2)"
   if [ "$1" -lt -50 ] || [ "$1" -gt 50 ] || [ "$(echo "$2" | tr -d .)" -lt 800 ]; then
      echo "jgr_disc: Fast I/O: the sound after the load is not where it is with the option off"
      GOOD=0
   fi
   # run-ahead through the loading screen
   if ! fio enabled 300 HEADLESS_UNDUMP=0:"$PDC_JGR_GARAGE" HEADLESS_PRESS="$(mash 30 1200)" HEADLESS_AHEAD=40 \
         HEADLESS_AHEAD_PRESS=same >/dev/null 2>"$WORK/ahead.log"; then
      echo "jgr_disc: Fast I/O: run-ahead: $(grep -m 1 'not the frame it was' "$WORK/ahead.log")"
      GOOD=0
   fi
   # a state saved in the loading screen, loaded by a new process; and
   # loaded with the option the other way
   LATER=$(mash 30 1200 | tr ',' '\n' | awk -F: '$1 >= 120 { printf "%s%d:%s:%d", s, $1 - 120, $2, $3; s = "," }')
   for X in enabled disabled; do
      fio $X 421 HEADLESS_UNDUMP=0:"$PDC_JGR_GARAGE" HEADLESS_PRESS="$(mash 30 1200)" \
         HEADLESS_DUMP=120:"$WORK/fio_mid_$X.st" HEADLESS_DUMP2=420:"$WORK/fio_end1_$X.st" >/dev/null 2>&1
      fio $X 301 HEADLESS_UNDUMP=0:"$WORK/fio_mid_$X.st" HEADLESS_PRESS="$LATER" \
         HEADLESS_DUMP=300:"$WORK/fio_end2_$X.st" >/dev/null 2>&1
      if ! cmp -s "$WORK/fio_end1_$X.st" "$WORK/fio_end2_$X.st"; then
         echo "jgr_disc: Fast I/O: a state saved in the loading screen ($X) loaded in a new process does not run as the process that saved it"
         GOOD=0
      fi
   done
   for X in enabled disabled; do
      Y=$([ $X = enabled ] && echo disabled || echo enabled)
      E_=$(fio $Y 800 HEADLESS_UNDUMP=0:"$WORK/fio_mid_$X.st" HEADLESS_PRESS="$LATER" \
         HEADLESS_DUMP_WHEN=0:0x8C2E2E18:0x5DC0:0xFFFF:"$WORK/fio_cross_$X.st" 2>/dev/null \
         | sed -n 's/^state saved before frame //p')
      if [ -z "$E_" ] || ! N_=$($WORDS near "$WORK/fio_disabled_a.st" "$WORK/fio_cross_$X.st" 48); then
         echo "jgr_disc: Fast I/O: a state saved in the loading screen with the option $X, loaded with it $Y, does not go on to the option off's stage (${N_:-no stage})"
         GOOD=0
      else
         echo "jgr_disc: Fast I/O: saved in the loading screen with the option $X and loaded with it $Y: the stage $((E_ + 120)) frames from the select, $N_"
      fi
   done
   rm -f "$WORK"/fio_*
else
   echo "jgr_disc: Fast I/O: no state of the character select (PDC_JGR_GARAGE): its loads skipped"
fi
[ $GOOD = 1 ] && echo "jgr_disc: Fast I/O: every read the drive's bytes, the loads sooner, run-ahead and states across the option" || FAIL=1

[ "$FAIL" = 0 ] && echo "jgr_disc: ok"
exit $FAIL
