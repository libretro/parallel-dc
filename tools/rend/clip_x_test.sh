#!/bin/sh
# The columns a pixel clip leaves drawn, with a title's wide picture. See
# clip_x_test.c. Extra flags (-fsanitize=address,undefined) go to the compiler
# and the link.
set -e
cd "$(dirname "$0")/../.."
EXTRA="$*"
WORK=${TMPDIR:-/tmp}/clip_x_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
CCMD=$(make -n -B $PATCH_MAKE core/rend/transform_matrix.o 2>/dev/null | grep 'transform_matrix\.c' | tail -n 1)
[ -n "$CCMD" ] || { echo "cannot get the core's C compile flags from make" >&2; exit 1; }
CCMD=${CCMD% -o *}
CFLAGS_T=$(echo "$CCMD" | sed 's| [^ ]*transform_matrix\.c||; s/ -MMD -MP//')
CC=${CFLAGS_T%% *}
for SRC in core/rend/transform_matrix.c tools/rend/clip_x_test.c; do
   eval "$CFLAGS_T $EXTRA \"$SRC\" -o \"$WORK/$(basename "$SRC" .c).o\""
done
"$CC" $EXTRA -o "$WORK/clip_x_test" "$WORK"/*.o -lm
"$WORK/clip_x_test"
