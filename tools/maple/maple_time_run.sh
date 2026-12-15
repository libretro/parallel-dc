#!/bin/sh
# How long a maple transfer takes (core/hw/maple/maple_if.c) by itself,
# with a machine of the test's own.
#
#   sh tools/maple/maple_time_run.sh [extra flags]
#
# maple_time_test.c is built with maple_if.c and maple_helper.c, with the C
# flags the core is built with; see the test for what it holds. Extra flags,
# such as -fsanitize=address,undefined, go to the compiler and the link.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
EXTRA="$*"
WORK=${TMPDIR:-/tmp}/maple_time_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

CCMD=$(make -n -B core/hw/maple/maple_if.o 2>/dev/null | grep 'maple_if\.c' | tail -n 1)
[ -n "$CCMD" ] || { echo "cannot get the core's C compile flags from make" >&2; exit 1; }
CCMD=${CCMD% -o *}
CFLAGS_T=$(echo "$CCMD" | sed 's| [^ ]*maple_if\.c||; s/ -MMD -MP//')
CC=${CFLAGS_T%% *}

for SRC in core/hw/maple/maple_if.c core/hw/maple/maple_helper.c \
      tools/maple/maple_time_test.c; do
   eval "$CFLAGS_T $EXTRA \"$SRC\" -o \"$WORK/$(basename "$SRC" .c).o\""
done
"$CC" $EXTRA -o "$WORK/maple_time_test" "$WORK/maple_if.o" "$WORK/maple_helper.o" \
   "$WORK/maple_time_test.o" -lm
"$WORK/maple_time_test"
