#!/bin/sh
# The Vulkan per-pixel renderer's bands (rend/oit_bands.h) on a device whose
# storage buffers bind little (vk_hdr.c's VKH_STORAGE_RANGE): the fragment
# buffer holds a few of a frame's fragments, and the frames of the test
# discs (tools/threads/live_disc.py) that have more are drawn in bands,
# uneven ones cut where the fragments are. Checked, with TA processing on
# the CPU (threaded rendering on and off) and on the GPU:
#  - the renderer drew in more than one band;
#  - with TA processing on the CPU, each band drew only the polygons in its
#    rows (rend/oit_cull.h): the renderer counts what it left out, which
#    is some;
#  - the last picture is the one drawn whole, to the byte, with nothing
#    from the validation layer.
#
#   sh tools/vulkan/vk_oit_bands.sh [core.so]
#
# KEEP=1 keeps the logs and pictures, in $TMPDIR/vk_oit_bands.<pid>. Needs
# the core built with Vulkan, a Vulkan driver (lavapipe will do:
# VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json) and python3.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
WORK=$(readlink -f "${TMPDIR:-/tmp}")/vk_oit_bands.$$
mkdir -p "$WORK"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$WORK"' EXIT
LVP=/usr/share/vulkan/icd.d/lvp_icd.json
[ -f $LVP ] && [ -z "${VK_DRIVER_FILES:-}${VK_ICD_FILENAMES:-}" ] && export VK_DRIVER_FILES=$LVP
fails=0
${CC:-cc} -O1 -Wall -I./core/libretro-common/include -I./core/deps/khronos \
   -DTARGET_NO_THREADS -o "$WORK/vk_hdr" tools/vulkan/vk_hdr.c tools/rend/alloc_count.c tools/hdr/hdr_post_ref.c \
   core/rend/hdr/hdr_output.c core/rend/hdr/hdr_transform.c core/rend/hdr/hdr_aces2.c \
   core/rend/hdr/hdr_libretro.c core/rend/hdr/hdr_display.c -ldl -lm -lpthread
DISCS="plain blend cull"
for d in $DISCS; do
   mkdir -p "$WORK/$d"
   if [ $d = plain ]; then python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi"
   else python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi" --$d; fi > /dev/null
done
FRAMES=${FRAMES:-100}
# (four storage buffers of this: room for 4096 fragments)
RANGE=${RANGE:-16384}
PIX="reicast_alpha_sorting=per-pixel (accurate)"
for d in $DISCS; do
   for t in enabled disabled gpu; do
      name=$d-$t
      case $t in
      gpu) set -- reicast_ta_processing=gpu reicast_threaded_rendering=disabled;;
      *) set -- reicast_ta_processing=cpu reicast_threaded_rendering=$t;;
      esac
      for c in whole bands; do
         rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"
         if [ $c = bands ]; then range=$RANGE; else range=; fi
         env ${range:+VKH_STORAGE_RANGE=$range} VKH_VERBOSE=1 VKH_UNLOAD=1 VKH_DIR="$WORK/dir" timeout 600 "$WORK/vk_hdr" "$CORE" \
            "$WORK/$d/$d.gdi" "$WORK/$name.$c.raw" $FRAMES "$PIX" "$@" \
            > "$WORK/$name.$c.log" 2>&1 \
            || { echo "  FAIL: $name ($c) did not run:"; tail -3 "$WORK/$name.$c.log"; fails=$((fails + 1)); }
      done
      bad=0
      bands=$(sed -n 's/.*Vulkan per-pixel renderer: room for [0-9]* translucent fragments: \([0-9]*\) band.*/\1/p' "$WORK/$name.bands.log" \
         | sort -n | tail -n 1)
      if [ -z "$bands" ] || [ "$bands" -lt 2 ]; then
         echo "  FAIL: $name: not drawn in bands with room for $((RANGE * 4 / 16)) fragments"; bad=1
      fi
      left=$(sed -n 's/.*in bands, \([0-9]*\) polygons drawn, \([0-9]*\) left out.*/\1 \2/p' "$WORK/$name.bands.log" | head -n 1)
      if [ $t = gpu ]; then
         left="${left:-0 0}"
      elif [ -z "$left" ] || [ "${left#* }" -eq 0 ]; then
         echo "  FAIL: $name: no band left out a polygon not in its rows (${left:-nothing counted})"; bad=1
      fi
      if grep -q "Validation" "$WORK/$name.bands.log"; then
         echo "  FAIL: $name: the validation layer:"; grep -m 3 "Validation" "$WORK/$name.bands.log"; bad=1
      fi
      if ! [ -s "$WORK/$name.whole.raw" ] || ! cmp -s "$WORK/$name.whole.raw" "$WORK/$name.bands.raw"; then
         echo "  FAIL: $name: in bands, not the picture drawn whole"; bad=1
      elif ! python3 tools/rend/raw_colours.py "$WORK/$name.whole.raw" 16 > /dev/null; then
         echo "  FAIL: $name: drew nothing (its picture a few colours at most)"; bad=1
      fi
      fails=$((fails + bad))
      [ $bad -ne 0 ] || echo "ok    $name: up to $bands bands, polygons drawn and left out of bands: ${left% *}, ${left#* }; the picture drawn whole"
   done
done
[ $fails -eq 0 ] || { echo "vk_oit_bands: $fails failed"; exit 1; }
echo "vk_oit_bands: all passed"
