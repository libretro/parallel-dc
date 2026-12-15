# Ikaruga (Japan), T38706M V1.002: FPS Unlock, Code Optimizations and Fast I/O Enhancements

`core/patch/patch_ika.c`. Options `patch_ika_fps_unlock` (OFF, 60, 90,
120), `patch_ika_code_opt` and `patch_ika_fast_io` (Fast I/O
Enhancements, its own section below; off by default). Tests:
`tools/patch/ika_run.sh` (no disc), `tools/patch/ika_disc.sh CORE DISC
[BIOS_DIR]` (the disc; skipped without it).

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
`patch_ika.c` has a table (`field_types`, `field_offsets`) of 120 draw
functions with, for each, the offsets in the task of 729 words its draw
reads as floats, 98 it turns by as 32-bit Ninja angles and 1 as a 16-bit
one, (`var_fields`) 6 of the game's own variables that draws turn by
(among them the ship's, `0x8C1D1528..34`), and (`side_types`) one kind
of thing drawn from a block of the heap beside its task.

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
are left out for one reason or the other). 48 windows were traced: 41
of 1200 steps, one every 3000 steps of a whole game from stage 1 to the
ending (played by holding fire with the lives kept at 2), the title,
the menu and the attract demo; and 7 of 600 to 1200 steps where the
whole game has things moving whose draw functions the 41 had not met
(below).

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

**The rings** (`side_types`, `between_sides()`). The ring an explosion
or a change of polarity spreads is a task drawn by `0x8C08163C`: 64 or
128 points in a block of the heap of its own (0x31 or 0x61 units), the
block's address at 0x7C in the task and the count of points, a byte, at
0x1A; the draw hands them to the library as they are (`0x8C030E24`).
A point is the library's vertex of 24 bytes: x, y, z, u, v as floats
and a colour of four bytes; the step writes all of them every step (the
radii grow, the colour's top byte fades by 8). For a picture between two
steps each point's five floats are moved by the float's rule, and each
of the colour's four bytes by itself (`FIELD_COLOUR`: a byte that went
the same way in the last two steps, a third of to three times as far,
is put between; `0x3CFFFFFF` is a colour here, never a float). The
points are kept with the task's two last states and put back with it
after the picture; with a count of points its block does not hold, or
an address that is no block of the heap, nothing of it is touched.
What the words are comes from the vertex the library is given, not from
their values.

**What it covers.** Of the words the draws read as floats or turned by
that moved in a step, the share that is in the table, from the traces:

| Scene | Windows | Words that moved | In the table |
|---|---|---|---|
| Stage 1 / its boss | 5 / 1 | 1157703 / 331412 | 98.8% / 99.5% |
| Stage 2 / its boss | 6 / 2 | 1974714 / 266974 | 99.2% / 98.7% |
| Stage 3 / its boss | 7 / 1 | 2709135 / 435938 | 99.3% / 99.7% |
| Stage 4 / its boss | 7 / 2 | 3036866 / 869282 | 99.2% / 99.5% |
| Stage 5 / its boss | 9 / 3 | 2651817 / 969311 | 98.8% / 99.5% |
| Attract demo / title / menu | 1 / 1 / 1 | 241368 / 37192 / 1492 | 99.1% / 93.4% / 88.3% |
| All 48 windows | | 14686325 | 99.14% |

Stage 2's table had 92.8% of 43 windows: the rings' points were 6.3% of
what moved (917919 words here: their floats and their colours). What is
left, by weight: angles that are also shifted, variables, and other
tasks' words read in passing. Whole numbers the draws turn into floats
(16-bit texture coordinates the background's step writes into its
model, draw functions `0x8C092C24` and `0x8C0933B4`: 40 words a step in
stage 1) cannot be put between two steps and follow the steps.

**What moves and is not in the table**, counted from memory over the
whole game at its own rate (119801 steps; every task's every word that
passes the float's rule at a step, by the task's draw function): 48.0
million word-steps. 62.6% are fields of the table; 31.7% are other
words of the same draw functions (what their draws do not read:
speeds, targets, what a step keeps for itself); 3.3% are tasks with no
draw function; 2.45% are tasks of 12 draw functions not in the table.
Before the 7 windows it was 5.3% of 27: the movers were traced where
they are (`0x8C0C34E8`, 192 floats, the last boss's; `0x8C0806F0`;
`0x8C08A7D0`; `0x8C0B81A0`; `0x8C0C4238`; `0x8C0BD6E0`; `0x8C0A03B0`;
`0x8C0C20F0`; `0x8C081294` and six smaller) and are in the table now.
The 12 that are left were all in a traced window and have no moving
word their draw reads as a float or turns by: `0x8C0AA8D0` (1.39%),
`0x8C0A8F1C` (0.70%) and `0x8C0AA6F8` (0.23%), parts of stage 3's boss,
are drawn from matrices in the game's variables and from blocks beside
them; `0x8C08D0C4`, `0x8C0A7604`, `0x8C0990A0` and six with less than
0.02% each.

## The writes

Traps (`0x085B`, `PDC_PATCH_TRAP`: `pdc_patch_title_t.trap`) are put in
the padding after the function at `0x8C037020` (eight) and before its
constants (three, `0x8C036FFA..FE`), and calls are sent to them by
their words in the literal pools:

| Place | Game's word | 90/120 | What |
|---|---|---|---|
| `0x8C037042..50` (8 × 16 bit), `0x8C036FFA..FE` (3) | `0x0009` | `0x085B` at every setting | the traps |
| `0x8C056CC4` | `0x8C041EC8` | `0x8C037042` | pads: on step blanks |
| `0x8C056CC8` | `0x8C066B84` | `0x8C037044` | frame: on step blanks; else the frame entered at `0x8C066764` (`0x8C0666F4` paused), returning through `0x8C037046` |
| `0x8C056CCC` | `0x8C011272` | `0x8C037050` | the loop's wait: one vertical blank (and, with the ledger, the turn's time added up) |
| `0x8C056CD0` | `0x8C04196A` | `0x8C03704E` | drive's state: on step blanks |
| `0x8C0668F8` | `0x8C011484` | `0x8C037048` | scene's end: the second draw begun, or its changes put back |
| `0x8C011324` | `0x8C037080` | `0x8C03704A` | the other loops' wait: to a step blank (return through `0x8C03704C`) |
| `0x8C064BA4`, `0x8C065E50`, `0x8C06717C` | `0x8C04101A` | `0x8C036FFC`, with the ledger on only | the library's read of a file: its time is the disc's (return through `0x8C036FFE`) |
| `0x8C06574C`, `0x8C067010` | `0x8C041180` | `0x8C036FFA`, with the ledger on only | its other read, the same |

Off and at 60 the eleven calls are the game's own. The trap words stay at
every setting, off included: they are padding the game never runs, each
does what its call did when the option is off, and a state saved with
the option on can hold a return to one (a wait in a change of screen).
This is the one place the off table is not the game's own words.

Four words of padding before the wait, `0x8C037070..7C` (zeros the game
never reads), are written by the title, in the game's memory so that a
state carries them: `0x8C037070` is `0x494B4100` with bit 0 while a
picture's own draw runs and bit 1 when the loop's last turn made a
picture and no step (bits 2 to 4 are the slowdown's, below); the three
after it are the heap's three words (`0x8C1106F8`, `0x8C1106FC`,
`0x8C110718`) as that draw found them. Three words of the padding after
the traps, `0x8C037054..5C`, are the slowdown's count.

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

## The stock game's slowdown

The game skips no frame, so a turn of its loop that is not done when
the next vertical blank comes costs it a sixtieth. Over the whole game
at its own rate (the soak's play: fire held, 119801 steps) 19 turns
take more than a vertical blank and 199 sixtieths are lost:

- 9 turns in play, 10 sixtieths: steps 6091, 10073 (two), 10366 of
  stage 1; 19798, 19805, 29589, 29604 of stage 2; 36861 and 36872 of
  stage 3. Each is a single turn of 1.03 to 2.2 vertical blanks of the
  SH4's own work (something set up, not a crowd of shots: all but 15
  of the other turns are under half a vertical blank; 5 are of 0.75 to
  1, the longest 0.991);
- 10 turns that load, 189 sixtieths: between the stages (14 and 10, 11
  and 7, 75, 15 and 25, 26), one in stage 5 (12) and one in the ending
  (4). These read files through the BIOS with the SH4 waiting: the
  disc's time.

At 250% and 300% the turns in play are done within their vertical
blank, and the game is ahead of the stock game by a sixtieth after each
(the pad's presses, given by the clock, then fall on other steps).
**That is how the title ships.** A ledger that holds the steps back by
the sixtieths the stock game loses is in `patch_ika.c`, tested, and
off (`pdc_patch_ika_slowdown`, 0): it was to be turned on only if the
game with it was the stock game's turn for turn, and it is not quite
(what was measured with it on is below, and why it is off after that).
With it off nothing of it runs: no time is counted, the game's reads
are not sent through its traps, and the turns are paced as in stage 2.

With it on the title keeps the ledger in the game's memory (`0x8C037054..5C` and three bits of `0x8C037070`: a
state carries it, nothing of it is on the host):

- when the loop's wait returns (the trap at the drive's state) the
  turn's time begins to be counted, in the scheduler's time
  (`sh4_sched_now64()`): times the SH4's speed, less 2%, while the SH4
  works; as it is while the game is in the library's read of a file
  (the five calls go through traps: `0x8C04101A`, `0x8C041180`); not at
  all while a picture's own draw runs;
- a turn that makes a step notes that the next is not before the
  sixtieth after its own (`0x8C037054`), and when it comes to the loop's
  wait, the sixtieths the stock game's turn would have lost by then
  (the time counted, plus 6700 cycles from the vertical blank to the
  count's start, over the stock vertical blank of 3336666 cycles) are
  added to that;
- the turns before that sixtieth make no step: the pads are not read,
  the picture is of the state as it is. A turn can cost five seconds at
  most. The waits of the game's other loops are held the same way.

The SH4's speed is never changed. Lateness is judged by the scheduler's
time, so at 90, where a sixtieth does not end on a vertical blank, the
count is the same.

**The count is an estimate.** The recompilers charge each block its cycles
divided by the speed and rounded, so the scheduler's time of a turn
times the speed is not the stock SH4's time of it. Measured over the
whole game, turn by turn against the game at its own rate: the mean is
1.1% long (2.0% for the turns of a fifth to a half of a vertical blank:
the 2% taken off), and the turns of more than half a vertical blank are
between 3.6% short and 4.0% long before that. A turn the stock SH4
takes within a few percent of a whole number of vertical blanks for can
be judged the other way: of the whole game's turns, one of 0.991 (step
81263 at 120: late by the count before the 2% were taken off) and one
of 1.032 are that near. With the interpreter, which keeps the
remainders, the count would be 2% short.

## Before the game's program is there

The BIOS has the memory the tables write while it starts the console,
until the game's program is loaded over it at 10.9 s (frame 656; 891 at
90, 1144 at 120). Every table (the traps, the game's own words at OFF,
the idle loops', the models' routines', Fast I/O's) waits for `ready()`: fifteen
words of the program no table writes (`0x8C011270`, `0x8C037080`,
`0x8C0370B0`, `0x8C056CC0`, `0x8C066B84`, `0x8C064BA0`, `0x8C06700C`,
one in each of the models' routines and after the cut's return, and
`0x8C04101C` in the library's read), and `loaded()` writes nothing
of the game's memory (the ledger's mark) before them. Before, the
tables were written from power on: 20 words of the BIOS's memory
differed from a core without the Patch Manager, at every setting, until
the program came; the sound of the boot was the same. Now the
boot is the boot without it at every setting (off, Code Optimizations,
60, 90, 120; at the rates against the same rate with nothing written)
but for five words that differ between two runs without it as well.
`tools/patch/patch_manager_run.sh` holds it.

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

### Stage 3: sound, interrupts, the slowdown, a core that has not run the game

**Sound over a stage** (stage 5 whole from its 42nd second: 405 s, with
its file read in the middle of the stage, the change of music at the
boss and a load of 12 vertical blanks; fire not held, so that the music
is what is heard; the envelopes compared in windows of 20 s, to 2 ms).
Two runs at the game's own rate are the same bytes. 90 and 120 against
60 (the same step clock): the lag is 0 ms for the first 200 s and,
from the change of music on, -12 ms to the end at 120 and -12 to
-16 ms at 90, with -32 ms in the last window at 90 (after the load at
343 s, which is shorter there: where the music picks up, not its
time). No window drifts; the offsets are one vertical blank, two after
that load at 90. (With the ledger on: 0 ms, then -8 to -16 ms to the
end at both.) 60
against the game's own rate: what the steps start (sound effects, a
change of music) is 1 ms a second early, the display being 60 Hz for
59.94, and music once started keeps its time (the lag of a window is
the music's, 0 and then a constant -200 ms from the change of music at
200 s, or the effects', -170 to -290 ms between 160 and 290 s,
whichever is louder in it). The music is the sound chip's time at
every rate.

**What runs once a vertical blank** (the tracer, every store by its
context, 10 s each of stage 1, the main menu and the title at the
game's own rate, 90 and 120). The steps' own stores and those of the
loop outside the frame (the pads, the drive's state) are as many a
second at every rate (stage 1: 95416 and 7920 at the game's own rate,
95436 and 7926 at 120). 2822 words are stored to in interrupt context,
1.5 and 2 times as often at 90 and 120; of those that change, the step
or the loop reads 18:

| Words | Read by | What |
|---|---|---|
| `0x8C10BFC8`, the count of vertical blanks | the wait (`0x8C03709C..CC`) only | what the wait waits for |
| `0x8C10D6D0` | the wait's first call (`0x8C03A924`) | whether it may wait |
| `0x8C11098C`, `0x8C110A1C`, `0x8C110AAC`, `0x8C110B3C` | the pads' read (`0x8C041C0E`) | each port's newest data: an address that changes sides, no count |
| `0x8C1108CC`, `0x8C1108D0` | `0x8C045336`, `0x8C044C56` | counts of the library's lock taken and given back: read only to add one |
| `0x8C11B818` | `0x8C04F416`, `0x8C04F456` | a queue's length, 764 in and 764 out at every rate |
| `0x8C111030..70`, `0x8C111FA4..B8`, `0x8C11208C` | the file library (`0x8C0493E6..0x8C049762`) | a file read's progress: the disc's time |

No count a step reads is advanced by an interrupt: nothing is held, and
no handler is touched. The main menu has the first nine and nothing
else (its key repeat and its fades are counted by its steps: 16597
stores a second by the steps at the game's own rate, 16615 at 120; stage 2's 1200 steps of
menus the same to the bit). The draws store to 815 words outside the
game's variables and the tasks (the library's vertex buffers, its
matrix stack, its lists), 2.5 and 3 times as often; the steps read one
of them, the heap's rover, which is put back.

The file streams' thread is that file read's progress: it runs in the
vertical blank's interrupt, so 90 or 120 times a second. A file the
game asks for while it plays is there after the same time, but the step
that finds it there can be the one before or after the stock game's
(the steps are a third to two thirds of a sixtieth from the stock
game's own times at 90, half at 120, and a held sixtieth is three
vertical blanks of the thread at 90 for the stock game's two): stage
1's step 6091 at 90, stage 5's at 81000 at both. What the file brings
in is then made a step apart, in other blocks of the heap. The play
does not differ (below).

**The slowdown, with the ledger on, the whole game** (a lab build with
`pdc_patch_ika_slowdown` 1: the soak's play at 90 and at 120 against
the game at its own rate, 119796 steps; a step's time is the sixtieth
its turn begins in).

| | 120 | 90 |
|---|---|---|
| The stock game's 9 late turns in play, 10 sixtieths: late on the same step by the same | 7 | 6 |
| ... by the same, one or two steps from the stock game's | 2 (36860 for 36861, 36871 for 36872) | 3 (6092 for 6091, 36860 for 36861, 36870 for 36872) |
| Turns late that are not in the stock game, or not late that are | 0 | 0 |
| Sixtieths the play takes, against 119796 | 119796 | 119796 |
| The 10 loads, 199 sixtieths | 202 (three a sixtieth more: 12 for 11, 76 for 75, 16 for 15) | 202 (the same three) |
| Score, random numbers, screen at each of 119799 steps | same | same |
| The nearest calls: the stock game's 0.991 and 1.032 counted as | 0.988, 1.024 | 0.983, 1.020 |

So every sixtieth the stock game loses in play is lost, and none that
it does not; but the turn is not always the stock game's. A late turn
that a file's arrival sets off is where the file is found, a step or
two from the stock game's at 2 of 9 (120) and 3 of 9 (90): the three
loads that take a sixtieth more put the game's clock a sixtieth from
the disc's (36860, 36870/1: the first seconds of stage 3), and at 90 a
file is found a step late by itself (6092). Between the two turns of
such a pair the game is a sixtieth from the stock game. The loads'
sixtieth is what the SH4 waits for besides the files in the same turn
(0.4 of a sixtieth: most likely the sound bank's way to the sound
chip, `0x8C050434` and `0x8C050A10` after the file is read), counted as
the SH4's work and so three times.

**Stage 1's window at 6000 with the pad moved by the clock, the ledger
on** (stage 2: the presses after step 1286 fell on other steps at 90
and 120). At 120 all 2397 steps are the same to the bit. At 90 the
random numbers, the score and the ship's place are the same at every
step, and 1101 steps differ in where the heap has what a file brought
in (step 10083 on: with the steps held, the file is found a step
apart; without the ledger this window had no such difference at 90).
The windows at 12000, 30000, 57000 and 99000 are the same to the bit at
90 and 120 but for one step of one (below). 3600 steps from the stage's
start through the late turn at 3303 with the pad moved by the clock
after it: the player's variables and the random numbers end the same at
the game's own rate, 90 and 120; with the ledger off 120 ends
elsewhere.

**Why it is off.** It was to ship only if the turns' times were the
stock game's across the whole game, that window read the same again at
90 and 120, and all of stage 2 still held. The sixtieths are right, 2
or 3 turns of 9 are a step or two off, three loads are a sixtieth long,
and at 90 the window at 6000 lost what it had in stage 2 (the heap the
same when no press follows the late turn). The count cannot be made
exact from the scheduler's time (above), and what is left is the file
streams' thread and the loads, not the count.

**As it ships, the whole game** (the ledger off; the same soak at 90
and at 120, 119798 steps, with the table of 120 draw functions and the
rings): both ran to the end; the score, the random numbers' state and
the screen are the stock game's at every step; 119386 pictures had
fields moved, 33.8 million words (1.94 million of them the rings'
points), the heap's blocks found after every picture as before it (0
differences), and of the floats moved none became anything else (the
same 10 a run outside the rule's range as in stage 2, none moved while
it is: nine of 2^-28 to 2^-26 and the word explained below). Of the
stock game's ten sixtieths lost in play, 120 loses none and 90 one
(step 10073: two for three), and the ten loads take 187 (120) and 186
(90) sixtieths for 199 (the SH4's part of a load is done sooner: 70
for 75 at the longest): at the end of the game 120 is 22 sixtieths
ahead of the stock game and 90 is 21. Stage 1's window at 6000 with the
pad moved by the clock: 60 the same, 90 and 120 differ at 833 and 834
steps from 10186 on, as in stage 2 (the presses fall on other steps
after the late turn); the windows at 12000 and 30000 the same at 90 and
120 but for the one step of a sound's handle (below); at 81000, 546 and 578 steps as in stage 2 (the file).

**What was not explained in stage 2.**

- The single steps (60 from 24000, step 28929; 120 from 30000, step
  33896) are the same step in every run, not chance: a task's copy of a
  sound's handle. Task `0x8C099990`'s byte at 0x81 is what
  `0x8C06C4A8` stops a sound by (0xFF: none) and task `0x8C09C624`'s
  byte at 0x28 what `0x8C06C844` returned (a slot of 20, or 0xFF when
  none is free): `0x06` for `0xFF` and `0xFF` for `0x08` at that one
  step. Whether a sound has ended is the sound chip's time (the tables
  at `0x8C1CB22C..0x8C1CB84C`, which the comparison leaves out for that
  reason), so a slot is free a step apart; the step after, the bytes
  are the same again.
- The word `0x103128AF` (draw function `0x8C0811A4`, at 0x3C) is the
  game's own, at its own rate too: a thing that follows another (its
  step, `0x8C0812E8`, copies a place through the address at 0x34 while
  the byte at 1 of the task at 0x30 is 0) goes on reading after that
  task has ended and its block has been given to others. In stage 4
  (800 steps from 66000) the task at `0x8CA046E0` reads `0x8C9DC5B4`,
  in a block that is no task any more: (`0xC15200FF`, `0x103128AF`, 0)
  for a place. It is drawn at whatever is there until it ends. The rule
  moves no such word.

**A core that has not run the game** (`ika_disc.sh`): in play at 90 and
at 120 a state is saved, the run goes on 200 sixtieths and saves
another; a new process loads the first and runs as far: the two last
states are the same bytes. For that, what the title keeps on the host
of the two steps before is given up when a state is saved as when one
is loaded (it was: at a load only, and the pictures a core drew from
what it kept left other bytes in the library's buffers, 178 at 120).
The ledger, on, is in the game's memory: the same test passed with it.

## No decoder

The disc's files are loose Ninja models (`.NJ`), texture lists and
textures (`.PVM`, `.PVR`), sound banks and the program's `.BIN` data,
none of them packed, and the program has no decoder: no ring buffer's
constants, no loop that copies a byte from behind where it writes, and
a lab build counting the stores made by pc through power on into the
first stage (5,000 frames) finds only copies, clears and the game's own
work. So Code Optimizations has nothing to add here for loads
(Soulcalibur's decoder: docs/patch-sc.md).

## Code Optimizations: the models' geometry

Code Optimizations has the idle loop (above) and the routines that draw
the models, each done at once on the host by a trap.

**Where a frame goes.** The SH4 by the instruction (the interpreter at
one cycle an instruction, counting each instruction's address, the clock
pinned, the option off), 300 frames from each of nine states: the
attract demo, the start of a game, and the whole game's play at steps
6000 (stage 1), 12000 (its boss), 24000 (stage 2), 36000 (stage 3),
57000 (stage 4), 90000 (stage 5) and 102000 (its boss). A frame is
3,336,314 instructions; the waits (the library's wait for the vertical
blank, `0x8C037080`, the callbacks it calls, and the dispatcher of the
vertical blank's callbacks, `0x8C03CD60`) are the rest of the game's
work, which is 817,235 to 1,409,131 a frame (stage 4 the heaviest),
1,088,799 on average. By routine, the mean of the nine and the
heaviest:

| | a frame (mean) | of the game's work | calls | instructions a call | heaviest |
|---|---|---|---|---|---|
| `0x8C018F1C` a chunk's strips near the eye | 165,649 | 15.2 % | 52.4 | 3,161 | 395,509 (stage 5's boss) |
| `0x8C0196FC` a chunk's strips | 127,745 | 11.7 % | 95.2 | 1,342 | 287,963 (stage 4) |
| `0x8C01B500` the strips with packed colours | 98,612 | 9.1 % | 194 | 508 | 226,335 (stage 2) |
| `0x8C019890` a chunk's plain vertices | 94,171 | 8.6 % | 18.2 | 5,182 | 186,433 (stage 5's boss) |
| `0x8C01BE98` the vertices lit by the scene's lights | 80,172 | 7.4 % | 30.5 | 2,627 | 185,217 (stage 2) |
| `0x8C019B60` a chunk's vertices with normals | 44,601 | 4.1 % | 2.9 | 15,621 | 226,610 (a game's start) |
| `0x8C01BFC4` the walk that calls `0x8C01BE98` | 20,841 | 1.9 % | 30.5 | 683 | 55,408 (stage 2) |
| `0x8C019D8C` (called by the cut) | 18,935 | 1.7 % | 148 | 128 | 52,461 (stage 4) |
| `0x8C012044` | 17,908 | 1.6 % | 344 | 52 | 36,783 (stage 4) |
| `0x8C019140` the cut of a triangle at the eye | 6,404 and more | 0.6 % and more | 103 | 62 and more | 18,246 (stage 5's boss) |

The first three and the next two are Ninja's chunk model library (the
same as Jet Grind Radio's: `0x8C0196FC` is its `0x8C23214C` word for word
but for the two counts' addresses in its pool, `0x8C018F1C` its
`0x8C232D60`), the sixth Ninja's with the lights of the scene.

**How the models are drawn.** On the SH4 entirely, as in Jet Grind Radio
(docs/patch-jgr.md): a chunk's vertices are transformed by XMTRX into a
table of 16 bytes a vertex (x and y on the screen, 1/z, an intensity or
the vertex's fourth word), and its strips go to the store queues, 32
bytes a vertex (the control word, x, y, 1/z, u and v by the strip's
halfwords and fr4's scale, the intensity and the intensity less one).
Ikaruga's `z` is the view's negative: 1/-z, and "behind" is -z not over
1. Then:

- the strips near the eye (`0x8C018F1C`) test each triangle: if its
  three vertices have 1/z over 0 and not over 1 it goes on a strip of its
  own sent (begun with its first two vertices, ended with an end-of-strip
  control word, `0xF0000000`, where a triangle is not), and one with a
  vertex between the eye and z = -1 is cut through the near plane by the
  game's `0x8C019140` (a clip of the triangle, with its own call of
  `0x8C019D8C`);
- the strips with packed colours (`0x8C01B500`) are of vertices of 32
  bytes (the vertex and its two colours, four floats each), sent as two
  blocks of 32: the vertex, then its colours (the first's alpha by fr4,
  the others raised by fr5 to fr7 less one; the second's each one more);
- the lit vertices (`0x8C01BE98`) are lit by the scene's lights
  (`0x8C122710`: a word of three bits a light - there, a point, the last
  - and from 16 bytes on 32 bytes a light): a direction's colour by the
  cosine where the normal faces it; a point's, in its reach and faced,
  by the cosine over the distance (FSRRA), and less past its fall; 32
  bytes out (-z, x and y on the screen, 1/-z, 1 and the three sums).

**The routines built** (`core/patch/patch_ika.c`, "the models'
geometry"): `0x8C019890` and `0x8C019B60` (r4 their parameters, the
view's scale and middle at `0x8C10AF34`), `0x8C0196FC` and `0x8C01B500`
(r4 the strips, r5 the table, r6 the count of strips and in bits 14 and
15 the halfwords after each vertex past the second, r7 the store queue;
each adds what it sent to the two counts at `0x8C10AFAC`), `0x8C01BE98`
(r4 its parameters, r5 the view), and `0x8C018F1C` in two parts:

- **the strips near the eye and the cut.** The cut is the game's, left
  to the SH4 (2.3 % of the routine's work, and a clip of up to eight
  vertices with a call of its own): the trap at the routine's start does
  the routine up to the cut's call and stops there, with every register,
  pr and the stack (its pushes, and the call's own: r1 to r6, fr3, fr7
  and fr9) as the routine leaves them; the SH4 runs the cut, and a second
  trap where the cut returns (`0x8C01910C`, the routine's `fmov
  @r15+,fr9`) goes on with the routine from the registers and the stack
  as they are, to the next cut or to its end. Nothing is kept on the host
  between the two: a state saved in the cut, a frontend's run-ahead, the
  option turned on or off in the middle (the routine run by the SH4 from
  its start, the trap where the cut returns, or the other way round) all
  go on as the routine does.

Each is written again as the SH4 runs it, instruction by instruction
where the registers it leaves depend on it: the same reads and writes in
the same order, the same store queue words sent at the same places,
every register, both FPU banks, FPUL, MACL, T and FPSCR as the routine
leaves them, and the words its pushes leave below r15. The arithmetic is
the core's own, as Soulcalibur's and Jet Grind Radio's: FTRV's and
FIPR's products summed in turn in doubles and rounded once, FMAC rounded
once (`sh4_fmac()`), FSRRA a root and a division as every recompiler
does it (the root of a float in double rounded to a float is the float's
root rounded once), FNEG the sign's bit, a NaN made the core's one NaN.
They are traps on every host.

Left to the game (the trap does the routine's first instruction and the
SH4 goes on): Code Optimizations off; FPSCR's PR or SZ set; memory not
main memory in P1 or P2 (the parameters, the stack, the strips' stream,
the reach of the indices, read from the stream, in the table, the
lights); a table or strip not to the store queues where the routine
sends them, or the MMU emulated in full; a count of 0 or over 65536; a
strip of fewer than three vertices (the routines would count 2^32 down);
a light word with no last light in 32 (the routine would turn for ever).
All are checked before the first write; where the cut returns, what is
left of the strips is checked again.

**The store queues with AT on.** Ikaruga runs with MMUCR.AT on (the
library maps the store queues through the UTLB), and the Patch Manager
gave a title no store queues then (`pdc_patch_sq()` NULL: every trap
here was left to the game). With the MMU not emulated in full, every
pref of the SH4's - the interpreter's, every recompiler's - sends a
store queue where the UTLB's entries for them put it (`sq_remap`), and
raises nothing; `pdc_patch_sq_send()` now does the same
(`core/hw/sh4/sh4_mmr.c`), and the store queues are a title's but with
the MMU in full. Jet Grind Radio and Soulcalibur run with AT off: for
them nothing changes.

**With the other options.** The traps are a code table of their own
(`code()`): the routines' own first halfwords (and the cut's return's)
off, written once whether Code Optimizations or FPS Unlock puts it in
force, only after `ready()`, which looks at a word of each routine
besides (fourteen words now). No routine is one of FPS Unlock's places;
its pictures between two steps run the game's draws again, and with them
the traps. Nothing is kept on the host.

**Proof.** A build of the core for this, not in the repository (the
lab, as Jet Grind Radio's): each trap does its routine into a log, puts
memory back, and lets the game's routine run on the recompiler with the
interrupts held off, to a trap at its return (in the padding at
`0x8C019902`) or, for the strips near the eye, at the cut
(`0x8C019140`), where every register, pr included, every byte the hook
wrote, the store queues and the blocks the game sent (the SH4's
`do_sqw_mmu` watched) are compared with the hook's, block for block.
From the eleven states (the nine above, the title and the menu), 3600
vertical blanks each at the game's own rate, 5400 at 90 and 7200 at 120:
113,259,858 calls (6,034,421 of the strips near the eye at their start
and 16,255,643 where the cut returns, 2,332,943 and 13,922,700 of them
stopping at a cut; 34,417,902 of the strips, 44,114,819 of the strips
with packed colours, 2,879,761 of the plain vertices, 3,999,591 with
normals, 5,557,721 lit by the scene's lights; 2,561,147,481 blocks of 32
bytes sent): none different, none left to the game. And 40 frames of
four states with the whole of main memory compared after each call
(65,379 calls): the same but for three calls, in each of which a byte of
the maple bus's receive buffers (`0x8C1420C0` on, the maple DMA's table
at `0x8C1360A0`) changed that neither the routine nor the hook writes:
the pads' DMA.

The game is the game: from seven states (the demo, stages 1 to 3 and
5's boss), 1800 steps with the option and without end on the same
random numbers' state and the same sum of all the game's variables (as
`ika_disc.sh` compares them), in 1800 vertical blanks; at 120 too.

**Measured** (the game's instructions a frame, the interpreter, the
nine states above; 300 frames each, Code Optimizations off, then on):

| | before | with the models | |
|---|---|---|---|
| mean of the nine | 1,088,799 | 478,064 | -56.1 % |
| stage 4 (the heaviest) | 1,409,132 | 759,264 | -46.1 % |
| stage 5's boss | 1,230,150 | 396,531 | -67.8 % |
| the attract demo | 852,639 | 329,031 | -61.4 % |
| stage 3 (the least saved) | 987,480 | 515,858 | -47.8 % |
| traps a frame (an instruction each) | 0 | 312 to 863 | |

Host time a frame (the recompiler, no screen: the core's processor time,
1800 frames less 60 of the same start, ABBA, four runs each, the
medians; the core before with Code Optimizations, its idle loop, against
the core with the models; at 120 FPS Unlock alone, which puts the code
table in force too):

| | before | with the models | |
|---|---|---|---|
| stage 4, 60 | 3.00 ms | 2.75 ms | -8.3 % |
| stage 4, FPS Unlock 120 | 3.34 ms | 3.10 ms | -7.3 % |
| stage 5's boss, 60 | 2.50 ms | 2.40 ms | -3.8 % |
| stage 5's boss, FPS Unlock 120 | 2.76 ms | 2.53 ms | -8.3 % |
| the attract demo, 60 | 1.97 ms | 1.83 ms | -7.3 % |
| the attract demo, FPS Unlock 120 | 2.12 ms | 1.92 ms | -9.2 % |

(The runs spread by up to 10 % on this machine; what is saved is the
SH4's half of the game's work, and the rest of a frame - the sound's
ARM7 and DSP, the accelerator's lists, the recompiler's other blocks -
is as it was.) Nothing the game does waits on it: the pace is the same
(`ika_disc.sh`, and the 1800 steps in 1800 vertical blanks above).

**Not built.** The title's and the menu's work is not the models': the
menu's `0x8C0285C4` (27 % of its 899,274 instructions a frame) and the
title's `0x8C06A7CC` are left. The walk that calls the lit vertices
(`0x8C01BFC4`, 1.9 %), the cut (`0x8C019140` with `0x8C019D8C`, a clip
with calls through pointers, 2.3 % together) and `0x8C012044` (1.6 %)
are the next, each under 2 % of a frame.

**Tests.** `ika_test.c` runs the six routines' own instructions (as the
disc has them; `ika_disc.sh` holds them to its boot file) by a small
SH4 of the test's with the core's arithmetic, against the traps: the
first 8 MB of memory compared whole, registers, both banks, FPUL, MACL,
T, FPSCR and the store queues' sends, 60 random calls a routine (NaNs,
infinities, denormals and the largest floats among the inputs, negative
indices, tables to the store queues and to memory, both windings,
vertices in front, behind, past and on the edges of the near plane,
lights there and not, directions and points in reach and out), the
strips near the eye with a cut of the test's own (it sends a block,
moves the store queue on and changes registers the call may change)
taken back up where it returns, the cases left to the game (the routine
on from its first instruction the same), and broken results (a
register, a byte, an FPU register, T, FPUL, a block sent) found. It
runs on 32-bit ARM too (under qemu, with the host's FPSCR.DN set as the
core sets it). Each of these breakages of the hooks fails it: FMAC
rounded twice, FTRV's or FIPR's products rounded to floats, FSRRA
without the root, an odd vertex's last `pref` left out, a strip near the
eye ended with the wrong control word, the push of fr3 before the cut
left out, fr2 not set again where the cut returns, a packed colour not
raised by one, a point light's fall applied in its reach, the chunk
strips' FPUL not left, the strips' count one short, the lit vertices'
count without its carry, the lights' pop of fr12 left out.
`ika_disc.sh` paces the game with the option alone and at 120 with it.

## Fast I/O Enhancements

Option `reicast_patch_ika_fast_io`: OFF (default) / ON. Read when the
content starts. The core's side (the list of the disc's files, the read
itself, a real disc in a drive) is `core/patch/patch_disc.c` and
`patch_manager.h`; the rule is AGENTS.md's. It is apart from
`reicast_gdrom_fast_loading` and needs none of it.

### How the game loads

The disc has 737 files, 37 MB, at the end of the high-density area: loose
Ninja models (`.NJ`), texture lists and textures (`.PVM`, `.PVR`), small
tables (`.BIN`), the sound driver and the sound banks (`MANATEE.DRV`,
`SD/*.MLT`, `.MPB`, `.MSB`, `.OSB`). No archive, nothing packed ("No
decoder", above), no film, and no music on the disc's tracks or in
streams: the music is the sound chip's, sequenced, from banks read as
files before a stage starts. So nothing of this game's has a pace of its
own on the drive.

Every read is Shinobi's file library's (GDFS): open `0x8C0417E8`, close
`0x8C040EF0`, a file's size `0x8C040F28` and `0x8C040F42`, how a read
goes `0x8C0414A0`, and two reads:

- **the read that waits**, `0x8C04101A` (the handle in r4, sectors in
  r5, where to in r6). It asks the drive through the other read and
  turns, with the SH4, in the library's wait (`0x8C040DEC`: the library's
  server called, the handle looked at, a time-out counted) until the
  handle says the read is done. The game stands still for the disc's
  time. Three loaders of the game's call it: a file whole into a block
  of the heap (`0x8C0670F4`: open, size, block, read, close - models,
  texture lists, tables, sound banks), the palettes (`0x8C065DBC`), and a
  texture a piece at a time through one buffer into video memory
  (`0x8C0648FC`). The start of the game, the changes of screen
  (`0x8C066390`) to the menu, a stage, the ending and the results, and
  the last boss's sound bank in the middle of stage 5 load this way, in
  one turn of the game's loop or two.
- **the read that returns at once**, `0x8C041180`, looked at once a step
  (`0x8C067014`, and the textures' own state machine, whose function is
  at `0x8C15C4F0`): a file in two steps or more, with the game stepping.
  The background's pieces a stage brings in while it plays (the task
  with step function `0x8C067B50`), and the logos' and the title's
  pictures, come this way.

The emulated drive gives a large read 1.8 MB/s and has no seek time
(core/hw/gdrom/gdromv3.c), so a load's length is its sectors'.

### The hook

`patch_ika.c`, "Fast I/O Enhancements". One word of the game is written:
the first instruction of the read that waits (`0x8C04101A`,
`mov.l r14,@-r15`, `0x2FE6`) is a trap; off, the game's own word. A word
beside it is one of `ready()`'s (fifteen now). At the trap, the sectors
asked for, held to the file's end, are copied from the image to where
the game wants them (`pdc_patch_fast_io_read()`: one copy, no buffer
between, nothing allocated), and the handle is left as the library's
server leaves it after a read that went well:

| Handle | After the read |
|---|---|
| 20, the sector of the file the next read begins at | moved on by the sectors read |
| 24, the bytes the read brought | sectors × 2048 |
| 28, the sectors asked of the drive | the sectors read |
| 60, the drive's number of the request | 0: none |
| 64, what the drive said of a read on its way | 1 |
| 72 (16 bits), what is asked of the drive | 0: nothing |
| 74 (16 bits) | 2: done |
| 80 (16 bits), the handle's state | 1: nothing on its way |

r0 is 0, the routine's answer, and the SH4 goes on where the routine
returns. Nothing is in flight then: no request with the drive, no word
of the library's saying one is, so a state cannot be saved in the middle
of such a read. The trap keeps nothing on the host. (What the handle is
after a read is the library's own code - its server's end of a read,
`0x8C03F5B6..0x8C03F606` - and was measured on the disc: every waiting
read logged, the 370 from power on into the first stage, the attract
demo's and a lost game's, leaves the word at 64 at 1, which the server
has from the drive while a read is on its way.)

Left to the game - the trap does the routine's own first instruction and
the SH4 goes on into the routine, the drive's read: the option off, or a
disc that is not an image (`pdc_patch_fast_io()`); a handle that is not
open, not on a word or not in main memory; a read on its way, or the
library serving one (the library's own answer is to try again); a
request's number in the handle; a function the game asked to have called
at a read's end (the library calls it; this game sets none); no sector
asked for, or the file's end (the library says so in the handle: the
textures' loader asks so once a file); a place to read to that is not 32
bytes aligned (the library's other way to the drive, which this game
never takes), not main memory, or over the handle or the library's
variables; sectors that are no file's of the disc's list (the directory's
own, 27 reads of a sector when the game starts); the image not read.

**What stays on the drive.** The read that returns at once: the stages'
background pieces, the bosses' models and the logos' and title's
pictures. Nine in ten of those reads are of 12 sectors or fewer, done in
a step or two as it is (the largest, the title's picture and a boss's
model, 256 and 208 sectors: 17 and 14 steps); the game goes on stepping
while they come, and which step finds one there is part of how the stage
goes (below): done at once, the stage's things would be made on other
steps than the stock game's. The
directory's sectors at the start. Everything of a real disc in a drive.
The game has no CD-DA, streams or film to leave.

### Measured

Vertical blanks the game stands still in a load: those a step lasts
beyond its one (beyond its two at 120, where a vertical blank is a
120th). Code Optimizations on; the pad's presses on the same steps of
the game's count at every setting (START at the notice and the title, A
through the menu); the stages one after the other in a whole game played
by holding fire from a state in the first stage (the lives kept),
117,000 steps. The first 803 vertical blanks from power on (twice as
many at 120) are the BIOS's, before the game's program runs.

| Load | off | Fast I/O | at 120: off | Fast I/O |
|---|---|---|---|---|
| power on to the notice drawn (its second step), in vertical blanks from power on | 1,026 | 839 | 1,809 | 1,427 |
| power on to the title's first step (START at the notice), the same | 1,984 | 1,797 | 3,725 | 3,343 |
| power on to chapter 1's step 3000, the same | 4,112 | 3,845 | 7,971 | 7,427 |
| title to the menu (mode select) | 55 | 4 | 106 | 3 |
| menu to chapter 1 | 33 | 4 | 61 | 2 |
| the attract demo begun | 31 | 3 | 59 | 2 |
| the demo ended, to the title | 4 | 1 | 6 | 1 |
| chapter 1 to 2 | 22 | 2 | 40 | 1 |
| chapter 2 to 3 | 16 | 2 | 32 | 1 |
| chapter 3 to 4 | 74 | 8 | 138 | 6 |
| chapter 4 to 5 | 38 | 5 | 70 | 2 |
| chapter 5, the last boss's sound bank | 11 | 0 | 22 | 0 |
| chapter 5 to the ending | 25 | 1 | 49 | 0 |
| the ending to the results | 3 | 0 | 5 | 0 |
| a game lost, to the results | 3 | 1 | 6 | 0 |
| the whole game's seven loads together | 189 | 18 | 356 | 10 |

Not a load of the disc's: a credit used after the last ship is lost
goes on in place; "Quit" in the pause menu and the logos bring the
title's four files in by the read that returns at once, forty steps,
while the title is already drawn. The chapter select was not reached (no
memory card with chapters opened): each chapter's load is measured where
the chapter before ends.

So the start is 3.1 s sooner, a change of screen stands still for 0.13 s
at most where it stood for up to 1.2 s, and a whole game's loads are 0.3
s for 3.2 s (0.08 s for 3.0 s at 120). The core's GD-ROM Fast Loading,
on instead of this option, takes this game to the same vertical blanks
(3,845 to chapter 1's step 3000): every read of the game's is a DMA read
whose pieces it shortens, for every disc, the BIOS's reads and any
stream's with them. This option is the title's own, changes nothing of
the drive, and leaves no read under way for a state to be saved in.

**What is left of a load** is the SH4's own work and the other chips',
in the same turn: at the start 0.39 s for the sound driver's start and
the first bank's way to the sound chip, 0.13 s for the models' and
textures' own setting up, and ten vertical blanks the notice screen
waits for the memory card (`0x8C088088`: a vertical blank at a time
until the library's look for `IKARUGA_DATA` no longer says busy); at a
stage 1 to 8 vertical blanks of models set up (stage 4's `LV3.NJ` alone
40 ms) and of the stage's bank sent to the sound chip.

**Nothing else is shortened.** The game has no loading screen as such,
no count held for one and no wait that is the disc's alone: what stands
between two screens besides the load is the screen's own fade and the
chapter's card, which the game steps like everything else, on its count
of steps. A step taken out of those moves every step after it, and the
replays and the attract demo are counted from them.

### The same game

Off against on, the pad's presses on the same steps:

- **Memory after each load**, from power on: at the notice (step 300),
  the title (1300), the menu (2100) and in the first stage (2700, 3000),
  to the word: the random numbers, all of the game's variables
  (`0x8C15C4F0..0x8C1EA4F8`, less the sound channels' status as
  everywhere here), every block of the heap (`0x8C1EA520` to the end of
  main memory: the files as read and all that is made of them) and the
  library's handle. Two words of the heap are left out, twice: the
  console's record of the time, which is the host's clock and differs
  between any two runs.
- **The rest of a state**, at step 2787: video memory is the same
  bytes. Main memory differs in 295 words, none of them the game's:
  the library's counts of vertical blanks and its timers, the pads' and
  the memory card's buffers, the BIOS's count of the requests made of the
  drive (`0x8C0013A8`), words below the stack pointers, and three tables
  of the libraries' that follow when a load was (the sound library's
  list of what it sent to the sound chip, `0x8C114698` and `0x8C11C6B8`:
  the first bank and a command in the other order; a word in each of 27
  records at `0x8C122C40`). The same words differ the same way between
  the stock core and the stock core with GD-ROM Fast Loading. The sound
  chip's memory differs in a block of 64 KiB and some 1,100 bytes of the
  driver's, and the chips' own registers and timers hold the time.
- **The attract demo**, a replay of the first stage (steps 1889 to
  5790 with START pressed at the notice and nothing after): the same
  screen, score, random numbers and loader's state at each of 9,003
  steps from power on, through the logos, the title, the demo whole and
  the title after it; memory to the word, as above, at steps 2400, 4000,
  5700 and at 6000.
- **A whole game** (the play above, 116,803 steps through five stages,
  the ending and back to the title): the screen and the score are the
  same at every step, the random numbers at every step but two (36860
  and 36861: below), and the game stands still 18 vertical blanks in its
  loads for 189. At 120 with FPS Unlock the same play has the same
  screen, score, random numbers and loader's state at each of 116,824
  steps with the option as without it.
- **The pace**: 600 vertical blanks of play are 600 steps; 1200 at 120.
- **States**: one saved in the menu and one saved in the middle of the
  first stage's load (the first frame that begins with the change of
  screen on its way: with the option off the SH4 is in the library's
  wait, the drive reading), each with the option off and with it on,
  loaded in a new process with it off and with it on: all eight are
  where the game is with the option off at step 3000, to the word as
  above. A read a state has on its way is the drive's to finish at
  either setting; the trap is at the routine's start and is not come to
  from the middle of one. At 120 the eight end the same with the option
  as without.
- **Run-ahead**: 370 frames through that load each run twice from a
  state saved before it, the states after the two the same bytes; and
  with other presses on the frames thrown away the game ends where it
  does without.

**Sound.** The music is started by a step and so comes in on the same
step: over the ten seconds after a load the sound with the option is
within 2 ms of the sound without, by the envelopes, with each run laid on
its own step (the first stage's start; stage 2's and stage 4's; the last
boss's bank in stage 5: by the samples -3.4 to +1.8 ms, a fifth of a step
at most, from where in its vertical blank the turn that loads comes to
start it). What sounds through a load - a screen's last sound, a siren -
goes on for the load's time as ever, and so for less of it: 180 ms less
where the last boss's bank is read. The stock console hitches there for
11 vertical blanks in the middle of the stage; with the option it does
not.

### The memory card: nothing to take

The option covers the memory card as well as the disc, and for this game
it buys nothing. The numbers, so that nobody looks for a gain that is not
there:

The card is read and written over the maple bus, a command at a time.
Sega's file library gives the bus one transfer a vertical blank and takes
the answer at the next one, so a card command is a vertical blank, and
nothing of the core's makes it less: the library steps at the vertical
blank. The option takes a card's answers at the bus's own speed (2 Mbit/s)
instead of the card's measured 740 kbit/s, which is the least the wire can
carry them in; that only buys a vertical blank where the answers of a
transfer outlast one, and this game asks one port at a time.

| the notice screen's look for `IKARUGA_DATA` | off | Fast I/O |
|---|---|---|
| its commands (the media information, then the directory's 15 blocks) | 16 | 16 |
| vertical blanks, the first command's to the last, at its own rate | 16 | 16 |
| the same at FPS Unlock 120 | 16 | 16 |

One card's answer to a block read is 527 bytes on the wire: 6.8 ms at the
card's speed, 3.2 ms at the bus's, and a vertical blank is 16.7 ms (8.3 at
120). It fitted either way, so the library sends one command a vertical
blank either way, and the ten vertical blanks the notice screen waits for
the card are the library's own 16 going on behind it, which the screen's
own count hides all but ten of. The file the game makes and writes is the
same: its phases are one command a vertical blank at both settings.

What the option does hold to is that the card is written what it was
written: the commands are the library's own, the card answers them byte
for byte as it did, and nothing of the card's path is left out, so no
write is left half done. The card's file made from blank at both settings
is the same bytes but for the second the console's clock stamps it with -
a start that ends sooner stamps an earlier one (`ika_disc.sh`,
`IKA_PART=card`).

### Tests

`ika_test.c` (`sh tools/patch/ika_run.sh`; `IKA_PART=fastio` for this
part alone), with a disc of its own, an ISO9660 volume of four files
given to the manager as the core gives a disc's: the table (the trap for
the routine's own word, a place no other table of the title's writes);
a file read whole, a piece at a time, held to its end, of one byte - the
bytes where the game wants them and not one past them, the handle's
eight words, r0, pc, every other register and the stack as they were,
the image read once; and each case left to the game above, with the
routine's own instruction done and not a byte of memory changed
besides, the option off and a disc that is not an image among them. It
runs with the sanitizers and on 32-bit ARM under qemu. Each of these
breakages of the hook fails it: the place in the file not moved on; the
bytes read, the sectors asked for, the drive's word, the done word, the
state, what is asked of the drive or the request's number not as the
library leaves them; r0 not 0; a sector short, a byte past the sectors,
the sector after, every read from the file's start, a read not held to
the file's end; a read in flight, the library serving, a request's
number, the read's end function, the alignment, a closed file, a handle
not on a word, no sector asked for or the file's end not looked at; no
file's sectors, or sectors past a file's last, read; a read over the
handle or over the library's variables; the routine's own instruction
not done; a read done sent on into the routine; the trap not at the
read; the off table not the game's word (31).

`maple_time_run.sh` (`tools/maple/maple_time_test.c`): how long a maple
transfer takes - the console's and the devices' measured speeds for every
device and every disc, a memory card's answers at the bus's speed with
Fast I/O Enhancements in force and at the card's without it, a
controller's and a microphone's at the device's either way, one card's
block inside a vertical blank at both speeds (which is why this game gains
nothing) and four cards' over one at the card's speed and inside one at
the bus's, and the cap at a second. It fails if the gate is dropped, if a
card's answers are charged at the card's speed with the option on, or if
another device is taken for a card.

`ika_disc.sh` (the disc; `IKA_PART=card` for the card alone): the file
made on a blank card at both settings - the same bytes but for the second
the console's clock stamps it with - read back at the next start and not
made again; a state saved in the middle of the write, at either setting,
loaded in a new process at either setting, ending with that setting's
card; and run-ahead over the write, every frame run twice from a state,
ending with the same card. With the card made to answer a block read with
another block while the option is on, it fails.

`ika_disc.sh` (the disc; `IKA_PART=fastio` for this part alone, 4
minutes of processor time): what "The same game" lists from power on -
memory after each load off against on, at 120 too; the attract demo;
the pace; the states of the menu and of the middle of a load, saved and
loaded at each setting; run-ahead through a load - and that the first
stage is come to at least 200 vertical blanks sooner. With the hook
made to read the sector after the one asked for, or to leave the
handle's place in the file where it was, it fails.

### Fast I/O: not right yet, or not measured

- **Stage 3's first background pieces come a step sooner.** The first
  read that returns at once after a load is asked for in the load's own
  turn. With the drive's reads that turn ends somewhere in a vertical
  blank, and when it ends late in one the read is not done by the next
  step (stage 3: asked at step 36726, found at 36728); with the reads at
  once the turn ends early and it is (36727). The stage's pieces are then
  read, and its background's things made, a step sooner for 122 steps
  (36728 to 36849), and the turn that sets them up is at step 36860 for
  36861 (with Code Optimizations off there are two, 36860 and 36871 for
  36861 and 36872): the random numbers it takes are taken a step sooner,
  and are the same again after it. The play is the same (score and
  screen at every step; the random numbers at all 116,801 others);
  stages 1, 2, 4 and 5 are the same to the step, and at 120 stage 3 is
  too. It is
  the difference the file's arrival already makes between this title's
  rates ("Loading is real time", below), and it would take the drive's
  own time counted without waiting for it to put the turn's end where
  the stock game has it.
- **At 90** the steps fall on other vertical blanks once the start is
  shorter, and the logos' and the title's files, which the drive brings,
  are found a step apart: from power on into the first stage (3,003
  steps) the loader's state differs at 10 steps of the logos and the
  title, and the score and the random numbers at none. Past the first
  stage's start 90 was not run.
- **Not run**: the chapter select and the game's other menus (its
  gallery's pictures among them: whichever read they come by, it is
  done as above or left to the drive), two players, the HLE BIOS, a disc
  as .gdi or .chd, netplay. With GD-ROM Fast Loading on as well, the
  game's memory in the first stage (step 2787) is what it is with both
  off.
- Nobody has seen or heard it: the loads above are counted from memory.

## Not right yet, or not measured

- **What follows the steps at 90 and 120** (sixty a second, among things
  that move at the display's rate): textures the background
  scrolls by 16-bit coordinates in its model; anything a draw picks by a
  whole number (an animation's frame, a count); a field for the two
  steps after its task is made and for the step it starts, turns back or
  jumps; the 12 draw functions not in the table (2.45% of what moves in
  tasks, above: stage 3's boss's parts among them, drawn from matrices
  the steps make). Nobody has looked at these pictures: which of it
  shows is for the eye.
- **The game does not slow down where the stock game does**: nine
  turns of a whole game, ten sixtieths (above). The ledger that holds
  the steps back is there and off. To turn it on rightly: the loads'
  other wait counted as the disc's time (the two sound calls), the file
  streams' thread held to the stock game's sixty runs a second or its
  finds otherwise tied to the steps, and, for a count that is no
  estimate, the stock SH4's cycles themselves (the scheduler's time
  made to advance by a slice's cycles over the speed, in place of each
  block's cycles rounded: the recompilers' and the scheduler's, for all
  titles).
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
- **Run-ahead and rewind** show the steps' own pictures only (above):
  what is kept of the last two steps is given up at every state saved
  or loaded, so a state saved by hand costs the pictures between for
  two steps.
- **Host cost.** Three draws for two pictures at 120, the game's memory
  set aside twice a step (0.6 MB): the headless core takes 6.9 s for the
  3000 frames that take 3.3 s as 1500 at the game's own rate.
- **The file streams' thread runs once a vertical blank**, so a file
  read while the game plays is found by a step that can be one apart
  from the stock game's (stage 5 at 81000, the ending; above). Holding
  the thread to sixty runs a second would be gating what the interrupt
  calls, and was not done.
- **Code Optimizations and the stock game's slowdown.** With the models'
  routines done on the host a turn of the loop takes the SH4 about half
  the time, so a turn that takes the stock SH4 more than a vertical blank
  (nine in a whole game's play, above) may now be done within one, as at
  90 and 120: the game is then a sixtieth ahead of the stock game after
  it. The nine states compared above, 1800 steps each, met none; a
  whole game with the option was not played through.
- `sh tools/patch/patch_manager_run.sh` needs every title with a hook to
  have `settle` and `loaded`: it passes for this title.

## For the maintainer's eyes and ears

Nobody here has seen or heard any of it. Each against OFF, at 120
(and 90 where said):

1. **Stage 1, the first minute.** Enemies, shots, the ship's roll and
   the rings of explosions and of a change of polarity should move at
   the display's rate. Known to stay at 60: the background's texture
   scroll (its ground and clouds), anything that flips through frames
   of an animation, a thing in its first two steps.
2. **Any explosion's ring, and a change of polarity** (press B): the
   ring is the one thing drawn from points beside its task; it should
   spread and fade evenly, with no flicker of colour between two steps.
3. **Stage 3's boss** (about 13 minutes in): its parts are among the
   draw functions not in the table. Do they step at 60 against shots
   that move at 120, and does it show?
4. **Stage 1 at about 0:55 and 2:01, stage 2 at about 0:40 and 3:23
   into the stage, stage 3's first seconds** (steps 3303, 7285 and 7578
   of stage 1; 2354, 2361, 12145 and 12160 of stage 2; 106 and 117 of
   stage 3): the console hitches for one or two sixtieths. 90 and 120
   do not, and are that much ahead after each: ten sixtieths over the
   whole game. Is the hitch missed, or the game felt to be ahead? (The
   ledger that would keep it is off: `pdc_patch_ika_slowdown`.) That
   count is of one play, one player holding fire. Not measured: two
   players, and a full homing release into a dense wave. If the console
   slows down there for longer than a sixtieth or two, 90 and 120 will
   not, and that is the case for keeping its slowdown exactly.
5. **The music across a stage and into its boss** (stage 5 is the one
   measured): no drift against the play, the boss's music in at the
   same moment. At 60 everything the play starts is 0.1% early against
   OFF (60 Hz for 59.94); the music itself is not. That is a
   millisecond a second, about 0.3 s by the end of a five-minute stage:
   listen at the end of a stage, where its boss's music comes in, not
   only at its start.
6. **Loading between stages**, with the music fading: one to five
   sixtieths less than OFF (the SH4's part of a load is done sooner);
   no stall.
7. **Saving a state in play at 120**: the next two steps are drawn
   without pictures between (33 ms); with rewind or run-ahead on there
   are none between at all. Is that seen?
8. **Code Optimizations alone, stage 1 to 5 and the bosses**: the
   models are drawn by the host (above); every vertex, strip and colour
   should be the same as with the option off, in particular a model cut
   at the screen's near edge (the background's buildings and the bosses
   coming close), and the lit models (stage 2's).
9. **The attract demo, the title, the menus, a pause**: the same at
   every rate to the bit as far as the game goes; look for anything
   that fades or blinks faster.
10. **Fast I/O Enhancements on**: the black between two screens and the
    hitch where stage 5's last boss comes should be gone, and nothing
    else different: the music in on the same moment of each stage, the
    attract demo playing as it does.

