# Ikaruga (Japan), T38706M V1.002: FPS Unlock and Code Optimizations

`core/patch/patch_ika.c`. Options `patch_ika_fps_unlock` (OFF, 60, 90,
120) and `patch_ika_code_opt`. Tests: `tools/patch/ika_run.sh` (no disc),
`tools/patch/ika_disc.sh CORE DISC [BIOS_DIR]` (the disc; skipped
without it).

## What the game does

The program is Ninja2/Kamui2/Shinobi (SDK of March 2001) with the game
on top, compiled without optimisation.

- **Main loop**, `0x8C056B9A`, once a vertical blank:
  pads `0x8C041EC8`, frame `0x8C066B84`, wait `0x8C011272` (a jump to the
  library's `0x8C037080`), disc drive's state `0x8C04196A`. One turn, one
  step, one picture; the count of turns is `0x8C15C524`. There is no
  time step and no count of vertical blanks missed anywhere in it.
- **The frame**, `0x8C066B84`: each player's buttons (`0x8C0668FC`), then
  by the screen byte `0x8C15C564` either a change of screen
  (`0x8C066390`, which ends every task, runs the new screen's start
  function and has its own waits for loading) or, for 0, the tasks
  (`0x8C066644`): every screen of the game, title, menus, play, pause,
  attract demo, is tasks.
- **`0x8C066644`**: pause (`0x8C066544`), sound (`0x8C06CB10`), then
  `0x8C066DDC(list)` steps the tasks of lists 0 to 5 (list 6 alone when
  paused, `0x8C15C578` = 1), `0x8C011344` begins the scene, `0x8C066E38(list)`
  draws the lists, `0x8C0682A8` the fade, `0x8C011484` ends the scene.
  Stepping and drawing are apart: the paused game draws without stepping.
- **A task** is a block of the heap (`0x8C043FB2`/`0x8C044080`; blocks
  one after the other from `[0x8C11071C]`, next-free and size in 32-byte
  units in the first two words, the task 32 bytes in): priority and
  countdown to its end at 0 and 1, step, draw and end functions at 4, 8,
  12, links at 16 and 20, its own state from 24. Lists at `0x8C15C594`.
- **The draws are not free of effects.** They take numbers from the
  generator the steps use (`0x8C06D378`, state `0x8C1CB8D0`: the ship's
  and the enemies' draws do, every frame), write tables the next step
  reads (`0x8C1DF594..`), and take and give back heap blocks. A draw made
  one time more or less changes what the game does afterwards.
- **A thread of the disc's file streams** (stack near `0x8C1544CC`,
  variables `0x8C1521C0..0x8C152424`) runs once a vertical blank. Sound is
  the AICA's own time.
- **Idle loop**: the wait, `0x8C0370BA..0x8C0370D8`, calls two library
  callbacks the game leaves empty (`0x8C03B320`: `rts`) and counts a
  time-out down until the interrupt's count changes.
- **Frame skipping: the game has none.** A turn that takes longer than a
  vertical blank waits for the next one and the game slows down; it never
  steps twice or leaves a draw out. Measured with the SH4 made slower
  (the interpreter at 8 cycles an instruction): 33 steps in 100 vertical
  blanks, three vertical blanks a step, each step the same as at full
  speed.

Measured at the game's own rate, stage 1 and the attract demo: the turn
takes 20% of a vertical blank on average and 30% at most; the idle loop
turns 2293 times a frame (2005 to 2766).

## The shape: sixty steps a second, pictures between

The game is deterministic and so are its replays: a step cannot be made
longer or shorter. It is stepped sixty times a second at every rate
(shape (b), as Tekken Tag Tournament in parallel-ps2), and here the game's
structure allows more than there:

- every step is followed by the draw the game makes after it, of the
  state itself, so the random numbers and the tables the draws leave are
  the stock game's;
- the picture shown is a *second* draw, by the same functions, of the
  state at the picture's time, and everything that draw changes in the
  game's memory is put back: the heap's block headers, every task whole,
  and the game's variables `0x8C15C4F0..0x8C1EA4F8`;
- a step's own state is shown when it is at 60: at 120 Hz the picture
  half a step before it comes one vertical blank earlier, not later. No
  step of latency is added (at 90 Hz up to 5.6 ms: a third of a step).

Vertical blank *p* (the library's count, `0x8C10BFC8`) shows the game at
60·*p*/fps steps. It has a step when a sixtieth is completed in it
(every second one at 120, two of three at 90) and its picture is that
far before the step: 1/2 at 120; 2/3, 1/3 at 90; the third of three at
90 and every second at 120 is the state as it is.

For the picture between, the fields a task's draw function is known to
draw from (the table below) are moved from where they were before the
step towards where they are; everything else, and every task whose draw
function is not in the table, is drawn as the step left it.

## The fields the draws draw from

A task's draw function, at 8 in the task, says what kind of thing it is.
`patch_ika.c` has a table (`field_types`, `field_offsets`) of 105 draw
functions with, for each, the offsets in the task of 490 words its draw
reads as floats, 84 it turns by as 32-bit Ninja angles and 1 as a 16-bit
one, and (`var_fields`) 6 of the game's own variables that draws turn
by (among them the ship's, `0x8C1D1528..34`).

**How it was made.** The game was run on the interpreter with a tracer
that follows every word a draw function loads to where it is used: a
float load (`fmov.s`, also of a word first copied through registers and
the stack) is a float read of the word it came from; a word that reaches
`FSCA` through moves, sign extensions and adds alone is an angle. Words
the draws themselves wrote (Ninja's vertex buffer through the store
queues, its matrix stack) are not state and are left out, and a field is
kept only if it moved between two steps. A word seen both as a float and
as an angle is in neither list, and a word that reaches `FSCA` only
through shifts, masks or a product is not taken for an angle (13 words
are left out for one reason or the other). 43 windows of 1200 steps were traced: one every 3000 steps of a
whole game from stage 1 to the ending (played by holding fire with the
lives kept at 2), the title, the menu and the attract demo.

**The rule** (`pdc_patch_ika_between()`, a function of three words: the
field before the last step, after it, and now):

- a float is moved if all three are numbers (0, or 2^-25 to 2^23 in
  size) and the last two steps went the same way, the one between a
  third of and three times as far as the other. A count in a float's
  exponent makes each step four times the one before, or more, and is
  never moved;
- an angle is moved the short way round (0xFFF0 to 0x0010 passes 0) if
  the last two steps turned the same way, by less than a quarter of a
  turn, the one between a third of and three times the other; a 32-bit
  angle that wraps is turned within its low 16 bits only if all three
  words are within one turn;
- anything else is drawn where it is: a new task for its first two
  steps, a start, a turn back, a jump, a wrap of a float.

So the things that turn (formations, the ship's roll, shots that spin)
turn at the display's rate with the things that move, and nothing is
told from a float by its value alone. The word that crashed the game in
stage 1's first rule (the attract demo, step 3718 at 90 Hz: draw
function `0x8C08163C`, the word at 0x18, `0xC740011F`, a count in its
top byte that goes down by 8 a step) is no field of its task, and as
three words fails the rule at every step (`tools/patch/ika_test.c`).

**What it covers.** Of the words the draws read as floats or turned by
that moved in a step, the share that is in the table, from the traces:

| Scene (windows of 1200 steps) | Moved a step | In the table |
|---|---|---|
| Stage 1 (3) / its boss (1) | 203 / 276 | 91.6% / 84.8% |
| Stage 2 (5) / its boss (2) | 313 / 111 | 93.5% / 90.7% |
| Stage 3 (5) / its boss (1) | 368 / 363 | 89.6% / 93.5% |
| Stage 4 (7) / its boss (2) | 362 / 362 | 93.6% / 95.8% |
| Stage 5 (7) / its boss (2) | 284 / 210 | 93.7% / 95.2% |
| Attract demo / title | 201 / 31 | 99.1% / 93.4% |
| All 43 windows | | 92.8% |

(Stage 1's rule by values moved 98 to 99% of the float words *of tasks*
that moved, counted from memory; this count is of what the draws read,
which is the fairer one, and the rule by values is gone, not kept behind
the table.) What is not in the table, by weight: 6.3% is the floats of
one kind of thing kept in a block of the heap beside its task (draw
function `0x8C08163C`, a block of 0x31 units holding a strip of points
the step remakes: it follows the steps); 0.3% angles that are also
shifted; the rest variables and other tasks' words read in passing.
Whole numbers the draws turn into floats (16-bit texture coordinates the
background's step writes into its model, draw functions `0x8C092C24` and
`0x8C0933B4`: 40 words a step in stage 1) cannot be put between two
steps and follow the steps.

## The writes

Traps (`0x085B`, `PDC_PATCH_TRAP`: `pdc_patch_title_t.trap`) are put in
the padding after the function at `0x8C037020`, and calls are sent to
them by their words in the literal pools:

| Place | Game's word | 90/120 | What |
|---|---|---|---|
| `0x8C037042..4E` (7 × 16 bit) | `0x0009` | `0x085B` at every setting | the traps |
| `0x8C056CC4` | `0x8C041EC8` | `0x8C037042` | pads: on step blanks |
| `0x8C056CC8` | `0x8C066B84` | `0x8C037044` | frame: on step blanks; else the frame entered at `0x8C066764` (`0x8C0666F4` paused), returning through `0x8C037046` |
| `0x8C056CCC` | `0x8C011272` | `0x8C037080` | the loop's wait: one vertical blank |
| `0x8C056CD0` | `0x8C04196A` | `0x8C03704E` | drive's state: on step blanks |
| `0x8C0668F8` | `0x8C011484` | `0x8C037048` | scene's end: the second draw begun, or its changes put back |
| `0x8C011324` | `0x8C037080` | `0x8C03704A` | the other loops' wait: to a step blank (return through `0x8C03704C`) |

Off and at 60 the six calls are the game's own. The trap words stay at
every setting, off included: they are padding the game never runs, each
does what its call did when the option is off, and a state saved with
the option on can hold a return to one (a wait in a change of screen).
This is the one place the off table is not the game's own words.

Four words of padding before the wait, `0x8C037070..7C` (zeros the game
never reads), are written by the title, in the game's memory so that a
state carries them: `0x8C037070` is `0x494B4100` with bit 0 while a
picture's own draw runs and bit 1 when the loop's last turn made a
picture and no step; the three after it are the heap's three words
(`0x8C1106F8`, `0x8C1106FC`, `0x8C110718`) as that draw found them.

A turn of the loop that follows one with a picture and no step makes a
step, on whatever vertical blank it comes: a picture that outlasts its
own vertical blank would otherwise be followed by a vertical blank
without a step again, and the game would stand still.

Idle loop (its own table, in force once with FPS Unlock, Code
Optimizations or both): `0x8C0370BA` `0x4E0B` (`jsr @r14`) → `0x001B`
(`sleep`), `0x8C0370BC` `0xE407` (`mov #7,r4`) → `0x0009`. The loop still
calls its second callback, counts and looks at the vertical blank count
after every interrupt.

SH4 speed: 250% at 90, 300% at 120: a step blank holds the step, its
own draw and the picture's in 1/90 or 1/120 s. Measured, the turn then
takes 36% (90) and 39% (120) of its vertical blank at most in stage 1,
against 30% at the game's own rate.

## Measured

All from memory, by `tools/patch/ika_disc.sh` or the lab harness, the
pad's presses given at the same times of the game's clock at every rate.
"Same" is to the bit: every task's block and the game's variables at
every step, less the sound channels' status (`0x8C1CB22C..0x8C1CB800`,
which follows the AICA and differs between two runs at the game's own
rate too).

| What | OFF | 60 | 90 | 120 |
|---|---|---|---|---|
| Steps a second | 59.94 | 60 | 60 | 60 |
| Vertical blanks per step, 1500 steps | 1 | 1 | 1,2,1,2… (751/749) | 2 |
| Pictures in 20 s | 1200 | 1200 | 1800 | 2400 |
| Play from the pad, 1500 steps: steps the same as OFF | | 1500 | 1500 | 1500 |
| …score / random state at 6, 12, 18, 24 s | 20, 2580, 6500, 6500 / `0A156D9D`, `1A847C75`, `30B60D72`, `089EBC9F` | same | same | same |
| Pause, pause menu, back, 900 steps | | same | same | same |
| Title, main menu, 1200 steps | | same | same | same |
| Mode select, its countdown, the start of a game, 1466 steps | | same | same but 40 steps about a load | same |
| Attract demo (a replay), 3995 steps | | same | same to the first load, see below | same |
| Sound: length of 20 s, envelope against OFF | | | 0.85 at a constant 20 ms | 0.85 at a constant 20 ms |
| State saved at 120, loaded at OFF / 90; at OFF, loaded at 120 | | | same | same |
| Every frame run twice from a state (run-ahead): stage 1's measurement, see below for what holds now | | | same then | same then |
| Idle loop turns a frame (without / with the rewrite) | 2293 / 3 | 2293 / 3 | 3839 / 3 | 3446 / 3 |

### Stage 2: the later stages, states, run-ahead

A whole game was played by the pad's script (fire held, the lives kept
at 2 by the lab frontend): stage 1 to 14656 steps, stage 2 to 33967,
stage 3 to 53445, stage 4 to 78493, stage 5 to 105422, the ending to
112101. States of it every 3000 steps are where the windows below begin;
each is 2400 steps with the ship moved about and the polarity changed,
compared step by step as above at OFF, 60, 90 and 120.

| Window (steps into the game) | 60 | 90 | 120 |
|---|---|---|---|
| Stage 1: 6000 | same | same but after a late frame, see below | same but after a late frame |
| Stage 1's boss: 12000 | same | same | same |
| Stage 2: 18000, 24000 | same (one step of 2400 not, at 24000) | same | same |
| Stage 2's boss: 30000 | same | same | same but one step |
| Stage 3: 36000, 45000; its boss: 51000 | same | same | same |
| Stage 4: 57000, 66000; its boss: 75000 | same | same | same |
| Stage 5: 81000 | same | 546 steps not: a load, see below | 578 steps not: the same load |
| Stage 5: 90000, 99000; its boss: 102000 | same | same | same |
| The ending: 108000 | same | 40 steps not | 1943 steps not: loading |

- **Stage 1, 6000.** At its 1286th step the game's own frame takes
  three vertical blanks at its own rate (the stock game slows down
  there, two sixtieths lost); at 120 the same step takes three of the
  faster vertical blanks and the turn after it makes the time up, so
  the game is two sixtieths ahead of the stock game from there on and
  the script's presses, given by the clock, fall on other steps. With no
  press after that step all 2397 steps are the same at 90 and 120.
- **Stage 5, 81000.** A file read in the middle of the stage completes a
  step apart (the loader's state at `0x8C15C4F0..F8` and its task, step
  function `0x8C067B50`), and the things it starts (list 0, draw
  function `0x8C0806F0`: the background's) are made a step apart for as
  long as they live. The random numbers' state, the score, the ship's
  place and the screen are the same at every one of the 2400 steps.
- The single steps at 24000 (60) and 30000 (120) are a word that is back
  the step after; which one was not looked for.

**Soak, for a crash.** The whole game, 120000 sixtieths from the first
stage's start through the ending and back to the title, at 90 (180000
vertical blanks) and at 120 (240000), with a count kept of every
picture: both ran to
the end. At every one of the 119801 steps the score, the random
numbers' state and the screen are those of the run at the game's own
rate, at 90 and at 120, through the five stages, their bosses and their
loads. 119386 pictures had fields moved, 30.7 million words (257 a
picture), and at the end of every one the heap's blocks were found as
the draw had found them (0 differences: the draws give back what they
take).

**Words moved that were no floats.** Every float moved for a picture was
followed, in those two runs, for as long as its task lived: none
became an address, a whole number or anything of 2^24 or more. 10 a run
were flagged as outside the rule's range of numbers: 9 floats between
2^-28 and 2^-26 (what is left of a sine at a quarter turn, such as
`0x32300000`), and one word `0x103128AF` (draw function `0x8C0811A4`,
at 0x3C; 3.5e-29 as a float, and what it is was not found out). The
rule moves none of them while it has such a value. Stage 1's count of
words moved wrongly could not be made (it was the crash); by this count
the table's is 0 of 30.7 million, with that one word open.

**States at every place between two steps** (`ika_disc.sh`): at 90 and
at 120 a state saved at each of six vertical blanks one after the other
in stage 1, loaded in another run with the option off and with it on;
600 steps later each of the 24 runs is where the game is at its own
rate (the random numbers' state and the sum of all its variables).

**Run-ahead** (`ika_disc.sh`): every frame run twice from a state as a
frontend that runs ahead does, the frame thrown away given other
presses (every direction and button, by the frame's number): after 600
steps at 90 and at 120 the game is where a plain run at its own rate
is. What is kept on the host of the steps before (two copies of the
tasks) is dropped at every load, at every setting (`loaded`), and is not
put in states: it is megabytes, copied for every frame a frontend runs
ahead or rewinds. So after a load the pictures are the steps' own until
two steps have been made, and with run-ahead or rewind there are none
between. A frame run from a state loaded and the same frame run on from
the frame before then draw different pictures, and the states after
them differ in what a picture leaves outside the game's own memory
(Ninja's vertex buffer, the graphics chip's lists): the byte-for-byte
comparison of stage 1 holds at 60 only, and at 90 and 120 it is the
game that is compared.

**A state saved in the middle of a picture's own draw** (`settle`). The
stock game at 300% never has a vertical blank come in one, so:

- `ika_disc.sh` makes two tasks' draw functions the game's own wait for
  the vertical blank (from the same step in every run), so that every
  draw outlasts its vertical blank, the pictures' own too. 600 steps of
  that, 300 with one of the two, and the game is where it is at its own
  rate with the same two tasks, at 60, 90 and 120. A state saved at 90
  and one at 120 with the picture's own draw on its way (in the lab's own
  run of this, the one at 120 was saved after the draw had taken random
  numbers) are loaded in other runs with
  the option off, at 90 and at 120: all six end where the game is at its
  own rate.
- In the lab, with the SH4 left at its own speed at 120 Hz (a build for
  the measurement), a vertical blank comes in the middle of the second
  draw in the busy scenes, with fields moved for the picture: states
  saved there in stage 1's boss (156 words of tasks not as the step left
  them), stage 3 (144), stage 4 (307) and stage 5 (9), each with random
  numbers taken by the draw, were loaded in the shipped build with the
  option off, at 90 and at 120. 900 steps on, all twelve are where the
  game is at its own rate from the state of the same stage (the random
  numbers' state and the sum of its variables).

How: `settle` puts the tasks and the variables back as the step left
them and leaves the word at `0x8C037070` saying a draw is on its way;
`loaded` sets the game as loaded aside, and the trap at that draw's end
puts back what the rest of the draw changed. With the option off the
frame's call of the scene's end is the game's own word again from the
load on, except after such a load: then the trap stays until that draw
has ended through it (`writes_off` is not const for this).

So for the checklist: input cadence (the pads are read on step blanks,
sixty times a second; autofire, polarity change, a press of two
sixtieths), enemy and bullet speeds, patterns, scrolling and camera,
collision, absorbing and the energy gauge, damage, a death, the chain,
score, the random numbers' cadence, timers, pause, menus and the attract
demo's replay are the stock game's step for step. Stage 1's own measurements are to the first enemies' waves and one
death; the later stages and the bosses are in the table above, played by
holding fire with the ship moved about (the homing laser's release and
a chain were not scripted).

The second draw: the picture of a vertical blank without a step is the
stock picture of that step (differences only where a draw takes random
numbers: flames, sparks); the picture between was halfway between its
neighbours by the sum of pixel differences with stage 1's rule (5068 and
4427 against 7203 between the neighbours). Pictures were not taken again
for the table: what is moved is counted from memory, above.

The idle loop at the game's own rate: 2293 turns of about 52
instructions a frame, 80% of the SH4's time, become 3 (one an
interrupt). The game's steps are the same with it (1500 compared). Host
time of the headless core for 1500 frames: 3.99 s → 3.28 s. At 90 and
120 the faster SH4 would spin 3839 and 3446 times a frame; asleep, the
speed costs nothing while the game waits.

## Not right yet, or not measured

- **What follows the steps at 90 and 120** (sixty a second, among things
  that move at the display's rate): the strip of points of the things
  drawn by `0x8C08163C` (6.3% of what moves); textures the background
  scrolls by 16-bit coordinates in its model; anything a draw picks by a
  whole number (an animation's frame, a count); a field for the two
  steps after its task is made and for the step it starts, turns back or
  jumps; the tasks of the 60% of the game between the traced windows
  whose draw functions are not among the 105 (they are drawn as their
  step left them; how many there are was not counted). Nobody has
  looked at these pictures: which of it shows is for the eye.
- **The game does not slow down where the stock game does.** A turn that
  outlasts a vertical blank waits for the next one at the game's own
  rate; with the SH4 at 250% and 300% it seldom does, and at 120 Hz a
  late step costs one picture, not a step. Measured in stage 1 (step
  1286 of the window at 6000): the stock game loses two sixtieths there,
  at 120 none, so the game is 33 ms ahead of the stock game after it.
  Running the step and its own draw at the SH4's own speed and only the
  pictures' draws faster would keep the stock game's slowdown; that is a
  change of pacing and was not made here.
- **Loading is real time.** A file read completes on a step that depends
  on when the steps fall: in stage 5 the background's things started by
  a load are a step apart at 90 and 120 for 546 and 578 steps (the play
  is the same: random numbers, score, ship), the ending's steps differ
  through its loads (40 of 2365 at 90, 1943 at 120), and at 90 Hz the
  attract demo's change of screen at step 5517 loaded a step or two
  apart from OFF for 267 steps.
- **A state saved in the middle of a picture's own draw** is put right
  at every setting (above), but the picture being drawn when it was
  saved is partly of the fields as the step left them: one picture.
- **Run-ahead and rewind** show the steps' own pictures only (above).
- **Host cost.** Three draws for two pictures at 120, the game's memory
  set aside twice a step (0.6 MB): the headless core takes 6.9 s for the
  3000 frames that take 3.3 s as 1500 at the game's own rate.
- The stream thread runs once a vertical blank, so more often at 90 and
  120; music stayed in time over 20 s, longer was not measured.
- `sh tools/patch/patch_manager_run.sh` needs every title with a hook to
  have `settle` and `loaded`: it passes for this title.
