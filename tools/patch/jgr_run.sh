#!/bin/sh
# The title MK-51058 (core/patch/patch_jgr.c), by itself.
#
#   sh tools/patch/jgr_run.sh [extra C flags]
#   WINDOWS=1 sh tools/patch/jgr_run.sh
#
# jgr_test.c is built with the manager and every title's file,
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
WORK=${TMPDIR:-/tmp}/jgr_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

if [ -n "$WINDOWS" ]; then
   PATCH_MAKE=${PATCH_MAKE:-"platform=win CC=x86_64-w64-mingw32-gcc"}
   LIBS="-static"
   EXE="$WORK/jgr_test.exe"
   RUN=${WINE:-wine}
else
   LIBS=""
   EXE="$WORK/jgr_test"
fi

CCMD=$(make -n -B $PATCH_MAKE core/patch/patch_manager.o 2>/dev/null | grep 'patch_manager\.c' | tail -n 1)
[ -n "$CCMD" ] || { echo "cannot get the core's C compile flags from make" >&2; exit 1; }
CCMD=${CCMD% -o *}
CFLAGS_T=$(echo "$CCMD" | sed 's| [^ ]*patch_manager\.c||; s/ -MMD -MP//')
CC=${CFLAGS_T%% *}

for SRC in core/patch/*.c tools/patch/jgr_test.c; do
   eval "$CFLAGS_T $EXTRA \"$SRC\" -o \"$WORK/$(basename "$SRC" .c).o\""
done
"$CC" $EXTRA -o "$EXE" "$WORK"/*.o -lm $LIBS
# (what the disc walk counts as a model change, on made-up pictures)
if [ -z "$WINDOWS" ] && command -v python3 > /dev/null; then
   python3 tools/patch/jgr_models.py selftest
fi
# (with JGR_BOOT, the disc's boot file: the models' routines are its own,
# jgr_disc.sh)
if [ -n "$JGR_BOOT" ]; then
   $RUN "$EXE" boot "$JGR_BOOT"
else
   $RUN "$EXE"
fi
