#!/bin/sh
# The deko3d renderer (the Switch's) with no console: its pictures against
# the Vulkan per-triangle renderer's, on the test discs
# (tools/threads/live_disc.py), from one build of the core that has both.
#
#   sh tools/deko3d/dk_same.sh core.so
#
# core.so is built with HAVE_DEKO3D=1 DEKO3D_INCLUDE=$PWD/tools/deko3d/include.
#
# deko3d is dk_mock.h's: it draws in software, running the shaders' own
# machine code (dk_dksh.inc, as it ships) for every vertex and pixel, runs
# what it is given as late as it may, and counts what the API, the GPU or
# libretro_deko3d.h does not allow: a missing barrier, memory or a
# descriptor changed or gone while the GPU has still to read it, a picture
# written while the frontend has it. One fails the run, as does any
# allocation while the game runs. dk_frames.c is the frontend.
#
# The pictures are compared to a step of 255 a channel, but for the few
# pixels each run may have over (Vulkan's own rounding of a filter's
# weights is not deko3d's). What this does not show: anisotropic filtering
# (the mock has none, and the runs that would show it turn it off), the
# last bits of the Switch's own filtering and interpolation, and its speed.
# tools/deko3d/dk_real.sh has deko3d's own checks.
#
# SANITIZE=address|undefined: core.so is built with DEBUG_ASAN=1 or
# DEBUG_UBSAN=1, and this frontend and its GPU with the same: no report of
# the sanitizer is what the runs are for then, and Vulkan is not run.
#
# ONLY="name ..." for some of the runs. KEEP=1: the logs and pictures are
# kept, in $TMPDIR/dk_same.<pid>. Needs a Vulkan driver (lavapipe will do:
# VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json) and python3.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
WORK=$(readlink -f "${TMPDIR:-/tmp}")/dk_same.$$
mkdir -p "$WORK"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$WORK"' EXIT
LVP=/usr/share/vulkan/icd.d/lvp_icd.json
[ -f $LVP ] && [ -z "${VK_DRIVER_FILES:-}${VK_ICD_FILENAMES:-}" ] && export VK_DRIVER_FILES=$LVP
CC=${CC:-cc}
FLAGS="-Wall -Wextra -Wdeclaration-after-statement -isystem tools/deko3d/include -Icore/libretro-common/include"
$CC -O1 -Wall -I./core/libretro-common/include -I./core/deps/khronos \
   -DTARGET_NO_THREADS -o "$WORK/vk_hdr" tools/vulkan/vk_hdr.c tools/rend/alloc_count.c tools/hdr/hdr_post_ref.c \
   core/rend/hdr/hdr_output.c core/rend/hdr/hdr_transform.c core/rend/hdr/hdr_aces2.c \
   core/rend/hdr/hdr_libretro.c core/rend/hdr/hdr_display.c -ldl -lm -lpthread
# (-O2 whatever CFLAGS are: a frame is a few hundred million instructions;
# the allocations are not counted with a sanitizer, which has its own malloc)
count=-DALLOC_COUNT
case "${SANITIZE:-}" in
"") ;;
address|undefined)
   count="-fsanitize=$SANITIZE -fno-sanitize-recover=all"
   export ASAN_OPTIONS=halt_on_error=1:detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ;;
*) echo "dk_same: SANITIZE is address or undefined" >&2; exit 2 ;;
esac
# shellcheck disable=SC2086
$CC -O2 -g $FLAGS $count -rdynamic -o "$WORK/dk_frames" tools/deko3d/dk_frames.c tools/deko3d/dk_mock_api.c \
   tools/deko3d/dk_mock_draw.c tools/deko3d/gm20b.c tools/rend/alloc_count.c -ldl -lm
$CC -O1 $FLAGS -DDKF_NO_LIBRARY -o "$WORK/dk_frames_none" tools/deko3d/dk_frames.c -ldl
fails=0
disc() { # disc NAME: made once
   [ -d "$WORK/$1" ] && return 0
   mkdir "$WORK/$1"
   if [ "$1" = plain ]; then python3 tools/threads/live_disc.py "$WORK/$1/$1.gdi"
   else python3 tools/threads/live_disc.py "$WORK/$1/$1.gdi" "--$1"; fi > /dev/null
}
wanted() { [ -z "${ONLY:-}" ] || case " $ONLY " in *" $1 "*) true ;; *) false ;; esac; }

# A frontend with no deko3d library is never asked for the context
disc plain
if wanted none && [ -z "${SANITIZE:-}" ]; then
   if "$WORK/dk_frames_none" --none "$CORE" "$WORK/plain/plain.gdi" > "$WORK/none.log" 2>&1; then
      echo "ok    none: $(tail -n 1 "$WORK/none.log")"
   else
      echo "  FAIL: none:"; tail -n 5 "$WORK/none.log"; fails=$((fails + 1))
   fi
fi

# run NAME DISC STEP PIXELS [environment...] -- [options...]
#    80 frames of the disc: the last picture's channels no more than STEP
#    from Vulkan's in all but PIXELS pixels, Vulkan's drawn with the options
#    $VK as well, for one deko3d's is changed to. The discs' scenes start at the
#    64th; what is drawn before the 62nd is left out, as it takes long.
run() {
   name=$1; d=$2; step=$3; pixels=$4; shift 4
   envs=
   while [ "$1" != -- ]; do envs="$envs $1"; shift; done
   shift
   wanted "$name" || return 0
   disc "$d"
   rm -rf "$WORK/dir"; mkdir "$WORK/dir"
   if [ -z "${SANITIZE:-}" ] && ! VKH_DIR="$WORK/dir" timeout 600 "$WORK/vk_hdr" "$CORE" "$WORK/$d/$d.gdi" "$WORK/$name.vk.raw" 80 "$@" ${VK:-} \
         > "$WORK/$name.vk.log" 2>&1; then
      echo "  FAIL: $name: Vulkan did not run:"; tail -n 3 "$WORK/$name.vk.log"; fails=$((fails + 1)); return 0
   fi
   rm -rf "$WORK/dir"; mkdir "$WORK/dir"
   # shellcheck disable=SC2086
   if ! env DKF_DIR="$WORK/dir" DKF_DRAW_FROM=62 DKF_ALLOCS=20 $envs timeout 1200 "$WORK/dk_frames" "$CORE" \
         "$WORK/$d/$d.gdi" "$WORK/$name.dk.raw" 80 "$@" > "$WORK/$name.dk.log" 2>&1 \
         || { [ -z "${SANITIZE:-}" ] && ! grep -q 'during play.*: 0 heap allocations' "$WORK/$name.dk.log"; }; then
      echo "  FAIL: $name:"; grep -v bios "$WORK/$name.dk.log" | tail -n 12; fails=$((fails + 1)); return 0
   fi
   if [ -n "${SANITIZE:-}" ]; then
      echo "ok    $name: the $SANITIZE sanitizer has nothing to say"; return 0
   fi
   if said=$("$WORK/dk_frames" --compare "$WORK/$name.vk.raw" "$WORK/$name.dk.raw" "$step" "$pixels"); then
      echo "ok    $name: $said"
   else
      echo "  FAIL: $name: not Vulkan's picture: $said"; fails=$((fails + 1))
   fi
}
TRI="reicast_alpha_sorting=per-triangle (normal)"
STRIP="reicast_alpha_sorting=per-strip (fast, least accurate)"
SHARP=reicast_anisotropic_filtering=off

# every way there is to shade, sort and blend
run shades shades 1 500 -- "$TRI" $SHARP
run shades-strip shades 1 500 -- "$STRIP" $SHARP
# (what is a step of 255 before the write-out can be one of 32 after it)
run shades-writeout shades 8 450 -- "$TRI" $SHARP reicast_pvr2_scaler=enabled
# (its textures are a texel a pixel at 2x: at 1x each pixel is on an edge)
run atlas atlas 1 0 -- "$TRI" reicast_internal_resolution=1280x960
run cull cull 1 0 -- "$TRI"
run blend blend 1 0 -- "$STRIP"
run clip clip 1 0 -- "$TRI"
run slant slant 1 0 -- "$TRI"
run heavy heavy 1 0 -- "$TRI"
run fade fade-not 1 0 -- "$TRI"
run retex retex 1 0 -- "$TRI"
run odd odd 1 0 -- "$TRI"
run dma dma 1 0 -- "$TRI"
run rtt-finer dma 1 0 -- "$TRI" reicast_render_to_texture_upscaling=2x
run upscaled retex 1 0 -- "$TRI" reicast_texupscale=2x
run wide plain 1 0 -- "$TRI" reicast_widescreen_hack=enabled
run vmu plain 1 0 -- "$TRI" reicast_vmu1_screen_display=enabled reicast_vmu1_screen_size_mult=2x reicast_vmu1_screen_opacity=50%
run one-thread dma 1 0 -- "$TRI" reicast_threaded_rendering=disabled
# the frontend's side: the context made again on another device; pictures
# it does not show, so that its index stays; two indexes and one;
# every picture read at once, and again when its index comes round; run-ahead
# (what is made for the new context, or a new size, is made between frames:
# allocations are counted from after it)
run reset cull 1 0 DKF_RESET_AT=74 DKF_ALLOCS=75 --
run skip plain 1 0 DKF_SKIP=2 --
run skip3 plain 1 0 DKF_SKIP=3 DKF_INDEXES=2 --
run index plain 1 0 DKF_INDEXES=1 --
run all dma 1 0 DKF_ALL=/dev/null --
run ahead keep 1 0 DKF_AHEAD=64 --
# options changed while the game runs (of another size, the pictures the
# frontend still has are made again when it is done with them)
VK=reicast_internal_resolution=1280x960
run change-size plain 1 0 DKF_OPTS_AT=70:$VK DKF_ALLOCS=75 --
VK=reicast_pvr2_scaler=enabled
run change-writeout plain 1 0 DKF_OPTS_AT=70:$VK DKF_ALLOCS=72 --
VK=reicast_render_to_texture_upscaling=2x
run change-rtt dma 1 0 DKF_OPTS_AT=70:$VK DKF_ALLOCS=72 --
VK=
# the renderer made again in the same context, time after time: all it had
# is given back
run again plain 1 0 DKF_AGAIN=40 DKF_ALLOCS=75 --
[ $fails -eq 0 ] || { echo "dk_same: $fails failed"; exit 1; }
if [ -n "${SANITIZE:-}" ]; then echo "dk_same: the $SANITIZE sanitizer has nothing to say"
else echo "dk_same: every picture is Vulkan's"; fi
