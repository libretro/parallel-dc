#!/bin/sh
# The Patch Manager (core/patch/), by itself.
#
#   sh tools/patch/patch_manager_run.sh [extra C flags]
#
# patch_manager_test.c is built with the manager and every title's file,
# with the C flags the core is built with, and stands in for the rest of
# the machine; see the test for what it checks. Extra flags, such as
# -fsanitize=address,undefined, go to the compiler and the link.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
EXTRA="$*"
WORK=${TMPDIR:-/tmp}/patch_manager_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

CCMD=$(make -n -B core/patch/patch_manager.o 2>/dev/null | grep 'patch_manager\.c' | tail -n 1)
[ -n "$CCMD" ] || { echo "cannot get the core's C compile flags from make" >&2; exit 1; }
CCMD=${CCMD% -o *}
CFLAGS_T=$(echo "$CCMD" | sed 's| [^ ]*patch_manager\.c||; s/ -MMD -MP//')
CC=${CFLAGS_T%% *}

for SRC in core/patch/*.c tools/patch/patch_manager_test.c; do
   eval "$CFLAGS_T $EXTRA \"$SRC\" -o \"$WORK/$(basename "$SRC" .c).o\""
done
"$CC" $EXTRA -o "$WORK/patch_manager_test" "$WORK"/*.o -lm
"$WORK/patch_manager_test"
