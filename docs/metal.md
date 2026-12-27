# The Metal renderer (macOS, iOS, tvOS)

`core/rend/metal/`, built with `HAVE_METAL=1`: the per-triangle, per-strip
and per-pixel renderer on Metal, on the device and command queue of a frontend
whose video driver is Metal's (RetroArch's). It draws what the Vulkan
per-triangle and per-pixel renderers draw, with those renderers' shaders,
SSAA and the HDR output included.

**Nothing of it has run on a Mac.** What has been checked, and how, is
under "Tests"; what that cannot show is under "Not known".

## Building and choosing it

`platform=osx`, `ios-arm64` and `tvos-arm64` build it (`HAVE_METAL=0`
leaves it out). A frontend that prefers Metal
(`RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER`) gets this renderer; one on
Vulkan or OpenGL gets those as before. A core with Metal alone (`HAVE_GL=0
HAVE_GL3=0 HAVE_VULKAN=0`) links. The core links to the Objective-C runtime
and to no framework: Metal's objects are the frontend's.

| File | |
|---|---|
| `mtl_context.c` | the messages, pipeline states, commands, the ring, what is bound, the pictures handed over |
| `mtl_texture.c` | the texture pool and cache, renders to textures read back |
| `mtl_renderer.c` | a frame: the lists, sorting, volumes, SSAA, renders to textures, the screen |
| `mtl_oit.c` | per-pixel sorting's memory: the lists, their count, the bands |
| `mtl_ta.c` | GPU-side TA processing: the kernels, their memory, what is drawn from it |
| `mtl_overlay.c` | VMU screens and crosshairs |
| `mtl_hdr.c` | the HDR output |
| `mtl_air.inc` | the shaders, for macOS and for iOS and tvOS |

## Shaders

AIR, the Apple Intermediate Representation, in the `.metallib` container
Metal loads: LLVM bitcode, made offline and committed. There is no Metal
source, and nothing is compiled from any when the core runs. It is the AIR
of Metal 1.1 (macOS 10.11, iOS 9, tvOS 9), which every later system takes;
that of the functions that write to memory is Metal 1.2's (macOS 10.12, iOS
10), and is only handed to a system that has it. A function with atomics is
there twice, the second time as Metal 2.0 has it, for macOS 10.13 and iOS 11
on: Apple's compiler of today ends on atomics in the AIR of Metal 1
(parallel-n64's kernels, on a Mac). From 2.0 on every call that samples,
reads or writes a texture has one argument more.

`tools/rend/kernels_air.sh update` makes it of **the Vulkan renderer's own
GLSL**: glslang to SPIR-V, spirv-opt, and `tools/rend/gen_air.py` to AIR,
which stops at an instruction it does not know. `check`, in CI, compares the
SHA-1 of each shader's text, and with the same tools every word. The
arithmetic is Vulkan's: no fast math, nothing fused, so that a polygon drawn
again for its shadow has the depth it had.

What differs from Vulkan's text is in `inputs.glsl` and `tri.vert`: Metal's
samplers have no bias of the level, so the shader adds it; and one function
serves flat and smooth polygons. The lists' declarations are in
`oit_lists.glsl` and `oit_keep.glsl`.

**Every pipeline state is made with the context.** Metal has the blending
in it, so there is one for each of the PowerVR's 64 pairs of instructions:
150 in all, 264 more with SSAA, 14 more with the HDR output, 8 more for
per-pixel sorting (7 more yet with SSAA). An opaque
polygon has a function for what is fetched, how colours are interpolated and
whether it may discard; a blended one reads that from its key.

## Design

- **Commands.** One command buffer a render, on the frontend's queue,
  committed before `video_refresh`. What the processor writes for one (24 MB
  of ring, four slices of parse arena) is written again when its command
  buffer says it is completed, which is asked and not waited for. A frame of
  the screen is left out where the GPU has as many as the frontend has
  indexes and one more. A render to a texture is not, as the game may read
  it: that waits, with 28 command buffers out. The other waits are for what
  the game reads back, and as the renderer goes.
- **No copy of the geometry.** The TA's lists are parsed into shared memory
  the draws read (`rend/parse_arena.h`), and sorted there.
- **Textures** come from `rend/tex_pool.h`, made at the start, and are
  copied to by the GPU from the ring, where the converters write. 16-bit
  ones are 16-bit on Apple's GPUs; another Mac's has no such formats, and
  gets them as 32-bit. With GPU Texture Decoding (as it is by default) the
  ring has their bytes as they are in video memory, and a fragment function
  makes each level of them (`rend/texdecode.h`), a pass a level: it is drawn,
  as no GPU of Apple's can write the 16-bit formats from a kernel.
- **Passes.** Depth and stencil are cleared and never kept: in tile memory
  alone on Apple's GPUs, as SSAA's samples are. A picture is drawn in one
  pass; the write-out, the HDR output, and with SSAA what goes over the
  picture, are passes after it.
- **Flat polygons.** Metal takes the first vertex's colours, the console the
  last's: they are moved, as for Vulkan and Direct3D.
- **SSAA.** 2, 4 or, where the device has it, 8 samples, as
  `rend/ssaa_rate.h` has it: polygons shaded at each sample, sprites and the
  like once a pixel. Metal's own resolve brings them together. Renders to
  textures have one sample a pixel. Where its pipeline states cannot be made,
  the picture is drawn without.
- **Per-pixel sorting** (`mtl_oit.c`, and `draw_frame_lists()`), where the
  device's fragment functions can write to buffers: any Mac's from macOS
  10.12, an A9 or later from iOS 10, an A10X or later from tvOS 11.
  Elsewhere the option sorts per triangle, and the log says so.
  - The pass that draws the opaque polygons keeps the translucent ones'
    fragments, in a buffer, a linked list a pixel. The device's depth test
    comes before the function, so the depth is not read by one.
  - The next pass has a triangle over the picture, whose function sorts each
    pixel's list and blends it onto the colour the first pass left. A game's
    render of several passes goes on from there, back and forth between two
    pictures. No picture is read in the pass that draws it, and no order of
    draws is asked for within one: a Mac's GPU that is not Apple's promises
    neither.
  - Translucent modifier volumes toggle a bit of the fragments behind them,
    with atomics; what sums volumes up has a pass of its own, after them.
  - A polygon of two volumes is shaded with its second words inside of one.
    Its other colours are 16 bytes on in the vertex: the buffer is bound at
    that offset, and no pipeline state is added.
  - The fragments have room for two layers (`rend/oit_size.h`); a render with
    more is drawn in bands (`rend/oit_bands.h`), by the counts of the frames
    before, so that nothing is dropped.
  - With SSAA each sample keeps its own fragment, all of a pixel shaded
    alike. Vulkan keeps one a pixel with the samples it is seen at, for which
    Metal would need `post_depth_coverage`, or the samples' depth stored and
    read. At an edge between two triangles a pixel can differ by it.
- **GPU-side TA processing** (`mtl_ta.c`), when the option has it on and
  polygons are not sorted per pixel: the kernels of `rend/ta_gpu.h` make a
  frame's vertices, indices and volumes from the blocks the game sent, in one
  compute encoder before the frame's passes, and the draws' commands with
  them. As with Vulkan the processor still sorts translucent triangles, from
  the blocks' depths, and a frame the header pass does not do is parsed.
  - Translucent strips that are not sorted are a draw each, of a number only
    the GPU knows. Vulkan has a command for that; here one more kernel
    (`ta_join.comp`) puts an index of all ones between a group's strips,
    which begins a new strip in every draw of Metal's, and the group is one
    indirect draw.
  - Per-pixel sorting numbers each strip, which such a draw cannot: there the
    lists are parsed on the processor.
  - Wants what the lists want of the device; indirect draws came with it.
- **HDR.** Direct3D 11's way: a pass over the finished picture into an
  RGB10A2 or RGBA16F one, which is handed over in its place. With SSAA the
  resolved 24-bit picture is encoded, not the samples' exact average.

Nothing is allocated, locked or compiled during play, with two exceptions:
a texture of a shape the pool has too few of, as with every renderer, and
memory for a frame's texels where the ring has no room left.

## Not there

The options for these are hidden while this renderer runs, and it draws on
without them.

- **Compute rendering**: the tile renderer of `rend/tile/`, whose kernels
  read textures as well, which `gen_air.py` gives no kernel yet.
- **The temporal upscaler.**

## Tests

- `tools/rend/kernels_air.sh check`: the AIR is of the shaders there are.
- `tools/metal/mtl_same.sh`: the pictures, against Vulkan's on lavapipe.
  Metal is a stand-in (`mtlsim.c`) that draws in software by running **the
  committed AIR** as this machine's code. The runs cover every shading
  instruction, blend, list and sort, SSAA, the HDR output, renders to
  textures, a context made again, skipped frames, a GPU far behind,
  run-ahead, options changed in mid-game, and Macs with other GPUs and old
  systems. It filters and blends in as few bits as lavapipe does while it is
  compared with it (`mtlsim_lavapipe`), so that what is left is a step of
  255 at a handful of pixels under many layers, and with SSAA at a sample
  that is right between two texels. A breach of Metal's rules or of `libretro_metal.h`, an object
  never let go of, and anything made during play each fail a run.
- `tools/metal/mtl_small.sh`: some of them with next to no ring, and room
  for so few fragments that per-pixel sorting draws in dozens of bands.
- The same frames under ASan and UBSan (`SANITIZE=`).
- `tools/metal/mac_check.sh`, on a Mac: Apple's Metal, with its API
  validation, against the same pictures, loosely.

## Not known

Until it has run on a Mac:

- whether Metal takes this AIR. The container, the sampling and reading, and
  the metadata are those of cores that run there; new here are the
  math functions without fast math (`air.floor.f32` and the like), a bias
  given to a sample, derivatives, inputs taken at samples and centroids, and
  for per-pixel sorting atomics (`air.atomic.global.*`, with the order, scope
  and flag that Metal's compiler gives them), fragment functions with no
  result, and `early_fragment_tests`; for TA processing kernels at all, with
  atomics on shared memory (`air.atomic.local.*`) and the number of groups
  (`air.threadgroups_per_grid`);
- a GPU's own rounding, filtering and edges, and anisotropic filtering;
- its speed, how long 150 pipeline states take the first time a system sees
  them, and the memory the texture pool's small images take.
