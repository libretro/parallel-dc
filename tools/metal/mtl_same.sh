#!/bin/sh
# The Metal renderer with no Mac: its pictures against the Vulkan
# per-triangle renderer's, on the test discs (tools/threads/live_disc.py),
# from one build of the core that has both.
#
#   sh tools/metal/mtl_same.sh core.so
#
# core.so is built with HAVE_METAL=1 METAL_INCLUDE=$PWD/tools/metal/include
# METAL_LIB=-Wl,-z,undefs: the Objective-C runtime is the frontend's here.
#
# Metal is mtlsim.h's: it draws in software, running the AIR the core ships
# (core/rend/metal/mtl_air.inc, which air_native.py takes out of its
# containers and makes this machine's code of) for every vertex and pixel,
# runs what it is given as late as it may, and counts what Metal or
# libretro_metal.h does not allow: a pipeline state, a pass and a draw that
# do not go together, something not bound or of another kind, an object let
# go of too soon or never, a picture written while the frontend has it. One
# fails the run, as does anything made or allocated while the game runs.
# mtl_frames.c is the frontend.
#
# The pictures are compared to a step of 255 a channel, with the stand-in
# filtering and blending in as few bits as lavapipe does (mtlsim_lavapipe
# in mtlsim.h): another Vulkan driver's differ by more. What this does not
# show: whether Apple's Metal takes the AIR (mac_check.sh, on a Mac),
# anisotropic filtering (mtlsim has none, and the runs that would show it
# turn it off), a GPU's own filtering and interpolation, and its speed.
#
# SANITIZE=address|undefined: core.so is built with DEBUG_ASAN=1 or
# DEBUG_UBSAN=1, and this frontend and its GPU with the same: no report of
# the sanitizer is what the runs are for then, and Vulkan is not run.
#
# PICTURES=dir: Vulkan's pictures are left there, for mac_check.sh.
#
# ONLY="name ..." for some of the runs. KEEP=1: the logs and pictures are
# kept, in $TMPDIR/mtl_same.<pid>. Needs a Vulkan driver (lavapipe will do:
# VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json), python3, and clang
# and llvm-dis (CLANG, LLVM_DIS) of LLVM 15 or later; x86-64.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
WORK=$(readlink -f "${TMPDIR:-/tmp}")/mtl_same.$$
mkdir -p "$WORK"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$WORK"' EXIT
LVP=/usr/share/vulkan/icd.d/lvp_icd.json
[ -f $LVP ] && [ -z "${VK_DRIVER_FILES:-}${VK_ICD_FILENAMES:-}" ] && export VK_DRIVER_FILES=$LVP
CC=${CC:-cc}
FLAGS="-Wall -Wextra -Wdeclaration-after-statement -isystem tools/metal/include -Itools/metal -Icore/libretro-common/include"
$CC -O1 -Wall -I./core/libretro-common/include -I./core/deps/khronos \
   -DTARGET_NO_THREADS -o "$WORK/vk_hdr" tools/vulkan/vk_hdr.c tools/rend/alloc_count.c tools/hdr/hdr_post_ref.c \
   core/rend/hdr/hdr_output.c core/rend/hdr/hdr_transform.c core/rend/hdr/hdr_aces2.c \
   core/rend/hdr/hdr_libretro.c core/rend/hdr/hdr_display.c -ldl -lm -lpthread
# (the allocations are not counted with a sanitizer, which has its own malloc)
count=-DALLOC_COUNT
case "${SANITIZE:-}" in
"") ;;
address|undefined)
   count="-fsanitize=$SANITIZE -fno-sanitize-recover=all"
   export ASAN_OPTIONS=halt_on_error=1:detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ;;
*) echo "mtl_same: SANITIZE is address or undefined" >&2; exit 2 ;;
esac
CLANG=${CLANG:-$(command -v clang || ls /usr/bin/clang-[0-9]* 2>/dev/null | sort -V | tail -n 1)}
export LLVM_DIS="${LLVM_DIS:-$(command -v llvm-dis || ls /usr/bin/llvm-dis-* 2>/dev/null | sort -V | tail -n 1)}"
mkdir "$WORK/air"
python3 -I tools/metal/air_native.py core/rend/metal/mtl_air.inc "$WORK/air"
# (nothing fused, as in what the pictures are compared with)
find "$WORK/air" -name '*.ll' | xargs -P "$(nproc)" -I{} "$CLANG" -O2 -fPIC -ffp-contract=off -Wno-override-module -c {} -o {}.o
# (no call made last in place of a return: what mtlsim allocates would be
# taken for the core's)
fma=; grep -qw fma /proc/cpuinfo && fma=-mfma
# shellcheck disable=SC2086
$CC -std=gnu99 -O3 -g -Wall -Wextra -Wno-clobbered -ffp-contract=off -fno-optimize-sibling-calls $fma ${SANITIZE:+-fsanitize=$SANITIZE -fno-sanitize-recover=all} \
   -Itools/metal/include -Itools/metal -c -o "$WORK/mtlsim.o" tools/metal/mtlsim.c
# shellcheck disable=SC2086
$CC -O2 -g $FLAGS $count -rdynamic -o "$WORK/mtl_frames" tools/metal/mtl_frames.c tools/rend/alloc_count.c \
   "$WORK/mtlsim.o" "$WORK/air/air_native.c" "$WORK"/air/*.o -ldl -lm -lpthread
$CC -O1 -Wall -shared -fPIC -o "$WORK/objc_none.so" tools/metal/objc_none.c
fails=0
disc() { # disc NAME: made once
   [ -d "$WORK/$1" ] && return 0
   mkdir "$WORK/$1"
   if [ "$1" = plain ]; then python3 tools/threads/live_disc.py "$WORK/$1/$1.gdi"
   else python3 tools/threads/live_disc.py "$WORK/$1/$1.gdi" "--$1"; fi > /dev/null
}
wanted() { [ -z "${ONLY:-}" ] || case " $ONLY " in *" $1 "*) true ;; *) false ;; esac; }

# run NAME DISC STEP PIXELS [environment...] -- [options...]
#    80 frames of the disc: the last picture's channels no more than STEP
#    from Vulkan's in all but PIXELS pixels, Vulkan's drawn with the option
#    $VK in place of the run's (the first of two counts), for one Metal's is
#    changed to. The discs' scenes start at the
#    64th; what is drawn before the 62nd is left out, as it takes long.
run() {
   name=$1; d=$2; step=$3; pixels=$4; shift 4
   envs=
   while [ "$1" != -- ]; do envs="$envs $1"; shift; done
   shift
   wanted "$name" || return 0
   disc "$d"
   rm -rf "$WORK/dir"; mkdir "$WORK/dir"
   # shellcheck disable=SC2086
   if [ -z "${SANITIZE:-}" ] && ! env LD_PRELOAD="$WORK/objc_none.so" VKH_DIR="$WORK/dir" $envs timeout 600 "$WORK/vk_hdr" "$CORE" "$WORK/$d/$d.gdi" "$WORK/$name.vk.raw" 80 ${VK:+"$VK"} "$@" \
         > "$WORK/$name.vk.log" 2>&1; then
      echo "  FAIL: $name: Vulkan did not run:"; tail -n 3 "$WORK/$name.vk.log"; fails=$((fails + 1)); return 0
   fi
   rm -rf "$WORK/dir"; mkdir "$WORK/dir"
   # shellcheck disable=SC2086
   if ! env MTLF_DIR="$WORK/dir" MTLF_DRAW_FROM=62 MTLF_ALLOCS=20 MTLF_LAVAPIPE=1 $envs ${MTLF_LATE_MOST:+MTLF_LATE=$MTLF_LATE_MOST} timeout 1200 "$WORK/mtl_frames" "$CORE" \
         "$WORK/$d/$d.gdi" "$WORK/$name.mtl.raw" 80 "$@" > "$WORK/$name.mtl.log" 2>&1 \
         || { [ -z "${SANITIZE:-}" ] && ! grep -q 'during play.*: 0 heap allocations' "$WORK/$name.mtl.log"; }; then
      echo "  FAIL: $name:"; grep -v bios "$WORK/$name.mtl.log" | tail -n 12; fails=$((fails + 1)); return 0
   fi
   if [ -n "${SANITIZE:-}" ]; then
      echo "ok    $name: the $SANITIZE sanitizer has nothing to say"; return 0
   fi
   [ -z "${PICTURES:-}" ] || { mkdir -p "$PICTURES" && cp "$WORK/$name.vk.raw" "$PICTURES/"; }
   if said=$("$WORK/mtl_frames" --compare "$WORK/$name.vk.raw" "$WORK/$name.mtl.raw" "$step" "$pixels"); then
      echo "ok    $name: $said"
   else
      echo "  FAIL: $name: not Vulkan's picture: $said"; fails=$((fails + 1))
   fi
}
TRI="reicast_alpha_sorting=per-triangle (normal)"
STRIP="reicast_alpha_sorting=per-strip (fast, least accurate)"
PIX="reicast_alpha_sorting=per-pixel (accurate)"
SHARP=reicast_anisotropic_filtering=off

# (MTLF_LATE: a shape of texture the pool every renderer sizes the same way,
# rend/tex_pool.h, has too few of for the disc: one made is its own late one)
# every way there is to shade, sort and blend; the pixels over: some of up to
# seven polygons on one another, each a step of rounding, and with SSAA some
# with a sample right between two texels, which either may be taken for
run shades shades 1 8 -- "$TRI" $SHARP
run shades-strip shades 1 8 -- "$STRIP" $SHARP
# (what is a step of 255 before the write-out can be one of 32 after it)
run shades-writeout shades 8 8 -- "$TRI" $SHARP reicast_pvr2_scaler=enabled
# (its textures are a texel a pixel at 2x: at 1x each pixel is on an edge)
run atlas atlas 1 0 -- "$TRI" reicast_internal_resolution=1280x960
run cull cull 1 0 -- "$TRI"
run blend blend 1 0 -- "$STRIP"
run clip clip 1 0 -- "$TRI"
run slant slant 1 0 -- "$TRI"
run heavy heavy 1 0 -- "$TRI"
run fade fade-not 1 0 -- "$TRI"
run retex retex 1 0 MTLF_LATE=1 -- "$TRI"
run odd odd 1 0 MTLF_LATE=1 -- "$TRI"
run dma dma 1 0 -- "$TRI"
run rtt-finer dma 1 0 -- "$TRI" reicast_render_to_texture_upscaling=2x
run upscaled retex 1 0 MTLF_LATE=1 -- "$TRI" reicast_texupscale=2x
run wide plain 1 0 -- "$TRI" reicast_widescreen_hack=enabled
run vmu plain 1 0 -- "$TRI" reicast_vmu1_screen_display=enabled reicast_vmu1_screen_size_mult=2x reicast_vmu1_screen_opacity=50%
run one-thread dma 1 0 -- "$TRI" reicast_threaded_rendering=disabled
# (4x: lavapipe has 4 samples and no other number)
# SSAA: the samples, those shaded once a pixel, volumes, sorting, the write-out
run ssaa shades 1 8 -- "$TRI" $SHARP reicast_ssaa=4x
run ssaa-strip shades 1 8 -- "$STRIP" $SHARP reicast_ssaa=4x
run ssaa-writeout shades 8 8 -- "$TRI" $SHARP reicast_ssaa=4x reicast_pvr2_scaler=enabled
run ssaa-cull cull 1 0 -- "$TRI" reicast_ssaa=4x
run ssaa-atlas atlas 1 0 -- "$TRI" $SHARP reicast_ssaa=4x reicast_internal_resolution=1280x960
run ssaa-dma dma 1 0 -- "$TRI" reicast_ssaa=4x
run ssaa-slant slant 1 0 -- "$TRI" reicast_ssaa=4x
run ssaa-clip clip 1 0 -- "$TRI" reicast_ssaa=4x
run ssaa-heavy heavy 1 0 -- "$TRI" reicast_ssaa=4x
run ssaa-vmu plain 1 0 -- "$TRI" reicast_ssaa=4x reicast_vmu1_screen_display=enabled
# textures converted on the CPU: elsewhere the GPU makes them, from their bytes
CPU=reicast_gpu_texture_decode=disabled
run textures-cpu shades 1 8 -- "$TRI" $SHARP $CPU
run textures-cpu-atlas atlas 1 0 -- "$TRI" reicast_internal_resolution=1280x960 $CPU
run textures-cpu-retex retex 1 0 MTLF_LATE=1 -- "$TRI" $CPU
# ...and the two are the same to the bit, on a GPU without 16-bit formats too
# in every picture of the run - with the GPU as far behind as it gets, a
# texture whose making it has not come to yet would show in one - with no
# wait that the other has not, and nothing made or allocated in play
textures() { # textures NAME GPU DISC LAG LATE
   name=$1; gpu=$2; d=$3; lag=$4; late=$5
   wanted "$name" && [ -z "${SANITIZE:-}" ] || return 0
   disc "$d"
   for m in enabled disabled; do
      rm -rf "$WORK/dir"; mkdir "$WORK/dir"
      if ! env MTLF_DIR="$WORK/dir" MTLF_DRAW_FROM=62 MTLF_ALLOCS=20 MTLF_LATE="$late" MTLF_LAG="$lag" MTLF_ALL="$WORK/$name.$m.all" \
            ${gpu:+MTLF_GPU=$gpu} timeout 1200 "$WORK/mtl_frames" "$CORE" \
            "$WORK/$d/$d.gdi" "$WORK/$name.$m.raw" 80 "$TRI" $SHARP reicast_gpu_texture_decode=$m > "$WORK/$name.$m.log" 2>&1 \
            || ! grep -q 'during play.*: 0 heap allocations' "$WORK/$name.$m.log"; then
         echo "  FAIL: $name:"; grep -v bios "$WORK/$name.$m.log" | tail -n 12; fails=$((fails + 1)); return 0
      fi
   done
   said() { sed -n "s/^mtlsim: .*[^0-9]\\([0-9][0-9]*\\) $2.*/\\1/p; s/^mtlsim: \\([0-9][0-9]*\\) $2.*/\\1/p" "$WORK/$name.$1.log" | head -n 1; }
   # (each level made is a pass of its own)
   made=$(($(said enabled passes) - $(said disabled passes)))
   if [ "$made" -gt 0 ] && [ "$(said enabled waits)" = "$(said disabled waits)" ] \
         && [ -s "$WORK/$name.enabled.all" ] && cmp -s "$WORK/$name.enabled.all" "$WORK/$name.disabled.all"; then
      echo "ok    $name: $made levels made by the GPU, every picture as with the CPU's, no wait more"
   else
      echo "  FAIL: $name: $made levels made by the GPU, $(said enabled waits) waits and $(said disabled waits), or other pictures"
      fails=$((fails + 1))
   fi
   rm -f "$WORK/$name".*.all
}
textures textures-same "" shades 4 0
textures textures-same-other other shades 4 0
textures textures-same-behind "" retex 9 1
textures textures-same-dma "" dma 9 0
textures textures-same-atlas "" atlas 9 0
# GPU-side TA processing (the pictures are Vulkan's of lists parsed on the CPU)
TA=reicast_ta_processing=gpu
VK=reicast_ta_processing=cpu
run ta shades 1 8 -- "$TRI" $SHARP $TA
run ta-strip shades 1 8 -- "$STRIP" $SHARP $TA
run ta-atlas atlas 1 0 -- "$TRI" reicast_internal_resolution=1280x960 $TA
for d in cull blend slant clip heavy dma keep; do run ta-$d $d 1 0 -- "$TRI" $TA; done
run ta-ssaa cull 1 0 -- "$TRI" reicast_ssaa=4x $TA
run ta-other slant 1 0 MTLF_GPU=other -- "$TRI" $TA
run ta-old slant 1 0 MTLF_GPU=old -- "$TRI" $TA
run ta-pixel slant 1 0 -- "$PIX" $TA
run ta-again plain 1 0 MTLF_AGAIN=40 MTLF_ALLOCS=75 -- "$TRI" $TA
run ta-reset cull 1 0 MTLF_RESET_AT=74 MTLF_ALLOCS=75 -- "$TRI" $TA
run ta-behind plain 1 0 MTLF_LAG=9 -- "$TRI" $TA
run ta-ahead keep 1 0 MTLF_AHEAD=64 -- "$TRI" $TA
run ta-dma-behind dma 1 0 MTLF_LAG=9 -- "$TRI" $TA
VK=
# Per-pixel sorting: every blend and a second volume, volumes, sorting, more
# passes than one, renders to textures; a system that has no writes to memory
# from fragment functions sorts per triangle
run pixel shades 1 0 -- "$PIX" $SHARP
run pixel-blend blend 1 0 -- "$PIX"
run pixel-cull cull 1 0 -- "$PIX"
run pixel-slant slant 1 0 -- "$PIX"
run pixel-clip clip 1 0 -- "$PIX"
run pixel-heavy heavy 1 0 -- "$PIX"
run pixel-dma dma 1 0 -- "$PIX"
run pixel-keep keep 1 0 -- "$PIX"
run pixel-writeout heavy 8 0 -- "$PIX" reicast_pvr2_scaler=enabled
run pixel-vmu plain 1 0 -- "$PIX" reicast_vmu1_screen_display=enabled
run pixel-other slant 1 0 MTLF_GPU=other -- "$PIX"
# (where two triangles share a pixel, each sample is sorted by its own depth
# here and the pixel by one of its in Vulkan)
run pixel-ssaa shades 1 60 -- "$PIX" $SHARP reicast_ssaa=4x
run pixel-ssaa-slant slant 1 0 -- "$PIX" reicast_ssaa=4x
run pixel-ssaa-cull cull 1 0 -- "$PIX" reicast_ssaa=4x
run pixel-ssaa-writeout heavy 8 0 -- "$PIX" reicast_ssaa=4x reicast_pvr2_scaler=enabled
run pixel-ssaa-vmu plain 1 0 -- "$PIX" reicast_ssaa=4x reicast_vmu1_screen_display=enabled
run pixel-ssaa-dma dma 1 0 -- "$PIX" reicast_ssaa=4x
VK="$TRI"
run pixel-old slant 1 0 MTLF_GPU=old -- "$PIX"
VK=
# a Mac's GPU that is not Apple's (no 16-bit textures, no tile memory; it
# has 8 samples), the oldest system, and one that takes none of SSAA's
# shaders, which is drawn on without
run other retex 1 0 MTLF_GPU=other MTLF_LATE=1 -- "$TRI"
run other-ssaa slant 1 0 MTLF_GPU=other -- "$TRI" reicast_ssaa=4x
run other-ssaa8 cull 1 0 MTLF_GPU=other -- "$TRI" reicast_ssaa=8x
run old dma 1 0 MTLF_GPU=old -- "$TRI"
VK=reicast_ssaa=disabled
run no-ssaa cull 1 0 MTLF_GPU=no-ssaa -- "$TRI" reicast_ssaa=4x
VK=
# The HDR output (Color Format): Vulkan's picture within five of 1023 a
# channel (one step of 255 in the picture encoded is as much; one of 32 after
# the write-out, 40), over curves with tables of their own and without, and the post
# effects; what an exact picture encodes to is hdr_same()'s, below
hdr() { # hdr NAME DISC STEP [options...]
   name=$1; d=$2; step=$3; shift 3
   run "$name" "$d" "$step" 0 VKH_FRONTEND=hdr10 MTLF_FRONTEND=hdr10 MTLF_ALLOCS=70 -- "$TRI" $SHARP reicast_color_format=30bit_hdr "$@"
}
hdr hdr slant 5
hdr hdr-aces2 heavy 5 reicast_hdr_display_transform=aces2full
hdr hdr-filmic heavy 5 reicast_hdr_display_transform=filmiclog
hdr hdr-agx heavy 5 reicast_hdr_display_transform=agx reicast_hdr_expansion=hue
hdr hdr-post heavy 5 reicast_hdr_bloom=standard reicast_hdr_halation=subtle reicast_hdr_chromatic=subtle
hdr hdr-pyramid heavy 5 reicast_hdr_bloom=intense reicast_hdr_bloom_convolution=enabled reicast_hdr_post_compact=enabled
hdr hdr-writeout heavy 40 reicast_pvr2_scaler=enabled
# the 24-bit picture, and the HDR output of it, against the encode on the CPU
# (vk_hdr --compare, --post)
hdr_same() { # hdr_same NAME FRONTEND FORMAT CHECK [options...]
   name=$1; fe=$2; format=$3; check=$4; shift 4
   wanted "$name" && [ -z "${SANITIZE:-}" ] || return 0
   disc shades
   for f in 24bit $format; do
      rm -rf "$WORK/dir"; mkdir "$WORK/dir"
      if ! env MTLF_DIR="$WORK/dir" MTLF_DRAW_FROM=62 MTLF_FRONTEND=$fe timeout 1200 "$WORK/mtl_frames" "$CORE" \
            "$WORK/shades/shades.gdi" "$WORK/$name.$f.raw" 80 "$TRI" $SHARP reicast_color_format=$f "$@" > "$WORK/$name.$f.log" 2>&1; then
         echo "  FAIL: $name:"; grep -v bios "$WORK/$name.$f.log" | tail -n 12; fails=$((fails + 1)); return 0
      fi
   done
   if said=$("$WORK/vk_hdr" "$check" "$WORK/$name.24bit.raw" "$WORK/$name.$format.raw" "$@" 2>&1); then
      echo "ok    $name: $(echo "$said" | tail -n 1)"
   else
      echo "  FAIL: $name: not what the CPU makes of the picture: $said"; fails=$((fails + 1))
   fi
}
hdr_same hdr10-cpu hdr10 30bit_hdr --compare
hdr_same scrgb-cpu scrgb 64bit_scrgb --compare
hdr_same scrgb-post-cpu scrgb 64bit_scrgb --post reicast_hdr_bloom=standard reicast_hdr_halation=strong
# a frontend that presents no HDR is given the 24-bit picture
run hdr-refused plain 1 0 -- "$TRI" reicast_color_format=30bit_hdr
# the frontend's side: the context made again on another device; pictures
# it does not show, so that its index stays; two indexes and one;
# every picture read at once, and again when its index comes round; run-ahead
# (what is made for the new context, or a new size, is made between frames:
# allocations are counted from after it)
run reset cull 1 0 MTLF_RESET_AT=74 MTLF_ALLOCS=75 --
run skip plain 1 0 MTLF_SKIP=2 --
run skip3 plain 1 0 MTLF_SKIP=3 MTLF_INDEXES=2 --
run index plain 1 0 MTLF_INDEXES=1 --
run all dma 1 0 MTLF_ALL=/dev/null --
# (a GPU behind by more than there is room for: frames are left out, and
# nothing is waited for)
run behind plain 1 0 MTLF_LAG=9 --
run ahead keep 1 0 MTLF_AHEAD=64 --
# options changed while the game runs (of another size, the pictures the
# frontend still has are made again when it is done with them)
VK=reicast_internal_resolution=1280x960
run change-size plain 1 0 MTLF_OPTS_AT=70:$VK MTLF_ALLOCS=75 --
VK=reicast_pvr2_scaler=enabled
run change-writeout plain 1 0 MTLF_OPTS_AT=70:$VK MTLF_ALLOCS=72 --
VK=reicast_ssaa=4x
run change-ssaa cull 1 0 MTLF_OPTS_AT=70:$VK MTLF_ALLOCS=75 --
VK=reicast_render_to_texture_upscaling=2x
run change-rtt dma 1 0 MTLF_OPTS_AT=70:$VK MTLF_ALLOCS=72 --
VK=
# the renderer made again in the same context, time after time: all it had
# is given back
run again plain 1 0 MTLF_AGAIN=40 MTLF_ALLOCS=75 --
[ $fails -eq 0 ] || { echo "mtl_same: $fails failed"; exit 1; }
if [ -n "${SANITIZE:-}" ]; then echo "mtl_same: the $SANITIZE sanitizer has nothing to say"
else echo "mtl_same: every picture is Vulkan's"; fi
