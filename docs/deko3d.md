# The deko3d renderer (Nintendo Switch)

`core/rend/deko3d/`, built with `HAVE_DEKO3D=1`: the per-triangle and
per-strip renderer on deko3d, the Switch's own graphics API, for a frontend
whose video driver is deko3d's (RetroArch's). It draws what the Vulkan
per-triangle renderer draws, with that renderer's shaders.

**Nothing of it has run on a Switch.** What has been checked, and how, is
under "Tests"; what that cannot show is under "Not known".

## Building and choosing it

`platform=libnx` turns it on where devkitPro's libnx has `deko3d.h`
(`HAVE_DEKO3D=0` leaves it out), and `platform=libounce` where libounce has
`drako3d.h`. No other platform's build changes.

The library is the frontend's: the core calls it through weak references
(`dk_library.h` lists every function), links with a frontend that has none
of it, and does not ask such a frontend for the context
(`lr_dk_library_there()`). A frontend that prefers deko3d
(`RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER`) gets this renderer; one on
OpenGL gets the OpenGL one as before.

| File | |
|---|---|
| `dk_context.c` | the queue, frames, memory, barriers, state, quads, the picture handed over |
| `dk_texture.c` | the texture pool and cache, renders to textures read back |
| `dk_renderer.c` | a frame: the lists, sorting, volumes, renders to textures, the screen |
| `dk_overlay.c` | VMU screens and crosshairs |
| `dk_dksh.inc`, `dk_dksh2.inc` | the shaders, for the Switch and the Switch 2 |

## Shaders

DKSH is to deko3d what DXBC, DXIL and SPIR-V are to the other renderers: the
shader's binary, here the GPU's own code. It is made offline and committed;
the core has no GLSL, no intermediate form and no compiler, and nothing is
compiled when it runs. deko3d has no pipelines either: state is set by
commands, so there is nothing to make ahead but the 22 programs.

`tools/rend/kernels_dksh.sh update` makes `dk_dksh.inc` with uam
(devkitPro's compiler) and `dk_dksh2.inc` with uam2, for the Switch 2, whose
GPU has other code; a build has the one of its console (`__SWITCH2__`).
Both are made of **the Vulkan renderer's own GLSL**
(`core/rend/vulkan/shaders`): one text of the PowerVR's rules, so a fix there
reaches both. `check`, in CI, compares the SHA-1 of each shader's text with
the one the include was made of, and, where there is the compiler, every word.

- **How the GLSL becomes uam's.** The script rewrites the declarations: one
  set of bindings, the push constants a uniform block, no specialization
  constant. The key the general Vulkan pipeline reads from its push
  constants (`pso_key.h`) is read from there here too. boom3 and beetle-psx
  go from SPIR-V through SPIRV-Cross to GLSL; these shaders need neither, and
  what uam is given stays readable. A declaration the script does not know
  stops it.
- **The variants** are what would cost a pixel most to decide: what is
  fetched (nothing, a texture, a palette), whether it may discard (which
  ends the early depth test), and flat or interpolated colours: twelve; and
  the depth prepass, four. Everything else is a branch on a constant.
- **One shader is not Vulkan's:** `writeout.frag`, the chip's write-out
  (reicast_pvr2_scaler). Vulkan's is a compute kernel that works in place, a
  column at a time. This is a pixel shader's `main` around the same
  functions, `rend/tile/pvr_scaler.h`'s.

The other way there was, translating the committed SPIR-V to the GPU's code
when the core starts (parallel-n64, parallel-gx1), suits cores that write
their shaders at run time. Here it would add a compiler of some 5000 lines to
the core, with its own scheduling rules to get right on hardware no CI has,
for programs that are fixed.

## Design

- **deko3d ends the process on any error** in its release build. So memory
  is this core's allocation handed over (deko3d's own would end the process
  where there is none), and room in the commands' memory is made sure of
  before each draw, clear or copy. A command new to the renderer has its size
  from deko3d's source (`COST_*`).
- **Frames.** One more slot than the frontend has sync indexes, each with
  2 MB of commands and its own fence. A slot is taken when its fence has
  passed, which it has unless the frontend runs the core ahead of the GPU:
  only then is it waited for (`dkc.waits` counts it). A frame that fills its
  commands, or the ring, goes on after the GPU has done its first part:
  nothing is dropped.
- **The picture** is drawn into an image of the core's and handed over as it
  is (`set_image`), with the frame's fence, after the queue is flushed, as
  `libretro_deko3d.h` asks. There is one image more than sync indexes. One is
  drawn into again only when the index it was given under has come round and
  it is not the last one given; a frame the frontend skips leaves the index
  where it is, which `dkc_next_picture()` takes into account.
- **Memory the GPU reads where it is written.** Vertices, indices (the
  sorted ones are sorted there) and texels go into one ring of 24 MB, let go
  of by the frames' fences. The TA's lists are copied into it once: they are
  parsed in the processor's cache, which reading them back from the ring's
  uncached memory would cost more than. Texture converters write into it
  directly (`upload_memory`), and the GPU copies from there into images laid
  out in its own order, which the processor cannot write.
- **Planar 16-bit textures are not converted.** 16-bit images have a
  descriptor for each order of bits, the PowerVR's among them.
- **Textures** come from `rend/tex_pool.h`, made at the start in one block.
  There is one queue, and it does things in order: an image given back can be
  used again at once.
- **Barriers.** Copies and drawing are different engines, which only a full
  barrier orders: one before the copies of a render and one after. Between
  drawing into an image and sampling it, a fragment barrier.
- **Constants** that differ between polygons go through
  `dkCmdBufPushConstants`, in order with the draws; a polygon alike has
  nothing to set. Every sampler there can be is made at the start.
- **Origin and winding.** The device's origin is the upper left and clip
  space's y goes up, so the matrix's y is Vulkan's negated and a picture's
  first line is its top. A flat triangle has its last vertex's colours, the
  console's rule and deko3d's: no colours are moved, as Vulkan's needs.
- **Renders to textures** stay on the GPU until the game touches them
  (`rend/rtt_watch.h`); the copy for one that will be read is begun a frame
  ahead.

Nothing is allocated, locked or compiled during play.

## Not there

- **Per-pixel sorting.** The option falls back to per triangle. It needs
  every pixel's fragments kept in memory; the Tegra X1 has a quarter of the
  bandwidth of the slowest desktop GPU it is used on, and it cannot be
  judged without the console.
- **SSAA, HDR output, the temporal upscaler.** RetroArch's deko3d driver has
  no HDR and no upscaler.
- **Textures and TA lists decoded on the GPU.** Both are compute kernels for
  GPUs whose memory is not the processor's; here it is one memory.
- **Compute rendering.**

The options for these are hidden while this renderer runs.

## Tests

Run in CI (`.github/workflows/deko3d.yml`) on a plain Linux runner:

- `tools/rend/kernels_dksh.sh check`: the DKSH is of the shaders there are.
- `tools/deko3d/dk_same.sh`: the pictures, against Vulkan's on lavapipe.
  deko3d is a stand-in (`dk_mock*.c`, after parallel-gx1's) that draws in
  software by running **the committed DKSH** on an interpreter of the GPU's
  code. The runs cover every shading instruction, fog mode, blend, list and
  sort (`live_disc.py --shades`), renders to textures, a context made again,
  skipped frames, run-ahead and options changed in mid-game. It runs the
  GPU's work as late as the API allows, and fails a run for a missing
  barrier, for memory, descriptors, commands or a picture changed too early,
  for a breach of `libretro_deko3d.h`, and for any allocation during play.
- `tools/deko3d/dk_small.sh`, by hand: the pictures again from a core built
  with little room for commands, the ring and descriptors, and the ring by
  itself: what a frame draws from is not given out before it is done.
- `tools/deko3d/dk_real.sh`: the same core on the real deko3d library, its
  debug build, with no GPU behind it. None of deko3d's own checks objects,
  and every address in the command words is mapped memory.
- The frames again with the core, the frontend and the stand-in under ASan
  and UBSan (`SANITIZE=` in `dk_same.sh`).

`platforms.yml` builds the core with devkitPro's own libnx and deko3d. The
frontend must link all of the library's functions the core lists: a weak
reference pulls nothing out of an archive. With those RetroArch's own
deko3d driver calls, the released `libdeko3d.a` brings all of them.

`tools/deko3d/include/deko3d.h` is deko3d's own header (zlib licence), for
the tests alone.

## The Switch 2

`platform=libounce` builds the core with devkitA64, libounce and drako3d,
deko3d for that console: an archive for a RetroArch linked with one core
(`HAVE_DYNAMIC=0` there), or with `HAVE_DYNAMIC=1` the `.nro` one with
dynamic cores loads. The renderer is the same source, with `dk_dksh2.inc`.
There is Vulkan beside it, and no OpenGL. Both build and link; **neither has
been run**.

What the core needs of the system besides is in
`core/libretro/switch_host.c`, for both consoles:

- **Memory for compiled code.** Code is written at one address and run at
  another. On the Switch it goes in the core's own `.text`, within reach of the
  functions it calls, where the system lets that be mapped again
  (`svcMapProcessMemory()`); otherwise, and on the Switch 2, `jitCreate()` gives
  the memory. The Switch 2's loader keeps what is run, and has to be handed all
  that changes (`kaihenPublishJitAlias()`): `vmem_platform_flush_cache()` does.
  With no memory for code the interpreter runs.
- **Faults.** The core write-protects the pages textures and compiled code were
  made from, and reads the game's writes off the faults. The system has one
  handler for a program, `__libnx_exception_handler`, looked up when it starts.
  The archives have it. The `.nro` is loaded later, and asks RetroArch for its
  faults (`libnx_set_fault_handler()`, `os/libnx/crash_handler.c` there); with one
  that does not have that it loads no game, and says so in the log.
  `nx_resume()` goes back to where the fault was with every register but `x17`.
- There is no address-space mirroring (`TARGET_NO_NVMEM`), and no recompiler for
  the sound processor (`TARGET_NO_AREC`).

`sh tools/switch/run.sh` checks these on Linux on a system of its own, with a
core for 64-bit ARM: every way of getting memory for code, and every fault.
One thing the system cannot do is keep two faults apart: libnx has the
registers in one place, and one stack for the handler, for all threads.

## Not known

- Anything a Tegra X1 does: the pictures, the speed, whether the barriers are
  enough or too many, whether the memory (some 140 MB at 640x480, by the
  stand-in's count) is there when RetroArch runs as an applet.
- Anisotropic filtering: deko3d takes the samplers; no picture shows them.
- The Switch 2's DKSH has been compiled, and nothing has run it: the
  stand-in's interpreter is of the Switch's GPU.
