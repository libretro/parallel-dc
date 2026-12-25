#!/bin/sh
# The Metal renderer with next to no ring for its texels: what a frame
# with more new textures than there is room for does (memory of their own,
# mtlc_ring_take()), and one that finds the GPU behind (left out), happens
# in every run then. The pictures are Vulkan's all the same.
#
#   sh tools/metal/mtl_small.sh core.so
#
# core.so is built for this alone, from a clean tree:
#   CFLAGS=-DMTLC_RING_BYTES=65536u make HAVE_METAL=1 \
#      METAL_INCLUDE=$PWD/tools/metal/include METAL_LIB=-Wl,-z,undefs
set -e
cd "$(dirname "$0")/../.."
export MTLF_LATE_MOST=100000 ONLY="${ONLY:-shades cull retex rtt-finer ahead again}"
sh tools/metal/mtl_same.sh "${1:-parallel_dc_libretro.so}"
