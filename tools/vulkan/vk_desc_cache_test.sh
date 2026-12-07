#!/bin/sh
# The polygons' descriptor sets (core/rend/vulkan/vk_desc_cache.c) without
# a GPU: see vk_desc_cache_test.c. Built as C89 (gnu89 only because
# Vulkan's own headers use // comments), once plain and once under ASan
# and UBSan where the compiler has them.
#
#   sh tools/vulkan/vk_desc_cache_test.sh
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
WORK=${TMPDIR:-/tmp}/vk_desc_cache_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
CC=${CC:-cc}
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
echo 'int main(void){return 0;}' > "$WORK/san.c"
$CC $SAN -o "$WORK/san" "$WORK/san.c" 2>/dev/null || SAN=
for san in "" "$SAN"; do
   $CC -std=gnu89 -Wall -O1 -g $san -DHAVE_VULKAN -DTARGET_NO_THREADS \
      -I "$ROOT/core" -I "$ROOT/core/rend/vulkan" -I "$ROOT/core/deps" -I "$ROOT/core/deps/khronos" \
      -I "$ROOT/core/libretro-common/include" \
      -o "$WORK/vk_desc_cache_test" "$ROOT/tools/vulkan/vk_desc_cache_test.c" "$ROOT/core/rend/vulkan/vk_desc_cache.c"
   "$WORK/vk_desc_cache_test"
done
