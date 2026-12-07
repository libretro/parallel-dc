#!/bin/sh
# The libretro Vulkan sync-index contract (libretro_vulkan.h): what the
# core keeps for a frontend frame index is touched only once the frontend's
# wait_sync_index for that index has returned, and nothing else is waited
# for in a frame. Run on a frontend that hands the indices out as one may
# (vk_sync.c): mask 0x3, then 0x7, then 0x3 again, the indices in an order
# that is not the one a ring of the core's own would go in, the same one
# twice running at times; the core set up again for each new mask before
# the frame, waiting for its own work only. Each renderer - per triangle,
# per strip, per pixel, per pixel with SSAA, compute - and per triangle
# with threaded rendering off, with TA processing on the GPU and with the
# PowerVR2's write-out, on the test disc, whose frames have several renders
# each: to textures, and twice to the screen in some.
#
#   sh tools/vulkan/vk_sync.sh [core.so]
#
# Needs the core built with Vulkan, a Vulkan driver (lavapipe will do:
# VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json) and python3 for
# the test disc (tools/threads/live_disc.py).
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
WORK=$(readlink -f "${TMPDIR:-/tmp}")/vk_sync.$$
mkdir -p "$WORK"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$WORK"' EXIT
${CC:-cc} -O1 -g -Wall -I./core/libretro-common/include -I./core/deps/khronos \
   -o "$WORK/vk_sync" tools/vulkan/vk_sync.c -ldl
python3 tools/threads/live_disc.py "$WORK/plain.gdi" > /dev/null
TRI="reicast_alpha_sorting=per-triangle (normal)"
STRIP="reicast_alpha_sorting=per-strip (fast, least accurate)"
PIX="reicast_alpha_sorting=per-pixel (accurate)"
fails=0
for m in ${MODES:-tri strip pix pix-ssaa compute tri-nothread tri-gpu tri-scaler pix-scaler}; do
   # (from frame 67 on, two renders to textures and the screen's each frame;
   # a renderer set up again for a new mask makes its pipelines before it
   # draws again, which takes the compute renderer's kernels longer)
   frames=240
   case $m in
   tri) set -- "$TRI";;
   strip) set -- "$STRIP";;
   pix) set -- "$PIX";;
   pix-ssaa) set -- "$PIX" reicast_ssaa=4x;;
   compute) set -- "$PIX" reicast_rendering_method=compute; frames=900;;
   tri-nothread) set -- "$TRI" reicast_threaded_rendering=disabled;;
   tri-gpu) set -- "$TRI" reicast_ta_processing=gpu;;
   tri-scaler) set -- "$TRI" reicast_pvr2_scaler=enabled;;
   pix-scaler) set -- "$PIX" reicast_pvr2_scaler=enabled;;
   esac
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"
   if VKS_DIR="$WORK/dir" timeout 900 "$WORK/vk_sync" "$CORE" "$WORK/plain.gdi" $frames "$@" > "$WORK/$m.log" 2>&1; then
      echo "$m: $(grep '^vk_sync: [0-9]* frames' "$WORK/$m.log")"
   else
      echo "  FAIL: $m"
      grep '^vk_sync' "$WORK/$m.log" | tail -12
      fails=$((fails + 1))
   fi
done
[ $fails -eq 0 ] || { echo "vk_sync.sh: $fails failed"; exit 1; }
echo "vk_sync.sh: every renderer keeps to the frontend's frame indices"
