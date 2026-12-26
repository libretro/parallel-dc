#!/bin/sh
# The Metal renderer on a Mac's GPU, under Metal's own API validation: does
# Apple's Metal take the AIR, and are the pictures the test discs'.
#
#   sh tools/metal/mac_check.sh core.dylib [pictures]
#
# pictures: the directory PICTURES=... had tools/metal/mtl_same.sh leave
# Vulkan's in, on Linux. A GPU rounds, filters and draws edges its own way,
# so all but one pixel in twenty are to be within 8 of 255. Without it the
# frames only have to be drawn. Exits 77 where there is no Metal device.
set -u
cd "$(dirname "$0")/../.." || exit 1
CORE=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
PICTURES=${2:-}
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
export MTL_DEBUG_LAYER=1
cc -O1 -Wall -Icore/libretro-common/include -o "$WORK/mtl_frames" tools/metal/mtl_frames.c \
   -framework Metal -framework Foundation -lobjc || exit 1
fails=0
: > "$WORK/told"
run() { # run NAME DISC [environment...] -- [options...]
   name=$1; d=$2; shift 2
   envs=
   while [ "$1" != -- ]; do envs="$envs $1"; shift; done
   shift
   if [ ! -d "$WORK/$d" ]; then
      mkdir "$WORK/$d"
      kind=--$d; [ "$d" = plain ] && kind=
      # shellcheck disable=SC2086
      python3 tools/threads/live_disc.py "$WORK/$d/$d.gdi" $kind > /dev/null || exit 1
   fi
   rm -rf "$WORK/dir"; mkdir "$WORK/dir"
   # shellcheck disable=SC2086
   env MTLF_DIR="$WORK/dir" MTLF_VERBOSE=1 $envs "$WORK/mtl_frames" "$CORE" "$WORK/$d/$d.gdi" "$WORK/$name.raw" 80 "$@" \
      > "$WORK/$name.log" 2>&1
   rc=$?
   [ $rc -eq 77 ] && { echo "mac_check: no Metal device"; exit 77; }
   # What Metal refused, in its own words, each once: a log is only read by
   # those who are signed in, an annotation by anyone (and ten a step)
   refused="$(sed -n 's/^.*Metal: \([a-z0-9_]*: .*\)$/\1/p; s/^.*Metal: \(a pipeline state .*\)$/\1/p' "$WORK/$name.log" \
      | grep -v '^Metal' | sort -u)"
   if [ -n "$refused" ]; then
      echo "$refused" | grep -vxF -f "$WORK/told" > "$WORK/new" || true
      cat "$WORK/new" >> "$WORK/told"
      if [ -s "$WORK/new" ]; then
         echo "::error::mac_check: $name: $(wc -l < "$WORK/new" | tr -d ' ') refused by Metal:$(head -c 12000 "$WORK/new" | sed 's/%/%25/g; s/^/%0A/' | tr -d '\n')"
      fi
   fi
   # and what it was drawn without: the core goes on another way, which is no
   # failure for who plays, and is one here
   without="$(grep 'could not be set up\|could not be made\|stays on the CPU\|goes out as 24-bit' "$WORK/$name.log" | sort -u | head -n 5 | tr '\n' ' ')"
   lacks="$(grep 'this GPU or system has no\|this GPU has no' "$WORK/$name.log" | sort -u | tr '\n' ' ')"
   said="$(grep 'Metal: .*pipeline states made' "$WORK/$name.log")"
   if [ -n "$lacks" ]; then
      echo "::warning::mac_check: $name: not tried: $lacks"
      without="$(echo "$without" | sed 's/.*this GPU has no indirect draws.*//')"
   else
      case $name in
      pixel*) grep -q 'per-pixel renderer: [1-9][0-9]* renders with lists' "$WORK/$name.log" || without="$without no render was sorted per pixel";;
      ta*) grep -q 'TA processing: [1-9][0-9]* renders decoded on the GPU' "$WORK/$name.log" || without="$without no render was decoded on the GPU";;
      esac
   fi
   if [ $rc -ne 0 ] || [ -z "$said" ] || [ -n "$refused" ] || [ -n "$without" ]; then
      [ -z "$said" ] && without="$without the Metal renderer did not run"
      echo "::error::mac_check: $name: status $rc;$without; $(grep -v bios "$WORK/$name.log" | grep -i 'assert\|fail\|error\|mtl_frames' | tail -n 3 | tr '\n' ' ')"
      grep -v bios "$WORK/$name.log" | tail -n 20
      fails=$((fails + 1)); return 0
   fi
   if [ -n "$PICTURES" ] && [ -f "$PICTURES/$name.vk.raw" ]; then
      if ! same=$("$WORK/mtl_frames" --compare "$PICTURES/$name.vk.raw" "$WORK/$name.raw" 8 15360); then
         echo "::error::mac_check: $name: not Vulkan's picture: $same"
         fails=$((fails + 1)); return 0
      fi
      said="$same"
   fi
   echo "ok    $name: $said"
}
TRI="reicast_alpha_sorting=per-triangle (normal)"
STRIP="reicast_alpha_sorting=per-strip (fast, least accurate)"
PIX="reicast_alpha_sorting=per-pixel (accurate)"
SHARP=reicast_anisotropic_filtering=off
run cull cull -- "$TRI"
run shades shades -- "$TRI" $SHARP
run shades-strip shades -- "$STRIP" $SHARP
run dma dma -- "$TRI"
run retex retex -- "$TRI"
run heavy heavy -- "$TRI"
run ssaa shades -- "$TRI" $SHARP reicast_ssaa=4x
run ssaa-cull cull -- "$TRI" reicast_ssaa=4x
# (sorted per triangle where the system has no fragment functions that write
# to memory: the log says so)
run pixel shades -- "$PIX" $SHARP
run pixel-cull cull -- "$PIX"
run pixel-heavy heavy -- "$PIX"
run pixel-ssaa shades -- "$PIX" $SHARP reicast_ssaa=4x
run ta shades -- "$TRI" $SHARP reicast_ta_processing=gpu
run ta-cull cull -- "$TRI" reicast_ta_processing=gpu
run ta-dma dma -- "$TRI" reicast_ta_processing=gpu
run hdr slant MTLF_FRONTEND=hdr10 -- "$TRI" $SHARP reicast_color_format=30bit_hdr
run hdr-post heavy MTLF_FRONTEND=hdr10 -- "$TRI" $SHARP reicast_color_format=30bit_hdr reicast_hdr_bloom=standard \
   reicast_hdr_halation=subtle reicast_hdr_chromatic=subtle
run reset cull MTLF_RESET_AT=74 --
run ahead keep MTLF_AHEAD=64 --
[ $fails -eq 0 ] || { echo "mac_check: $fails failed"; exit 1; }
echo "mac_check: every run went through on this Mac's GPU"
