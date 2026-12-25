#!/bin/sh
# The core's deko3d renderer on the real deko3d library, its debug build,
# over a stand-in for libnx with no GPU (dk_real_gpu.c). Nothing is drawn:
# the library's own checks of every call, and a walk over the command words
# it wrote - every one part of a command, every address memory that is
# mapped - are what is run. dk_same.sh has the pictures.
#
#   sh tools/deko3d/dk_real.sh core.so
#
# core.so is built with HAVE_DEKO3D=1 DEKO3D_INCLUDE=$PWD/tools/deko3d/include.
# DK_REAL_DIR (~/.cache/parallel-dc-deko3d) keeps the library built from one
# run to the next. Needs git, python3, a C++ compiler (deko3d is C++; nothing
# of it goes into the core), meson, ninja, bison and flex.
set -e
cd "$(dirname "$0")/../.."
CORE=$(readlink -f "${1:-parallel_dc_libretro.so}")
B=${DK_REAL_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/parallel-dc-deko3d}
mkdir -p "$B"
B=$(cd "$B" && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
CC=${CC:-cc}
CXX=${CXX:-c++}
fetch() { # fetch DIR URL COMMIT
   [ "$(cat "$B/$1/.fetched" 2>/dev/null)" = "$3" ] && return 0
   rm -rf "${B:?}/$1" "$B/gen"
   git init -q "$B/$1"
   git -C "$B/$1" fetch -q --depth 1 "$2" "$3"
   git -C "$B/$1" checkout -q FETCH_HEAD
   echo "$3" > "$B/$1/.fetched"
}
# deko3d (zlib licence), its tools, which make its register names and
# macros, and libnx's headers (ISC licence)
fetch deko3d https://github.com/devkitPro/deko3d 373bfd43d8b2d805fa2eb7d406dbb823032df958
fetch dekotools https://github.com/fincs/dekotools c15523cea963c04fad77a46f23c3a96d26a86ab9
fetch libnx https://github.com/switchbrew/libnx 846b36ed45ee65afaafc683edc77cb115b58c689
cmp "$B/deko3d/include/deko3d.h" tools/deko3d/include/deko3d.h
[ -x "$B/dekotools/build/dekodef" ] ||
   { meson setup "$B/dekotools/build" "$B/dekotools" && ninja -C "$B/dekotools/build"; } > "$WORK/tools.log" 2>&1 ||
   { tail -5 "$WORK/tools.log"; echo "dk_real: dekotools did not build"; exit 1; }
G=$B/gen
S=$B/deko3d/source
INC="-I$G -I$S -I$S/maxwell -I$B/deko3d/include -Itools/deko3d/real_include -I$B/libnx/nx/include"
if [ ! -f "$G/made" ]; then
   mkdir -p "$G"
   mme=
   for d in "$S"/maxwell/*.def; do
      n=$(basename "$d" .def)
      case $n in
      *_3d) "$B/dekotools/build/dekodef" -h "$G/$n.h" -m "$G/$n.mme" "$d"; mme=$G/$n.mme ;;
      *)    "$B/dekotools/build/dekodef" -h "$G/$n.h" "$d" ;;
      esac
   done
   "$B/dekotools/build/dekomme" -o "$G/mme_macros.h" "$mme" "$S"/maxwell/*.mme
   for c in "$S"/*.cpp "$S"/maxwell/*.cpp; do
      # (nothing here is shown on a screen, and the renderer has no
      # variables; both files have what only an ARM or a console has)
      case $c in */dk_swapchain.cpp|*/dk_variable.cpp) continue ;; esac
      "$CXX" -std=gnu++17 -O2 -g -w -fPIC -fno-rtti -fno-exceptions -DDEBUG=1 -D__SWITCH__ -D__DK_INTERNAL__ \
         $INC -c "$c" -o "$G/$(basename "$c" .cpp).o"
   done
   touch "$G/made"
fi
"$CC" -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -fPIC -D__SWITCH__ $INC -Itools/deko3d \
   -c tools/deko3d/dk_real_gpu.c -o "$WORK/dk_real_gpu.o"
"$CC" -O1 -g -Wall -Wextra -isystem tools/deko3d/include -Icore/libretro-common/include \
   -c tools/deko3d/dk_frames.c -o "$WORK/dk_frames.o"
"$CXX" -rdynamic -o "$WORK/dk_frames" "$WORK/dk_frames.o" "$WORK/dk_real_gpu.o" "$G"/*.o -ldl -lm
fails=0
run() { # run NAME DISC [environment...] -- [options...]
   name=$1; disc=$2; shift 2
   envs=
   while [ $# -gt 0 ] && [ "$1" != -- ]; do envs="$envs $1"; shift; done
   shift
   if [ ! -d "$WORK/$disc" ]; then
      mkdir "$WORK/$disc"
      flag=--$disc; [ "$disc" = plain ] && flag=
      python3 tools/threads/live_disc.py "$WORK/$disc/$disc.gdi" $flag > /dev/null
   fi
   rm -rf "$WORK/dir"; mkdir "$WORK/dir"
   # shellcheck disable=SC2086
   if env DKF_DIR="$WORK/dir" $envs timeout 600 "$WORK/dk_frames" "$CORE" "$WORK/$disc/$disc.gdi" "$WORK/x.raw" 100 "$@" \
         > "$WORK/$name.log" 2>&1; then
      echo "ok    $name: $(sed -n 's/^\[real\] //p' "$WORK/$name.log")"
   else
      echo "  FAIL: $name:"; grep -v bios "$WORK/$name.log" | tail -12
      fails=$((fails + 1))
   fi
}
for d in plain atlas cull dma shades heavy retex; do
   run $d $d -- "reicast_alpha_sorting=per-triangle (normal)"
done
run strip shades -- "reicast_alpha_sorting=per-strip (fast, least accurate)"
run finer dma -- reicast_internal_resolution=1280x960 reicast_render_to_texture_upscaling=2x
run bigger atlas -- reicast_texupscale=4x
run reset cull DKF_RESET_AT=80 --
run skip dma DKF_SKIP=2 DKF_INDEXES=2 --
[ $fails -eq 0 ] || { echo "dk_real: $fails failed"; exit 1; }
echo "dk_real: deko3d takes every call"
