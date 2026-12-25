#!/bin/sh
# core/libretro/switch_host.c, what the core needs of the Switch and the Switch
# 2, on Linux on a system of its own (system.c): memory for code, and faults.
#
#   sh tools/switch/run.sh [core.so]
#
# With a core for 64-bit ARM made with it, that core runs what
# tools/threads/headless.sh has, once for each way a system may give memory for
# code. Every fault of a page it protects then goes the consoles' way:
#
#   make platform=arm64 CC=aarch64-linux-gnu-gcc AS=aarch64-linux-gnu-gcc SWITCH_HOST_TEST=1
#
# On another machine the programs run under qemu-aarch64-static.
set -e
cd "$(dirname "$0")/../.."
if [ "$(uname -m)" = aarch64 ]; then CC=${CC:-cc} NM=${NM:-nm} RUN=
else CC=${CC:-aarch64-linux-gnu-gcc} NM=${NM:-aarch64-linux-gnu-nm} RUN="qemu-aarch64-static -cpu cortex-a72 -L /usr/aarch64-linux-gnu"; fi
WORK=${WORK:-/tmp/dc-switch}
mkdir -p "$WORK"
$CC -O1 -g -Wall -DSWITCH_HOST_TEST -DSWITCH_MODULE -DTARGET_NO_AREC -DTARGET_NO_NVMEM -DFEAT_NO_RWX_PAGES -DHOST_CPU=0x20000006 \
   -Itools/switch/sdk -Icore -Icore/libretro -Icore/deps -Icore/libretro-common/include \
   -Wl,--unresolved-symbols=ignore-all -no-pie -o "$WORK/resume_test" tools/switch/resume_test.c tools/switch/system.c \
   core/libretro/switch_host.c core/rec-ARM64/ngen_arm64.S
$RUN "$WORK/resume_test"
[ -n "$1" ] || exit 0
export CC NM RUN
for SWITCH_WAY in ${WAYS:-loader object one none}; do
   export SWITCH_WAY
   echo "== switch: memory for code by way of: $SWITCH_WAY"
   SWITCH_STATS=1 GLES=1 WORK="$WORK/$SWITCH_WAY" sh tools/threads/headless.sh "$1"
done
