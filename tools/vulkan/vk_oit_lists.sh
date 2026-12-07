#!/bin/sh
# The Vulkan per-pixel renderer's lists, the work they take:
#
#  - its last pass reads each fragment of a pixel once, and sorts and
#    blends what it read; without SSAA it empties the pixel's list itself,
#    and no pass of oit_clear.frag is drawn (tools/vulkan/oit_lists_check.py,
#    on the embedded SPIR-V);
#  - on the test discs (tools/threads/live_disc.py), without SSAA and with
#    SSAA 4x: the render passes the renderer counts, those with SSAA (the
#    screen's) each with a pass emptying the lists, none of the others;
#  - a fragment's place in the lists taken a subgroup at a time where the
#    device has subgroup ballot and shuffle in fragment shaders (lavapipe
#    has), and on its own on a device without (vk_hdr.c's
#    VKH_NO_FRAGMENT_SUBGROUPS): the same pictures, to the byte, with
#    nothing from the validation layer.
#
#   sh tools/vulkan/vk_oit_lists.sh [core.so]
#
# KEEP=1 keeps the logs and pictures, in $TMPDIR/vk_oit_lists.<pid>. Needs
# the core built with Vulkan, a Vulkan driver (lavapipe will do:
# VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json) and python3.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
WORK=$(readlink -f "${TMPDIR:-/tmp}")/vk_oit_lists.$$
mkdir -p "$WORK"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$WORK"' EXIT
LVP=/usr/share/vulkan/icd.d/lvp_icd.json
[ -f $LVP ] && [ -z "${VK_DRIVER_FILES:-}${VK_ICD_FILENAMES:-}" ] && export VK_DRIVER_FILES=$LVP
fails=0
python3 tools/vulkan/oit_lists_check.py core/rend/vulkan/raster_spv.inc || fails=$((fails + 1))
${CC:-cc} -O1 -Wall -I./core/libretro-common/include -I./core/deps/khronos \
   -DTARGET_NO_THREADS -o "$WORK/vk_hdr" tools/vulkan/vk_hdr.c tools/rend/alloc_count.c tools/hdr/hdr_post_ref.c \
   core/rend/hdr/hdr_output.c core/rend/hdr/hdr_transform.c core/rend/hdr/hdr_aces2.c \
   core/rend/hdr/hdr_libretro.c core/rend/hdr/hdr_display.c -ldl -lm -lpthread
for d in plain blend cull; do
   mkdir -p "$WORK/$d"
   if [ $d = plain ]; then python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi"
   else python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi" --$d; fi > /dev/null
done
FRAMES=${FRAMES:-100}
PIX="reicast_alpha_sorting=per-pixel (accurate)"
for d in plain blend cull; do
   for m in pix pix-ssaa; do
      case $m in
      pix) set -- "$PIX";;
      pix-ssaa) set -- "$PIX" reicast_ssaa=4x;;
      esac
      name=$d-$m
      for c in sg own; do
         rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"
         if [ $c = own ]; then hide=1; else hide=; fi
         env ${hide:+VKH_NO_FRAGMENT_SUBGROUPS=1} VKH_VERBOSE=1 VKH_UNLOAD=1 VKH_DIR="$WORK/dir" timeout 600 "$WORK/vk_hdr" "$CORE" \
            "$WORK/$d/$d.gdi" "$WORK/$name.$c.raw" $FRAMES "$@" > "$WORK/$name.$c.log" 2>&1 \
            || { echo "  FAIL: $name ($c) did not run:"; tail -3 "$WORK/$name.$c.log"; fails=$((fails + 1)); }
      done
      # (where the device has no subgroups in fragment shaders, both runs are the plain one's)
      if grep -q "place in the lists taken a subgroup at a time" "$WORK/$name.sg.log"; then sg="a subgroup at a time"
      else sg="on their own (the device has no subgroup ballot and shuffle in fragment shaders)"; fi
      grep -q "place in the lists taken on its own" "$WORK/$name.own.log" \
         || { echo "  FAIL: $name: with VKH_NO_FRAGMENT_SUBGROUPS a fragment's place not taken on its own"; fails=$((fails + 1)); }
      if [ -s "$WORK/$name.sg.raw" ] && cmp -s "$WORK/$name.sg.raw" "$WORK/$name.own.raw"; then
         if ! python3 tools/rend/raw_colours.py "$WORK/$name.sg.raw" 16 > /dev/null; then
            echo "  FAIL: $name: drew nothing (its picture a few colours at most)"; fails=$((fails + 1))
         fi
      else
         echo "  FAIL: $name: places taken $sg and on their own: not the same picture"; fails=$((fails + 1))
      fi
      # what the renderer counted, told as it is taken down (the screen's,
      # and the renders to a texture's where there were any)
      grep "Vulkan per-pixel renderer: [0-9]* render passes" "$WORK/$name.sg.log" \
         | sed 's/.*renderer: \([0-9]*\) render passes, \([0-9]*\) with SSAA, \([0-9]*\) with a pass.*/\1 \2 \3/' > "$WORK/counts"
      bad=0
      [ -s "$WORK/counts" ] || { echo "  FAIL: $name: the renderer counted no render pass"; bad=1; }
      ssaa=0
      while read passes withSsaa clears; do
         ssaa=$((ssaa + withSsaa))
         if [ "$clears" -ne "$withSsaa" ]; then
            echo "  FAIL: $name: $clears of $passes render passes drew a pass emptying the lists ($withSsaa: those with SSAA, the last pass empties them without)"
            bad=1
         fi
      done < "$WORK/counts"
      if { [ $m = pix ] && [ $ssaa -ne 0 ]; } || { [ $m = pix-ssaa ] && [ $ssaa -eq 0 ]; }; then
         echo "  FAIL: $name: $ssaa render passes with SSAA"; bad=1
      fi
      fails=$((fails + bad))
      [ $bad -ne 0 ] || echo "ok    $name: render passes, with SSAA, emptying the lists in a pass of their own: $(tr '\n' ',' < "$WORK/counts" | sed 's/,$//; s/ /:/g'); places $sg, the same picture as on their own"
   done
done
[ $fails -eq 0 ] || { echo "vk_oit_lists: $fails failed"; exit 1; }
echo "vk_oit_lists: all passed"
