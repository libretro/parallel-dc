#!/bin/sh
# The OpenGL per-pixel renderer's layers (core/rend/oit_layer.h): a flat
# translucent rectangle over the screen, the last translucent polygon of a
# sorted pass - a game's fade - is drawn as the lists are put on the
# picture, each of its fragments putting its pixel together, and not kept
# in the lists. On a real OpenGL with no screen (gl_frames.c, Mesa's
# surfaceless EGL: llvmpipe), 140 frames of each of the test discs of
# tools/vulkan/vk_oit_layer.sh and one more (tools/threads/live_disc.py),
# with TA processing on the CPU and on the GPU:
#  - with one (--fade), and with one in each of its two passes, whose lists
#    are put together in different places, clipped in some frames and not
#    in others (--fade-both): layers were drawn; every frame that of the
#    build before (BEFORE=core.so) and of the build that keeps every
#    fragment (KEPT=core.so: the core with GL4_OIT_TEST_NO_LAYER defined in
#    gl4/gldraw.c); the fragments the renderer counted fewer than that
#    build's by the rectangles' pixels in the 48 frames with an alpha their
#    blend keeps: none more, none fewer;
#  - with a fragment buffer that holds a few of a frame's (GLF_SSBO_MAX):
#    layers drawn in bands, the pictures those drawn whole;
#  - of polygons that are nearly one (--fade-not): no layer drawn, every
#    fragment kept, the frames those of the other builds;
#  - nothing compiled inside retro_run, and no OpenGL error.
#
#   [BEFORE=before.so] [KEPT=kept.so] sh tools/gl/gl_oit_layer.sh [core.so]
#
# KEEP=1: the pictures and logs are kept, in $TMPDIR/gl_oit_layer.<pid>.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
[ -z "${BEFORE:-}" ] || BEFORE=$(readlink -f "$BEFORE")
[ -z "${KEPT:-}" ] || KEPT=$(readlink -f "$KEPT")
WORK=${TMPDIR:-/tmp}/gl_oit_layer.$$
mkdir -p "$WORK"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$WORK"' EXIT
fails=0
${CC:-cc} -O1 -g -Wall -o "$WORK/gl_frames" tools/gl/gl_frames.c -lEGL -lGL -ldl
for d in fade fade-both fade-not; do
   mkdir -p "$WORK/$d"
   python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi" --$d > /dev/null
done
# The rectangle's pixels, of the 640 by 480 picture (four to one of the
# program's 320 by 240), in its clipping rectangle, tiles 1 to 8 by 1 to 6,
# and (_WHOLE) without one, less what is in front of it there: in the first
# pass an opaque polygon (x 270 to 310, y 100 to 140); in the second also
# what of the first's translucent ones was, as they write depth: one of x
# 205 to 300, y 60 to 120, and twelve small ones, 17.5 by 16 together
FIRST=$(( (8 * 32 * 6 * 32 - (288 - 270) * (140 - 100)) * 4 ))
SECOND=$(( FIRST - ((288 - 205) * (120 - 60) - (288 - 270) * (120 - 100) + 35 * 16 / 2) * 4 ))
FIRST_WHOLE=$(( (320 * 240 - (310 - 270) * (140 - 100)) * 4 ))
SECOND_WHOLE=$(( FIRST_WHOLE - ((300 - 205) * (120 - 60) - (300 - 270) * (120 - 100) + 35 * 16 / 2) * 4 ))

# run @1 (a core) on disc @2 with TA processing on the @3, to @4.raw, @4.log
# and @4.frames (every frame's sum)
run() {
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"
   GLF_VERBOSE=1 GLF_EVERY=1 GLF_ERRORS=1 GLF_SLOW_COMPILE=1 GLF_COUNT_PROGRAMS=1 GLF_DIR="$WORK/dir" timeout 900 \
      "$WORK/gl_frames" "$1" "$WORK/$2/$2.gdi" "$WORK/$4.raw" 140 "reicast_alpha_sorting=per-pixel (accurate)" \
      reicast_threaded_rendering=disabled reicast_ta_processing=$3 > "$WORK/$4.log" 2>&1 \
      || { echo "  FAIL: the $4 run failed:"; tail -5 "$WORK/$4.log"; return 1; }
   grep "^frame " "$WORK/$4.log" > "$WORK/$4.frames" || { echo "  FAIL: $4: no frames"; return 1; }
}
# of @1.log: the fragments counted, the layers drawn, those in the frames counted
counted() {
   sed -n 's/.*renderer: \([0-9]*\) translucent fragments kept in the frames counted, \([0-9]*\) layers drawn in the last pass, \([0-9]*\) of them.*/\1 \2 \3/p' \
      "$WORK/$1.log" | head -n 1
}
number() {
   case "$1" in ''|*[!0-9]*) echo -1;; *) echo "$1";; esac
}

for d in fade fade-both fade-not; do
   case $d in
      fade) want=$((48 * FIRST)) ;;
      fade-both) want=$((32 * (FIRST + SECOND) + 16 * (FIRST_WHOLE + SECOND_WHOLE))) ;;
      *) want=0 ;;
   esac
   for ta in cpu gpu; do
      name=$d-$ta
      bad=0
      run "$CORE" $d $ta $name || { fails=$((fails + 1)); continue; }
      set -- $(counted $name)
      fragments=$(number "${1:-}"); layers=$(number "${2:-}")
      [ "$fragments" -gt 0 ] || { echo "  FAIL: $name: no fragment counted"; bad=1; }
      if [ $d = fade-not ]; then
         [ "$layers" -eq 0 ] || { echo "  FAIL: $name: $layers layers drawn"; bad=1; }
      else
         [ "$layers" -gt 0 ] || { echo "  FAIL: $name: no layer drawn"; bad=1; }
      fi
      if ! python3 tools/rend/raw_colours.py "$WORK/$name.raw" 16 > /dev/null; then
         echo "  FAIL: $name: drew nothing (its picture a few colours at most)"; bad=1
      fi
      if ! grep -q "^programs: 0 compiled, 0 linked, 0 loaded in retro_run" "$WORK/$name.log"; then
         echo "  FAIL: $name: compiled on the draw path: $(grep '^programs: ' "$WORK/$name.log")"; bad=1
      fi
      if [ $ta = gpu ]; then
         cmp -s "$WORK/$name.frames" "$WORK/$d-cpu.frames" \
            || { echo "  FAIL: $name: not the frames of TA processing on the CPU"; bad=1; }
         grep -q "TA processing: [1-9][0-9]* frames decoded and drawn on the GPU" "$WORK/$name.log" \
            || { echo "  FAIL: $name: no frame decoded on the GPU"; bad=1; }
      fi
      if [ -n "${BEFORE:-}" ]; then
         if run "$BEFORE" $d $ta $name.before; then
            cmp -s "$WORK/$name.frames" "$WORK/$name.before.frames" \
               || { echo "  FAIL: $name: not the frames of the build before"; bad=1; }
         else bad=1; fi
      fi
      saved=
      if [ -n "${KEPT:-}" ]; then
         if run "$KEPT" $d $ta $name.kept; then
            cmp -s "$WORK/$name.frames" "$WORK/$name.kept.frames" \
               || { echo "  FAIL: $name: not the frames of the build that keeps every fragment"; bad=1; }
            set -- $(counted $name.kept)
            [ "$(number "${2:-}")" -eq 0 ] || { echo "  FAIL: $name: KEPT drew layers: not the core with GL4_OIT_TEST_NO_LAYER"; bad=1; }
            saved=$(($(number "${1:-}") - fragments))
            [ $saved -eq $want ] || { echo "  FAIL: $name: $saved fragments fewer kept, not $want"; bad=1; }
         else bad=1; fi
      fi
      # in bands: room for 65536 fragments
      bands=
      if [ $d != fade-not ]; then
         if GLF_SSBO_MAX=1048576 run "$CORE" $d $ta $name.bands; then
            bands=$(sed -n 's/.*room for [0-9]* translucent fragments: \([0-9]*\) band.*/\1/p' "$WORK/$name.bands.log" | sort -n | tail -n 1)
            [ "${bands:-0}" -ge 2 ] || { echo "  FAIL: $name: not drawn in bands with room for 65536 fragments"; bad=1; }
            set -- $(counted $name.bands)
            [ "$(number "${2:-}")" -eq "$layers" ] || { echo "  FAIL: $name: ${2:-0} layers drawn in bands, $layers whole"; bad=1; }
            # (the first frames of a scene are drawn before their fragments
            # were counted, and without room for all: those of a rectangle
            # half seen through, frames 114 to 124, long after)
            grep -E "^frame (11[4-9]|12[0-4]) " "$WORK/$name.frames" > "$WORK/a.frames"
            grep -E "^frame (11[4-9]|12[0-4]) " "$WORK/$name.bands.frames" > "$WORK/b.frames"
            [ -s "$WORK/a.frames" ] && cmp -s "$WORK/a.frames" "$WORK/b.frames" \
               || { echo "  FAIL: $name: in bands, not the pictures drawn whole"; bad=1; }
            cmp -s "$WORK/$name.raw" "$WORK/$name.bands.raw" \
               || { echo "  FAIL: $name: in bands, not the last picture drawn whole"; bad=1; }
         else bad=1; fi
      fi
      fails=$((fails + bad))
      [ $bad -ne 0 ] || echo "ok    $name: $layers layers drawn, $(wc -l < "$WORK/$name.frames") frames${BEFORE:+, the build before's}${saved:+, $saved fragments fewer kept}${bands:+; up to $bands bands, the pictures drawn whole}"
   done
done
[ $fails -eq 0 ] || { echo "gl_oit_layer: $fails failed"; exit 1; }
echo "gl_oit_layer: all passed"
