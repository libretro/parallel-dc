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

For the picture between, each word of a task's own state is moved from
where it was before the step towards where it is, if it holds a float
(0, or 2^-25 to 2^23 in size) in the last three states and moved the
same way in both of the last two steps, by between a quarter of and four
times as much. Anything else is drawn where it is: a new task for its
first step, a jump, a wrap, a sign that flips. Bytes below the lowest
byte that changed are kept, so a word of byte fields that passes for a
float cannot get a byte it never held.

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
| Every frame run twice from a state (run-ahead), 280 frames | | | same | same |
| Idle loop turns a frame (without / with the rewrite) | 2293 / 3 | 2293 / 3 | 3839 / 3 | 3446 / 3 |

So for the checklist: input cadence (the pads are read on step blanks,
sixty times a second; autofire, polarity change, a press of two
sixtieths), enemy and bullet speeds, patterns, scrolling and camera,
collision, absorbing and the energy gauge, damage, a death, the chain,
score, the random numbers' cadence, timers, pause, menus and the attract
demo's replay are the stock game's step for step. Stage 1 only, to the
first enemies' waves and one death: later stages, bosses and the homing
laser's release run the same code path (tasks) but were not played.

The second draw: the picture of a vertical blank without a step is the
stock picture of that step (differences only where a draw takes random
numbers: flames, sparks); the picture between is halfway between its
neighbours by the sum of pixel differences (5068 and 4427 against 7203
between the neighbours). In stage 1 and the demo 98 to 99% of the float
words that move in a step are moved for the picture (201 of 207, 302 of
307 a step).

The idle loop at the game's own rate: 2293 turns of about 52
instructions a frame, 80% of the SH4's time, become 3 (one an
interrupt). The game's steps are the same with it (1500 compared). Host
time of the headless core for 1500 frames: 3.99 s → 3.28 s. At 90 and
120 the faster SH4 would spin 3839 and 3446 times a frame; asleep, the
speed costs nothing while the game waits.

## Not right yet, or not measured

- **Whole numbers are not moved.** Ninja's angles are integers: a task
  that turns by an integer angle turns sixty times a second while it
  moves ninety or a hundred and twenty. So are counters that pick an
  animation's frame, and anything a draw works out from the game's
  variables rather than a task's state.
- **The float test is a guess from values.** A word of byte fields whose
  top byte is in a float's exponent range and of which two or more bytes
  move steadily would be moved wrongly for one picture; the first form
  of the rule crashed the game that way in the demo (step 3718 at 90 Hz,
  a counter in the top byte) before the limits above. 4000 steps of the
  demo and the runs above show none since; stages 2 to 5 are not run.
- **Loading is real time.** A file read completes on a step that depends
  on when the steps fall: at 90 Hz the attract demo's change of screen
  at step 5517 loaded a step or two apart from OFF for 267 steps and came
  back to the same tasks; two words (`0x8C1E78A4`, `0x8C1E78B4`, heap
  addresses) stayed different. Play itself does not load.
- **A state saved in the middle of a second draw** (a frame longer than
  its vertical blank) has the true state, but the rest of that draw's
  random numbers are not undone when it is loaded in another session.
  Not seen in any run; not exercised by a test.
- **Slowdown.** The game slows down where a turn outlasts a vertical
  blank. With the SH4 faster this comes later than at the game's own
  rate, and at 120 Hz a late step costs one picture, not a step.
- **Host cost.** Three draws for two pictures at 120, the game's memory
  set aside twice a step (0.6 MB): the headless core takes 6.9 s for the
  3000 frames that take 3.3 s as 1500 at the game's own rate.
- The stream thread runs once a vertical blank, so more often at 90 and
  120; music stayed in time over 20 s, longer was not measured.
