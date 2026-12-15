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
#
# Then the fight word for word (tools/patch/sc_words.py, which says how):
# from a state saved in that fight, with the timer the game takes its
# randomness from held still and the same pad given to the same steps,
# the game's memory after a step is what it is with the option off, at
# 60, 90 and 120; so it is from a state saved at every vertical blank of
# some steps at 90 and 120 and loaded with the option off or on, and
# what such a state holds is the steps' own memory; and so it is with a
# frontend that runs ahead, each frame run from a state loaded leaving
# the state it left before, the pad it guessed right or wrong; and a
# state saved in the fight and loaded into a core that has not run the
# game goes on as the run that saved it, to the byte, at 90 and 120.
# SC_DISC_QUICK set leaves that part out. That part also holds
# Widescreen: from the fight's state, more is drawn at each wider shape,
# and the fight is the option off's at every shape (sc_words.py wide).
#
# And Fast I/O Enhancements: the loads sooner and what they leave in
# memory the option off's, states saved in the middle of one, a frontend
# that runs ahead through one (tools/patch/sc_fast.py).
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
T=$ROOT/tools/threads
CORE=${1:-$ROOT/parallel_dc_libretro.so}
# (the frontend loads the core by its path as given: one with no
# directory in it is looked for in the system's, and not found)
[ -f "$CORE" ] || { echo "sc_disc: no core at $CORE" >&2; exit 1; }
CORE=$(cd "$(dirname "$CORE")" && pwd)/$(basename "$CORE")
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
PREFIX=$(grep -o 'define CORE_OPTION_NAME "[a-z_]*"' "$ROOT/core/libretro/libretro_core_option_defines.h" | cut -d'"' -f2)
KEY=${PREFIX}_patch_sc_fps_unlock
WIDE_KEY=${PREFIX}_patch_sc_widescreen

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
# The film player the disc runs first (from 0x8C010000, until about 10.6 s
# from power on), five seconds in: its own code and words where FPS
# Unlock's turn goes and the game's own words would be, at every setting.
# Nothing of the title's is written before the game's program is loaded
# (the title's ready()).
for SET in "0" "0 ${PREFIX}_patch_sc_code_opt=enabled" "0 $WIDE_KEY=32:9" "60 $KEY=60" "90 $KEY=90" "120 $KEY=120"; do
   set -- $SET
   HZ=$1; [ "$HZ" = 0 ] && HZ=60
   shift
   W1=$(peek $HZ 5 0x8c010118 "$@"); W2=$(peek $HZ 5 0x8c03144c "$@")
   echo "boot: ${*:-off}: the film player's words at 0x8C010118 and 0x8C03144C: $W1 $W2"
   [ "$W1" = 0xd827d928 ] && [ "$W2" = 0x89f72238 ] \
      || { echo "FAIL: ${*:-off}: the film player's memory written before the game's program is there" >&2; FAIL=1; }
done
# (and with Code Optimizations alone, its traps doing the models' geometry
# and the fighters' motion: the same steps and pictures)
for RATE in 0 code 60 90 120; do
   if [ "$RATE" = 0 ]; then HZ=60; OPTION=""
   elif [ "$RATE" = code ]; then HZ=60; OPTION="${PREFIX}_patch_sc_code_opt=enabled"
   else HZ=$RATE; OPTION="$KEY=$RATE"; fi
   S50=$(peek $HZ 50 $STEPS $OPTION); S60=$(peek $HZ 60 $STEPS $OPTION)
   P50=$(peek $HZ 50 $PICTURES $OPTION); P60=$(peek $HZ 60 $PICTURES $OPTION)
   [ -n "$S50" ] && [ -n "$S60" ] && [ -n "$P50" ] && [ -n "$P60" ] \
      || { echo "FAIL: rate $RATE: the disc did not run on $CORE" >&2; exit 1; }
   DS=$((S60 - S50)); DP=$((P60 - P50))
   echo "rate $RATE: $DS steps and $DP pictures in ten seconds"
   [ "$DS" -ge 599 ] && [ "$DS" -le 601 ] || { echo "FAIL: the fight made $DS steps, not 600" >&2; FAIL=1; }
   [ "$DP" -ge $((HZ * 10 - 1)) ] && [ "$DP" -le $((HZ * 10 + 1)) ] \
      || { echo "FAIL: $DP pictures, not $((HZ * 10))" >&2; FAIL=1; }
done
# The decoder (Code Optimizations, docs/patch-sc.md). Every packed stream
# of the disc (tools/patch/sc_lz_blobs.py finds the places, sc_test.c's
# "lz" decides which are streams): the trap's memory and registers the
# game's routine's, run by the test's SH4. And the models' and the
# motion's routines sc_test.c runs against their traps are the boot
# file's own. Then the first fight's load,
# from a state saved on the way there with the option off (the A that
# chooses the second fighter next, 29.8 s from power on): with Code
# Optimizations the first step comes sooner, and the two fighters' data
# the load unpacked (0x8C8D6C80-0x8C8FB000, 0x8CA95C80-0x8CD8B000, where
# the game puts it from this state, the clock pinned) is the same, word
# for word, at the first step.
python3 "$ROOT/tools/patch/sc_lz_blobs.py" "$SC_DISC" > "$WORK/lz.manifest" \
   && SC_LZ_MANIFEST=$WORK/lz.manifest TMPDIR=$WORK sh "$ROOT/tools/patch/sc_run.sh" \
   || { echo "FAIL: the disc's packed streams" >&2; FAIL=1; }
# (the clock the machine is set from at power on pinned: the runs are
# the same every time, and so is where the game puts the fighters)
printf '#include <time.h>\ntime_t time(time_t *t) { if (t) *t = 1000000000; return 1000000000; }\n' > "$WORK/fixtime.c"
"${CC:-cc}" -O1 -shared -fPIC -o "$WORK/fixtime.so" "$WORK/fixtime.c"
NOW="$WORK/fixtime.so"
PRESS=""
for S in 500 700 900 1100 1300 1500; do PRESS="$PRESS$S:3:5,"; done
PRESS="${PRESS}1700:0:5"
rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$SC_SYSTEM/dc" "$WORK/dir/dc"
LD_PRELOAD=$NOW HEADLESS_DIR=$WORK/dir HEADLESS_PRESS=$PRESS HEADLESS_DUMP=1790:$WORK/load.state \
   LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
   "$WORK/headless" "$CORE" "$SC_DISC" 1791 ${PREFIX}_patch_sc_code_opt=disabled >/dev/null 2>&1 || true
LOADS=""
for OPT in disabled enabled; do
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$SC_SYSTEM/dc" "$WORK/dir/dc"
   F=$(LD_PRELOAD=$NOW HEADLESS_DIR=$WORK/dir HEADLESS_UNDUMP=0:$WORK/load.state HEADLESS_PRESS=10:0:5,110:0:5,210:0:5 \
      HEADLESS_UNTIL=$STEPS:1 LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" 600 ${PREFIX}_patch_sc_code_opt=$OPT 2>/dev/null \
      | sed -n 's/^until frame //p')
   [ -n "$F" ] || F=x
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$SC_SYSTEM/dc" "$WORK/dir/dc"
   [ "$F" = x ] || LD_PRELOAD=$NOW HEADLESS_DIR=$WORK/dir HEADLESS_UNDUMP=0:$WORK/load.state HEADLESS_PRESS=10:0:5,110:0:5,210:0:5 \
      HEADLESS_RAM=$F:$WORK/load_$OPT.ram LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" $((F + 1)) ${PREFIX}_patch_sc_code_opt=$OPT >/dev/null 2>&1
   LOADS="$LOADS $F"
done
set -- $LOADS
echo "decoder: the first fight's load $1 frames without Code Optimizations, $2 with"
if [ "$1" = x ] || [ "$2" = x ] || [ "$2" -ge "$1" ]; then
   echo "FAIL: the load is not sooner with Code Optimizations" >&2; FAIL=1
elif ! python3 -c "
import sys
a = open(sys.argv[1], 'rb').read(); b = open(sys.argv[2], 'rb').read()
sys.exit(any(a[lo - 0x8C000000:hi - 0x8C000000] != b[lo - 0x8C000000:hi - 0x8C000000]
             for lo, hi in ((0x8C8D6C80, 0x8C8FB000), (0x8CA95C80, 0x8CD8B000))))" \
      "$WORK/load_disabled.ram" "$WORK/load_enabled.ram"; then
   echo "FAIL: the fighters' unpacked data is not the same with Code Optimizations" >&2; FAIL=1
fi
rm -f "$WORK/load_disabled.ram" "$WORK/load_enabled.ram" "$WORK/load.state"
# The opening, from states made from the disc: its steps send up to
# 565 KB straight to the accelerator, kept for the pictures without a
# step (in video memory, past what is kept beside the game's variables),
# and it draws a fire through a texture whose coordinates scroll. What
# is drawn is judged by the pictures (tools/gl/gl_frames.c, a real OpenGL
# with no screen; skipped where it cannot be built or run): the mean
# brightness of each, for 4 s from each state at 90 and 120, against the
# two beside it, from a quarter of a second after the state is loaded.
# No more pictures may be outside the range of those two where they agree
# (to 3%; outside by 2 grey levels and 5%), or darker than half of both,
# than with the option off from the same state: the film has cuts of its
# own. (Before,
# every picture without a step was almost black in the flight through
# the clouds, and the fire was smeared on the pictures between two
# steps.)
if "${CC:-cc}" -O1 -rdynamic -o "$WORK/gl_frames" "$ROOT/tools/gl/gl_frames.c" -lEGL -lGL -ldl 2>/dev/null; then
   rm -rf "$WORK/card"; mkdir -p "$WORK/card"; cp -r "$SC_SYSTEM/dc" "$WORK/card/dc"
   # the game's file made on the memory card (START), then from power on
   # with it and no pad: the logos, the opening
   HEADLESS_DIR=$WORK/card HEADLESS_PRESS=1500:3:5,1700:3:5,1900:3:5 \
      LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" 2600 >/dev/null 2>&1 || true
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$WORK/card/dc" "$WORK/dir/dc"
   # the flight through the clouds, the fire, the light before the title
   HEADLESS_DIR=$WORK/dir HEADLESS_DUMP=2050:$WORK/open1.state HEADLESS_DUMP2=6050:$WORK/open2.state \
      LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" 6051 >/dev/null 2>&1 || true
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$WORK/card/dc" "$WORK/dir/dc"
   HEADLESS_DIR=$WORK/dir HEADLESS_DUMP=9560:$WORK/open3.state \
      LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" 9561 >/dev/null 2>&1 || true
   # The Namco logo (a black rectangle as wide as the screen, drawn by the
   # game's rectangle routine 0x8C0632BE, over the flight through the
   # clouds): black across the whole picture at each wider shape, not the
   # clouds beside a 4:3 box
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$WORK/card/dc" "$WORK/dir/dc"
   HEADLESS_DIR=$WORK/dir HEADLESS_DUMP=1560:$WORK/logo.state \
      LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" 1561 >/dev/null 2>&1 || true
   if [ -s "$WORK/logo.state" ]; then
      for SHAPE in 16:9 21:9 32:9; do
         rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$WORK/card/dc" "$WORK/dir/dc"
         rm -f "$WORK/logo.raw"
         GLF_DIR=$WORK/dir GLF_STATE=$WORK/logo.state LIBGL_ALWAYS_SOFTWARE=1 \
            "$WORK/gl_frames" "$CORE" "$SC_DISC" "$WORK/logo.raw" 20 "$WIDE_KEY=$SHAPE" >/dev/null 2>&1 || true
         python3 - "$WORK/logo.raw" "$SHAPE" <<'LOGO' || FAIL=1
import struct, sys
try:
    d = open(sys.argv[1], 'rb').read()
except OSError:
    d = b''
shape = sys.argv[2]
if len(d) < 16:
    print('FAIL: the logo at %s: no picture' % shape); sys.exit(1)
w, h = struct.unpack_from('<II', d, 8)
want = {'16:9': 853, '21:9': 1120, '32:9': 1707}[shape]
if (w, h) != (want, 480):
    print('FAIL: the logo at %s: %dx%d' % (shape, w, h)); sys.exit(1)
side = (w - 640) // 2
lit = n = 0
for y in range(0, 480, 4):
    for x in list(range(0, side)) + list(range(w - side, w)):
        o = 16 + (y * w + x) * 4
        lit += d[o] + d[o + 1] + d[o + 2] > 36
        n += 1
print('wide: the logo at %s: %d of %d pixels past the 4:3 not black' % (shape, lit, n))
if lit > n // 100:
    print('FAIL: the logo at %s: the sides of the picture are not black' % shape); sys.exit(1)
LOGO
      done
   else
      echo "FAIL: no state of the logo was saved" >&2; FAIL=1
   fi
   for N in 1 2 3; do
      [ -s "$WORK/open$N.state" ] || { echo "FAIL: no state of the opening ($N) was saved" >&2; FAIL=1; continue; }
      for RATE in 0 90 120; do
         if [ "$RATE" = 0 ]; then HZ=60; OPTION=""; else HZ=$RATE; OPTION="$KEY=$RATE"; fi
         rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$WORK/card/dc" "$WORK/dir/dc"
         GLF_DIR=$WORK/dir GLF_STATE=$WORK/open$N.state GLF_BRIGHT=1 LIBGL_ALWAYS_SOFTWARE=1 \
            "$WORK/gl_frames" "$CORE" "$SC_DISC" /dev/null $((HZ * 4)) $OPTION 2>/dev/null \
            | sed -n 's/^bright //p' > "$WORK/bright$N.$RATE"
      done
      python3 - "$WORK/bright$N" "$N" <<'PY' || FAIL=1
import sys
def odd(path, hz):
    # (from a quarter of a second after the state is loaded: a state saved
    # with the option off has none of the title's words, and its first
    # step's blocks were not taken)
    v = [float(l.split()[1]) for l in open(path)][hz // 4:]
    if len(v) < 30:
        return None
    out = dark = 0
    for k in range(1, len(v) - 1):
        lo, hi = min(v[k - 1], v[k + 1]), max(v[k - 1], v[k + 1])
        tol = 2.0 + 0.05 * hi
        # (where the two beside it agree: a sword flying past the view is
        # darker than both on a picture between them, as it should be)
        out += hi - lo <= 1.0 + 0.03 * hi and (v[k] < lo - tol or v[k] > hi + tol)
        dark += lo > 8 and v[k] < 0.5 * lo
    return len(v), out, dark
base, n = sys.argv[1], sys.argv[2]
off = odd(base + '.0', 60)
bad = off is None
for rate in ('90', '120'):
    got = odd(base + '.' + rate, int(rate))
    if got is None or off is None:
        print('FAIL: opening %s at %s: no pictures' % (n, rate)); bad = True; continue
    print('opening %s: %s, %d pictures: %d outside the two beside them where they agree, %d darker than half of both'
          ' (off: %d of %d, %d)' % (n, rate, got[0], got[1], got[2], off[1], off[0], off[2]))
    if got[1] > off[1] or got[2] > off[2]:
        print('FAIL: opening %s at %s: pictures unlike the two beside them' % (n, rate)); bad = True
sys.exit(1 if bad else 0)
PY
   done
else
   echo "sc_disc: no OpenGL to draw with (tools/gl/gl_frames.c), the opening's pictures not judged"
fi

# Fast I/O Enhancements (docs/patch-sc.md; tools/patch/sc_fast.py says
# how): the loads sooner with the option - power on past the logos, the
# character chosen to the first fight's first step, a fight won to the
# next stage's - and memory after each the option off's, word for word;
# a state saved in the middle of a load and loaded into a new core, at
# the same setting and at the other; a frontend that runs ahead through
# the load; and the load with FPS Unlock at 120.
SC_PREFIX=$PREFIX LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
   python3 "$ROOT/tools/patch/sc_fast.py" "$WORK/headless" "$CORE" "$SC_DISC" "$SC_SYSTEM" "$WORK" || FAIL=1

if [ -z "$SC_DISC_QUICK" ]; then
   # a state of the fight, 50 seconds in with the option off
   PRESS=""
   for S in 500 700 900 1100 1300 1500; do PRESS="$PRESS$S:3:5,"; done
   for S in 1700 1800 1900 2000; do PRESS="$PRESS$S:0:5,"; done
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"; cp -r "$SC_SYSTEM/dc" "$WORK/dir/dc"
   HEADLESS_DIR=$WORK/dir HEADLESS_PRESS=${PRESS%,} HEADLESS_DUMP=3000:$WORK/fight.state HEADLESS_DUMP2=1900:$WORK/vs.state \
      LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" 3001 >/dev/null 2>&1 || true
   if [ -s "$WORK/fight.state" ]; then
      # Widescreen draws more at each wider shape (the models and sprites
      # the game left out past 4:3's sides): the vertices drawn in two
      # seconds of the fight, its randomness held still (the timer's
      # literals, tools/patch/sc_words.py's), at OFF, 16:9, 21:9, 32:9
      FREEZE=$(python3 -c "import sys; sys.path.insert(0, '$ROOT/tools/patch'); import sc_words; print(sc_words.FREEZE)")
      LAST=
      for SHAPE in off 16:9 21:9 32:9; do
         OPT=""
         [ "$SHAPE" = off ] || OPT="$WIDE_KEY=$SHAPE"
         rm -rf "$WORK/wdir"; mkdir -p "$WORK/wdir"; cp -r "$SC_SYSTEM/dc" "$WORK/wdir/dc"
         V=$(HEADLESS_DIR=$WORK/wdir HEADLESS_UNDUMP="0:$WORK/fight.state" HEADLESS_POKE="$FREEZE" HEADLESS_DRAWN=1 \
            LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
            "$WORK/headless" "$CORE" "$SC_DISC" 120 $OPT 2>/dev/null | awk '/^drawn/ { s += $3 } END { print s + 0 }')
         echo "wide: $SHAPE: $V vertices drawn in two seconds of the fight"
         if [ -n "$LAST" ] && [ "$V" -le "$LAST" ]; then
            echo "FAIL: Widescreen $SHAPE draws no more than the shape before it" >&2; FAIL=1
         fi
         LAST=$V
      done
      # The versus screen's two bands (added to what is under them): the
      # picture's ends are the bands' own colour, not a sum of frames - the
      # background plane reaches the picture's sides, so that nothing there
      # keeps the last frame's colour (blown out to white at 32:9 before)
      if [ -s "$WORK/vs.state" ] && [ -x "$WORK/gl_frames" ]; then
         rm -rf "$WORK/wdir"; mkdir -p "$WORK/wdir"; cp -r "$SC_SYSTEM/dc" "$WORK/wdir/dc"
         rm -f "$WORK/vs.raw"
         GLF_DIR=$WORK/wdir GLF_STATE=$WORK/vs.state LIBGL_ALWAYS_SOFTWARE=1 \
            "$WORK/gl_frames" "$CORE" "$SC_DISC" "$WORK/vs.raw" 166 "$WIDE_KEY=32:9" >/dev/null 2>&1 || true
         python3 - "$WORK/vs.raw" <<'VS' || FAIL=1
import struct, sys
try:
    d = open(sys.argv[1], 'rb').read()
except OSError:
    d = b''
if len(d) < 16:
    print('FAIL: the versus screen at 32:9: no picture'); sys.exit(1)
w, h = struct.unpack_from('<II', d, 8)
if (w, h) != (1707, 480):
    print('FAIL: the versus screen at 32:9: %dx%d' % (w, h)); sys.exit(1)
top = 0
for y in (60, 65, 70, 410, 415, 420):
    for x in list(range(0, 60, 4)) + list(range(w - 60, w, 4)):
        o = 16 + (y * w + x) * 4
        top = max(top, d[o], d[o + 1], d[o + 2])
print('wide: the versus screen at 32:9: the brightest of the bands at the picture ends is %d' % top)
if top > 140:
    print('FAIL: the versus screen at 32:9: the bands blow out at the picture ends'); sys.exit(1)
VS
      fi
      SC_KEY=$KEY SC_WIDE_KEY=$WIDE_KEY LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
         python3 "$ROOT/tools/patch/sc_words.py" "$WORK/headless" "$CORE" "$SC_DISC" \
         "$WORK/dir" "$WORK" "$WORK/fight.state" || FAIL=1
   else
      echo "FAIL: no state of the fight was saved" >&2; FAIL=1
   fi
fi
# ---- The memory card, with Fast I/O Enhancements ----
#
# The game makes its file as it starts, on a blank card, and reads it back
# at every start after that. With the option the cards answer at the bus's
# own speed, which is what the game's library needs for one command of its
# own to be one vertical blank and not two while it asks all four ports at
# once (its 17 commands at the start: 17 vertical blanks, not 31). The
# commands are the library's own either way, and so are the bytes the card
# is given.
#
# What the game puts in its file is not the same in two runs that reach the
# save at different moments - the game's own, from its heap and its timer,
# as the file made by two runs with the option off whose presses are three
# frames apart shows - so the file is compared with the run that made it at
# the same setting: made, read back and not made again, a state of the
# middle of the write going on in another process, and run-ahead over it.
FAST=${PREFIX}_patch_sc_fast_io=enabled
card_run() {
   HEADLESS_DIR="$WORK/cdir" LD_LIBRARY_PATH=$WORK${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} \
      "$WORK/headless" "$CORE" "$SC_DISC" "$@" 2>/dev/null
}
card_blank() {
   rm -rf "$WORK/cdir"; mkdir -p "$WORK/cdir"; cp -r "$SC_SYSTEM/dc" "$WORK/cdir/dc"
   for P in A1 B1 C1 D1; do rm -f "$WORK/cdir/dc/vmu_save_$P.bin"; done
}
CARD_A=$WORK/cdir/dc/vmu_save_A1.bin
# the bytes two cards differ in, less the eight the console's clock stamps
# the first file of the directory with (block 0xFD, 0x10 to 0x17)
card_same() {
   cmp -l "$1" "$2" 2>/dev/null | awk '$1 < 129553 || $1 > 129560 { n++ } END { print n + 0 }'
}
# START at the three screens of the start: the file is made on the card
CARD_PRESS=1500:3:5,1700:3:5,1900:3:5
for SET in off on; do
   if [ "$SET" = on ]; then WITH=$FAST; else WITH=; fi
   card_blank
   HEADLESS_PRESS=$CARD_PRESS card_run 2600 $WITH > /dev/null
   if [ ! -s "$CARD_A" ]; then
      echo "FAIL: the card was not written ($SET)" >&2; FAIL=1; continue
   fi
   cp "$CARD_A" "$WORK/card_$SET.bin"
   # the game reads its own file back and does not make it again
   card_run 2600 $WITH > /dev/null
   if [ "$(card_same "$WORK/card_$SET.bin" "$CARD_A")" != 0 ]; then
      echo "FAIL: the card was written again at the next start ($SET)" >&2; FAIL=1
   else
      echo "sc_disc: card ($SET): the file made, read back at the next start and not made again"
   fi
   # A state saved in the middle of the write (the file's own blocks are
   # written one phase a vertical blank), loaded in a new process at this
   # setting and at the other: the card ends what the run that made it
   # ended with.
   for TO in off on; do
      if [ "$TO" = on ]; then BACK=$FAST; else BACK=; fi
      card_blank
      HEADLESS_PRESS=$CARD_PRESS HEADLESS_DUMP=1540:$WORK/card_mid.state \
         card_run 1541 $WITH > /dev/null
      if [ ! -s "$WORK/card_mid.state" ]; then
         echo "FAIL: no state in the middle of the write ($SET)" >&2; FAIL=1; break
      fi
      HEADLESS_UNDUMP=0:$WORK/card_mid.state card_run 2600 $BACK > /dev/null
      if [ "$(card_same "$WORK/card_$SET.bin" "$CARD_A")" != 0 ]; then
         echo "FAIL: a state saved in the write ($SET) and loaded ($TO) left another card" >&2; FAIL=1
      fi
   done
   # Run-ahead over the write: every frame run twice from a state saved
   # before it, the states after the two the same bytes, and the card the
   # card of a plain run.
   card_blank
   if ! HEADLESS_PRESS=$CARD_PRESS HEADLESS_AHEAD=1495 HEADLESS_AHEAD_PRESS=same \
         card_run 2600 $WITH > /dev/null; then
      echo "FAIL: a frame of the write run again from a state is not the frame it was ($SET)" >&2; FAIL=1
   elif [ "$(card_same "$WORK/card_$SET.bin" "$CARD_A")" != 0 ]; then
      echo "FAIL: run-ahead over the write left another card ($SET)" >&2; FAIL=1
   else
      echo "sc_disc: card ($SET): a state of the middle of the write loaded either way, and run-ahead over it: the same card"
   fi
done
# (and that what the game puts in the file is its own, not the card's: two
# runs with the option off whose presses are three frames apart differ in
# it too)
card_blank
HEADLESS_PRESS=1503:3:5,1703:3:5,1903:3:5 card_run 2600 > /dev/null
echo "sc_disc: card: the file of a run whose presses are three frames later differs in $(card_same "$WORK/card_off.bin" "$CARD_A") bytes: the game's own"

[ "$FAIL" = 0 ] && echo "sc_disc: ok"
exit $FAIL
