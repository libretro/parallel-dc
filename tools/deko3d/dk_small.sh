#!/bin/sh
# The deko3d renderer with little of what a frame can run out of: commands,
# the ring its vertices and texels go through, image descriptors. What
# takes a scene of tens of thousands of polygons, or hours of play, with
# the sizes it ships with, every frame of a test disc does then. The pictures are
# Vulkan's all the same, and the stand-in library (dk_same.sh) sees what is
# written over while the GPU has still to read it.
#
#   sh tools/deko3d/dk_small.sh core.so
#
# core.so is built for this alone, from a clean tree:
#   CFLAGS="-DDKC_COMMAND_BYTES=24576u -DDKC_RING_BYTES=1572864u -DDKC_IMAGE_DESCRIPTORS=4000u" \
#      make HAVE_DEKO3D=1 DEKO3D_INCLUDE=$PWD/tools/deko3d/include
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
RING=$(mktemp -d)
trap 'rm -rf "$RING"' EXIT
${CC:-cc} -O1 -Wall -std=gnu99 -isystem tools/deko3d/include -Icore -Icore/libretro -Icore/deps -Icore/libretro-common/include \
   -Itools/deko3d -DHAVE_DEKO3D -DHOST_CPU=0x20000004 -DTARGET_LINUX_x64 -D__LIBRETRO__ -o "$RING/dk_ring" \
   tools/deko3d/dk_ring.c core/rend/deko3d/dk_context.c tools/deko3d/dk_mock_api.c tools/deko3d/dk_mock_draw.c \
   tools/deko3d/gm20b.c -lm
"$RING/dk_ring"
export ONLY="${ONLY:-shades cull retex rtt-finer again}"
sh tools/deko3d/dk_same.sh "$CORE"
