# Crazy Taxi (USA), MK-51035 V1.004: Code Optimizations and Fast I/O Enhancements

`core/patch/patch_ct.c`. Option `patch_ct_code_opt` (on by default,
shown only for this disc; no FPS Unlock). Option `patch_ct_fast_io`
(below; off by default). Tests:
`tools/patch/patch_manager_run.sh` and `tools/patch/ct_run.sh` (no disc)
and `tools/hle/katana_disc.sh` (the disc, in play; skipped without it).

## The waits

The SH4 spends the rest of every frame in the display library's wait
(KAMUI Ver 1.11.0.1): a loop that calls a callback and looks at the flag `0x0C2E7E94` and the count `0x0C2E7E90`, which the interrupt
handlers set. The callback is `0x0C2E7D88`, which holds `0x0C156C30` (`rts`, `nop`) from frame 795 of a power-on to the end of a 9000-frame run; the library's resetter (`0x8C1566F8`) puts that function back, and no code of the program stores another through that address.

The table makes the call (`jsr`) at `0x8C1583FC` (the wait for the scene to be drawn, `0x8C1583A0`) and `0x8C15843C` (its second wait, up to 20 vertical blanks) a `sleep`: the SH4 stands still
until an interrupt, the instruction after it (the call's delay slot) runs
as before, and the loop looks again. Nothing in the loop writes what it
looks at, so only an interrupt can end it; it ends at the same interrupt
as before. OFF, the table is the game's own words (`0x420B`/`0x4D0B`):
a state saved with it on loads with it off and the words are put back.
Written only while `ready()` finds four words of the program (the loop's
own and the empty callback), as every title's table.

## The models' strips

In a ride the taxi, the traffic, the people and the town are models of the
game's own library, all drawn by `0x8C080E20`, which sends each list of
strips' header and calls `0x8C081200` for its vertices: 170 to 450 calls
and 3,200 to 9,900 vertices a frame, 15 to 31 % of the instructions the
SH4 does besides waiting and 9 to 13 % of the host's time (the largest by
far: the next one is 2 to 3 %).

A list is a word, how many vertices, and the vertices: 32 bytes each (x, y,
z, the normal, u and v) with the lowest bit of x set, or, that bit clear,
two words, the second how far on from them the vertex is. A word past 0
with bit 7 after a strip begins another; any other ends the call. Each
vertex is transformed (FTRV), divided (FDIV) and sent through the store
queues, 32 bytes of it, lit by what r8 has:

| r8 | at | |
|---|---|---|
| 0 | `0x8C081328` | one light: FIPR of the normal and fv12, added to the ambient (fr15) where it is past 0 |
| odd | `0x8C081210` | none: 1 |
| a table | `0x8C081476` | one light, and a highlight: FIPR with fv8, over 309 looked up in the table |

The routine's first instruction is a trap, and the hook (`ct_strips()`)
does all of the call, as ChuChu Rocket!'s and Jet Grind Radio's do
(docs/patch-chu.md): every register, FPUL, T, the store queues and what
each `pref` sends as the SH4 leaves them, the arithmetic the core's. Not
taken, with nothing written: Code Optimizations off, FPSCR's PR or SZ set,
no store queues (the MMU on) or r6 not in them, a list not in main memory,
of no vertices or of more than 65,536. A vertex, a later list or the table
outside main memory is met in the middle: the registers are left as they
are at that instruction of the routine, and the SH4 goes on from there.

**The time is spent.** The SH4's time for the call (its instructions but
the FPU's, as the recompilers count) is counted from what was sent, and the
machine goes on by it (`pdc_patch_spend()`, whole time slices of 448
cycles). Without it all the game does after its drawing came up to 0.9 ms
sooner in the frame, its writes to the sound chip too: the engine's and the
tyres' loops were at other places of their waves, and the sound's envelope
(2 ms steps) was 0.74 to 0.94 like the option off's, where it is 0.97 to
1.00 now.

**Proof.** A build of the core for it, not in the repository, ran every
call of 1920 frames in each of the six places below by the tests' SH4
(`gt_sh4.h`) on the routine's own instructions besides, from the same
registers and store queues: 3,880,000 calls and 78 million vertices of the
three kinds, every register, FPUL, T, FPSCR and block sent the same, none
left to the game.

## Measured, in play

Rides in Arcade, from states saved in six places of the town, the gas held
and the wheel turned at random (the same in every run), the ride's time
kept from running out: the start by the beach, by the stadium with
passengers and buses, on the hills, downtown, on the main street, with a
fare in the car. Traffic in all of them.

| | off | the waits alone | on |
|---|---|---|---|
| SH4 instructions a frame, but the waits' `sleep` (the interpreter, one cycle an instruction) | 3.05 to 3.08 M | 1.03 to 1.56 M | 0.88 to 1.09 M |

Host time a frame, the recompiler, nothing drawn (headless's OpenGL), no
threaded rendering, the processor time of 1800 frames: the settings run in
lockstep on one processor, 8 frames each in turn, the median of three such
runs. A second run of the option off is the control.

| | off | the control | the waits alone | Code Optimizations | HLE Emulation alone |
|---|---|---|---|---|---|
| the start | 1.97 ms | +0.1 % | -1.4 % | **-9.1 %** | -0.5 % |
| the stadium | 2.47 ms | -0.2 % | -1.4 % | **-11.1 %** | -0.1 % |
| the hills | 1.97 ms | +0.3 % | -1.0 % | **-8.7 %** | -0.5 % |
| downtown | 2.30 ms | 0.0 % | -0.9 % | **-10.4 %** | -0.3 % |
| the main street | 1.66 ms | -0.4 % | -1.1 % | **-7.7 %** | -0.1 % |
| a fare | 1.53 ms | +0.1 % | -1.8 % | **-7.6 %** | -0.9 % |
| "Press A to create a new file" | 0.64 ms | -0.8 % | -5.5 % | -7.5 % | +0.1 % |

One run is good to 1 or 2 %. So the waits by themselves are worth 1 to 2 %
of a ride (a turn of a wait is cheap in recompiled code, and in play there
is less of it), not the 11 % this document had: that was measured on the
last row's screen, which has no 3D, where the test's buttons (B for A) had
left the game. HLE Emulation gains nothing here: the routines it does are
the divisions, which the game hardly calls (docs/hle.md).

**The same game.** In all six, 1920 frames at each setting, with Code
Optimizations and with HLE Emulation against without: the same vertices
drawn in every frame, and at the end the 4 million words of main memory
that `cri_words.py` compares (all but what goes by the time) the same but
for the patched words and a few of the display library's own. The sound is
not the same sample for sample with either: it comes when it did (0 ms, by
its envelope), the envelopes 0.97 to 1.00 alike. The game's writes to the
sound chip come a little sooner or later within the frame, and a loop then
begins at another sample.

Run-ahead with it on gives every state back byte for byte, and a state
saved with it on runs on with it off.

**Tests.** `ct_test.c` runs the routine's own instructions (the disc's,
which `katana_disc.sh` holds to its boot file) by the tests' SH4 against
the trap, as `chu_test.c` does: 3,000 calls of the three kinds, strips
after strips, vertices in the list and elsewhere, odd floats; vertices,
lists and tables outside main memory, on from the middle; what is not
taken; the time spent within 5 in a hundred of the routine's; broken
results found. `katana_disc.sh` holds a ride on the disc to all of the
above, and to being one: the ride's time goes on.

## Not done

Left to the game: the wait at `0x8C02D4F0` (47 % of the frames at
power-on: the disc's reads, through gdFs's status; the drive answers in
its own time, so a sleep there changes nothing the host does but when the
next look comes). In a ride nothing else is worth a trap: the models' walk
(`0x8C080E20`, 2 to 3 % of the host's time), a routine at `0x8C077AF0`
(2 %), the strips cut at the eye (`0x8C0817E0`, 1.5 %), and the rest under
1.6 % each. The host's other time is the sound's (14 to 21 %), the
PowerVR's (17 to 25 %) and the SH4's memory.

## Fast I/O Enhancements

Option `reicast_patch_ct_fast_io`: OFF (default) / ON. Read when the
content starts. The core's side (the list of the disc's files, the read,
a real disc in a drive) is `core/patch/patch_disc.c`; the rule is
AGENTS.md's. The traps are `core/patch/patch_cri.c`'s, shared with Dead or
Alive 2 (docs/patch-doa2.md).

### How the game loads

CRI's file library (ADXT Ver.5.66, ADXF Ver.5.53: Dead or Alive 2's
build, word for word but for the addresses, and older than Jet Grind
Radio's 5.78 and 5.55) over the console's (gdFs Ver 1.08). A read
(ADXF_ReadNw32, `0x8C150D68`) makes a stream, and the library's servers
take it on one step a vertical blank (`0x8C1669F8`): a request for 32
sectors, then what it read and the next. The drive gives 64 KB in 2.2
vertical blanks, so a step is three of them, and with GD-ROM Fast Loading
one: 1,566 sectors of a course's collisions are 49 of those whatever the
drive does.

The callers, by where the read returns to:

| caller | what | |
|---|---|---|
| `0x8C02D53A` | a file whole (`0x8C02D4E2`): textures, models, sounds, sprites | waits, nothing else runs |
| `0x8C02E7B8` | the first voices' piece | waits |
| `0x8C02F1A8`, `0x8C02F260` | the heads of a course's pieces and its land's | waits |
| `0x8C02DFC6`, `0x8C02E0EC` | a course's pieces, as the taxi comes to them | goes on beside it |
| `0x8C02E82E` | a voice | goes on beside it |

The music and the talk are ADXT's streams (SONG01.AFS, VOICE01.AFS), which
make the same steps without ADXF.

### What the option does

- **ADXF_ReadNw32 with its read begun** (`0x8C150E30`, `mov.l`, the
  interrupts masked) is a trap: called for one of the four that wait, the
  library's own step is called from there until the stream has all of the
  file, then the file's own (`0x8C150EEC`), which closes it; and the
  routine goes on. The game's own code does each step.
- **gdFsReqRd32's look for a request under way** (`0x8C15E040`) is a trap:
  called by such a step, the sectors come from the image in one copy, and
  the handle is left as the library's server leaves it when the drive has
  done (`0x8C14AE86`). It does not ask for the drive, so a stream's
  request under way does not hold it up, and is left alone.
- Whose call it is is read from the return addresses on the stack.
  Nothing is kept, on the host or in the game's memory, and nothing is
  under way between two steps but what the library's own words say: a
  state saved there goes on at either setting.
- **The textures given back** (`0x8C02EDBC`) is a trap. Before a course
  the game gives back every texture one may have had, each until the free
  video memory grows, a hundred tries at the most. One that is not loaded
  (its count at `0x8C2AC120`'s table is 0) is given back by no try and
  changes nothing: 336 of them at a hundred and one counts of the free
  blocks each were 180 frames of the SH4. The routine's answer, 0, is
  given at once for such a one; one that is loaded is the game's.

On the emulated drive as ever: the music, the voices, the course's pieces
in play, the directory, everything of a real disc.

### Measured

Frames (60 a second) in which nothing is drawn, from the button; the
pad's presses at the same frames.

| screen | off | GD-ROM Fast Loading | Fast I/O |
|---|---|---|---|
| power on: the start's files | 334 | 134 | 17 |
| the attract demo's course (its files' frames) | 412 | 156 | under 4 at a time |
| its second course | 274 | 113 | 10 |
| ARCADE to the driver's choice | 529 | 318 | 10 |
| ORIGINAL to the driver's choice | 518 | 315 | 10 |
| a CRAZY BOX game | 349 | 253 | 10 |
| a ride left for the menu | 42 | 25 | 11 |
| RETRY (no file read) | 55 | 50 | 51 |

Of ARCADE's 529 frames 211 are the drive's own time, 128 or so the
library's steps (one a vertical blank, and two or three between files),
180 the textures given back, and the 10 left the game's: sounds sent to
the sound chip, textures and models set up. Not touched: the logos (149
frames), the driver's gesture before a ride (150 frames, to his line's
end) and RETRY's wait, which are the game's own times.

### The same game

`cri_disc.sh`, from a state in the mode's menu: at the first picture after
the load and 600 frames later, main memory is the option off's in all
4,016,416 words compared, and the same vertices are drawn in each of the
600 frames. Left out of the comparison (`cri_words.py`): the counts of
vertical blanks, the clock, the pads' buffers, the stack, the display's
and the sound's libraries and the 505 KB the game gives ADXT to work in,
which go by the music's place (the menu's plays on through the load).
Video memory is the same, also where the course's textures were loaded
before. A ride compared from its start is the same for 800 frames of
play; it starts 182 frames after the button for 186, the driver's line,
which comes from the drive, being done sooner.

A state saved in the middle of the load at either setting and loaded at
the other ends in the same game; run-ahead through the load gives every
state back byte for byte. The music after the load is where the option
off's is (0 ms). The attract demos ran for 40,000 frames and an arcade
ride with the pad for 36,000 without a hang or a silence.

### Tests

`cri_run.sh` (`cri_test.c`): a load as the games' own code does it (its
words are in `cri_code.h`, held to the discs' by `cri_disc.sh`), run by a
small SH4 with a drive that answers a vertical blank later, against the
same load with the traps, from the same memory: every word the same. A
load cut short between any two steps; streams, the reads the game goes on
beside, the option off, a real disc, a sector the image cannot give, a
handle of another kind left to the drive; a stream's request under way
passed; the textures given back. `cri_disc.sh` is the discs' part.
