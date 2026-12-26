#!/bin/sh
# The Direct3D 9 renderer's shaders as they are in the core: the bytecode
# still its source's (tools/rend/kernels_dx9.sh check, by its sum; every word
# with D3DCOMPILER), shader model 2's within what a card of it takes, and
# drawing what shader model 3's do in every state a polygon can be in
# (tools/rend/dx9_bytecode_test.c, which runs both). No Windows wanted.
#
#   sh tools/rend/dx9_bytecode_test.sh [pixels a state]
set -e
cd "$(dirname "$0")/../.."
sh tools/rend/kernels_dx9.sh check
WORK=$(readlink -f "${TMPDIR:-/tmp}")/dx9_bytecode_test.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
${CC:-cc} -std=c89 -pedantic -Wall -O2 ${CFLAGS:-} -Icore -Icore/libretro-common/include -o "$WORK/test" \
   tools/rend/dx9_bytecode_test.c -lm
"$WORK/test" ${1:-16}
