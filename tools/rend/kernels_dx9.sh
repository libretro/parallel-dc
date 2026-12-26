#!/bin/sh
# core/rend/dx9/dx9_dxbc.inc: the Direct3D 9 renderer's shaders
# (core/rend/dx9/dx9_shaders.hlsl) as bytecode, in shader model 3 and in
# shader model 2. The core has nothing else of them: it starts, and runs,
# with no shader compiler.
#
#   D3DCOMPILER=path/to/d3dcompiler_47.dll sh tools/rend/kernels_dx9.sh
#                                          made again from the source
#   sh tools/rend/kernels_dx9.sh check     whether it is the source's still
#
# Compiled with Microsoft's d3dcompiler_47.dll by tools/rend/dx9_dxbc_make.c,
# built with mingw-w64 and run under wine (CC_WIN, WINE; WINE="" on Windows).
# The file has the SHA-1 of what it was made of - the source, and the list of
# the shaders in dx9_dxbc_make.c - and of the compiler. check compares the
# first, which needs no compiler; with the same compiler given in
# D3DCOMPILER it compares every word too. What the bytecode does is
# tools/rend/dx9_bytecode_test.sh's, which runs this check.
set -e
cd "$(dirname "$0")/../.."
INC=core/rend/dx9/dx9_dxbc.inc
HLSL=core/rend/dx9/dx9_shaders.hlsl
MAKE=tools/rend/dx9_dxbc_make.c
WINE=${WINE-wine}
MODE=${1:-update}
sum_of() { sha1sum | cut -c1-40; }
SUM=$({ cat $HLSL; sed -n '/^ \* SHADERS \*\/$/,/^\/\* END \*\/$/p' $MAKE; } | tr -d '\r' | sum_of)
case $MODE in update|check) ;; *) echo "usage: $0 [update|check]" >&2; exit 2;; esac

if [ $MODE = check ]; then
   if ! grep -q "source $SUM" $INC; then
      echo "$INC is not what $HLSL makes: D3DCOMPILER=... sh tools/rend/kernels_dx9.sh" >&2
      exit 1
   fi
   [ -n "${D3DCOMPILER:-}" ] || { echo "kernels_dx9: the source's (its sum)"; exit 0; }
fi
[ -n "${D3DCOMPILER:-}" ] && [ -f "$D3DCOMPILER" ] \
   || { echo "$0: D3DCOMPILER=/path/to/d3dcompiler_47.dll is needed" >&2; exit 1; }
COMPILER=$(sum_of < "$D3DCOMPILER")
WORK=$(readlink -f "${TMPDIR:-/tmp}")/kernels_dx9.$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
${CC_WIN:-x86_64-w64-mingw32-gcc} -O1 -Wall -std=c89 -static -o "$WORK/make.exe" $MAKE
cp "$D3DCOMPILER" "$WORK/d3dcompiler_47.dll"
cp $HLSL "$WORK/shaders.hlsl"
(cd "$WORK" && env -u TMPDIR WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;d3dcompiler_47=n" \
   $WINE ./make.exe ./d3dcompiler_47.dll shaders.hlsl "source $SUM, d3dcompiler_47 $COMPILER" out.inc)
if [ $MODE = check ]; then
   if ! grep -q "d3dcompiler_47 $COMPILER" $INC; then
      echo "kernels_dx9: the source's (its sum; another d3dcompiler_47.dll made it)"
   elif cmp -s "$WORK/out.inc" $INC; then
      echo "kernels_dx9: the source's, every word"
   else
      echo "$INC is not what $HLSL makes" >&2
      exit 1
   fi
else
   cp "$WORK/out.inc" $INC
fi
