#!/bin/sh
# HLE Emulation (core/hle/), by itself: no disc.
#
#   sh tools/hle/hle_run.sh [extra C flags]
#
# hle_test.c is built with hle.c and the C flags the core is built with,
# and stands in for the rest of the machine; see the test for what it
# checks. Extra flags, such as -fsanitize=address,undefined, go to the
# compiler and the link.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
EXTRA="$*"
WORK=${TMPDIR:-/tmp}/hle_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

CCMD=$(make -n -B core/hle/hle.o 2>/dev/null | grep 'hle\.c' | tail -n 1)
[ -n "$CCMD" ] || { echo "cannot get the core's C compile flags from make" >&2; exit 1; }
CCMD=${CCMD% -o *}
CFLAGS_T=$(echo "$CCMD" | sed 's| [^ ]*hle\.c||; s/ -MMD -MP//')
CC=${CFLAGS_T%% *}

for SRC in core/hle/hle.c tools/hle/hle_test.c; do
   eval "$CFLAGS_T $EXTRA \"$SRC\" -o \"$WORK/$(basename "$SRC" .c).o\""
done
"$CC" $EXTRA -o "$WORK/hle_test" "$WORK"/*.o -lm
"$WORK/hle_test"
