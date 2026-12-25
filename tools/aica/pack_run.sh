#!/bin/sh
# The sound chip's DSP's 16-bit floating point, on every input there is.
#
#   sh tools/aica/pack_run.sh [extra C flags]
#
# pack_test.c is built with the core's PACK() and UNPACK()
# (core/hw/aica/dsp.c) for each way they find the highest bit - the
# compiler's own instruction, MSVC's intrinsic (its stand-in, bitscan.h)
# and plain C - and, on x86-64, with the code its DSP compiler puts in a
# program for them (dsp_x64.c); each is held to the definition they had
# before. Extra flags, such as -fsanitize=address,undefined, go to all.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
EXTRA="$*"
WORK=${TMPDIR:-/tmp}/aica_pack.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

CMD=$(make -n -B core/hw/aica/dsp.o 2>/dev/null | grep 'dsp\.c' | tail -n 1)
[ -n "$CMD" ] || { echo "cannot get the core's C compile flags from make" >&2; exit 1; }
CMD=${CMD% -o *}
FLAGS=$(echo "$CMD" | sed 's| [^ ]*dsp\.c||; s/ -MMD -MP//; s/ -c / /')

# $1: name, $2: flags of its own
try() {
   # (the flags come out of make quoted for a shell)
   eval "$FLAGS $EXTRA -c $2 core/hw/aica/dsp.c -o \"$WORK/dsp.o\""
   eval "$FLAGS $EXTRA $3 tools/aica/pack_test.c \"$WORK/dsp.o\" -o \"$WORK/pack_test\""
   printf 'pack_test: %s: ' "$1"
   "$WORK/pack_test" || { echo "FAIL: $1" >&2; exit 1; }
}
try "as this compiler takes it" ""
try "MSVC's _BitScanReverse()" "-DDSP_SCAN=2 -include tools/aica/bitscan.h"
try "plain C" "-DDSP_SCAN=0"
case $(uname -m) in
   x86_64|amd64) try "in place, x86-64" "" "-DPACK_INLINE" ;;
esac
