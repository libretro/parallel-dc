#!/bin/sh
# The widescreen hack at the shapes a Patch Manager title's Widescreen asks
# for (16:9, 21:9, 32:9), drawn by each renderer: the generated test disc
# (tools/threads/live_disc.py), given Soulcalibur's product number so that
# its Widescreen is in force (the title's words are not written: the disc
# has none of its program), with OpenGL (tools/gl/gl_frames.c: per-strip,
# per-triangle, per-pixel) and Vulkan (tools/vulkan/vk_hdr.c under the
# validation layer: per-triangle, per-pixel, compute):
#
#  - the picture handed over is 853, 1120 or 1707 wide by 480;
#  - at 21:9, where the game's 640 starts on a whole pixel (240), those
#    640 columns are the 4:3 picture's, to the byte;
#  - at 16:9 and 32:9 the middle is the 4:3 picture's, but for the
#    half-pixel the game's 640 is off a whole one there (a mean difference
#    of a few levels, judged against the 4:3 picture moved half a pixel).
#
#   sh tools/rend/wide_shapes.sh [core.so]
#
# Skips what it cannot run: OpenGL needs Mesa's surfaceless EGL, Vulkan a
# driver (lavapipe will do: VK_DRIVER_FILES=.../lvp_icd.json).
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
WORK=${TMPDIR:-/tmp}/wide_shapes.$$
mkdir -p "$WORK/sys/dc"
trap 'rm -rf "$WORK"' EXIT
python3 tools/threads/live_disc.py "$WORK/test.gdi"
python3 - "$WORK/track03.bin" <<'PY'
import sys
with open(sys.argv[1], 'r+b') as f:
    data = bytearray(f.read(2352))
    ip = data.find(b'SEGA SEGAKATANA')
    assert ip >= 0, 'no IP.BIN'
    data[ip + 0x40:ip + 0x4a] = b'T1401N'.ljust(10)
    data[ip + 0x4a:ip + 0x50] = b'V1.000'.ljust(6)
    f.seek(0)
    f.write(data)
PY
FRAMES=70
FAIL=0

# judge 4X3.raw WIDE.raw NAME: the wide picture against the 4:3 one
judge()
{
   python3 - "$1" "$2" "$3" <<'PY' || FAIL=1
import struct, sys
def load(p):
    d = open(p, 'rb').read()
    assert d[:4] == b'VKHR', p
    w, h = struct.unpack_from('<II', d, 8)
    return w, h, d[16:]
w0, h0, a = load(sys.argv[1])
w1, h1, b = load(sys.argv[2])
name = sys.argv[3]
want = {853: 'w16', 1120: 'w21', 1707: 'w32'}
ok = (w0, h0) == (640, 480) and h1 == 480 and name.split('-')[-1] == want.get(w1)
off2 = w1 - 640              # twice the left side's width
diff = n = 0
for y in range(0, 480, 2):
    for x in range(0, 640, 2):
        p = a[(y * 640 + x) * 4:(y * 640 + x) * 4 + 3]
        if off2 % 2 == 0:
            q = b[(y * w1 + x + off2 // 2) * 4:(y * w1 + x + off2 // 2) * 4 + 3]
            diff += sum(abs(p[i] - q[i]) for i in range(3))
        else:
            # (half a pixel to the right: the mean of the two either side)
            l = b[(y * w1 + x + off2 // 2) * 4:(y * w1 + x + off2 // 2) * 4 + 3]
            r = b[(y * w1 + x + off2 // 2 + 1) * 4:(y * w1 + x + off2 // 2 + 1) * 4 + 3]
            diff += sum(abs(p[i] - (l[i] + r[i]) / 2.0) for i in range(3))
        n += 3
mean = diff / float(n)
ok = ok and (mean == 0 if off2 % 2 == 0 else mean < 6.0)
print('wide_shapes: %s: %dx%d, the middle 640 against the 4:3 picture: mean difference %.3f%s'
      % (name, w1, h1, mean, '' if ok else ' FAIL'))
sys.exit(0 if ok else 1)
PY
}

if ${CC:-cc} -O1 -rdynamic -o "$WORK/gl_frames" tools/gl/gl_frames.c -lEGL -lGL -ldl 2>/dev/null \
      && GLF_DIR="$WORK/sys" LIBGL_ALWAYS_SOFTWARE=1 "$WORK/gl_frames" "$CORE" "$WORK/test.gdi" \
         "$WORK/probe.raw" 10 >/dev/null 2>&1; then
   for r in "per-strip (fast, least accurate)|strip" "per-triangle (normal)|triangle" "per-pixel (accurate)|pixel"; do
      sort=${r%%|*}; name=gl-${r#*|}
      GLF_DIR="$WORK/sys" LIBGL_ALWAYS_SOFTWARE=1 "$WORK/gl_frames" "$CORE" "$WORK/test.gdi" "$WORK/$name.raw" \
         $FRAMES "reicast_alpha_sorting=$sort" >/dev/null 2>&1 || { echo "wide_shapes: $name failed"; FAIL=1; continue; }
      for w in 16 21 32; do
         GLF_DIR="$WORK/sys" LIBGL_ALWAYS_SOFTWARE=1 "$WORK/gl_frames" "$CORE" "$WORK/test.gdi" "$WORK/$name-w$w.raw" \
            $FRAMES "reicast_alpha_sorting=$sort" "reicast_patch_sc_widescreen=$w:9" >/dev/null 2>&1 \
            || { echo "wide_shapes: $name at $w:9 failed"; FAIL=1; continue; }
         judge "$WORK/$name.raw" "$WORK/$name-w$w.raw" "$name-w$w"
      done
   done
else
   echo "wide_shapes: no OpenGL to draw with, its pictures not judged"
fi

if ${CC:-cc} -O1 -g -I./core/libretro-common/include -I./core/deps/khronos -DTARGET_NO_THREADS \
      -o "$WORK/vk_hdr" tools/vulkan/vk_hdr.c tools/rend/alloc_count.c tools/hdr/hdr_post_ref.c \
      core/rend/hdr/hdr_output.c core/rend/hdr/hdr_transform.c core/rend/hdr/hdr_aces2.c \
      core/rend/hdr/hdr_libretro.c core/rend/hdr/hdr_display.c -ldl -lm -lpthread 2>/dev/null \
      && VKH_DIR="$WORK/sys" VKH_FRONTEND=sdr "$WORK/vk_hdr" "$CORE" "$WORK/test.gdi" "$WORK/probe.raw" 10 >/dev/null 2>&1; then
   for r in "per-triangle (normal)|rasterizer|triangle" "per-pixel (accurate)|rasterizer|pixel" \
            "per-pixel (accurate)|compute|compute"; do
      sort=${r%%|*}; rest=${r#*|}; method=${rest%%|*}; name=vk-${rest#*|}
      VKH_DIR="$WORK/sys" VKH_FRONTEND=sdr "$WORK/vk_hdr" "$CORE" "$WORK/test.gdi" "$WORK/$name.raw" $FRAMES \
         "reicast_alpha_sorting=$sort" "reicast_rendering_method=$method" >/dev/null 2>"$WORK/log.txt" \
         || { cat "$WORK/log.txt"; echo "wide_shapes: $name failed"; FAIL=1; continue; }
      for w in 16 21 32; do
         VKH_DIR="$WORK/sys" VKH_FRONTEND=sdr "$WORK/vk_hdr" "$CORE" "$WORK/test.gdi" "$WORK/$name-w$w.raw" $FRAMES \
            "reicast_alpha_sorting=$sort" "reicast_rendering_method=$method" "reicast_patch_sc_widescreen=$w:9" \
            >/dev/null 2>"$WORK/log.txt" || { cat "$WORK/log.txt"; echo "wide_shapes: $name at $w:9 failed"; FAIL=1; continue; }
         judge "$WORK/$name.raw" "$WORK/$name-w$w.raw" "$name-w$w"
      done
   done
else
   echo "wide_shapes: no Vulkan to draw with, its pictures not judged"
fi
[ "$FAIL" = 0 ] && echo "wide_shapes: ok"
exit $FAIL
