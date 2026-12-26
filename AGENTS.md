# AGENTS.md

Instructions for anyone, human or agent, changing this core. Read the
section that covers the code you touch before touching it.

## Shader compilation and stutter

This comes first. The target is the console's own behaviour: a game never
waits for a shader. Starting a game for the first time, with nothing kept
from an earlier run, must play the same as a run with everything kept.
Nobody should be able to see a shader stutter or a pause. Compilation gets
better with every commit, and never worse.

Where each renderer stands, and the order its draw-path compiles are
removed in, is `docs/ShaderStutterPlan.md`. Keep it current: a commit
that removes one takes it off the list there.

### Invariants

1. **Nothing compiles on the draw path.** After boot, no shader, program
   or pipeline is created on the thread that renders a frame or inside
   `retro_run`, and nothing there waits for one to compile: no
   `vkCreateGraphicsPipelines`/`vkCreateComputePipelines`/
   `vkCreateShaderModule`, no `glCompileShader`/`glLinkProgram`/
   `glProgramBinary` or a link status read of a program still linking,
   no `Create*PipelineState`, no `Create*Shader`. This holds for every
   renderer (OpenGL, OpenGL 4 per-pixel, Vulkan, Vulkan per-pixel, the
   compute renderers, Direct3D 9, 11 and 12, Metal) and every pipeline they own:
   the polygons', modifier volumes', quads', the texture and TA decoders',
   writeout, SSAA resolve, the upscaler and the HDR output. A code path
   that adds one is a bug, even when it runs only the first time a state
   is seen, and even when it is logged.
2. **Every draw has a correct pipeline ready.** A draw whose specialized
   pipeline is not made yet uses one that renders the same result: a
   general pipeline that reads its key from push constants, root
   constants or uniforms. Never a skipped draw, a placeholder or a
   guessed approximation. What a general pipeline cannot take as a
   constant (Direct3D 12's blend, depth and cull state) is made for every
   reachable combination before the first frame. Before a key loses a
   field to a constant or to dynamic state, show that the constant
   version renders the same (`tools/rend/dx12_blend_fold_test.sh` is the
   pattern).
3. **Workers never hold up a draw.** A full queue defers speculative
   work, and the draw goes ahead with its ready pipeline. Finished work
   is adopted on the thread that owns the cache, without waiting.
   Shutdown stops the producers, cancels queued work, finishes active work
   and drains results before any device object is destroyed. Workers are
   lock-free (retro_atomic, SPSC rings, eventcount park and wake): parking
   one is fine, busy-spinning one or waiting on the draw path for a free
   slot is not.
4. **The disk cache is never what removes a stutter.** Invariants 1 and
   2 hold with nothing kept from an earlier run. Where a cache is kept
   (the Vulkan pipeline cache, the OpenGL program binaries, the Direct3D
   12 pipeline library):
   - nothing reads or writes the disk on the render thread or in
     `retro_run`; what is new collects in memory and is written at
     shutdown or by a worker;
   - files live in the frontend's system directory;
   - a corrupt or mismatched file is a recoverable miss, never a crash.
5. **Zero-copy in the shader path.** Shader bytecode is embedded once
   (the `*_spv.inc`, `*_dxbc.inc`, `*_dxil.inc` files) and handed to the
   driver in place. Cache files are mapped or read in place through
   libretro-common's filestream/VFS, and validated slices go straight to
   the driver (`vkCreatePipelineCache` initial data, `glProgramBinary`,
   `CreatePipelineLibrary`). No intermediate copies, and no heap
   allocation for shader work during play.
6. **Stable identity.** Keys are packed words compared exactly, with the
   bits a pipeline does not read cleared, folded the same way wherever a
   key is made (`DX12PsoKey::Pack()`). Never key on a pointer. A kept
   file names the bytecode it was made with (a sum of the shaders) and
   the key layout's version; changing what a key means bumps the version
   in the same commit.

### Measured, every commit

A commit that touches a renderer, its shaders or its pipeline caches
says in its delivery what it did to these numbers. They don't depend on
the machine, so they must not get worse:

- pipelines made on the draw path after boot, per renderer: 0;
- waits for a compile on the draw path: 0;
- pipelines made at the start, and how many of them a run used;
- pictures the same as the parent's (`tools/rend/d3d_same.sh`, and the
  Vulkan and OpenGL picture tests), with no validation errors.

Each renderer counts the first two where they happen (one add, nothing
logged on the draw path), and its CI test fails on a count not on that
renderer's allowed list, run on the test discs cold. The list only ever
shrinks (`docs/ShaderStutterPlan.md`, phase 0).

### Shaders are generated, never edited

The embedded bytecode is made by the tools from its source, with the
compiler each file records: `tools/rend/kernels_spv.sh` (SPIR-V),
`tools/rend/kernels_dx12.sh` (Direct3D 12 DXBC and DXIL),
`tools/rend/kernels_dxbc.sh` (Direct3D 11 and the shared kernels),
`tools/rend/kernels_dx11.sh` (what Direct3D 11's start makes, from the
core's own run), `tools/rend/kernels_dx9.sh` (Direct3D 9, shader models 3
and 2 of one source, `core/rend/dx9/dx9_shaders.hlsl`: a change to what one
draws is made to the other, and `tools/rend/dx9_bytecode_test.sh` and
`tools/rend/d3d9_models.sh` hold them to the same pixels),
`tools/rend/kernels_air.sh` (Metal's AIR, of the same shaders as deko3d's
and the HDR output's: there is no Metal source, and none is added) and
`tools/rend/kernels_dksh.sh` (deko3d's DKSH, for the Switch and the
Switch 2, of the Vulkan renderer's `tri`, `prepass`, `modvol` and `quad`
shaders). A change to a shader source regenerates its include in the same
commit, and `check` passes. Where a mode exists to make one include alone
(`update-raster`, `update-dxil`, `update-hdr`), use it, so the others'
bytes stay as they are.

## The Metal renderer

`docs/metal.md` has the design; what a change to `core/rend/metal/` keeps:

- **C89, and messages.** No Objective-C file. A message goes out through
  `objc_msgSend` cast to the method's own prototype, inside
  `mtlc_pool_begin()`/`mtlc_pool_end()`, from `mtl_context.c` alone.
- **A pipeline state for everything a frame can draw is there before the
  first one.** A new kind of draw adds its own to `mtl_context.c`; the count
  made in a frame, said when the context goes, is 0.
- **Memory the processor writes is written again when the commands that
  read it are done**, which `flights_look()` asks and does not wait for. A
  frame of the screen the GPU has no room for is left out.
- **A pass's attachments are of one size**, its depth is cleared and not
  kept, and it is not interrupted: copies come before it.
- **The frontend's interface is called where `libretro_metal.h` allows**:
  `set_texture` in `lr_mtl_present()`, after the frame's commands are
  committed.

## No allocations during play

As with compiles, a game never waits for memory. Once a game runs,
nothing is allocated mid-game: not on the thread that renders a frame,
not in `retro_run`, not on the emulation thread.

- **What counts.** Heap allocation of any kind (`malloc`, `new`, a
  container growing, a string built), and the GPU's: buffers, textures,
  heaps, descriptor heaps and pools, command allocators, memory
  (`vkAllocateMemory`, `vkCreateBuffer`/`vkCreateImage`,
  `CreateCommittedResource`/`CreatePlacedResource`/`CreateHeap`,
  `CreateDescriptorHeap`, D3D11's `Create*`, `glBufferData` that resizes,
  `glTexImage*` that defines a new level). Freeing during play is the
  same work and counts too.
- **Sized before the first frame.** Everything play needs is made at
  load or context reset, at its bound: pools, arenas, rings, free lists,
  sized from what the hardware can hold (VRAM, the TA's lists, the
  texture cache's budget). Play takes from them and gives back.
- **A full pool is handled, not grown.** Evict, recycle or defer to the
  next frame; never allocate on the spot, and never drop a draw.
- **Changing an option** sets up what the new setting needs between
  frames, with the machine not running, the way a renderer change makes
  its pipelines (`Renderer::Ready()`), and not in the frame drawn next.
- **Measured.** Allocations during play are counted
  (`tools/vulkan/vk_allocs.sh`): every place that still allocates is on
  its list, which only ever shrinks. Where the core still allocates, and
  the order the rest goes in, is `docs/AllocationPlan.md`; a commit that
  touches such code removes its allocation.

## MSVC C89, gradually

The core is C89 that MSVC compiles, and so are its tools: no C++ is left
in the repository, and none is added (`tools/c89/c89_check.sh` fails a
build that has any). The core is linked as C, by the C compiler: a build
needs no C++ compiler, and the core no C++ runtime
(`sh tools/c89/no_cxx_runtime.sh CORE`; CI builds with `CXX=false`).
What follows is how C++ was moved to it, a piece at
a time, and holds for any that comes in with code from elsewhere.

- **New files are C89.** `.c` files, test harnesses and tools included:
  declarations at the top of a block, `/* */` comments, no designated
  initializers, compound literals, VLAs or `//`.
- **Code touched in C++ files is written C89-shaped.** A struct and
  functions in place of a class, a switch on a kind in place of a
  virtual call, an explicit init and free in place of a constructor and
  destructor, no exceptions and no RTTI. Its codegen is checked to be
  faster than the C++ form, or at worst neutral.
- **No STL in the code a change touches.** Fixed arrays where a bound is
  known, a pointer, count and capacity grown by doubling where it is
  not, a function pointer and context in place of a callable. A list
  that is cleared keeps its storage, and its bound is reserved before
  play (No allocations during play).
- **A C++ file that has become C89 is renamed `.c`** and goes in the
  build's `SOURCES_C`. Headers keep their `extern "C"` (or
  `RETRO_BEGIN_DECLS`) guards and nothing else of C++. The log macros are a
  call to the frontend's `log_cb` and nothing more: each format ends in
  its own `\n` (`python3 tools/log/log_check.py`).
  `sh tools/c89/c89_check.sh [make arguments]` compiles every `.c` file
  of the core's own as `-std=c89 -pedantic` with the build's flags, and
  again with no recompilers, and with no MMU, where a file has code for
  that; CI runs it natively and for Windows. A function the C side calls is
  declared in a header the file that defines it includes, so both have
  C linkage; so is a variable either side defines and the other uses,
  and no C++ file declares one itself (GCC links that, MSVC does not:
  `python3 tools/c89/linkage_check.py`, after a build, finds them). In C, `bool` is `unsigned char` on the older MSVC:
  what goes into one is 0 or 1 (`(x & 4) != 0`, not `x & 4`). A
  template becomes a function with the parameter as an argument, and a
  thin one per value where a function pointer needs it.
- **Frames stay small.** A function's stack frame is 4 KiB at most.
- **Threads are lock-free.** retro_atomic, SPSC rings and eventcount park
  and wake; no mutexes, no sleeps or polling with a wall clock.
- **libretro-common is a plain copy** of RetroArch's
  `libretro-common/`, changed in RetroArch first: see "libretro-common:
  RetroArch first".

## Zero-copy and borrowed lends

Every change looks for copies to remove in the code it touches, and
every delivery says what it found and removed. A copy that stays has a
reason a reader can see.

- **One owner, the rest borrow.** Data is owned once. Everything else
  takes a pointer and a length for a bounded time, and the borrow ends
  before the owner frees or reuses the memory: a borrowed slice outlives
  every consumer, including the driver call it is passed to.
- **Producers write where the data ends up.** The TA parse writes
  vertices and indices into the memory the GPU reads (the parse arena),
  texture decoders into the upload the backend lends, a frame into the
  frontend's buffer. No intermediate buffer.
- **No slurps.** Files are mapped, or read in place through
  libretro-common's filestream/VFS.
- **Copies that must stay say why**, with a comment naming the reason:
  guest memory the GPU reads later is snapshotted as the emulated CPU
  goes on writing it; data an API hands over only for the length of a
  call.
- **Measure it.** Bytes copied and allocations made are work results:
  count them where they happen, and say what changed. They are not
  frame-time results until timing shows it.

## Measuring honestly

- **Clean runs.** Time on an idle machine, alternating parent and
  candidate (ABBA). Timing runs take no screenshots, picture hashes or
  readbacks; picture checks are separate runs. Report medians and the
  spread, never a single run.
- **Explain hitches with counters.** Don't diagnose a hitch by how it
  looks. A long frame is a compile only when the compile counters put
  one at that frame. Readbacks, guest CPU work and I/O look the same.
- **Counters cost nothing on the draw path.** One add where the event
  happens; no logging, no wall clocks there.
- **Count useful work.** A run that repeats frames or skips guest work
  only looks faster: check the machine state matches (a save state at a
  fixed frame) when emulation code changes.
- **Keep work and time apart.** Fewer compiles, fewer bytes copied and
  fewer allocations are work results. They are not frame-time results
  until timing shows it.

## Tests and delivery

- **A regression fix ships with its test**, wired into a workflow in
  `.github/workflows`, that fails on the broken code and passes on the
  fix. Show it fails: break the fix on purpose and run it.
- **A flaky test is fixed**, not rerun.
- **Every workflow that covers what a change touches passes** before it
  is delivered: `headless.yml`, `sanitizers.yml` (AddressSanitizer,
  UndefinedBehaviorSanitizer and LeakSanitizer, `make clean` between
  them), `vulkan-negotiation.yml` (the Vulkan, OpenGL and Direct3D tests
  under lavapipe and wine), `deko3d.yml` (the Switch's renderer against
  Vulkan's pictures, with no Switch: `docs/deko3d.md`), `metal.yml` (the Metal
  renderer against Vulkan's, with no Mac and on one: `docs/metal.md`), `chd.yml`, `webos.yml` (every
  C file against the webOS SDK's glibc 2.12).
- **Every platform.** A touched file also builds for Windows with
  mingw-w64, for AArch64, and is checked in an Apple shape; the
  buildbot's targets (macOS, iOS, Android, Switch) build from the same
  Makefile.
- **No game names or disc images** in files, comments or messages. The
  test discs are generated (`tools/threads/live_disc.py`). The Patch
  Manager is the exception: its options and documents name the games
  they are for.

## Patch Manager

`core/patch/` holds enhancement patches for the discs the core knows,
offered as core options (category Patch Manager) only while their disc
runs. A title is one file, `patch_<title>.c`, found by IP.BIN's product
number and version: another pressing is another title.

- **FPS Unlock goes through the vertical blank.** The emulated display
  runs at the chosen rate (`spg_set_unlock_hz()`), the SH4 at the speed
  the title asks (`sh4_set_cycle_percent()`), and the game's program is
  written so that it plays as it does at its own rate. Never by running
  the machine faster than the frontend is told, or by duplicating frames.
- **The game stays the game.** Speed, input windows, frame data, physics,
  damage, timers, AI and camera are measured at the game's own rate and
  again at each rate offered, per second of emulated time, and the
  title's document (`docs/patch-<title>.md`) has the numbers. A rate that
  cannot be made right is not offered.
- **Writes are a table**, made at each vertical blank while what is there
  differs; off, the table is the game's own words at the same places of
  its program, so a state saved with the option on loads right with it
  off. A `vblank` hook is for what a table cannot do, and follows the
  rules of play: nothing allocated, nothing blocking, nothing logged.
- **The patch port** (`PDC_PATCH_PORT`) is how a title's own code in the
  game calls the title's `call()` at a place in the game's turn that is
  not a vertical blank. What `call()` does to the game's memory it has
  undone by the next vertical blank, where a state may be saved.
- **A trap is for C in the middle of a frame.** A title's writes put the
  trap opcode (`PDC_PATCH_TRAP`) where a call of the game's is sent, and
  its `trap` hook is given the SH4's registers there. What it changes in
  the game's memory for a picture alone it puts back before the game
  steps again, and before a state is saved (`settle`); what it keeps
  between two traps on the host must not change what the game does. Where
  it does much of the SH4's work it says how long that took
  (`pdc_patch_spend()`), so that what the game does next, its sound above
  all, comes when it did.
- **A state never holds a picture's memory, and a title never trusts
  what it kept across a load.** A title with a hook has `settle`, called
  before a state is saved, which puts back whatever it changed for a
  picture alone, and `loaded`, called after every load at every setting,
  which drops what it keeps on the host. What a title keeps is not in
  the state: after a load the pictures are the steps' own until the
  title has seen two steps again, and the game is the same either way
  (run-ahead and rewind load a state every frame).
- **A table is not written into memory that is not the game's yet.**
  Until the game's program is loaded the BIOS, or a program the disc
  runs first, has that memory. Every title has `ready`, which looks for
  the game's program (words of it no table writes, next to each place
  one writes); the manager writes every table of the title (FPS
  Unlock's, the idle loops', the drawing ones, the game's own words at
  OFF too) and calls its `vblank` only while it says so, and a title's
  `loaded` writes nothing of the game's memory before it either
  (`tools/patch/patch_manager_run.sh` holds every title to that).
- **A title's code and its variables.** The code that writes the port
  or holds the trap opcode is in a page a table of the title's writes:
  the recompiler compiles those pages as written to
  (`pdc_patch_manager_hooked()`, `bm_HostPage()`), so a word the hook
  changes is read as it stands. Nothing else of FPS Unlock may depend on
  what a core has run before: the same frames come from the same state
  in a core that has just started (`sh tools/patch/fps_unlock_run.sh
  CORE`, on the generated disc, with the tests' own title).
- **Expansion RAM is the machine's, decided before it is made.** A
  title's Expansion RAM Enhancements makes the Dreamcast a NAOMI 1 in
  memory (32 MB main, 16 MB video, 8 MB sound) and in its PowerVR2's
  drawing time (and the core's room for a frame's modifier volumes),
  never in its GD-ROM drive or SH4 clock; the disc's IP.BIN
  is read from the image before `dc_prepare_system()`. Its table is
  written only on such a machine. States carry the memory sizes ahead of
  the rest (V32): another machine's is refused before anything is put in
  place; a Dreamcast's loads on the larger machine.
- **Fast I/O Enhancements finishes a load in the call.** A title's
  option (`reicast_patch_<game>_fast_io`, off by default) has a trap on
  the game's own load routine do the read at once, from the image
  (`pdc_patch_fast_io_read()`, with the list of the disc's files the
  core makes when a disc is put in: `patch_disc.c`), leaving exactly what
  the drive's read leaves: the same bytes, return values and status,
  what the library calls called. One call (nothing under way when it
  returns, so no state is saved in the middle of a read), one copy
  (image to the game's memory), nothing allocated, no clock but the
  emulated one. Streams whose pace is the game's (music, video) stay on
  the emulated drive, and so does everything on a real disc in a drive
  and on a disc with no list; the hook asks `pdc_patch_fast_io()` at
  every call and runs the game's own routine wherever it cannot do the
  read. A load is ended sooner only where the load is all that goes on:
  where the game does things by the clock meanwhile, their order with
  the load's end is kept, and the game's memory after the load is
  compared with the option off's. It is not the core's GD-ROM Fast
  Loading and needs none of it.
  States cross the option both ways; run-ahead and netplay need it the
  same on both sides, and the option's text says so.
- **A title's figures are of its play.** An option is measured, and its
  disc test run, in the game's play, not in a menu a blind series of
  buttons ended in: the test looks at the game's own clock and fails where
  that stands still (`tools/hle/katana_disc.sh`), and the document says
  which scenes the numbers are of.
- **`sh tools/patch/patch_manager_run.sh`** holds every title's tables to
  that, with no disc.
- **Fast I/O Enhancements and the memory card.** With a title's option in
  force for the disc in the drive, a memory card's answers on the maple bus
  are taken at the bus's own speed (2 Mbit/s) instead of the card's
  measured 740 kbit/s (`core/hw/maple/maple_if.c`): the least the wire can
  carry them in, the card's slow microcontroller left out. Nothing else
  changes - the commands are the game's library's own, the device's answers
  and its errors byte for byte what they were, and for every other disc,
  for a real disc in a drive and for every other device the measured
  figures stand (they are what Silent Scope needs). What it buys is the
  cadence: the file libraries of these games send one maple command a
  vertical blank at the most, and four cards' 512-byte answers in one
  transfer outlast a vertical blank at the card's speed, so the library
  takes two of them for every command; at the bus's speed they fit, and a
  command is one vertical blank, which is the library's own floor. The
  write of a file does not get there: its commands are short and are one a
  vertical blank already, and nothing of the core's can make a library that
  steps at the vertical blank step twice in one. The card is never written
  anything but what the game's own commands carry, and no write is left
  half done: nothing of the card's path is bypassed.

## libretro-common: RetroArch first

`core/libretro-common/` is a copy of RetroArch's `libretro-common/`
(https://github.com/libretro/RetroArch), file for file. No file there is
ever edited in this core.

- **Upstream first.** Anything the core needs changed in libretro-common
  (a fix, a new function, a new mode of an existing one) is made in
  RetroArch's `libretro-common/` first, as a patch against RetroArch,
  with its test under `libretro-common/samples/`. Once RetroArch has it,
  the core takes it by a resync. A core adaptation that is not a
  libretro-common change goes in the core's own files.
- **A resync is a copy, never a merge.** Every file here that RetroArch
  has is replaced by RetroArch's, so a change made only here is deleted
  by the next resync. Before one, compare the two: anything this copy has
  that RetroArch's lacks goes upstream first.
- **Bring in what the new files need.** A synced file that now needs
  another (a new source, a new header) brings it along, and the new
  source is added to every build that lists its neighbour: the
  Makefiles, the Android and CMake builds, the test scripts.
- **Follow moved declarations.** Where a function moved to another
  header, every call site includes the new one. A clean build of the
  core has no implicit-declaration warning: GCC 14 makes it an error, and
  older compilers cut the returned pointer to an int.

glsm, the GL state tracker RetroArch no longer ships, is this core's
own: it lives in `core/deps/glsm/`, not in libretro-common.
