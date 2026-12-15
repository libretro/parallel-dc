#!/bin/sh
# The HLE BIOS's GD-ROM calls (core/reios/gdrom_hle.c), by themselves.
#
#   sh tools/reios/gdrom_hle_run.sh [extra C flags]
#   WINDOWS=1 sh tools/reios/gdrom_hle_run.sh
#
# gdrom_hle_test.c is built with gdrom_hle.c, with the C flags the core is
# built with, and stands in for the rest of the machine; see the test for
# what it checks. Extra flags, such as -fsanitize=address,undefined, go to
# the compiler and the link. WINDOWS=1 builds it for Windows with mingw-w64
# and runs it under wine ($WINE, default wine).
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
EXTRA="$*"
WORK=${TMPDIR:-/tmp}/gdrom_hle_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

if [ -n "$WINDOWS" ]; then
   MAKEARGS="platform=win CC=x86_64-w64-mingw32-gcc"
   LIBS="-static"
   EXE="$WORK/gdrom_hle_test.exe"
   RUN=${WINE:-wine}
else
   MAKEARGS=""
   LIBS=""
   EXE="$WORK/gdrom_hle_test"
   RUN=""
fi

CCMD=$(make -n -B $MAKEARGS core/reios/gdrom_hle.o 2>/dev/null | grep 'gdrom_hle\.c' | tail -n 1)
[ -n "$CCMD" ] || { echo "cannot get the core's C compile flags from make" >&2; exit 1; }
CCMD=${CCMD% -o *}
CFLAGS_T=$(echo "$CCMD" | sed 's| [^ ]*gdrom_hle\.c||; s/ -MMD -MP//')
CC=${CFLAGS_T%% *}

for SRC in core/reios/gdrom_hle.c tools/reios/gdrom_hle_test.c; do
   eval "$CFLAGS_T $EXTRA \"$SRC\" -o \"$WORK/$(basename "$SRC" .c).o\""
done
"$CC" $EXTRA -o "$EXE" "$WORK"/*.o $LIBS
$RUN "$EXE"
