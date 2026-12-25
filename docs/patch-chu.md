# ChuChu Rocket! (USA), MK-51049 V1.007: Code Optimizations

`core/patch/patch_chu.c` (and Ninja's chunk routines in
`core/patch/patch_ninja.c`, shared with Jet Grind Radio). Option
`patch_chu_code_opt` (on by default, shown only for this disc; no FPS
Unlock): the waits, and the models' geometry. Tests:
`tools/patch/patch_manager_run.sh` and `tools/patch/chu_run.sh` (no
disc), and `tools/hle/katana_disc.sh` (the disc; skipped without it).

## The waits

The SH4 spends the rest of every frame in the display library's wait
(KAMUI Ver 1.11.0.0 (the same code as Soulcalibur's and JGR's waits: one signature)): a loop that calls a callback and looks at the flag `0x8C2D1A38` and the count `0x8C2D1A34`, which the interrupt
handlers set. The callback is `0x8C2D192C`, which holds `0x8C0ECB50` (`rts`, `nop`) from frame 792 of a power-on to the end of a 9000-frame run.

The table makes the call (`jsr`) at `0x8C0FE59C` (the wait for the scene to be drawn, `0x8C0FE440`) a `sleep`: the SH4 stands still
until an interrupt, the instruction after it (the call's delay slot) runs
as before, and the loop looks again. Nothing in the loop writes what it
looks at, so only an interrupt can end it; it ends at the same interrupt
as before. OFF, the table is the game's own words (`0x420B`/`0x4D0B`):
a state saved with it on loads with it off and the words are put back.
Written only while `ready()` finds four words of the program (the loop's
own and the empty callback), as every title's table.

## Measured

In the menus: from a state 6000 frames after power-on, START and B pressed
in turn, which is the choice of a memory card (its play is below), the
clock fixed:

| | off | on |
|---|---|---|
| SH4 instructions a frame (the interpreter, one cycle an instruction) | 3.34 M | 682 K |
| host time a frame (the recompiler, 5 or 3 runs each, the machine shared) | 0.59 ms | 0.59 ms (the spread: ChuChu's frame is the sound's, 56 % of the host's time) |
| pictures in 1200 frames | 1200 | 1200 |

The same vertices are drawn in every one of 1200 frames, from this state
and from one 3000 frames after power-on. Run-ahead with it on gives every
state back byte for byte, and a state saved with it on runs on with it
off. The game's memory after 600 frames is not word for word the option
off's: the patched words, the interrupt handlers' frames below the stack
(an interrupt now comes in the `sleep`, not in the callback) and a few
words the library counts by time.

## The models' geometry

**Where a frame goes.** The SH4 by the instruction (the interpreter at
one cycle an instruction, each instruction's address counted, the clock
pinned), 300 frames from each of five states of the game's play: a 4P
Battle on stage 1 (three states: its start, 25 and 60 seconds on), on
stage 14 (its start and 40 seconds on), and the game's own play at frame
3000 of a power-on. Its work (the frame less the display library's wait
and the system timer's delay, 0x8C0DB4E6 and the timer's reads, which
the next section leaves) is 615,605 instructions a frame on average, and
three routines are half of it:

| | of the work | calls a frame | |
|---|---|---|---|
| `0x8C0FB8B0` a chunk's strips | 21.2 % | 81 to 144 | Jet Grind Radio's `0x8C23214C` |
| `0x8C0F9CCC` the lists of strips | 15.7 % | 3 to 42 | this build's own |
| `0x8C0FC094` a chunk's lit vertices | 14.4 % | 80 to 146 | Jet Grind Radio's `0x8C2337B4` |
| `0x8C0FB38C` a triangle cut at the eye | 1.8 % | 1 | Jet Grind Radio's `0x8C232F84` |
| `0x8C0FB168` a chunk's strips near the eye | 1.0 % | 1 | Jet Grind Radio's `0x8C232D60` |

**Ninja's, shared.** The game's Ninja (01100105) is a few months older
than Jet Grind Radio's (01100111), and 985 functions are the same code
(their instructions and every literal but the linker's addresses). Each
of Jet Grind Radio's chunk routines (docs/patch-jgr.md, "The models'
geometry") is here byte for byte, its literals at the same places in
its pool: the strips (`0x8C0FB8B0`), the strips near the eye and their
cut (`0x8C0FB168`, `0x8C0FB38C`), and the four kinds of vertices
(`0x8C0FBB68` plain, `0x8C0FC094` lit, `0x8C0FC154` and `0x8C0FBD20`).
Their code table traps them at this game's addresses, and
`core/patch/patch_ninja.c` does them for both titles, reading what the
routines read from their own literals (the counts at 0x8C2C7634 and
0x8C2C7638, the cut's view at 0x8C2C75C0, its flags at 0x8C2C7608, the
library's kind of colours at 0x8C2C82F0, flat shading at 0x8C1792A8).
`ready()` looks at a word of each besides the waits'. (The chunks'
walk, `0x8C0E926A`, is not Jet Grind Radio's code.)

**The lists of strips** (`0x8C0F9CCC`, this build alone): r4 the
parameters (the light's direction, its scale, the ambient, the view's
scale and middle, the scale of u and v from a normal, and three scales
of a header's words), r5 where the place of the lists is kept (left
past them), r6 the store queue, r7 how many lists. Each list is a
header of 64 bytes (its flags: bit 2 a header of two blocks, the first
of 16 bytes; its kind; its words, three of them scaled; how many
vertices) and 32 bytes a vertex (x, y, z, a normal, a word and the
vertex's header). Each vertex is transformed (FTRV), lit (FIPR with the
light taken into the model, no less than the ambient), 1/z made by
FSRRA of z squared, x and y by the view's scale over z and about its
middle (FMAC), and sent as 32 bytes (its header, x, y, 1/z, the word
or u and v, the light plus one and the light); in the second kind u and
v are the normal turned into view (FTRV again) by the scale, plus it
(FMAC). The trap does it as the SH4 runs it, the pairs moved where the
routine sets FPSCR.SZ, every register and the stack's words as it
leaves them; FSRRA as the core's, one over the square root in floats.

Left to the game, as Jet Grind Radio's: Code Optimizations off; FPSCR's
PR or SZ set; memory not main memory in P1 or P2; the store queues not
there or not where it sends; a count of 0 or past 65536; a strip of
fewer than three vertices, a list of no vertices. Checked before the
first write. Nothing is kept on the host.

**Proof.** The lab (docs/patch-jgr.md, "Proof": each call done by the
hook into a log and put back, then the game's routine on the x86-64
recompiler with the interrupts held off, returning to a trap in the
padding at 0x8C0F9F22, every register, byte and block sent compared),
the clock pinned: the five states above and the stage's start of a
puzzle (two states) for 2400 or 1200 frames, the attract play at frame
1800 for 1200, power on with START and A pressed for 9000: 3,674,461
calls (1,565,329 of the lit vertices, 1,552,126 of the strips, 540,716
of the lists, 16,290 of the strips near the eye; 130,578,065 blocks of
32 bytes sent), none different, none left to the game; and 40 frames of
two states with the whole of main memory compared after each call
(19,724 calls), the same. The game's own play calls neither the plain
nor the other two kinds of vertices nor the lists' second kind or
two-block header; `chu_test.c` runs those (below), and Jet Grind Radio's
play the shared vertices (docs/patch-jgr.md).

**Measured** (the game's work a frame, as above, the interpreter, 300
frames each; the core before, a5ab5adc, with the waits, against it):

| | before | after | |
|---|---|---|---|
| mean of the five | 615,605 | 278,091 | -54.8 % |
| stage 14, its start | 748,003 | 313,454 | -58.1 % |
| stage 14, 40 seconds on | 779,240 | 321,445 | -58.7 % |
| stage 1, its start | 467,928 | 241,555 | -48.4 % |
| stage 1, 25 seconds on | 415,145 | 217,297 | -47.7 % |
| the attract play | 667,708 | 296,706 | -55.6 % |

Host time a frame (the recompiler, no screen, the core's processor
time, 1860 frames less 60 of the same start, ABBA, four runs each, the
medians, the machine shared): stage 14's start 1.48 ms before, 1.41
after (-4.8 %); stage 1's start 1.23 and 1.14 (-7.4 %); the attract play
0.97 and 0.87 (-10.9 %). (The rest of a frame is the sound's ARM7 and
DSP, more than half of the host's time here.)

What is left is spread out: the chunks' walk (3.7 % of what is left), a
matrix routine (3.5 %), memcpy and some fifteen routines of 2 to 3 %
each.

Pace: `katana_disc.sh`, from a state in a 4P Battle on stage 1 and from
the game's own play at frame 3000 (the board, the mice and the cats):
1200 pictures in 1200 frames and the same vertices drawn in every frame
with the option on as off, run-ahead with every state back as it was,
and a state saved with it on loaded with it off.

**Tests.** `chu_test.c` runs the routines' own instructions (the disc's,
which `katana_disc.sh` holds to its boot file) by the tests' small SH4
(`tools/patch/gt_sh4.h`, Jet Grind Radio's test's too) against the
traps, as `jgr_test.c` does: the first 8 MB of memory, every register,
both banks, FPUL, MACL, T, FPSCR and the store queues' sends, 60 random
calls a routine (the lists with both kinds and both headers), the cases
left to the game, pairs moved, and broken results found; the routines
are traps on every host (32-bit ARM under qemu too). Each of these
breakages fails it: FSRRA in doubles, a two-block header's word scaled
by another, the mapped u rounded twice, the word a lit vertex skips
written, the lists' place not left past them; and Ninja's (the cut's
and the strips near the eye's, docs/patch-jgr.md).

## Not done

Left to the game: a delay of 0x28870 microseconds on the system timer (`0x8C0DB4E6`, 8 to 10 % of the menus: it reads the timer, so a sleep would end it at the next interrupt, later than the game asks).
