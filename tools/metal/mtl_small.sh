#!/bin/sh
# The Metal renderer with next to no ring for its texels: what a frame
# with more new textures than there is room for does (memory of their own,
# mtlc_ring_take()), and one that finds the GPU behind (left out), happens
# in every run then. And with room for few of the fragments per-pixel sorting
# keeps, so that a frame is drawn in bands. The pictures are Vulkan's all the same.
#
#   sh tools/metal/mtl_small.sh core.so
#
# core.so is built for this alone, from a clean tree:
#   make HAVE_METAL=1 METAL_INCLUDE=$PWD/tools/metal/include METAL_LIB=-Wl,-z,undefs \
#      CC="cc -DMTLC_RING_BYTES=65536u -DMTL_OIT_MOST=524288u"
# (CFLAGS is the Makefile's own, and is not taken from outside.)
set -e
cd "$(dirname "$0")/../.."
export MTLF_LATE_MOST=100000 ONLY="${ONLY:-shades cull retex rtt-finer ahead again pixel pixel-dma pixel-heavy pixel-ssaa ta ta-heavy ta-dma}"
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
# (any other build passes as well, and says nothing)
SMALL=$(readlink -f "${TMPDIR:-/tmp}")/mtl_small.$$
mkdir "$SMALL"
trap 'rm -rf "$SMALL"' EXIT
export KEEP=1 MTLF_VERBOSE=1
TMPDIR=$SMALL sh tools/metal/mtl_same.sh "$CORE"
logs="$SMALL"/mtl_same.*
if grep -L 'a ring of 0 MB' $logs/*.mtl.log | grep .; then
   echo "mtl_small: the ring of these runs was not a small one: core.so is not built as this says" >&2; exit 1
fi
bands=$(sed -n 's/.*per-pixel renderer: .* fragments kept .*, \([0-9]*\) bands at most$/\1/p' $logs/*.mtl.log | sort -n | tail -n 1)
case " $ONLY " in *" pixel "*)
   [ "${bands:-1}" -gt 1 ] || { echo "mtl_small: no frame was drawn in bands" >&2; exit 1; }
   echo "mtl_small: with a small ring, and in up to $bands bands";;
esac
