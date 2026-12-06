# MK-51058 V1.005: FPS Unlock and Code Optimizations

`core/patch/patch_jgr.c`. Options `reicast_patch_jgr_fps_unlock`
(OFF / 60 / 90 / 120) and `reicast_patch_jgr_code_opt`.

## What the game does

* **One loop, one turn a picture.** The main loop (0x8C01408E) calls the
  turn (0x8C014338) and then the display library's wait (0x8C27CA0A,
  which hands the picture to the display driver at 0x8C2260E0). The turn
  is three calls: the pads and the like (0x8C0B2828), the logic of every
  object (0x8C0B2A60), and, when the game draws at all (0x8C2E9D04 not
  zero; it is zero while a level loads), the drawing (0x8C0FC8DC,
  0x8C0B2F18, 0x8C0FC914). Logic and drawing are apart: with the call of
  the logic taken out the game draws the same picture for ever.
* **Thirty turns a second, by the display driver.** Its vertical blank
  handler (0x8C2233A0) takes a new picture only when a count of vertical
  blanks runs out (0x8C32DA1C, reloaded from 0x8C32DA20, which is the
  library's "vertical blanks a picture" less one: 1); the turn waits for
  that in the driver (0x8C226238).
* **No time step, no frame skip.** Nothing scales by time: the level's
  clock (0x8C2E2E18) is a count of turns, 30 to the second. Made slow
  (the interpreter at 8 cycles an instruction, 7.5 turns a second) the
  game steps once a turn and its clock runs at a quarter of its speed:
  there is no count of frames gone by, no second step when it is late,
  no picture left out. The only thing in the way of a picture every
  vertical blank is the driver's count above.
* **The camera is applied in the drawing.** The camera's object moves in
  the logic; the drawing begins by copying it to the view (0x8C020580,
  through 0x8C0B2F2C to 0x8C0B2F9A) and its objects test what is in view
  against that. It has to run in every drawing: without it the picture
  is wrong (measured: the view is not set, and the passers-by mark
  themselves out of sight and stop).

## FPS Unlock

Shape: the logic stays at its own rate, and the pictures between two
steps are drawn from the state put between the two. The game has no
time step to scale, and everything it counts (the clock, input windows,
animation frames, timers of the police and the like) is a count of
steps: stepping it more often with every quantity scaled would mean
finding all of them. Left at thirty steps a second they are, by
construction and by measurement below, what they are with the option
off.

* The vertical blank is at 60, 90 or 120 Hz and the driver takes a
  picture at every one: `cmp/pz r2` at 0x8C223416 is `clrt`, so its
  count always runs out.
* The loop's call of the turn goes to the turn's own code at 0x8C004000
  (the literal at 0x8C014378, and `jsr` made `jmp` at 0x8C01433C). It
  is in the 16 KiB from 0x8C004000 that are empty from boot on (zero
  after the BIOS's boot and during play). Its source:

```
; The turn: entered from 0x8C01433C with pr pushed. r8 = control block.
cave:
 mov.l r8,@-r15
 mov.l l_ctl,r8
 mov.l @r8,r1
 mov #1,r0
 mov.l r0,@r8
 tst r1,r1
 bt step
 mov.l l_flag,r0
 mov.l @r0,r0
 tst r0,r0
 bt put
 mov.l l_begin,r0
 jsr @r0
 nop
 mov.l l_draw,r0
 jsr @r0
 nop
 mov.l l_end,r0
 jsr @r0
 nop
put:
 mov.l @(12,r8),r1
 mov.l l_list,r2
 bsr put_back
 nop
 mov.l @(16,r8),r1
 mov.l l_list2,r2
 bsr put_back
 nop
 mov #0,r0
 mov.l r0,@(12,r8)
 mov.l r0,@(16,r8)
 mov.l l_flag,r0
 mov.l @r0,r0
 tst r0,r0
 bt step
 mov.l @(4,r8),r0
 add #1,r0
 mov.l r0,@(4,r8)
 mov.l @(20,r8),r1
 cmp/hs r1,r0
 bf tail
step:
 mov #0,r0
 mov.l r0,@(4,r8)
 mov.l l_pre,r0
 jsr @r0
 nop
 mov.l l_logic,r0
 jsr @r0
 nop
 mov.l @(8,r8),r0
 add #1,r0
 mov.l r0,@(8,r8)
tail:
 mov.l l_c5384,r0
 jsr @r0
 nop
 tst r0,r0
 bt done
 mov.l l_c5254,r0
 jsr @r0
 nop
done:
 mov #2,r0
 mov.l r0,@r8
 mov.l @r15+,r8
 lds.l @r15+,pr
 rts
 mov #0,r0
put_back:
 tst r1,r1
 bt put_done
put_next:
 mov.l @r2+,r3
 mov.l @r2+,r0
 mov.l r0,@r3
 dt r1
 bf put_next
put_done:
 rts
 nop
 .align
l_ctl:
 .long 0x8C004180
l_list:
 .long 0x8C0041A0
l_list2:
 .long 0x8C008400
l_c5384:
 .long 0x8C0C5384
l_c5254:
 .long 0x8C0C5254
l_pre:
 .long 0x8C0B2828
l_logic:
 .long 0x8C0B2A60
l_flag:
 .long 0x8C2E9D04
l_begin:
 .long 0x8C0FC8DC
l_draw:
 .long 0x8C0B2F18
l_end:
 .long 0x8C0FC914
```

  A turn draws first, the state as it finds it; puts back the words in
  its two lists (0x8C0041A0, 1996 pairs of address and word, and
  0x8C008400, 1664 more, in the boot file's own code, which nothing
  reads again: the game's stack already runs over its end); counts the
  turn; and steps the pads and the logic when 2, 3 or 4 turns have gone
  by (TURNS, written by the hook). While the game does not draw it steps
  every turn, as the game does. A state that never ran the turn's code
  (one saved with the option off) steps before it draws.
* `vblank()` (the hook) runs at every vertical blank. When the turn is
  over (TURN is 2) it compares the game's state (its variables,
  0x8C2B9000 to 0x8C2FE000, and its heap below the display lists,
  0x8C35C000 to 0x8C5E0000: 2.9 MiB kept here) with what it kept, after
  each step, and so has the words the last step changed and what they
  were before. For a turn that will draw between two steps it writes,
  `turn / turns` of the way:
  * every changed word that is a number (zero, or an exponent from 2^-23
    to 2^25) in the last three states and went on as it was going (by
    between a third of its step before and three times it): positions,
    the camera's object, matrices, animation times. A word that jumps (a
    cut, a wrap of an animation, the first step of a movement) is drawn
    as it is after the step. Words that keep their lower 16 bits are
    left: packed fields.
  * the angles of a figure's pose: three 16-bit angles in a word and a
    half, 32 bytes a joint, three joints or more in a row. Each goes the
    short way round; more than an eighth of a turn is drawn as it is.
  and lists each with its word after the step, for the turn to put back
  when it has drawn. The logic never runs on a word that was moved: a
  state saved at any time holds its own list.
  It also lists the angle the drawing of the sky adds 10 to
  (0x8C2FAC44), as it is, so that it goes on once a step.
* A picture shows the game up to one step (1/30 s) behind its newest
  state: a press reaches the game's state as soon as with the option
  off (measured: 4 vertical blanks at 60 Hz, 8 at 120, both 67 ms) and
  the screen one step later.
* The SH4 runs at 250, 375 and 500 %: a turn has to be over before the
  hook's time in the next vertical blank. In the scene measured heaviest
  (the title's own play of the first city level) every turn was in time
  from 200, 300 and 400 %; below that the hook finds a turn still
  running, that turn's picture is drawn from the newest state instead of
  between two, and steps still come every 2, 3 or 4 turns. Loading is
  faster with it: 50 seconds from power-on were about 3 seconds further
  into the title (at 400 %).

## Code Optimizations (the idle loops)

The driver's two waits (0x8C226238 for the picture to be taken,
0x8C226278 for a render to end) loop on a word the vertical blank's
handler clears (0x8C32DBB0) and a count it adds to (0x8C32DBAC), and
each turn of the loop calls the wait function the library was given,
which is the library's own `rts` (0x8C224330; nothing sets another).
The call (`jsr @r2`, 0x8C22623C and 0x8C22627C) is `sleep`: the SH4
halts until an interrupt, then looks. FPS Unlock has them too; the
manager writes them once.

Measured (the interpreter at one cycle an instruction, the tutorial's
street, per vertical blank at 60 Hz): 3,336,431 instructions run with
the option off, 2,238,002 of them (67 %) in the wait; with it,
1,098,472 run and 58 are in the wait (7 sleeps). With FPS Unlock at
60 / 90 / 120: 12 / 11 / 10 instructions of the wait per vertical
blank. The game's timing is the same: 1800 vertical blanks from a state
with and without it end on the same count of steps (0x73F), the same
clock, random seed and place of the player; from power-on,
`tools/patch/jgr_disc.sh` has 300 steps in ten seconds both ways.

What it does not do: lower the SH4's speed FPS Unlock needs. That is
set by the work of a turn, which a wait does not change; the idle time
only becomes time the SH4 is halted.

A wake-up can be missed in principle (the handler clearing the word
between the loop's test and its sleep): the SH4 then sleeps until the
next interrupt, the vertical blank's second one a few lines later at
the latest. It was not seen in the runs above.

## Internal frame skipping

The game has none to take out (see "No time step, no frame skip"): its
30 pictures a second are the driver's count of two vertical blanks,
which FPS Unlock removes. Counted over ten seconds of the heaviest
scene, by the library's count of pictures handed over (0x8C32E190) and
the turn's count of steps:

| | pictures | of them between two steps | steps |
|---|---|---|---|
| off | 300 | | 300 |
| 60 | 599 | 300 | 300 |
| 90 | 899 | 600 | 300 |
| 120 | 1199 | 900 | 300 |

(one vertical blank of the ten seconds goes to the state's load).
Consecutive pictures at 120 were looked at and differ, each further
along.

## Measured: the game is the game

Method: from a state in play, the same script of the stick and buttons
is given in emulated time (at the vertical blanks that fall in the same
step at each rate), and at every step the game's words are compared
with the option off: the random seed (0x8C104540), the player's place
(0x8C2C9E08, three floats), the level's clock (0x8C2E2E18).

| scene | steps | 60 | 90 | 120 |
|---|---|---|---|---|
| tutorial street: skating, dash, turns, 6 jumps, the three trick buttons | 599 (20 s) | all equal | all equal | all equal |
| the title's own play of the first city level (passers-by, traffic, three draws of the random number after the first 15 s) | 699 (23 s) | all equal | all equal | all equal |

After 400 steps of the first, every word of the game's variables
(0x8C2B9000 to 0x8C2FE000) that is not an address was compared too: all
equal but the pads' receive buffer (written by interrupts), the
drawing's scratch (the view and matrices of the last picture), and the
sky's angle before it was listed.

So, per item:

* **Skating speed, acceleration, jump height and distance, collision**:
  the player's place is equal at every step of both scripts, through
  six jumps and a dash: equal per second by construction.
* **Input windows** (tricks, spray motions, anything in frames): the
  logic reads the pads once a step, as with the option off, and a press
  given at the same emulated time reaches the same step (measured for
  the jump at every vertical blank of a step: 2, 3 and 4 of them at 60,
  90, 120 belong to one step). The windows are counted in steps and are
  not touched.
* **The level's clock**: equal at every step; 30 a second at every rate
  (60 in two seconds, from a state; 300 in ten from power-on).
* **Police, opponents, their damage**: not reached in play (see below).
  The logic that runs them is the same code stepped at the same rate
  with the same random numbers, which is what was measured for the
  passers-by and traffic of the title's play.
* **Random numbers**: the seed is equal at every step, also when it is
  drawn from (three times in the second script).
* **Camera**: its object moves in the logic and is equal with the rest
  of the state; in the pictures between it is moved with everything
  else (its place went on by the same amount each vertical blank at
  120: +0.31 a picture where a step is +1.25).
* **Animation**: poses and animation times are moved between steps
  (the player's joints at 120: four even parts of each step's turn).
  What a drawing counts for itself is listed under "known".
* **Menus, the title, loading, cutscenes**: the same loop. The title
  and its play were run at every rate; the boot's and the level's
  loading ran (the turn steps every time while nothing is drawn).

## States, options

A state saved with the option on and loaded with it off, or the other
way, in a new session or a running one: the manager writes its tables
when a state is loaded (`pdc_patch_manager_loaded()`, and the
recompiler's code is dropped if a word was written); both ways the game
went on at 30 steps a second. A state saved at 120 between two steps and
loaded with the option OFF keeps the words that were moved for the
pending picture (nothing puts them back with the option off): those
words are up to a step's movement back from where the game had them.

The hook's own memory (the state kept, the last two steps' changes) is
not in a state. After a load it starts over from the game's count of
steps; the first two steps after it are drawn without pictures between.
With a frontend that loads a state every frame (run-ahead) that is
every frame: the game is right, its pictures between steps are the
newest state.

## Known not right, or not measured

* **What a drawing counts for itself runs once a picture, so 2, 3 or 4
  times as fast.** Found: an object's own count at +112, added to in its
  drawing at 0x8C0B0066 (0x8C48BA30 in the tutorial); a float the
  drawing takes 1 from at 0x8C0C3ED4 (0x8C2FAD50) is moved and put back
  like any number while it goes evenly, and runs fast on the steps it
  does not. The sky's angle was one and is put back. Others in levels
  not reached are likely. Putting back every word a step changed, or
  everything a picture's drawing changed, was tried and is not safe
  (words written by interrupts and by the drawing for the logic are
  among them: the title's play stopped after 130 steps).
* **What is counted in whole frames is drawn 30 times a second**: the
  passers-by's walk (a frame number), textures stepped by a count, the
  clock's digits.
* **The numbers are found by what they look like.** A packed word that
  is not a number but has an exponent in range, changes all of its
  upper half evenly and is not a pose, would be drawn wrong for the
  pictures between (never for the logic). None was seen in the pictures
  looked at; few were looked at.
* **Only the tutorial and the title's play were reached.** A level with
  police, a rival, the garage, the spray motions: not played. The
  equality above is of the logic's state and holds for whatever the
  logic does; what their drawing counts for itself is not known.
* **Sound**: the logic starts sounds at its steps as before and the
  music streams by emulated time; not listened to or measured.
* **The state's bounds are this pressing's** (variables to 0x8C2FE000,
  heap to 0x8C5E0000 where the display lists begin in both scenes). A
  level that keeps objects above that draws them 30 times a second.
* **The lists hold 3660 words**; the most moved in the city was 2047.
  Past that, words are left as they are after the step.
* **An interrupt's wake-up missed by the sleep** (above): bounded, not
  seen.
