#!/bin/sh
# The Vulkan per-pixel renderer's layers (core/rend/oit_layer.h): a flat
# translucent rectangle over the screen, the last translucent polygon of a
# sorted pass - a game's fade - is drawn in the last pass, each of its
# fragments putting its pixel together, and not kept in the lists. On the
# test disc with one (tools/threads/live_disc.py --fade: under a clipping
# rectangle, over, behind and level with other translucent polygons,
# behind an opaque one, over a place with more fragments than a list is
# read for; its alpha 0, 0x47, 0xFF and 0x80, sixteen frames each), with
# TA processing on the CPU and on the GPU:
#  - its modules keep nothing in the lists (tools/vulkan/oit_lists_check.py,
#    on the embedded SPIR-V);
#  - layers were drawn, the pictures those of the build before
#    (BEFORE=core.so) and of the build that keeps every fragment
#    (KEPT=core.so: the core with VK_OIT_TEST_NO_LAYER defined in
#    vulkan/oit/vk_oit_drawer.c), to the byte, at each alpha, and the same
#    with TA processing on the CPU and on the GPU, with nothing from the
#    validation layer;
#  - the fragments the renderer counted are fewer than the build's that
#    keeps them all by the rectangle's pixels, a frame it is drawn in with
#    an alpha its blend keeps: none more, none fewer;
#  - in bands (vk_hdr.c's VKH_STORAGE_RANGE) the pictures are those drawn
#    whole, with room for a sixteenth of a frame's fragments those of the
#    build before too, and with room for far fewer than the build before
#    needs still those drawn whole;
#  - with SSAA no layer is drawn, and the picture is the build before's.
# And on the disc of polygons that are nearly one (--fade-not: textured,
# in fog, not the last, with two volumes, taking shadows, of two colours,
# slanted, small, clipped outside, blended from the second buffer, a strip
# of eight, tilted, or in a pass with a translucent modifier volume): no
# layer drawn, the fragments counted and the pictures those of the other
# builds.
#
#   [BEFORE=before.so] [KEPT=kept.so] sh tools/vulkan/vk_oit_layer.sh [core.so]
#
# KEEP=1 keeps the logs and pictures, in $TMPDIR/vk_oit_layer.<pid>. Needs
# the core built with Vulkan, a Vulkan driver (lavapipe will do:
# VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json) and python3.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
[ -z "${BEFORE:-}" ] || BEFORE=$(readlink -f "$BEFORE")
[ -z "${KEPT:-}" ] || KEPT=$(readlink -f "$KEPT")
WORK=$(readlink -f "${TMPDIR:-/tmp}")/vk_oit_layer.$$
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
for d in fade fade-not; do
   mkdir -p "$WORK/$d"
   python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi" --$d > /dev/null
done
# The rectangle's pixels, of the 640 by 480 picture (four to one of the
# program's 320 by 240): its clipping rectangle, tiles 1 to 8 by 1 to 6,
# less what of the opaque polygon in front of it (x 270 to 310, y 100 to
# 140) is inside that
COVERED=$(( (8 * 32 * 6 * 32 - (288 - 270) * (140 - 100)) * 4 ))

# run @1 (a core) on disc @2 for @3 frames to @4.raw and @4.log; the rest: options, or RANGE=n
run() {
   core=$1; disc=$2; frames=$3; out=$4; shift 4
   range=
   case "${1:-}" in RANGE=*) range=${1#RANGE=}; shift;; esac
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"
   env ${range:+VKH_STORAGE_RANGE=$range} VKH_VERBOSE=1 VKH_UNLOAD=1 VKH_DIR="$WORK/dir" timeout 600 "$WORK/vk_hdr" "$core" \
      "$WORK/$disc/$disc.gdi" "$WORK/$out.raw" "$frames" "reicast_alpha_sorting=per-pixel (accurate)" \
      reicast_threaded_rendering=disabled "$@" > "$WORK/$out.log" 2>&1 \
      || { echo "  FAIL: $out did not run:"; tail -3 "$WORK/$out.log"; return 1; }
   if grep -q "Validation" "$WORK/$out.log"; then
      echo "  FAIL: $out: the validation layer:"; grep -m 3 "Validation" "$WORK/$out.log"; return 1
   fi
}
# of @1.log: the fragments counted, the layers drawn, those in the frames counted (the lines' sums)
counted() {
   sed -n 's/.*renderer: \([0-9]*\) translucent fragments kept in the frames counted, \([0-9]*\) layers drawn in the last pass, \([0-9]*\) of them.*/\1 \2 \3/p' \
      "$WORK/$1.log" | awk '{ f += $1; l += $2; c += $3 } END { printf "%.0f %d %d\n", f, l, c }'
}
same() {
   [ -s "$WORK/$1.raw" ] && cmp -s "$WORK/$1.raw" "$WORK/$2.raw"
}

for ta in cpu gpu; do
   for f in 76 92 108 124; do
      name=fade-$ta-$f
      bad=0
      run "$CORE" fade $f $name reicast_ta_processing=$ta || { fails=$((fails + 1)); continue; }
      set -- $(counted $name)
      fragments=$1; layers=$2; in=$3
      [ "$layers" -gt 0 ] || { echo "  FAIL: $name: no layer drawn"; bad=1; }
      if ! python3 tools/rend/raw_colours.py "$WORK/$name.raw" 16 > /dev/null; then
         echo "  FAIL: $name: drew nothing (its picture a few colours at most)"; bad=1
      fi
      if [ $ta = gpu ]; then
         same $name fade-cpu-$f || { echo "  FAIL: $name: not the picture of TA processing on the CPU"; bad=1; }
         grep -q "TA processing: [1-9][0-9]* frames decoded and drawn on the GPU" "$WORK/$name.log" \
            || { echo "  FAIL: $name: no frame decoded on the GPU"; bad=1; }
      fi
      if [ -n "${BEFORE:-}" ]; then
         if run "$BEFORE" fade $f $name.before reicast_ta_processing=$ta; then
            same $name $name.before || { echo "  FAIL: $name: not the picture of the build before"; bad=1; }
         else bad=1; fi
      fi
      saved=
      if [ -n "${KEPT:-}" ]; then
         if run "$KEPT" fade $f $name.kept reicast_ta_processing=$ta; then
            same $name $name.kept || { echo "  FAIL: $name: not the picture of the build that keeps every fragment"; bad=1; }
            set -- $(counted $name.kept)
            [ "$2" -eq 0 ] || { echo "  FAIL: $name: KEPT drew layers: not the core with VK_OIT_TEST_NO_LAYER"; bad=1; }
            saved=$(($1 - fragments))
            # the frames with a layer and an alpha kept: none of the first sixteen frames of the scene
            k=$((saved / COVERED))
            if [ $((k * COVERED)) -ne $saved ] || { [ $f = 76 ] && [ $k -ne 0 ]; } \
                  || { [ $f != 76 ] && { [ $k -lt 1 ] || [ $k -lt $((in - 16)) ] || [ $k -gt $((in - 10)) ]; }; }; then
               echo "  FAIL: $name: $saved fragments fewer kept ($1, $fragments) with $in layers in the frames counted: not $COVERED each, its alpha kept"
               bad=1
            fi
         else bad=1; fi
      fi
      # in bands, at two of the alphas
      bands=
      if [ $f -ge 108 ]; then
         for range in 262144 16384; do
            if run "$CORE" fade $f $name.b$range RANGE=$range reicast_ta_processing=$ta; then
               same $name $name.b$range || { echo "  FAIL: $name: in bands (a range of $range), not the picture drawn whole"; bad=1; }
               n=$(sed -n 's/.*room for [0-9]* translucent fragments: \([0-9]*\) band.*/\1/p' "$WORK/$name.b$range.log" | sort -n | tail -n 1)
               [ "${n:-0}" -ge 2 ] || { echo "  FAIL: $name: not drawn in bands with a range of $range"; bad=1; }
               bands="${bands:+$bands and }${n:-0}"
            else bad=1; fi
         done
         if [ -n "${BEFORE:-}" ]; then
            if run "$BEFORE" fade $f $name.before.b RANGE=262144 reicast_ta_processing=$ta; then
               same $name.b262144 $name.before.b || { echo "  FAIL: $name: in bands, not the picture of the build before"; bad=1; }
            else bad=1; fi
         fi
         if [ -n "${KEPT:-}" ] && run "$KEPT" fade $f $name.kept.b RANGE=262144 reicast_ta_processing=$ta; then
            set -- $(counted $name.kept.b) $(counted $name.b262144)
            [ $(($1 - $4)) -eq "$saved" ] || { echo "  FAIL: $name: in bands, $(($1 - $4)) fragments fewer kept, $saved drawn whole"; bad=1; }
         fi
      fi
      fails=$((fails + bad))
      [ $bad -ne 0 ] || echo "ok    $name: $layers layers drawn${BEFORE:+, the build before's picture}${saved:+, $saved fragments fewer kept ($k frames of $COVERED)}${bands:+; up to $bands bands, the picture drawn whole}"
   done
   # SSAA: no layer
   name=fade-$ta-ssaa
   bad=0
   if run "$CORE" fade 100 $name reicast_ta_processing=$ta reicast_ssaa=4x; then
      set -- $(counted $name)
      [ "${2:-0}" -eq 0 ] || { echo "  FAIL: $name: $2 layers drawn with SSAA"; bad=1; }
      if [ -n "${BEFORE:-}" ]; then
         if run "$BEFORE" fade 100 $name.before reicast_ta_processing=$ta reicast_ssaa=4x; then
            same $name $name.before || { echo "  FAIL: $name: not the picture of the build before"; bad=1; }
         else bad=1; fi
      fi
   else bad=1; fi
   fails=$((fails + bad))
   [ $bad -ne 0 ] || echo "ok    $name: no layer drawn with SSAA${BEFORE:+, the build before's picture}"
   # what is nearly a layer: thirteen of them, one a frame
   for f in 101 104 107 110; do
      name=fade-not-$ta-$f
      bad=0
      run "$CORE" fade-not $f $name reicast_ta_processing=$ta || { fails=$((fails + 1)); continue; }
      set -- $(counted $name)
      fragments=$1
      [ "$2" -eq 0 ] || { echo "  FAIL: $name: $2 layers drawn"; bad=1; }
      [ "$fragments" != 0 ] || { echo "  FAIL: $name: no fragment counted"; bad=1; }
      if [ $ta = gpu ]; then
         same $name fade-not-cpu-$f || { echo "  FAIL: $name: not the picture of TA processing on the CPU"; bad=1; }
      fi
      if [ -n "${BEFORE:-}" ]; then
         if run "$BEFORE" fade-not $f $name.before reicast_ta_processing=$ta; then
            same $name $name.before || { echo "  FAIL: $name: not the picture of the build before"; bad=1; }
         else bad=1; fi
      fi
      if [ -n "${KEPT:-}" ]; then
         if run "$KEPT" fade-not $f $name.kept reicast_ta_processing=$ta; then
            set -- $(counted $name.kept)
            [ "$1" = "$fragments" ] || { echo "  FAIL: $name: $fragments fragments kept, $1 by the build that keeps them all"; bad=1; }
         else bad=1; fi
      fi
      fails=$((fails + bad))
      [ $bad -ne 0 ] || echo "ok    $name: no layer drawn, $fragments fragments kept${BEFORE:+, the build before's picture}"
   done
done
[ $fails -eq 0 ] || { echo "vk_oit_layer: $fails failed"; exit 1; }
echo "vk_oit_layer: all passed"
