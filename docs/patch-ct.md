# Crazy Taxi (USA), MK-51035 V1.004: Code Optimizations and Fast I/O Enhancements

`core/patch/patch_ct.c`. Option `patch_ct_code_opt` (on by default,
shown only for this disc; no FPS Unlock). Option `patch_ct_fast_io`
(below; off by default). Tests:
`tools/patch/patch_manager_run.sh` (no disc) and
`tools/hle/katana_disc.sh` (the disc; skipped without it).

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

## Measured

From a state 6000 frames after power-on (START and A pressed in turn),
the clock fixed:

| | off | on |
|---|---|---|
| SH4 instructions a frame (the interpreter, one cycle an instruction) | 3.34 M | 662 K |
| host time a frame (the recompiler, 5 or 3 runs each, the machine shared) | 0.85 ms | 0.75 ms (-11 %) |
| pictures in 1200 frames | 1200 | 1200 |

The same vertices are drawn in every one of 1200 frames, from this state
and from one 3000 frames after power-on. Run-ahead with it on gives every
state back byte for byte, and a state saved with it on runs on with it
off. The game's memory after 600 frames is not word for word the option
off's: the patched words, the interrupt handlers' frames below the stack
(an interrupt now comes in the `sleep`, not in the callback) and a few
words the library counts by time.

## Not done

Left to the game: the wait at `0x8C02D4F0` (47 % of the frames at power-on: the disc's reads, through gdFs's status; the drive answers in its own time, so a sleep there changes nothing the host does but when the next look comes), and the game's own `0x8C07D7C4` (3.4 %) and `0x8C0750F0` (2.3 %).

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
