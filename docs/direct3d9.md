# The Direct3D 9 renderer: two shader models

The renderer (`core/rend/dx9/`) draws with shader model 3 or with shader
model 2, whichever the frontend's device takes. Both are bytecode in the core
(`dx9_dxbc.inc`), made from one source, `dx9_shaders.hlsl`. The core has no
HLSL and calls no compiler, the frontend's `D3DCompile` included.

## Which one

`dx9context_lr.c`, once, from the device's capabilities:

- vertex and pixel shaders of 3.0 or later: the shader model 3 set;
- else both of 2.0 or later: the shader model 2 set. It is all plain
  `vs_2_0` and `ps_2_0`: nothing wants `ps_2_a` or `ps_2_b`;
- else the device is refused, and the log says what it has.

A device has one set, whole. A draw never mixes them.

## What shader model 2 does another way

- **A polygon's flags.** Shader model 3's three polygon shaders branch on
  them. `ps_2_0` has no branches and 64 arithmetic instructions, so
  `dx9_sm2.h` makes the flags numbers the arithmetic takes, and there are 18
  shaders: untextured, textured, paletted and bump mapped, each with the
  fog's table and without, and the fog alone (look-up table mode 2); each
  again for a polygon whose pixels can be left out (punch-through, the depth
  prepass), as that costs a card its early depth test. The longest, bump
  mapped with the fog's table and the alpha test, is 64 instructions and 2
  texture reads; a textured one without the table is 19 and 1.
- **The fog's table** is one row of A8R8G8B8, an entry and the next in one
  texel, in place of two rows of A8.
- **A bump map's sines** are a polynomial (1.3e-7 off at most).
- **A polygon drawn only outside a rectangle** (tile clip "inside") is drawn
  up to four times, each within a scissor rectangle beside the hole: the
  pixel shader is not told where a pixel is.
- **Textures made by the pixel shader** (the core option's "Direct3D 9 too")
  need shader model 3: the processor makes the same textures.
- **Vertex positions** are worked out by the same instructions, to the bit.

## What else an older card has not

These go by the capability and not by the shader model:

- **16 bit indexes** (`MaxVertexIndex`), or fewer triangles a draw than a
  frame can have: `dx9_index16.h`, the indexes twice in the buffer.
- **Textures of any size repeated** (`POW2` with `NONPOW2CONDITIONAL`): such
  a texture is clamped and has one level. Only custom textures can be one;
  textures scaled up and renders to textures are kept to powers of two.
- **Textures smaller than what the options ask for**: with shader model 2,
  textures scaled up and renders to textures are brought down to what fits
  (2x on a card of 2048), and the log says so. A picture larger than the
  largest texture is not drawn, and the log says to choose a lower internal
  resolution.
- **A copy from a texture** (`CAN_STRETCHRECT_FROM_TEXTURES`): drawn.
- **Dynamic textures**: managed ones. **A float depth buffer**: D24S8.
  **A blend of the alpha's own**: the same factors, which have the same alpha.

Refused, and said why: no render target but of a power of two, no scissor
test, no A8R8G8B8 target or A8 texture, no depth buffer with 8 bits of
stencil.

Not told apart by any test here: a shader model 2 card may interpolate the
vertex colours in fewer bits than shader model 3's, and ATI's first ones work
in 24 bit floats, with which a colour comes out as much as two steps of 255
off where the fog's table is used (`dx9_bytecode_test`, "24 bit floats").

## Changing a shader

    D3DCOMPILER=path/to/d3dcompiler_47.dll sh tools/rend/kernels_dx9.sh
    sh tools/rend/kernels_dx9.sh check
    sh tools/rend/dx9_bytecode_test.sh          # both models, every state, no Windows
    sh tools/rend/d3d9_models.sh core.dll       # both models' frames, under wine

An instruction of `ps_2_0` reads one constant register, and has the swizzles
`xyzw`, `yzxw`, `zxyw`, `wzyx` and one component four times: numbers used
together are kept in one register for that. The compiler refuses a shader that
is too long.
