#!/bin/sh
# Direct3D 9 in shader model 2 draws what it draws in shader model 3: the
# core's Windows build under wine, on a frontend (tools/rend/d3d9_frames.c)
# whose device is wine's own, and then one of shader model 2 - which has no
# more than such a card and calls anything else a fault: the shaders,
# textures of 2048 with powers of two alone repeated, no float depth; and
# "bare", with 16 bit indexes, no dynamic textures and two triangles a draw.
# The test discs (tools/threads/live_disc.py: plain, the texture atlas, DMA
# over renders to textures, clipping, polygons shaded in every way there is,
# those with trilinear filtering), every frame compared: no fault, and no
# more than a pixel in a thousand another, by one step of 255. (Smooth
# shading for flat: wine has flat colours in shader model 2 alone.) Then a
# VMU's screen over the picture, a larger picture, renders to textures twice
# as large, sorting by strip, threaded rendering off, and the options that
# ask for more than the card has (textures 6 times as large, renders to
# textures 3 times, textures drawn on the GPU), brought down to what it has;
# a picture larger than its textures, said; and a device of shader model 1,
# refused, and said. No compiler is called by any.
#
#   sh tools/rend/d3d9_models.sh [core.dll]
#
# KEEP=1: the logs and last pictures are kept, in $TMPDIR/d3d9_models.<pid>.
# Needs mingw-w64, wine, Xvfb with OpenGL (mesa) and python3.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.dll}")
WORK=$(readlink -f "${TMPDIR:-/tmp}")/d3d9_models.$$
mkdir -p "$WORK"
DISPLAY_NO=${D3D9_MODELS_DISPLAY:-:91}
Xvfb $DISPLAY_NO -screen 0 640x480x24 >/dev/null 2>&1 &
XVFB=$!
trap 'kill $XVFB 2>/dev/null || true; rm -f "$WORK"/*.frames; [ -n "${KEEP:-}" ] || rm -rf "$WORK"' EXIT
${CC_WIN:-x86_64-w64-mingw32-gcc} -std=c89 -O1 -Wall -I./core/libretro-common/include \
   -o "$WORK/d3d9_frames.exe" tools/rend/d3d9_frames.c -ld3d9
for d in plain atlas dma clip shades trilinear; do
   mkdir -p "$WORK/$d"
   if [ $d = plain ]; then python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi"
   else python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi" --$d; fi > /dev/null
done
FRAMES=100
fails=0
fail() { echo "  FAIL: $*"; fails=$((fails + 1)); }

# run <name> <disc> <options...>: with nothing kept from an earlier run
run() {
   name=$1; disc=$2; shift 2
   rm -rf "$WORK/dir"; mkdir -p "$WORK/dir"
   # (wine's OpenGL renderer: its Vulkan one leaves a shader model 3 picture black)
   env -u TMPDIR DISPLAY=$DISPLAY_NO WINEDEBUG=-all WINE_D3D_CONFIG=renderer=gl WINEDLLOVERRIDES="winedbg.exe=d" \
      D3D9F_VERBOSE=1 D3D9F_SMOOTH=1 D3D9F_DIR="Z:$WORK/dir" timeout 600 wine "$WORK/d3d9_frames.exe" "Z:$CORE" \
      "Z:$WORK/$disc/$disc.gdi" "Z:$WORK/$name.raw" $FRAMES "$@" > "$WORK/$name.log" 2> "$WORK/$name.err" || true
}

# drew <name> <model>: it drew, with that model's shaders, and nothing was a fault
drew() {
   if ! grep -q "^faults: 0" "$WORK/$1.log"; then
      fail "$1: $(grep "^fault" "$WORK/$1.err" "$WORK/$1.log" -h | sort | uniq -c | head -5 | tr '\n' ' ')"
      tail -3 "$WORK/$1.err" | sed 's/^/    /'
      return 1
   fi
   grep -q "DX9: [0-9]* shaders of model $2, the core's" "$WORK/$1.err" || { fail "$1: not shader model $2"; return 1; }
   python3 tools/rend/raw_colours.py "$WORK/$1.raw" 16 > /dev/null || { fail "$1: drew nothing"; return 1; }
}

# near <name>: its frames those of shader model 3, or as good as
near() {
   said=$(grep "^against" "$WORK/$1.log" || true)
   echo "$1: ${said#against: }"
   echo "$said" | awk '{ ok = $2 > 50 && $8 <= 1 && $4 <= $2 * 307 } END { exit !ok }' || fail "$1: not shader model 3's picture"
}

# both <name> <disc> <options...>
both() {
   pair=$1; on=$2; shift 2
   D3D9F_KEEP="Z:$WORK/all.frames" run "$pair-3" $on "$@"
   drew "$pair-3" 3 || return 0
   for how in 1 bare; do
      [ $how = 1 ] || [ $pair = $on ] || continue
      D3D9F_SM2=$how D3D9F_AGAINST="Z:$WORK/all.frames" run "$pair-2-$how" $on "$@"
      if drew "$pair-2-$how" 2; then near "$pair-2-$how"; fi
   done
   rm -f "$WORK/all.frames"
}

both plain plain
both atlas atlas
both dma dma
both clip clip
both shades shades
both trilinear trilinear
both vmu plain reicast_vmu1_screen_display=enabled reicast_vmu1_screen_position="Lower Right"
both large plain reicast_internal_resolution=1280x960
both copies dma reicast_render_to_texture_upscaling=2x
both strip shades "reicast_alpha_sorting=per-strip (fast, least accurate)"
both nothread shades reicast_threaded_rendering=disabled

# More than the card has, asked for: brought down, and drawn
D3D9F_SM2=1 run more shades reicast_texupscale=6x reicast_render_to_texture_upscaling=3x reicast_gpu_texture_decode=enabled_d3d9
if drew more 2; then
   for say in "textures scaled up 2x and not 6x" "renders to textures at 2x and not 3x" "converted on the CPU"; do
      grep -q "DX9: .*$say" "$WORK/more.err" || fail "more: does not say \"$say\""
   done
   echo "more: $(grep -c "DX9: .*and not" "$WORK/more.err") options brought down"
fi
# A picture larger than it draws: said
D3D9F_SM2=1 run huge plain reicast_internal_resolution=2560x1920
if grep -q "DX9: a picture of 2560 x 1920 is more than this card can draw (2048 x 2048)" "$WORK/huge.err"; then
   echo "huge: said"
else
   fail "huge: does not say that the picture is too large"
fi
# Shader model 1: refused, and the reason said
D3D9F_SM2=1.4 run old plain
if grep -q "DX9: this card's shaders are too old: vertex shader 1.1 and pixel shader 1.4" "$WORK/old.err" \
      && ! grep -q "^frame " "$WORK/old.log"; then
   echo "old: refused"
else
   fail "old: shader model 1 not refused, or not said so"
   tail -3 "$WORK/old.err" | sed 's/^/    /'
fi
[ $fails -eq 0 ] || { echo "d3d9_models: $fails failed"; exit 1; }
echo "d3d9_models: all passed"
