#!/bin/sh
# A title of the Patch Manager (core/patch/patch_sc.c), by itself.
#
#   sh tools/patch/sc_run.sh [extra C flags]
#   WINDOWS=1 sh tools/patch/sc_run.sh
#
# sc_test.c is built with the manager and every title's file,
# with the C flags the core is built with, and stands in for the rest of
# the machine; see the test for what it checks. Extra flags, such as
# -fsanitize=address,undefined, go to the compiler and the link. For
# another host: PATCH_MAKE, make's arguments for it (ARCH=arm CC=...),
# and RUN, what runs its program (qemu-arm-static).
# WINDOWS=1 builds it for Windows with mingw-w64 and runs it under
# wine ($WINE, default wine).
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
EXTRA="$*"
WORK=${TMPDIR:-/tmp}/sc_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

if [ -n "$WINDOWS" ]; then
   PATCH_MAKE=${PATCH_MAKE:-"platform=win CC=x86_64-w64-mingw32-gcc"}
   LIBS="-static"
   EXE="$WORK/sc_test.exe"
   RUN=${WINE:-wine}
else
   LIBS=""
   EXE="$WORK/sc_test"
fi

CCMD=$(make -n -B $PATCH_MAKE core/patch/patch_manager.o 2>/dev/null | grep 'patch_manager\.c' | tail -n 1)
[ -n "$CCMD" ] || { echo "cannot get the core's C compile flags from make" >&2; exit 1; }
CCMD=${CCMD% -o *}
CFLAGS_T=$(echo "$CCMD" | sed 's| [^ ]*patch_manager\.c||; s/ -MMD -MP//')
CC=${CFLAGS_T%% *}

for SRC in core/patch/*.c tools/patch/sc_test.c; do
   eval "$CFLAGS_T $EXTRA \"$SRC\" -o \"$WORK/$(basename "$SRC" .c).o\""
done
"$CC" $EXTRA -o "$EXE" "$WORK"/*.o -lm $LIBS
# (with SC_LZ_MANIFEST, tools/patch/sc_lz_blobs.py's of the disc: every
# packed stream of it, sc_disc.sh)
if [ -n "$SC_LZ_MANIFEST" ]; then
   $RUN "$EXE" lz "$(sed -n 's/^T //p' "$SC_LZ_MANIFEST")" "$SC_LZ_MANIFEST"
else
   $RUN "$EXE"
fi
