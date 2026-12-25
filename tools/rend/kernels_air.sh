#!/bin/sh
# The Metal renderer's shaders as AIR, the Apple Intermediate
# Representation, in the .metallib container Metal loads: made here and
# committed, as the SPIR-V, DXBC, DXIL and DKSH of the other renderers are.
# There is no Metal source, nothing is compiled from any when the core
# runs, and a build of it needs no Apple tool for them.
#
#   core/rend/metal/mtl_air.inc    each function for macOS (10.11 on) and for
#                                  iOS and tvOS (9 on)
#
# They are made of the Vulkan per-triangle renderer's shaders
# (core/rend/vulkan/shaders) with only declarations put otherwise: the
# specialization constant a plain one, so that the key is read from the
# constants, and what comes of the vertices as core/rend/metal/inputs.glsl
# has it. The chip's write-out is rend/tile/pvr_scaler.h's functions in the
# main() deko3d has for them (core/rend/deko3d/writeout.frag). glslang makes
# SPIR-V of that, spirv-opt inlines it, and tools/rend/gen_air.py makes AIR
# of it.
#
#   kernels_air.sh update      writes the include
#   kernels_air.sh check       fails unless it is of the shaders there are (the
#                              SHA-1 of each one's text) and, with OPT, what the
#                              tools make of them
#   kernels_air.sh glsl DIR    only the text the compiler is given, into DIR
#
# OPT names the opt of LLVM 3.5.2 (tools/metal/build_opt.sh builds it);
# glslangValidator and spirv-opt are the path's. REQUIRE_OPT=1 has check
# fail without them. The words are of the glslang and SPIRV-Tools the
# include names: with others, check compares the sums alone.
#
# A pipeline state is made for each function and each blend before the first
# frame, so there are few functions: an opaque polygon's differ in what costs a
# pixel most to decide (what is fetched, whether anything is discarded, how
# colours are interpolated), and one is for every polygon that is blended.
set -eu
cd "$(dirname "$0")/../.."
SRC=core/rend/vulkan/shaders
INC=core/rend/metal/mtl_air.inc
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

known() { # known NAME VALUE: a bit of the key that the program is made for
   sed -e "s/^#define $1 KEY_BIT(.*\$/#define $1 $2/"
}

vertex() { # vertex FILE
   echo '#version 460'
   [ "$1" = $SRC/quad.vert ] || cat $SRC/position.glsl
   cat "$1"
}

polygon() { # polygon FILE TEXTURE PALETTE DISCARD GOURAUD RATE
   echo '#version 460'
   cat core/rend/vulkan/pso_key.h
   echo '#define pp_SampleRate 0'
   echo "#define pp_Gouraud $5"
   echo "#define AIR_RATE $6"
   [ "$1" = tri.frag ] || echo "#define pp_Texture $2"
   sed -e 's/^layout (constant_id = [A-Z_]*) const/const/' \
       -e 's/^#define TEX(t, coords, g) texture(t, coords)$/#define TEX(t, coords, g) air_texture(t, coords)/' \
       -e '/^layout (push_constant)/,/^}/{/^\tfloat palette_index;$/{n
s/^} pushConstants;$/\tint key; float lod_bias; vec2 texture_size;\n&/
}}' \
       -e 's/^\tint key;\t\/\/.*$/\tint key; float lod_bias; vec2 texture_size;/' \
       -e '/^layout (location = [012]) .* in_vtx_[a-z]*;$/d' \
       -e '/^#define vtx_\(base\|offs\) AT_CENTRE/d' \
       -e '/^#define vtx_uv AT_CENTRE(in_vtx_uv)$/{r core/rend/metal/inputs.glsl
d
}' $SRC/$1 \
      | if [ "$1" = tri.frag ] && [ "$2" != any ]; then known pp_Texture "$2" | known pp_Palette "$3"; else cat; fi \
      | if [ "$4" = 0 ]; then known cp_AlphaTest 0 | known pp_ClipInside 0; else cat; fi
}

writeout() {
   echo '#version 460'
   echo '#define PVR_SHADER_GLSL'
   echo '#define PVR_LANE_NONE'
   # (pvr_lane.h, pvr_resolve.h and pvr_scaler.h in the order they include
   # each other)
   cat core/rend/tile/pvr_lane.h core/rend/tile/pvr_resolve.h core/rend/tile/pvr_scaler.h | sed '/^ *# *include/d'
   sed -e 's/^layout (std140, binding = 2) uniform/layout (push_constant) uniform/' core/rend/deko3d/writeout.frag
}

# hdr FILE DEFINE...: the HDR output's (rend/hdr/), after hdr.glsl with
# hdr_transform.glsl where it includes it. The size of the image a pass reads
# is among its constants, and not asked of the texture.
hdr() {
   f=$1; shift
   echo '#version 460'
   echo '#define HDR_DT 1'
   for d in "$@"; do echo "#define $d 1"; done
   sed -e "/^#include \"hdr_transform.h\"/{r $SRC/hdr_transform.glsl
d
}" -e 's/^layout(constant_id = 1) const/const/' $SRC/hdr.glsl
   sed -e 's/vec2(textureSize(uScene, 0))/vec2(pc.pad1, pc.pad2)/' $SRC/$f
}

# In the order of enum mtl_function (rend/metal/mtl_context.h)
PROGRAMS="tri_vs modvol_vs quad_vs
   flat_plain flat_texture flat_palette
   smooth_plain smooth_texture smooth_palette
   flat_plain_discard flat_texture_discard flat_palette_discard
   smooth_plain_discard smooth_texture_discard smooth_palette_discard
   any any_discard any_each any_each_discard any_once any_once_discard
   plain_prepass texture_prepass plain_prepass_each texture_prepass_each
   plain_prepass_once texture_prepass_once
   modvol_fs quad_fs writeout_fs
   screen_vs hdr_encode hdr_linear hdr_post
   bloom_bright bloom_blur bloom_down bloom_down_karis bloom_up"

source_of() { # source_of NAME
   g=1; t=1; p=0; d=0; r=0
   case $1 in flat_*) g=0;; any*|*prepass*) g=2;; esac
   case $1 in *plain*) t=0;; *_palette*) p=1;; any*) t=any;; esac
   case $1 in *_discard) d=1;; esac
   case $1 in *_each*) r=1;; *_once*) r=2;; esac
   case $1 in
   tri_vs) vertex core/rend/metal/tri.vert;;
   modvol_vs) vertex $SRC/modvol.vert;;
   quad_vs) vertex $SRC/quad.vert;;
   modvol_fs) echo '#version 460'; cat $SRC/modvol.frag;;
   quad_fs) echo '#version 460'; cat $SRC/quad.frag;;
   writeout_fs) writeout;;
   screen_vs) echo '#version 460'; cat $SRC/ssaa_resolve.vert;;
   hdr_encode) hdr hdr_encode.frag;;
   hdr_linear) hdr hdr_encode.frag LINEAR_OUT;;
   hdr_post) hdr hdr_post.frag;;
   bloom_bright) hdr hdr_bloom.frag BRIGHT;;
   bloom_blur) hdr hdr_bloom.frag BLUR;;
   bloom_down) hdr hdr_bloom.frag DOWN;;
   bloom_down_karis) hdr hdr_bloom.frag DOWN KARIS;;
   bloom_up) hdr hdr_bloom.frag UP;;
   *prepass*) polygon prepass.frag $t $p 1 $g $r;;
   *) polygon tri.frag $t $p $d $g $r;;
   esac
}

sources() { # sources DIR
   for s in $PROGRAMS; do
      source_of $s > "$1/$s.glsl"
      # (each thing put otherwise was found, or the function is not the one it is taken for)
      case $s in
      *_vs|modvol_fs|quad_fs) continue;;
      hdr_*|bloom_*)
         if grep -n 'constant_id = 1)\|textureSize(uScene\|^#include' "$1/$s.glsl" >&2; then
            echo "kernels_air: $s: the HDR shaders are otherwise than this script knows" >&2
            exit 1
         fi
         continue;;
      esac
      if grep -n 'constant_id = \|std140, binding' "$1/$s.glsl" >&2 || ! grep -q push_constant "$1/$s.glsl"; then
         echo "kernels_air: $s: a declaration of another renderer's was not rewritten" >&2
         exit 1
      fi
      [ $s = writeout_fs ] && continue
      if ! grep -q '^#define AIR_AT$' "$1/$s.glsl" || [ "$(grep -c 'float lod_bias; vec2 texture_size;' "$1/$s.glsl")" != 1 ] \
            || ! grep -q 'TEX(t, coords, g) air_texture' "$1/$s.glsl" || grep -q '^#define vtx_uv AT_CENTRE' "$1/$s.glsl"; then
         echo "kernels_air: $s: the shader has its declarations otherwise than this script knows" >&2
         exit 1
      fi
   done
   if ! grep -q '^#define pp_Texture 0$' "$1/flat_plain.glsl" || ! grep -q '^#define pp_Palette 1$' "$1/flat_palette.glsl" \
         || ! grep -q '^#define cp_AlphaTest 0$' "$1/any.glsl" || ! grep -q '^#define pp_ClipInside 0$' "$1/any.glsl"; then
      echo "kernels_air: tri.frag has its key's bits otherwise than this script knows" >&2
      exit 1
   fi
}

sums() { # the shaders' names and their text's SHA-1, and gen_air.py's
   for s in $PROGRAMS; do
      echo " * shader $s $(sha1sum < "$TMP/$s.glsl" | cut -c1-40)"
   done
   echo " * gen_air.py $(sha1sum < tools/rend/gen_air.py | cut -c1-40)"
}

tools() {
   echo " * with $(glslangValidator --version | sed -n 's/^Glslang Version: /glslang /p'), $(spirv-opt --version 2>&1 | sed -n '1s/^SPIRV-Tools \([^ ]*\).*/spirv-tools \1/p')"
}

words() { # words NAME FILE
   echo "static const uint32_t $1[$(($(wc -c < "$2") / 4))] ="
   echo "{"
   od -An -v -tx1 "$2" | tr -s ' \n' '\n\n' | awk '
      NF { w = $1 w; if (++b % 4 == 0) { sub(/^0+/, "", w); line = line "0x" (w == "" ? "0" : w) ","; w = "" }
           if (b % 48 == 0) { print line; line = "" } }
      END { if (line) print line }'
   echo "};"
}

make_include() {
   for s in $PROGRAMS; do
      stage=frag; case $s in *_vs) stage=vert;; esac
      glslangValidator -V --target-env vulkan1.0 -S $stage -o "$TMP/$s.0.spv" "$TMP/$s.glsl" > "$TMP/said" \
         || { cat "$TMP/said" >&2; echo "kernels_air: glslang does not take $s" >&2; exit 1; }
      spirv-opt --merge-return --inline-entry-points-exhaustive --eliminate-dead-functions --scalar-replacement=100 -O \
         "$TMP/$s.0.spv" -o "$TMP/$s.spv" > "$TMP/said" 2>&1 \
         || { cat "$TMP/said" >&2; echo "kernels_air: spirv-opt does not take $s" >&2; exit 1; }
   done
   # shellcheck disable=SC2086
   OPT="$OPT" python3 -I tools/rend/gen_air.py "$TMP" $PROGRAMS
   echo "/* The Metal renderer's shaders as AIR, in .metallib containers: made by"
   echo " * tools/rend/kernels_air.sh update from vulkan/shaders/, vulkan/pso_key.h"
   echo " * and metal/,"
   tools
   echo " * Not to be edited."
   sums
   echo " */"
   echo "#if TARGET_OS_IPHONE"
   for s in $PROGRAMS; do words air_$s "$TMP/$s.ios.metallib"; done
   echo "#else"
   for s in $PROGRAMS; do words air_$s "$TMP/$s.macos.metallib"; done
   echo "#endif"
}

case "${1:-}" in
glsl)
   sources "$2"
   ;;
update)
   [ -n "${OPT:-}" ] || { echo "kernels_air: OPT is to name the opt of LLVM 3.5.2 (tools/metal/build_opt.sh)" >&2; exit 1; }
   sources "$TMP"
   make_include > "$TMP/out.inc"
   cp "$TMP/out.inc" $INC
   ;;
check)
   sources "$TMP"
   sums > "$TMP/sums"
   grep '^ \* \(shader\|gen_air.py\) ' $INC > "$TMP/had" || true
   if ! cmp -s "$TMP/sums" "$TMP/had"; then
      echo "FAIL: $INC is not the AIR of the shaders as they are: run '$0 update'" >&2
      exit 1
   fi
   if [ -z "${OPT:-}" ]; then
      [ -z "${REQUIRE_OPT:-}" ] || { echo "kernels_air: no OPT" >&2; exit 1; }
      echo "kernels_air: $INC is of the shaders as they are (sums; no OPT here)"
   elif ! grep -qxF "$(tools)" $INC; then
      echo "kernels_air: $INC is of the shaders as they are (sums; other tools here:$(tools | cut -c3-))"
   else
      make_include > "$TMP/out.inc"
      cmp -s "$TMP/out.inc" $INC || { echo "FAIL: $INC is not what the tools make of the shaders: run '$0 update'" >&2; exit 1; }
      echo "kernels_air: $INC is the shaders' AIR (sums and words)"
   fi
   ;;
*)
   echo "usage: $0 update | check | glsl DIR" >&2
   exit 2
   ;;
esac
