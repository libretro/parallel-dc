# Patch Manager: T1401N V1.000

`core/patch/patch_sc.c`. Two options, shown while this disc runs:
FPS Unlock (off, 60, 90, 120) and Code Optimizations (off, on). The
tests are `tools/patch/sc_run.sh` (no disc) and `tools/patch/sc_disc.sh`
(the disc, skipped without one).

## What the game does

All addresses are the SH4's, in the program as it sits in memory.

- **One loop, one step and one picture a turn** (`0x8C03144E`): a small
  camera copy (`0x8C03E9C0`), the step (`0x8C031800`), the picture
  (`0x8C03ED00`), three small calls (`0x8C222D20`, `0x8C02014C` which
  steps a fade, `0x8C224BE0`), the end of the scene and the wait for it
  to be drawn and shown (`0x8C2246A0`), the pads (`0x8C063040`).
- **No time step.** Everything the step counts is in turns: a fighting
  game's frame data. Nothing in the loop looks at how long a turn took.
- **No frame skipping.** The wait is the display library's: a flag the
  interrupt handlers clear when the picture is drawn and the vertical
  blank has come (`0x8C379E38`), with a count of blanks (`0x8C379E34`)
  for a way out after ten. A turn that is late waits for the next blank:
  the game slows down, and never steps twice or leaves a picture out.
  Run at an eighth of its speed (the interpreter, each instruction
  charged eight times over) it made one step and one picture a turn,
  five vertical blanks apart. There was nothing to take out.
- **The step draws too.** The picture's function sends the opaque
  polygons straight to the tile accelerator and the rest to four lists
  kept in memory until the scene ends (descriptor at `0x8C33D9F4`, found
  through `0x8C267304`: where each list begins at -0x24, where it ends
  at +4). But the step sends to those lists first: the fighters' shadow
  volumes, the weapons' trails, the 2D (bars, clock, texts).
- **Randomness from the clock.** The generator at `0x8C0639C8` /
  `0x8C063A00` (state `0x8C159060`) turns one to four times a call by
  the low bits of timer 2, and 46 more places take the timer's bits
  as they are (`0x8C220060`): the opponent, the sway of a stance. No two
  runs of the game are alike, at any rate, on any machine.
- **Its waits spin.** Thirteen loops of the display library call a
  function that does nothing (`0x8C22346C`, through `0x8C379D34`) and
  look at the flag and the count again.

## FPS Unlock

Shape: the fight is stepped sixty times a second at every rate and the
pictures between two steps are drawn from the state between them. The
other shape, a step a picture with every quantity scaled, is not to be
had: the frame data is whole numbers of sixtieths.

`60` is the game's own program on a display of exactly 60 Hz. At 90 and
120:

- The vertical blank is at the rate, and the SH4 and the time the chip
  takes to draw (`SetREP()`, `core/hw/pvr/spg.c`) are faster by the same
  ratio, 150% and 200%: a turn has the part of a vertical blank's time
  it has at the game's own rate.
- **The loop** (`sc_on`): its calls of the camera copy, the picture, the
  fade and the pads go through 112 bytes of code put where the program
  has nothing (`0x8C010118`, in its header). The pads' entry asks the
  core whether this turn steps; the camera copy, the step, the fade and
  the pads are left out of a turn that does not. The picture's entry
  tells the core before the picture and the call after it tells it
  after. Asking and telling are writes to the patch port
  (`PDC_PATCH_PORT`, the SH4's H-UDI data register, which no Dreamcast
  has anything behind). Off, every one of those places has the game's
  own word again.
- **Which turns step**: a count goes up by 60 a turn and wraps at the
  rate; a turn steps when it has wrapped. Every second turn at 120, two
  of three at 90. The pads are read on those turns: once a step.
- **The picture's time**: with the count at `a`, the picture is drawn the
  part `(a + rate - 60) / rate` of the way from the step before to the
  newest. At 120 a step's first picture is half way and its second is
  the step itself; at 90 the parts are 1/3, 1 and 2/3. A picture shows
  the fight up to one step behind the newest.
- **What is put between two steps**: every word of the game's variables
  and of its heap that changed over the step and holds a number in both
  (an exponent from 2^-24 to 2^24, or zero), unless it moved by more
  than an eighth of the largest of the 16 words it is one of (and 0.75).
  The words are found, not listed: a page that changes is compared word
  for word each step, the rest are looked at 64 pages a step. The
  lists' buffers are left out. After the picture every such word is
  the step's again, to the bit.
- **A cut**: when the view the picture is drawn with (`0x8C266D24`)
  turns by more than 0.2 or moves by more than 1.0 over a step, the
  pictures of that step are the step's.
- **What a picture writes for the next** (a light's flicker, a fade it
  counts, the flags it clears): what it wrote of the game's variables
  (`0x8C24A000` to `0x8C27D000`) is taken back after a picture that is
  not the last of its step, so a step finds what one picture leaves. A
  word a picture writes itself is not put between two steps again.
- **What the step sent to the lists** is still theirs for a picture
  without a step: the lists' ends are put back to where the step left
  them. Where two steps sent a list of the same shape (the 2D) its
  numbers are put between the two as well.
- **The game's two counts of vertical blanks** (`0x8C24A904`,
  `0x8C24A908`) go up sixty times a second.

Nothing of this is kept in a saved state but the three words after the
code (step or not, the count, the number of steps). A state loaded is
told by the number of steps, and the pictures are the steps' until two
steps have been made.

## Code Optimizations

`sc_idle_on`: the call in each of the thirteen waits (a `jsr`) is a
`sleep`. The flag and the count are set by interrupt handlers, so the
SH4 stands still until one has run and the loop looks again. FPS Unlock
includes it; the Patch Manager writes it once.

It does not let the SH4 be run slower at 90 and 120: the speed is for
the turn that steps, which takes the same part of a blank's time as at
the game's own rate, not for the wait.

## Measured

The disc, arcade mode, the first fight.

| | off | 60 | 90 | 120 |
|---|---|---|---|---|
| steps in 10 s of the fight (`0x8C24A3D4`) | 600 | 600 | 600 | 600 |
| pictures in those 10 s (`0x8C33DD14`) | 600 | 600 | 900 | 1200 |
| a press of one sixtieth, seen by the step of | the next blank | the same | the same | the same |
| steps a pad's "newly down" word lasts (`0x8C25B726`) | 1 | 1 | 1 | 1 |

(`tools/patch/sc_disc.sh` is the first two rows.) A press that falls
wholly between two reads of the pads is not seen, as at the game's own
rate: at 120 one of a 120th in the turn that does not step.

**The fight, word for word.** With the timer the game takes its
randomness from held still (a build for the purpose: the 48 calls of
`0x8C220060` return 0) a run is repeatable. From one state of the fight,
with 64 presses of the pad (attacks, guard, steps, held and tapped) given
to the same steps, the memory after 1, 5, 50, 300, 900 and 1700 steps
was compared with the 60 run's:

- 120: every word of the game's variables and heap the same, but one of
  the two counts of vertical blanks (three more, from the turn the state
  was loaded in). What else differs is the display library's.
- 90: the same, and besides them words only the picture writes and
  reads: `0x8C25E2A8`-`0x8C25E374` and `0x8C262884`-`0x8C262890` (a
  flicker and a fade of each fighter) and 243 numbers at `0x8CB35CC0`.
  At 90 the one picture of every second step is drawn between two
  steps, and those words are made from what it was drawn from.

That covers what the step computes: positions, speeds, gravity, ring
edges, hits and damage, guard and throw windows, the opponent's
decisions, the round's clock. None of it depends on the rate.

**Pictures.** Mean difference of consecutive pictures (grey levels) in
a stretch of attacks at 120: 4.3 4.7 3.8 4.5 5.1 4.7 5.2 4.9 5.7 4.9
(even; with nothing put between two steps every second one is 0). At a
cut of the view: 16 15 32 0 13 13 13 (the cut, then the step's two
pictures alike, none between two views).

**The SH4's instructions a vertical blank** (the interpreter, the fight
standing): off 3,336,427 (all of them: the wait spins); Code
Optimizations 1,731,587; 90: 1,570,003; 120: 1,488,730, of the same
3,336,427 a blank has at each rate's speed. Steps and pictures made
were the same with and without.

**States.** One saved at 120 goes on at off, 60 and 90 (299 steps in
299 blanks, 2/3 and 1/2 of them at 90 and 120 as due).

## Not right yet, or not measured

- **The fighters' shadows and the weapons' trails follow the steps.**
  The step sends them, as many triangles as face the light, so two
  steps' lists are not of one shape and are not put between two steps.
  On a picture between two steps they are the newer step's: up to one
  step ahead of the body. To be right the shadow's task has to be run
  again for the picture.
- **What a picture counts itself** (the flicker and fade above) moves
  once a step.
- **Only the first fight was measured**, and the way to it (logos,
  title, menu, character select all make their steps through the same
  loop). Throws, ring outs, the replay after a round, win poses, the
  attract demo, other stages, two players and the other modes were not
  looked at one by one. Sound was not listened to: the step that asks
  for it runs sixty times a second, the sound chip keeps its own time.
- **Twelve of the thirteen waits** made a `sleep` were not seen to run;
  the one that was is the wait of every turn (`0x8C2247FC`).
- **Run-ahead** loads a state every frame: the pictures are then the
  steps', sixty different ones a second.
- **A word that is not a number but looks like one** (a packed colour
  with its top byte from 0x33 to 0x4B, changing) would be put between
  two steps as a number. None was seen.
- The comparing has 17 MB of the core's own memory set aside for it
  (touched only while this title runs at 90 or 120).
