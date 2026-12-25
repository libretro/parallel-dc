#!/bin/sh
# The deko3d renderer's shaders as DKSH, deko3d's shader binary (the GPU's
# own code), made here and committed, as dx11_dxbc.inc and dx12_dxil.inc
# are for Direct3D: nothing is compiled when the core runs, and a build of
# it needs no shader compiler.
#
#   core/rend/deko3d/dk_dksh.inc   for the Switch, by uam
#                                  (github.com/devkitPro/uam)
#   core/rend/deko3d/dk_dksh2.inc  for the Switch 2, whose GPU has other
#                                  code, by uam2 (github.com/ouncebrew/uam2)
#
# They are made of the Vulkan per-triangle renderer's shaders
# (core/rend/vulkan/shaders), whose text this gives the compiler with only
# the declarations put as deko3d has them: one set of bindings, and the
# push constants and the key (pso_key.h) in a uniform buffer. The chip's
# write-out, which Vulkan does with the compute renderer's kernel, is that
# kernel's functions (core/rend/tile/pvr_scaler.h) in a pixel shader's main
# (core/rend/deko3d/writeout.frag).
#
#   kernels_dksh.sh update        writes the include of each compiler there is
#   kernels_dksh.sh check         fails unless each is of the shaders there are
#                                 (the SHA-1 of each one's text) and, where
#                                 there is its compiler, what that makes of them
#   kernels_dksh.sh glsl DIR      only the text the compiler is given, into DIR
#
# UAM and UAM2 name the compilers: $DEVKITPRO/tools/bin's, or the path's,
# when they are not set. tools/deko3d/build_uam.sh builds the uam the
# include was made with. REQUIRE_UAM=1 has check fail with no uam.
#
# The polygons' programs differ in what costs most when it is decided a
# pixel at a time: what is fetched, whether anything is discarded (which
# ends the early depth test), and how colours are interpolated. The rest of
# a polygon's bits are read from its constants, as the Vulkan renderer's
# general pipeline does.
set -eu
cd "$(dirname "$0")/../.."
SRC=core/rend/vulkan/shaders
INC=core/rend/deko3d/dk_dksh.inc
INC2=core/rend/deko3d/dk_dksh2.inc
compiler() { # compiler NAME: where it is, or nothing
   if [ -x "${DEVKITPRO:-/opt/devkitpro}/tools/bin/$1" ]; then
      echo "${DEVKITPRO:-/opt/devkitpro}/tools/bin/$1"
   else
      command -v "$1" || true
   fi
}
[ -n "${UAM:-}" ] || UAM=$(compiler uam)
[ -n "${UAM2:-}" ] || UAM2=$(compiler uam2)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# Vulkan's sets, push constants and specialization constant as uam has them:
# one set, the push constants a uniform buffer (binding 2), the key read from
# it; and no lowp, which these compilers know nothing of (uam2 refuses it
# between an output's qualifiers)
declarations() {
   sed -e 's/layout (std140, set = 0, binding = \([0-9]\))/layout (std140, binding = \1)/' \
       -e 's/layout (set = [01], binding = \([0-9]\))/layout (binding = \1)/' \
       -e 's/layout (push_constant) uniform/layout (std140, binding = 2) uniform/' \
       -e 's/^layout (constant_id = [A-Z_]*) const/const/' \
       -e 's/ lowp / /' "$@"
}

known() { # known NAME VALUE: a bit of the key that the program is made for
   sed -e "s/^#define $1 KEY_BIT(.*\$/#define $1 $2/"
}

vertex() { # vertex FILE: after position.glsl
   echo '#version 460'
   [ "$1" = quad.vert ] || declarations $SRC/position.glsl
   echo '#define pp_Gouraud 1'
   declarations "$SRC/$1"
}

polygon() { # polygon FILE TEXTURE PALETTE DISCARD GOURAUD
   echo '#version 460'
   cat core/rend/vulkan/pso_key.h
   echo '#define pp_SampleRate 0'
   echo "#define pp_Gouraud $5"
   if [ "$1" = prepass.frag ]; then
      echo "#define pp_Texture $2"
      declarations $SRC/prepass.frag
   else
      declarations $SRC/tri.frag | known pp_Texture "$2" | known pp_Palette "$3" \
         | if [ "$4" = 0 ]; then known cp_AlphaTest 0 | known pp_ClipInside 0; else cat; fi
   fi
}

plain() { # plain FILE
   echo '#version 460'
   declarations "$SRC/$1"
}

writeout() {
   echo '#version 460'
   echo '#define PVR_SHADER_GLSL'
   echo '#define PVR_LANE_NONE'
   # (pvr_lane.h, pvr_resolve.h and pvr_scaler.h in the order they include
   # each other; without their comments, one of which uam2 stops at)
   cat core/rend/tile/pvr_lane.h core/rend/tile/pvr_resolve.h core/rend/tile/pvr_scaler.h \
      | awk '/^ *\/\*/ { c = 1 } !c && !/^ *# *include/ { print } /\*\// { c = 0 }'
   cat core/rend/deko3d/writeout.frag
}

# name and stage of each, in the order of enum DkProgram (dk_context.h)
PROGRAMS="tri_vs modvol_vs quad_vs
   flat_plain flat_texture flat_palette
   smooth_plain smooth_texture smooth_palette
   flat_plain_discard flat_texture_discard flat_palette_discard
   smooth_plain_discard smooth_texture_discard smooth_palette_discard
   flat_plain_prepass flat_texture_prepass
   smooth_plain_prepass smooth_texture_prepass
   modvol_fs quad_fs writeout_fs"

source_of() { # source_of NAME
   g=1; t=1; p=0; d=0
   case $1 in flat_*) g=0;; esac
   case $1 in *_plain*) t=0;; *_palette*) p=1;; esac
   case $1 in *_discard) d=1;; esac
   case $1 in
   tri_vs) vertex tri.vert;;
   modvol_vs) vertex modvol.vert;;
   quad_vs) vertex quad.vert;;
   modvol_fs) plain modvol.frag;;
   quad_fs) plain quad.frag;;
   writeout_fs) writeout;;
   *_prepass) polygon prepass.frag $t $p 1 $g;;
   *) polygon tri.frag $t $p $d $g;;
   esac
}

sources() { # sources DIR
   for s in $PROGRAMS; do
      source_of $s > "$1/$s.glsl"
      if grep -n '[(,] *set = \|push_constant\|constant_id = ' "$1/$s.glsl" >&2; then
         echo "kernels_dksh: $s: a declaration of Vulkan's was not rewritten" >&2
         exit 1
      fi
   done
   # (each known bit was found, or the program is not the one its name says)
   if ! grep -q '^#define pp_Texture 0$' "$1/flat_plain.glsl" || ! grep -q '^#define pp_Palette 1$' "$1/flat_palette.glsl" \
         || ! grep -q '^#define cp_AlphaTest 0$' "$1/flat_plain.glsl" || ! grep -q '^#define pp_ClipInside 0$' "$1/flat_plain.glsl"; then
      echo "kernels_dksh: tri.frag has its key's bits otherwise than this script knows" >&2
      exit 1
   fi
}

sums() { # the shaders' names and their text's SHA-1
   for s in $PROGRAMS; do
      echo " * shader $s $(sha1sum < "$TMP/$s.glsl" | cut -c1-40)"
   done
}

words() { # words NAME FILE
   echo "static const uint32_t $1[$(($(wc -c < "$2") / 4))] ="
   echo "{"
   od -An -v -tx1 "$2" | tr -s ' \n' '\n\n' | awk '
      NF { w = $1 w; if (++b % 4 == 0) { line = line (line ? ", " : "") "0x" w; w = "" }
           if (b % 32 == 0) { print "\t" line ","; line = "" } }
      END { if (line) print "\t" line }'
   echo "};"
}

make_include() { # make_include NAME COMPILER
   for s in $PROGRAMS; do
      stage=frag; case $s in *_vs) stage=vert;; esac
      "$2" -s $stage -o "$TMP/$s.dksh" "$TMP/$s.glsl" >&2 || { echo "kernels_dksh: $1 does not take $s" >&2; exit 1; }
   done
   echo "/* DKSH of the deko3d renderer's shaders (vulkan/shaders/ and"
   echo " * vulkan/pso_key.h): made by tools/rend/kernels_dksh.sh update from them,"
   echo " * with $1. Not to be edited."
   sums
   echo " */"
   for s in $PROGRAMS; do words dksh_$s "$TMP/$s.dksh"; done
}

update() { # update NAME COMPILER INCLUDE
   [ -n "$2" ] || { echo "kernels_dksh: no $1: $3 left as it is" >&2; return 0; }
   make_include "$1" "$2" > "$TMP/out.inc"
   cp "$TMP/out.inc" "$3"
}

check() { # check NAME COMPILER INCLUDE
   [ -f "$3" ] || { echo "kernels_dksh: there is no $3"; return 0; }
   sums > "$TMP/sums"
   grep '^ \* shader ' "$3" > "$TMP/had" || true
   if ! cmp -s "$TMP/sums" "$TMP/had"; then
      echo "FAIL: $3 is not the DKSH of the shaders as they are: run '$0 update'" >&2
      rc=1
   elif [ -z "$2" ]; then
      echo "kernels_dksh: $3 is of the shaders as they are (sums; no $1 here)"
   else
      make_include "$1" "$2" > "$TMP/out.inc"
      if cmp -s "$TMP/out.inc" "$3"; then
         echo "kernels_dksh: $3 is the shaders' DKSH (sums and words)"
      else
         echo "FAIL: $3 is not what $1 makes of the shaders: run '$0 update'" >&2
         rc=1
      fi
   fi
}

case "${1:-}" in
glsl)
   sources "$2"
   ;;
update)
   [ -n "$UAM" ] || { echo "kernels_dksh: no uam (UAM=path)" >&2; exit 1; }
   sources "$TMP"
   update uam "$UAM" $INC
   update uam2 "$UAM2" $INC2
   ;;
check)
   [ -n "$UAM" ] || [ -z "${REQUIRE_UAM:-}" ] || { echo "kernels_dksh: no uam (UAM=path)" >&2; exit 1; }
   rc=0
   sources "$TMP"
   check uam "$UAM" $INC
   check uam2 "$UAM2" $INC2
   exit $rc
   ;;
*)
   echo "usage: $0 update | check | glsl DIR" >&2
   exit 2
   ;;
esac
