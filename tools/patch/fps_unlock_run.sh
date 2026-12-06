#!/bin/sh
# FPS Unlock's groundwork with no disc of a title's: the vertical blank at
# another rate (spg_set_unlock_hz()), the SH4 at another speed
# (sh4_set_cycle_percent()) and a title's hook called from the game's own
# code (the port), held to what the core is with the option off - the same
# frames from the same state, however the state was reached.
#
#   fps_unlock_run.sh CORE [key=value ...]     key=value are more core options
#
# The rate and the speed are the tests' own title's
# (pdc_patch_manager_start_test(): the option reicast_patch_test, which no
# frontend is told of). For each rate and speed, on the live test's disc
# (tools/threads/live_disc.py), under both SH4 timings:
#
#   - a state saved in the middle of a run and loaded into a core that has
#     not run the disc goes on as the run that saved it: the states both
#     reach the same number of frames later are the same in every byte;
#   - a state saved after every frame changes nothing: the same again;
#   - run-ahead holds (headless.c's HEADLESS_AHEAD: every frame run twice,
#     from the machine as it stood and from the state loaded, the states
#     after the two compared).
#
# Then the program that calls the port (hook_elf.py) with the tests'
# hook: every pass has to read what the hook left, from its start, from a
# state loaded into a core that has not run it, and run ahead.
#
# CC, NM, RUN, GLES, WORK as tools/threads/headless.sh has them (a core
# for another processor under qemu). Not for a Windows core.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CORE=$1
[ -n "$CORE" ] || { echo "usage: $0 CORE [key=value ...]" >&2; exit 2; }
shift
CORE=$(cd "$(dirname "$CORE")" && pwd)/$(basename "$CORE")
WORK=${WORK:-/tmp/fps-unlock-test}
T=$ROOT/tools/threads
mkdir -p "$WORK/dir"
EXTRA=$*

python3 "$T/live_disc.py" "$WORK/test.gdi"
python3 "$ROOT/tools/patch/hook_elf.py" "$WORK/hook.elf"
"${CC:-cc}" -O1 -o "$WORK/headless" "$T/headless.c" -ldl
"${NM:-nm}" -D --undefined-only "$CORE" | awk '{print $NF}' | sed 's/@.*//' \
   | grep '^gl' | python3 "$T/headless_gl.py" > "$WORK/nogl.c" || true
"${CC:-cc}" -O1 -shared -fPIC -Wl,-soname,libGLESv2.so.2 \
   -o "$WORK/libGLESv2.so.2" "$WORK/nogl.c"
PRELOAD=
[ -n "$GLES" ] || PRELOAD=$WORK/libGLESv2.so.2

fail() {
   echo "FAIL: $*" >&2
   [ -f "$WORK/run.log" ] && tail -n 20 "$WORK/run.log" >&2
   exit 1
}

# run CONTENT FRAMES OPTION...: the frontend, with what the caller has put
# in the environment
run() {
   CONTENT=$1
   FRAMES=$2
   shift 2
   HEADLESS_DIR=$WORK/dir LD_PRELOAD=$PRELOAD \
      $RUN "$WORK/headless" "$CORE" "$CONTENT" "$FRAMES" \
      reicast_use_real_bios=disabled reicast_threaded_rendering=disabled "$@" $EXTRA \
      > "$WORK/run.out" 2> "$WORK/run.log"
}

K=120
N=180
for CASE in "90:150 legacy" "120:500 legacy" "60:250 accurate" "120:300 accurate"; do
   set -- $CASE
   OPTS="reicast_patch_test=$1 reicast_sh4_timing=$2"
   echo "== FPS Unlock's groundwork: the disc at $1 (rate:percent), $2 SH4 timing"
   rm -f "$WORK"/at.state "$WORK"/went.state "$WORK"/fresh.state "$WORK"/saved.state
   HEADLESS_DUMP=$K:$WORK/at.state HEADLESS_DUMP2=$((K + N)):$WORK/went.state \
      run "$WORK/test.gdi" $((K + N + 1)) $OPTS || fail "the run ended badly"
   [ -s "$WORK/at.state" ] && [ -s "$WORK/went.state" ] || fail "no state was saved"
   HEADLESS_UNDUMP=1:$WORK/at.state HEADLESS_DUMP2=$((N + 1)):$WORK/fresh.state \
      run "$WORK/test.gdi" $((N + 2)) $OPTS || fail "the run from the state ended badly"
   grep -q "state loaded" "$WORK/run.out" || fail "the state was not loaded"
   cmp -s "$WORK/went.state" "$WORK/fresh.state" \
      || fail "at $1, a state loaded into a core that had not run the disc did not go on as the run that saved it"
   HEADLESS_SETTLE=1 HEADLESS_UNDUMP=1:$WORK/at.state HEADLESS_DUMP2=$((N + 1)):$WORK/saved.state \
      run "$WORK/test.gdi" $((N + 2)) $OPTS || fail "the run with a state saved every frame ended badly"
   cmp -s "$WORK/fresh.state" "$WORK/saved.state" \
      || fail "at $1, saving a state after every frame changed the run"
   HEADLESS_AHEAD=60 run "$WORK/test.gdi" $((K + N)) $OPTS \
      || fail "at $1, a frame run from a state loaded was not the frame it had been"
done

VERDICT=$(python3 "$ROOT/tools/patch/hook_elf.py" --verdict)
GOOD=600d0000
for CASE in "120:200:1 legacy" "90:150:1 accurate"; do
   set -- $CASE
   OPTS="reicast_patch_test=$1 reicast_sh4_timing=$2"
   echo "== FPS Unlock's groundwork: a hook called from the program's own code, at $1, $2 SH4 timing"
   rm -f "$WORK"/at.state "$WORK"/went.state "$WORK"/fresh.state
   HEADLESS_PEEK=$VERDICT HEADLESS_DUMP=20:$WORK/at.state HEADLESS_DUMP2=40:$WORK/went.state \
      run "$WORK/hook.elf" 41 $OPTS || fail "the run ended badly"
   tr -d '\r' < "$WORK/run.out" | grep -q "= $GOOD\$" \
      || fail "the program did not read what the hook wrote: $(tail -n 1 "$WORK/run.out")"
   HEADLESS_PEEK=$VERDICT HEADLESS_UNDUMP=1:$WORK/at.state HEADLESS_DUMP2=21:$WORK/fresh.state \
      run "$WORK/hook.elf" 22 $OPTS || fail "the run from the state ended badly"
   grep -q "state loaded" "$WORK/run.out" || fail "the state was not loaded"
   tr -d '\r' < "$WORK/run.out" | grep -q "= $GOOD\$" \
      || fail "from a state loaded into a core that had not run it, the program did not read what the hook wrote: $(tail -n 1 "$WORK/run.out")"
   cmp -s "$WORK/went.state" "$WORK/fresh.state" \
      || fail "a state loaded into a core that had not run the program did not go on as the run that saved it"
   HEADLESS_PEEK=$VERDICT HEADLESS_AHEAD=5 run "$WORK/hook.elf" 40 $OPTS \
      || fail "a frame run from a state loaded was not the frame it had been"
   tr -d '\r' < "$WORK/run.out" | grep -q "= $GOOD\$" \
      || fail "run ahead, the program did not read what the hook wrote: $(tail -n 1 "$WORK/run.out")"
done
echo "fps_unlock_run: ok"
