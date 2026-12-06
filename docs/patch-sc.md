# Patch Manager: T1401N V1.000

`core/patch/patch_sc.c`. Two options, shown while this disc runs:
FPS Unlock (off, 60, 90, 120) and Code Optimizations (off, on). The
tests are `tools/patch/sc_run.sh` (no disc) and `tools/patch/sc_disc.sh`
with `tools/patch/sc_words.py`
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
  lists' buffers are left out, and so are the four buffers the music is
  read into from the disc (`0x8C27DC00` to `0x8C28DC00`, 16-bit samples
  sent on to the sound chip whenever it asks). After the picture every
  such word is the step's again, to the bit.
- **A word that proves no number**: one that has been put between two
  steps and later holds an integer, a packed word or an address is
  never put between two steps again.
- **A cut**: when the view the picture is drawn with (`0x8C266D24`)
  turns by more than 0.2 or moves by more than 1.0 over a step, the
  pictures of that step are the step's.
- **What a picture writes for the next** (a light's flicker, a fade it
  counts, the flags it clears): what it wrote of the game's variables
  (`0x8C24A000` to `0x8C27D000`) is taken back before another picture of
  the same step is drawn, where nothing else has written since, so a
  step finds what one picture leaves. Between two pictures memory holds
  what the first left, as at the game's own rate. What the interrupts'
  handlers keep among those variables (the pad's library, the counts
  of vertical blanks: `0x8C24A4C0` to `0x8C24A910`) is never taken
  back. A word a picture writes itself is not put between two steps
  again.
- **What the step sent to the lists** is still theirs for a picture
  without a step: the lists' ends are put back to where the step left
  them. Where two steps sent a list of the same shape (the 2D) its
  numbers are put between the two as well.
- **The game's two counts of vertical blanks** (`0x8C24A904`,
  `0x8C24A908`) go up sixty times a second.
- **Bounds.** 32768 words put between two steps (`SC_BLEND_MAX`), 16384
  words of a list kept from a step (`SC_SENT_MAX`), a megabyte from a
  list's start taken for its buffer (`SC_LIST_BYTES`), 4096 words a
  picture writes of the game's variables (`SC_UNDO_MAX`). Past the
  first or the third the picture is the step's own; past the second
  the list's numbers are the step's; past the fourth the next picture
  is drawn over what the first left. Nothing is written past any of
  them. What they were put to is under Measured.

## States, run-ahead and rewind

All that a turn of the loop goes by is in the game's memory, in six
words after the code (`0x8C010188` to `0x8C01019C`): whether the turn
steps, the count that says which turns do and its like for the two
counts of vertical blanks, those counts' lowest bytes at the last
blank, the count of steps, and where the last step left the four
lists' ends. A state carries them; nothing else of the title decides
anything.

What is kept on the core's side is for the pictures alone: the memory
as the last step left it, the lists the last two steps sent, which
words a picture writes itself. It is 18.3 MB of static memory, touched
only while this title runs at 90 or 120, and none of it is in a state
(megabytes copied into every state a frontend that runs ahead or
rewinds saves would be the price).

- **Before a state is saved** (`settle`) whatever stands changed for
  the picture being drawn is the step's again. Memory is changed for a
  picture between the loop's call of the picture and the call after it,
  and nowhere else; a run of the core can end there (at line 0, or at
  the core's backstop, when a turn has taken more than a vertical
  blank's time; a render to the screen and the pad's transfer, where a
  run ends in the lines after the vertical blank, both come after the
  picture is done, and the vertical blank's own hook has put the
  picture back before those lines begin).
- **After a state is loaded** (`loaded`, at every setting) everything
  kept is dropped. For 16 steps (a quarter of a second) the pictures
  are the steps' own and nothing a picture wrote is taken back; then
  they are drawn between two steps again. 16 is more steps than a
  frontend runs between two loads when it runs ahead or rewinds: with
  either, every picture is a step's own, sixty different ones a second,
  and a frame run from a state loaded leaves the state it left the
  first time, byte for byte.
- The fight is the same either way: what differs between a picture
  drawn between two steps and a step's own is under Measured.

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

**The fight, word for word.** The game takes its randomness from a
timer, so the 48 places of its program that hold the address of the
function reading it (`0x8C220060`) are given that of a return of 0
(`0x8C031856`) in a state's memory, before any of the program has run
in the process: a run is then repeatable, on the core as it is built
(`tools/patch/sc_words.py`, run by `tools/patch/sc_disc.sh`). The same
pad is given to the same steps, by the game's own count of them
(`0x8C24A3D4`), and the game's variables and heap (`0x8C24A000` to
`0x8C379000`, `0x8C392000` to `0x8CD90000`) are compared after a step
with the run that has the option off.

What may differ, and does, is not the fight's:

- what only a picture writes and reads: `0x8C25E2A0`-`0x8C25E378` and
  `0x8C262880`-`0x8C262894` (a flicker and a fade of each fighter,
  counted once a picture), 243 numbers at `0x8CB35CC0` made from what a
  picture is drawn from;
- the display library's buffers, lists and counts (`0x8C31C000`-,
  `0x8C33C880`-, `0x8C34E800`-), the two counts of vertical blanks, and
  a count of 16 the pad's library keeps of its turns (`0x8C24A842`);
- the music: its samples (`0x8C27DC00`-`0x8C28DC00`) and the words of
  the stream and of the file system (`0x8C28DC00`-, `0x8C28F000`-,
  `0x8C310000`-, `0x8C316000`-, `0x8C328000`-). The game reads it from
  the disc by the clock, not by the steps: a piece of it comes a step
  earlier or later at 60 than with the option off (a step is 1/60 s
  and not 1/59.94), and again at 90 and 120.

Everything else is the same, to the word, at 60, 90 and 120:

| scene (arcade mode, Kilik) | steps compared | 60 | 90 | 120 |
|---|---|---|---|---|
| first fight, 37 presses | 1, 2, 3, 5, 50, 300 | same | same | same |
| first stage to the end of its second round, an attack every second: a K.O., its replay, the win pose, "Battle 2" | every 300 to 2700 | same | same | same |
| guard and attack together every 1.25 s: a throw, hits, being put out of the ring, "Out of the ring", its replay, the lose pose | every 150 to 1800 | - | same | same |
| second stage (Ivy): the fight, a K.O. lost, its replay, the lose pose, its second round | every 250 to 2500 | - | same | same |

Between the first stage and the second the next stage is read from the
disc (the "VS" screen): the fight's count stands still for 237 turns
with the option off, and the pad's library, which goes by interrupts,
comes out of it with other counts at each rate, at 60 too. The second
stage was therefore compared from a state saved in it. The read takes
about the same time at every rate (4.0 s off, 3.8 s at 120).

**The opening** (the title's own film, drawn by the game) is timed by
the music's clock and not by steps: its memory is not the same after
the same number of turns at 60 as with the option off, and no more so
at 90 and 120. It was run for 40 s at each rate and not compared.

**States** (`tools/patch/sc_disc.sh`, first fight, 90 and 120):

- A state saved after every vertical blank of four steps (8 blanks at
  90, 10 at 120, pictures being drawn between two steps) holds the
  steps' own memory: every word as with the option off after the same
  step.
- Each of those states, loaded with the option off, goes on as the
  fight with the option off from the start (compared 20 and 80 steps
  on); so does the run saved and loaded at each of those blanks at its
  own rate.
- A run ended in the middle of every third picture, as the core's
  backstop ends one (a build for the purpose), with a state saved after
  every run: 20 of 112 saves at 90 and 7 of 112 at 120 found a picture's
  memory in place and put it back. Those states hold the step's memory
  but for two words the picture is in the middle of writing
  (`0x8C2628C8`, `0x8C266C44`). On the disc as it runs no save found
  one: a turn ends well inside a vertical blank's time.
- **Run-ahead** of one frame: every frame run from a state loaded left
  the state it had left before, byte for byte (476 frames at 90, 632 at
  120, with the pad's presses in them); and with a pad guessed wrong
  for every frame run ahead, the fight after 30, 150 and 300 steps is
  what the same pad gives with the option off.

A state loaded into a core that has not run the game goes on a few
cycles apart from the run it was saved in, at 90 and 120: the
recompiler rounds each block's cycles to the SH4's speed
(`sh4_cycles_scaled()`), and makes its blocks anew. The fight is the
same; the pad's library, which goes by interrupts, has its words one
turn apart. Saving a state, or asking its size, at 90 and 120 moves the
reading of the music by a piece as well, on the core without this
title's code too.

**The bounds**, over those runs and the opening (the most seen, of the
bound):

| at 120 | first stage | throw, ring out | second stage | opening |
|---|---|---|---|---|
| steps | 2815 | 2115 | 2615 | 2415 |
| words put between two steps, of 32768 | 6108 | 6279 | 5084 | 6011 |
| words of a list a step sent, of 32768 | 6336 | 5432 | 3856 | 38400 |
| bytes a list reached, of 1048576 | 25376 | 21760 | 15456 | 153632 |
| words a picture wrote of the game's variables, of 4096 | 18 | 19 | 18 | 40 |
| views that jumped (cuts) | 9 | 6 | 5 | 64 |

The opening sends a list more than is kept of one at 174 of its 2415
steps: those lists' numbers were the steps'. No other bound was
reached. One run through both stages and the screen between them
(6750 steps at each of 90 and 120, 113 s) had a list of 20560 words
and 82272 bytes and 23 cuts.

**Words put between two steps that were no numbers**: counted when a
word that has been one later holds what cannot be a number.

| at 120 | first stage | throw, ring out | second stage | opening |
|---|---|---|---|---|
| an integer or a packed word | 397 | 161 | 370 | 748 |
| an address (memory given to another use) | 1494 | 626 | 1665 | 109 |

Those of the first fight were looked at one by one: packed colours
whose top byte makes them look numbers while they fade, the sparks'
(`0x8C8B6874` to `0x8C8BF074`, every 0x100). One is given a colour
between its two for a picture, and is not touched again once its top
byte leaves the range. The target of none
is not met. Before the music's buffers were left out there were about
a thousand more in 300 steps, samples taken for numbers.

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

## Not right yet, or not measured

- **The fighters' shadows and the weapons' trails follow the steps.**
  The step sends them, as many triangles as face the light, so two
  steps' lists are not of one shape and are not put between two steps.
  On a picture between two steps they are the newer step's: up to one
  step ahead of the body. Running the shadow's task again for the
  picture was not tried: it would be the game's own code run a second
  time a step, and it has not been read for what else it writes (it
  would have to be shown not to touch the timer's randomness). What
  could be done without it: the shadows are the first of the four
  lists, a volume's parameter (`0x81800040`) and after it triangles of
  64 bytes in the screen's own measures (three corners, x y z), so each
  volume of the newer step's list could be moved by the part of the
  way its middle has come since the list before, where both lists have
  the same volumes. Nothing of that is in the code, and the number it
  would be held to (the middle of a fighter's shadow less the fighter's
  root on the screen, the same on a picture between two steps as on a
  step's) needs the root's place on the screen, which was not looked
  for in memory. The trails are drawn from buffers of past places, which a
  picture between two steps has no entry for.
- **What a picture counts itself** (the flicker and fade above) moves
  once a step, and twice a step at 120 for a quarter of a second after
  a state is loaded and all the time with run-ahead or rewind, where
  nothing a picture wrote is taken back.
- **Packed colours put between two steps** as above.
- **Two players** were not run: the frontend the tests use has one pad.
  The other modes (time attack, survival, team battle, mission, the
  museum) were not run either; they make their steps through the same
  loop.
- **The opening** and the screen between two stages are not compared
  word for word (above).
- Sound was not listened to: the step that asks for it runs sixty
  times a second, the sound chip keeps its own time, and the music's
  samples are no longer touched.
- **Twelve of the thirteen waits** made a `sleep` were not seen to run;
  the one that was is the wait of every turn (`0x8C2247FC`).
- **A turn that takes more than a vertical blank's time** was not met
  on the disc at 90 or 120 (the first fight keeps its cadence at 120
  with the SH4 at its own speed, too). When one comes the picture
  being drawn is finished from the step's own memory.
