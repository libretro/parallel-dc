#!/bin/sh
# The Patch Manager's options are shown for the disc of their title, from
# the moment the game is loaded, whatever the frontend does next, and not
# for another disc.
#
#   sh tools/patch/visible_run.sh CORE
#
# The generated test disc (tools/threads/live_disc.py) is given each
# title's product number and version in its IP.BIN in turn, and once a
# product number no title has. The core is loaded on it by headless.c,
# which says what the core last told of the option's display right after
# retro_load_game() (before any context is made or frame run: not every
# renderer refreshes the options when its context is made) and after a
# few frames.
set -e
CORE=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
[ -f "$CORE" ] || { echo "usage: $0 CORE" >&2; exit 2; }
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
T="$ROOT/tools/threads"
WORK=${TMPDIR:-/tmp}/visible_run.$$
mkdir -p "$WORK/sys/dc"
trap 'rm -rf "$WORK"' EXIT

"${CC:-cc}" -O1 -o "$WORK/headless" "$T/headless.c" -ldl
"${NM:-nm}" -D --undefined-only "$CORE" | awk '{print $NF}' | sed 's/@.*//' \
   | grep '^gl' | python3 "$T/headless_gl.py" > "$WORK/nogl.c"
"${CC:-cc}" -O1 -shared -fPIC -Wl,-soname,libGL.so.1 -o "$WORK/libGL.so.1" "$WORK/nogl.c"
python3 "$T/live_disc.py" "$WORK/test.gdi"

# disc PRODUCT VERSION: the test disc's IP.BIN with those
disc()
{
   python3 - "$WORK/track03.bin" "$1" "$2" <<'PY'
import sys
path, product, version = sys.argv[1:]
with open(path, 'r+b') as f:
    data = bytearray(f.read(2352))
    ip = data.find(b'SEGA SEGAKATANA')
    assert ip >= 0, 'no IP.BIN'
    data[ip + 0x40:ip + 0x4a] = product.encode().ljust(10)
    data[ip + 0x4a:ip + 0x50] = version.encode().ljust(6)
    f.seek(0)
    f.write(data)
PY
}

FAIL=0
# shown KEY WANT: the option of KEY is WANT (1 shown, 0 hidden) at load and after
shown()
{
   OUT=$(HEADLESS_DIR="$WORK/sys" HEADLESS_VISIBLE=reicast_$1 LD_LIBRARY_PATH="$WORK" \
      "$WORK/headless" "$CORE" "$WORK/test.gdi" 10 2>/dev/null | grep '^loaded \|^visible ' | tr '\n' ' ')
   LOADED=$(echo "$OUT" | sed -n 's/.*loaded [^ ]* \(-\{0,1\}[0-9]\).*/\1/p')
   AFTER=$(echo "$OUT" | sed -n 's/.*visible [^ ]* \(-\{0,1\}[0-9]\).*/\1/p')
   # (hidden is 0, or never said: the frontend shows nothing of it then either way
   # only for an option the core declares hidden; a title's are said every load)
   if [ "$LOADED" = "$2" ] && [ "$AFTER" = "$2" ]; then
      echo "visible_run: $DISC: $1 is $2 at load and after"
   else
      echo "visible_run: $DISC: $1 is ${LOADED:-?} at load and ${AFTER:-?} after, $2 wanted"
      FAIL=1
   fi
}

for TITLE in "jgr MK-51058 V1.005" "sc T1401N V1.000" "ika T38706M V1.002"; do
   set -- $TITLE
   DISC="$2 $3"
   disc "$2" "$3"
   for OWN in jgr sc ika; do
      WANT=0
      [ "$OWN" = "$1" ] && WANT=1
      shown "patch_${OWN}_fps_unlock" $WANT
      shown "patch_${OWN}_code_opt" $WANT
      # (Graphics Enhancements: Jet Grind Radio's alone)
      [ "$OWN" = jgr ] && shown "patch_${OWN}_gfx" $WANT
   done
done
DISC="T-00000 V1.000"
disc T-00000 V1.000
shown patch_sc_fps_unlock 0
shown patch_jgr_gfx 0

[ "$FAIL" = 0 ] && echo "visible_run: ok"
exit $FAIL
