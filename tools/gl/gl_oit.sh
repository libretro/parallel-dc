#!/bin/sh
# The OpenGL per-pixel renderer (OpenGL 4.3, rend/gl4) on a frontend that
# draws with a real OpenGL and no screen (gl_frames.c, Mesa's surfaceless
# EGL: llvmpipe), its lists:
#  - in the sources: the last pass (abuffer.c's final shader) reads each
#    fragment of a pixel's list once and sorts and blends what it read,
#    and empties the list itself; no pass of the clear shader is drawn
#    during a frame (only when the lists are made);
#  - on the test discs (tools/threads/live_disc.py), with TA processing on
#    the CPU and on the GPU: given the build before (BEFORE=core.so),
#    every frame the same as its, frame for frame - what the lists put
#    together never changes unnoticed;
#  - with a fragment buffer that holds a few of a frame's fragments
#    (GLF_SSBO_MAX), the frames drawn in bands (rend/oit_bands.h), with TA
#    processing on the CPU each band drawing only the polygons in its rows
#    (rend/oit_cull.h, which the renderer counts), and the last picture
#    the one drawn whole, to the byte.
#
#   [BEFORE=before.so] sh tools/gl/gl_oit.sh [core.so]
#
# KEEP=1: the pictures and logs are kept, in $TMPDIR/gl_oit.<pid>.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
[ -z "${BEFORE:-}" ] || BEFORE=$(readlink -f "$BEFORE")
WORK=${TMPDIR:-/tmp}/gl_oit.$$
mkdir -p "$WORK"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$WORK"' EXIT
fails=0

# The sources: the final shader stores the list's end where it read the
# list (and where a layer had: gl_oit_layer.sh), and the clear shader is drawn in initABuffer() alone
final=$(sed -n '/^const char \*const gl4OitResolveShader/,/^static const char \*clear_shader_source/p' core/rend/gl4/abuffer.c)
if [ "$(echo "$final" | grep -c 'imageStore(abufferPointerImg, coords, uvec4(EOL))')" -ne 2 ]; then
   echo "  FAIL: the final shader does not empty the lists it reads"; fails=$((fails + 1))
fi
if [ "$(echo "$final" | grep -c 'pixels\[')" -ne 1 ]; then
   echo "  FAIL: the final shader reads the fragment buffer at more than one place"; fails=$((fails + 1))
fi
clears=$(awk '/^void initABuffer/ { f = "init" } /^[a-z].*\(/ && !/^void initABuffer/ { f = "other" } /glc_use_program\(g_abuffer_clear_shader.program\)/ { print f }' core/rend/gl4/abuffer.c | sort | uniq -c)
if echo "$clears" | grep -q other; then
   echo "  FAIL: the clear shader drawn outside initABuffer(): $clears"; fails=$((fails + 1))
fi

${CC:-cc} -O1 -g -Wall -o "$WORK/gl_frames" tools/gl/gl_frames.c -lEGL -lGL -ldl
DISCS="plain blend cull atlas"
for d in $DISCS; do
   mkdir -p "$WORK/$d"
   if [ $d = plain ]; then python3 tools/threads/live_disc.py "$WORK/$d/test.gdi"
   else python3 tools/threads/live_disc.py "$WORK/$d/test.gdi" --$d; fi > /dev/null
done
PIX="reicast_alpha_sorting=per-pixel (accurate)"

# run <core> <disc> <name> <options...>: 100 frames, every one's sum, from nothing kept
run() {
   run_core=$1; run_disc=$2; run_name=$3; shift 3
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"
   GLF_VERBOSE=1 GLF_EVERY=1 GLF_DIR="$WORK/dir" timeout 600 "$WORK/gl_frames" "$run_core" "$WORK/$run_disc/test.gdi" \
      "$WORK/$run_name.raw" 100 "$PIX" reicast_threaded_rendering=disabled "$@" > "$WORK/$run_name.log" 2>&1 \
      || { echo "  FAIL: the $run_name run failed:"; tail -5 "$WORK/$run_name.log"; return 1; }
}

for d in $DISCS; do
   for ta in cpu gpu; do
      name=$d-$ta
      run "$CORE" $d $name reicast_ta_processing=$ta || { fails=$((fails + 1)); continue; }
      grep "^frame " "$WORK/$name.log" > "$WORK/$name.frames" || true
      n=$(wc -l < "$WORK/$name.frames")
      if ! python3 tools/rend/raw_colours.py "$WORK/$name.raw" 16 > /dev/null; then
         echo "  FAIL: $name: drew nothing (its picture a few colours at most)"; fails=$((fails + 1)); continue
      fi
      if [ -n "${BEFORE:-}" ]; then
         run "$BEFORE" $d $name.before reicast_ta_processing=$ta || { fails=$((fails + 1)); continue; }
         grep "^frame " "$WORK/$name.before.log" > "$WORK/$name.before.frames" || true
         if [ "$n" -eq 0 ] || ! cmp -s "$WORK/$name.frames" "$WORK/$name.before.frames"; then
            echo "  FAIL: $name: not the frames of the build before ($n frames)"; fails=$((fails + 1)); continue
         fi
      fi
      # in bands: room for 4096 fragments
      GLF_SSBO_MAX=65536 run "$CORE" $d $name.bands reicast_ta_processing=$ta || { fails=$((fails + 1)); continue; }
      bands=$(sed -n 's/.*OpenGL per-pixel renderer: room for [0-9]* translucent fragments: \([0-9]*\) band.*/\1/p' "$WORK/$name.bands.log" \
         | sort -n | tail -n 1)
      left=$(sed -n 's/.*in bands, \([0-9]*\) polygons drawn, \([0-9]*\) left out.*/\1 \2/p' "$WORK/$name.bands.log" | head -n 1)
      bad=0
      if [ -z "$bands" ] || [ "$bands" -lt 2 ]; then
         echo "  FAIL: $name: not drawn in bands with room for 4096 fragments"; bad=1
      fi
      if [ $ta = gpu ]; then
         left="${left:-0 0}"
      elif [ -z "$left" ] || [ "${left#* }" -eq 0 ]; then
         echo "  FAIL: $name: no band left out a polygon not in its rows (${left:-nothing counted})"; bad=1
      fi
      if ! cmp -s "$WORK/$name.raw" "$WORK/$name.bands.raw"; then
         echo "  FAIL: $name: in bands, not the picture drawn whole"; bad=1
      fi
      fails=$((fails + bad))
      [ $bad -ne 0 ] || echo "ok    $name: $n frames${BEFORE:+, the build before's}; up to $bands bands, polygons drawn and left out of bands: ${left% *}, ${left#* }; the picture drawn whole"
   done
done
[ $fails -eq 0 ] || { echo "gl_oit: $fails failed"; exit 1; }
echo "gl_oit: all passed"
