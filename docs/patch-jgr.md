# MK-51058 V1.005: FPS Unlock and Code Optimizations

`core/patch/patch_jgr.c`. Options `reicast_patch_jgr_fps_unlock`
(OFF / 60 / 90 / 120) and `reicast_patch_jgr_code_opt`.

## What the game does

* **One loop, one turn a picture.** The main loop (0x8C01408E) calls the
  turn (0x8C014338), the display library's wait (0x8C27CA0A, which hands
  the picture to the display driver at 0x8C2260E0) and the pads' server
  (0x8C289416). The turn is three calls: the pads' words copied for the
  game (0x8C0B2828), the logic of every object (0x8C0B2A60), and, when
  the game draws at all (0x8C2E9D04 not zero; it is zero while a level
  loads), the drawing (0x8C0FC8DC, 0x8C0B2F18, 0x8C0FC914). Logic and
  drawing are apart: with the call of the logic taken out the game draws
  the same picture for ever.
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
* **What was pressed is worked out once a turn.** The pads' server
  (0x8C289448, through 0x8C289416) compares what the pad sends with what
  it sent at the server's call before, and the game's copy of "pressed
  now" (0x8C2E48D0, read by the menus, the pause and the title) is that.
  The player's own control (0x8C027C74) reads what is held (0x8C2E48CC)
  and keeps its own "held the step before".
* **The drawing advances things of its own.** Found by a census (below):
  the sky's angle, two sets of fading values, an object's counts, and the
  trails behind a skater, which are made, moved and freed in their draw
  function, the game's allocator included.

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
* Nothing is written before the game's program is in memory
  (`ready()`: three words of it that the tables leave alone; the
  manager asks before it writes the table, at every setting). The
  table's places are in use by the BIOS while it boots: with the traps
  written from power-on the game did not start.
* The loop's call of the turn goes to the turn's own code at 0x8C004000
  (the literal at 0x8C014378, and `jsr` made `jmp` at 0x8C01433C). It
  is in the 16 KiB from 0x8C004000 that are empty from boot on (zero
  after the BIOS's boot and during play). Its source:

```
; The turn: entered from 0x8C01433C with pr pushed. r8 = control block.
cave:
 mov.l r8,@-r15
 mov.l l_ctl,r8
 mov.l @(24,r8),r0
 tst r0,r0
 bf leave
 mov.l @r8,r1
 mov #1,r0
 mov.l r0,@r8
 tst r1,r1
 bt step
 mov.l l_flag,r0
 mov.l @r0,r0
 tst r0,r0
 bt put
; a draw: 2 for the last before a step, 1 for one between two steps
 mov.l @(4,r8),r0
 add #1,r0
 mov.l @(20,r8),r1
 cmp/hs r1,r0
 movt r0
 add #1,r0
 mov.l r0,@(28,r8)
 mov #0,r0
 mov.l r0,@(32,r8)
 mov.l r0,@(40,r8)
 bsr draw
 nop
; what a draw between two steps advanced for itself, back as it was
; (all of it, or, when not all of it could be noted, none)
 mov.l @(28,r8),r0
 dt r0
 bf drawn
 mov.l @(40,r8),r0
 tst r0,r0
 bf drawn
 mov.l @(32,r8),r1
 tst r1,r1
 bt drawn
 mov.l l_journal,r2
 mov r1,r0
 shll2 r0
 shll r0
 add r0,r2
back:
 add #-8,r2
 mov.l @r2,r3
 mov.l @(4,r2),r0
 mov.l r0,@r3
 dt r1
 bf back
drawn:
 mov #0,r0
 mov.l r0,@(28,r8)
put:
 bsr put_lists
 nop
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
 bsr after
 nop
 mov #2,r0
 mov.l r0,@r8
 mov.l @r15+,r8
 lds.l @r15+,pr
 rts
 mov #0,r0
; The option is off and this state was saved with it on: the picture of
; the state as it is, which the game has before its next step, and the
; game's own turn from the next on (the trap ends this one).
leave:
 mov.l @r8,r1
 tst r1,r1
 bt left
 mov.l l_flag,r0
 mov.l @r0,r0
 tst r0,r0
 bt left
 bsr draw
 nop
left:
 bsr put_lists
 nop
 mov #0,r0
 mov.l r0,@r8
 mov.l r0,@(4,r8)
 mov.l r0,@(24,r8)
 mov.l r0,@(28,r8)
 bsr after
 nop
trap_left:
 .word 0x085B
 nop
draw:
 sts.l pr,@-r15
 mov.l l_begin,r0
 jsr @r0
 nop
 mov.l l_draw,r0
 jsr @r0
 nop
 mov.l l_end,r0
 jsr @r0
 nop
 lds.l @r15+,pr
 rts
 nop
after:
 sts.l pr,@-r15
 mov.l l_c5384,r0
 jsr @r0
 nop
 tst r0,r0
 bt after_done
 mov.l l_c5254,r0
 jsr @r0
 nop
after_done:
 lds.l @r15+,pr
 rts
 nop
put_lists:
 mov.l @(12,r8),r1
 mov.l l_list,r2
 mov #0,r0
 mov.l r0,@(12,r8)
 tst r1,r1
 bt put_second
put_next:
 mov.l @r2+,r3
 mov.l @r2+,r0
 mov.l r0,@r3
 dt r1
 bf put_next
put_second:
 mov.l @(16,r8),r1
 mov.l l_list2,r2
 mov #0,r0
 mov.l r0,@(16,r8)
 tst r1,r1
 bt put_done
put_next2:
 mov.l @r2+,r3
 mov.l @r2+,r0
 mov.l r0,@r3
 dt r1
 bf put_next2
put_done:
 rts
 nop
; The pads' server, which the loop calls after its wait: before a turn
; that steps, as the game has it, so that what was pressed is what was
; pressed since the step before.
pads:
 mov.l l_ctl,r1
 mov.l @r1,r0
 tst r0,r0
 bt pads_do
 mov.l l_flag,r0
 mov.l @r0,r0
 tst r0,r0
 bt pads_do
 mov.l @(4,r1),r0
 add #1,r0
 mov.l @(20,r1),r2
 cmp/hs r2,r0
 bt pads_do
 rts
 nop
pads_do:
 mov.l l_pads,r0
 jmp @r0
 nop
 .align
l_ctl:
 .long 0x8C004200
l_journal:
 .long 0x8C004240
l_list:
 .long 0x8C005140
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
l_pads:
 .long 0x8C289416
```

  A turn draws first, the state as it finds it; puts back what a draw
  between two steps advanced for itself (the journal, below) and the
  words in its two lists (0x8C005140, 1496 pairs of address and word,
  and 0x8C008400, 1664 more, in the boot file's own code, which nothing
  reads again: the game's stack already runs over its end); counts the
  turn; and steps the pads and the logic when 2, 3 or 4 turns have gone
  by (TURNS, written by the hook). While the game does not draw it steps
  every turn, as the game does. A state that never ran the turn's code
  (one saved with the option off) steps before it draws. Its control
  block is at 0x8C004200: TURN, PHASE, STEPS, UNDO, UNDO2, TURNS, LEAVE,
  DRAW, JOURNAL, LOST, TAINT, ALIEN, four bytes each.
* The loop's call of the pads' server goes through the same code
  (`pads`, the literal at 0x8C014178; the `nop` after the call, at
  0x8C0140D4, is `mov r0,r0` so that the recompiler's check of the
  loop's code sees the change): it is made before the turns that step
  and no other, once a step as the game has it. Without that the server
  ran before every turn and "pressed now" was what had changed since
  the turn before: a button that went down in any vertical blank but
  the last before a step was never "pressed" for the game (measured
  below).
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
  when it has drawn. Never moved: the variables the drawing stores to
  (`jgr_drawn`, 17 ranges, 541 words, from the census) and the words the
  last draw advanced for itself (the journal's). The logic never runs on
  a word that was moved.
* **The journal.** Every store of the game's drawing that advances a
  word of its own is a trap (`jgr_sites`, 95 of them; the trap makes the
  store, or the branch and the store in its delay slot, as the game's
  instruction does). While a draw runs the trap first notes the word as
  it was in the journal (0x8C004240, 480 pairs, in the game's memory so
  that a state saved in the middle of a draw has it), and after a draw
  between two steps the turn's code writes the journal back, last entry
  first: the sky's angle, the fades, the trails and the counts advance
  in the last draw before a step alone, once a step. The game's
  allocator's eleven stores (malloc 0x8C28D66A, free 0x8C28D738) are
  among the traps, since the trails allocate in their draw; when it is
  called in a draw between two steps by code whose stores are not all
  traps (`jgr_owned`), or the journal is full, the draw is marked
  (TAINT) and nothing of it is taken back: such a draw counts, as every
  draw did before, and the memory stays whole.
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

## States, run-ahead, rewind

* **A state holds the game as it is with the option off.** `settle()`,
  called before a state is saved, writes the lists' words back (and, in
  the journal of a draw that runs, the game's word where a moved one was
  noted) whatever the turn is at, and empties the lists. This closes
  "a state saved between two steps and loaded with the option off keeps
  the moved words".
* **What the title keeps is not in a state, and is dropped whenever one
  is saved or loaded** (`settle()`, `loaded()`): the state kept and the
  last two steps' changes. After either, the pictures are the steps' own
  until two steps have been seen again; nothing is copied until a second
  vertical blank has gone by without a save or a load, so a frontend
  that does one every frame (run-ahead, rewind) costs nothing and always
  shows the steps' own pictures. Both the machine that goes on after a
  save and the one a state is loaded into have nothing kept, so they are
  the same machine: that is what makes the frame run ahead and the frame
  that replaces it the same frame.
* **Loaded with the option off**, a state saved with it on is in the
  turn's code, which draws before it steps where the game steps before
  it draws: the state's step has not had its own draw yet. `loaded()`
  then keeps the option's words in place (the table for "off" is the
  game's own words otherwise) and sets LEAVE; the turn's code's next
  turn is that draw alone and ends in a trap, at which the game's own
  words are written at once (`trap()`), and the game's own turn runs
  from the next on. A state saved in the middle of a turn finishes that
  turn in the turn's code first.
* A state of the first version of this code (its control block at
  0x8C004180) saved between two turns is converted when it is loaded;
  one saved in the middle of a turn of that code cannot be.

## Code Optimizations (the idle loops)

The driver's two waits (0x8C226238 for the picture to be taken,
0x8C226278 for a render to end) loop on a word the vertical blank's
handler clears (0x8C32DBB0) and a count it adds to (0x8C32DBAC), and
each turn of the loop calls the wait function the library was given,
which is the library's own `rts` (0x8C224330; nothing sets another).
The call (`jsr @r2`, 0x8C22623C and 0x8C22627C) is `sleep`: the SH4
halts until an interrupt, then looks. FPS Unlock has them too; the
manager writes them once.

Measured (the interpreter at one cycle an instruction, the first
challenge's street, per vertical blank at 60 Hz): 3,336,431 instructions
run with the option off, 2,238,002 of them (67 %) in the wait; with it,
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

## The census of the drawing's stores

The lab's interpreter records, with the option at 120 and nothing moved
for the pictures, every store made between the drawing's begin and its
end into 0x8C2B9000 to 0x8C5E0000: which word, from which instruction,
whether the draw read the word before it stored to it, whether an
interrupt's handler made the store, and whether the word is another
after the draw than before it; and it keeps the draws apart, the first
after a step (where a word changes because the step changed what it is
made from) from the others (where a change is the drawing's own). A
store site that changes a word of the game's variables or heap, read
first, in a draw that is not the first after a step, with no interrupt
in it, is one of `jgr_sites`; so is every other store to the game's
memory of a function that has one and allocates (found by following the
function's code), and the allocator's.

| scene | draws | words stored to: variables / libraries / heap | sites it gave |
|---|---|---|---|
| the title's own play, first city (Shibuya-cho, Tab) | 231 | 320 / 2283 / 991 | the sky's angle (0x8C0C3588), a float counted down (0x8C0C3ED4), the trails (41 stores of 0x8C0D9378 to 0x8C0D9EC8), the allocator (11) |
| the title's play, Kogane-cho | 272 | 319 / 2237 / 84 | the fades (37 stores of 0x8C0C3DFC to 0x8C0C3F6E) |
| the title's play, Shibuya-cho with Gum | 244 | 319 / 2252 / 251 | none new |
| the title's play, a fourth | 265 | 319 / 2232 / 128 | none new |
| the first challenge's street (the player's, with a dash, jumps and tricks) | 1012 | 320 / 2310 / 1114 | an object's counts at +112 and around (0x8C0B0036, 0x8C0B0054, 0x8C0B0066) |
| the same, another run | 310 | 512 / 2264 / 136 | an object's count at +0x98 (0x8C04E474) |

Between two draws of turns that do not step, nothing but interrupts
stores to the game's variables or heap (the same census, 506 such
turns).

Each listed counter's rate, per second of emulated time, over nine
seconds (and at 120 with the traps left out, which is what the first
version did but for the sky):

| | off | 60 | 90 | 120 | 120, no traps |
|---|---|---|---|---|---|
| the sky's angle (0x8C2FAC44), four scenes | 300 | 300 | 300 | 300 | 1200 |
| an object's count (0x8C48BA30, the challenge's street) | 30 | 30 | 30 | 30 | 120 |
| its second count (0x8C48BA44) | 1 | 1 | 1 | 1 | 0 |

(The trails, the fades and the float counted down do not go evenly, so
a rate says little of them: they are in the equality below, where every
word of them is the option off's at every step looked at.)

## Measured: the game is the game

The oracle is the game's memory: its variables and its heap, every
word, less what interrupts and emulated time write (the libraries'
interrupt handlers' words at 0x8C2B91DC and 0x8C2BA2A8 to 0x8C2BA2E8,
the pad's buttons as last received at 0x8C2E9D28 and 0x8C2EA128, the
pads' two receive buffers at 0x8C2EFE00 and 0x8C2F2E00, and the music
stream's place in samples, 0x8C4A68E4 or 0x8C4A68C0). Since the turn's
code has not drawn the newest state yet where the game has, a state is
compared after it is loaded with the option off and run on: the leave
(above) makes that draw. Inputs are given by the game's count of steps,
so that they are the same at every rate.

**Every place between two steps** (`tools/patch/jgr_disc.sh` does it on
the title's own play from power-on, with the repository's own
`tools/threads/headless.c`, and passes; the lab on six scenes). After the
option has run with moved pictures, a state is saved before each
vertical blank of three steps in a row; each is loaded with the option
off and run three steps; and each is loaded with the option on, run
three steps, saved again, and that one loaded off and run three steps.
Words that differ from the option off's own run at the same step:

| scene | 90 (9 states, 18 comparisons) | 120 (12 states, 24) |
|---|---|---|
| the title's play, Shibuya-cho | 0 | 0 |
| the title's play, Kogane-cho | 0 | 0 |
| the title's play, with Gum | 0 | 0 |
| the title's play, a fourth | 0 | 0 |
| the challenge's street: skating, turns, jumps, the trick buttons | 0 | 0 |
| the same from another start, with a dash | 0 | 0 |

**Run-ahead** (the same script; six scenes in the lab, 6 seconds each,
at 60, 90 and 120). The frame is run, a state saved, the next frame run
and thrown away by loading the state:
* with the frame run ahead given the same pad: every frame run from the
  loaded state left, byte for byte of the whole state, what it left when
  run from the machine (0 frames that did not, of 360 to 720 in each of
  18 runs), and the game's words after the last are the plain run's (0
  differ, but for the one word noted below);
* with the frame run ahead given a pad of its own (every button but
  START and the stick anywhere, another each frame): the game's words
  after the last frame are the plain run's (0 differ in each of 18
  runs, but for the same one word). This is the case the first version
  was never measured in.

(In four of the six scenes at 120 one word of the pads' receive buffer,
0x8C2EFED0, is another in both kinds of run-ahead than in the plain
run; it is among the words interrupts write.)

**Twenty seconds on** (600 steps with the option at 60, 90, 120, then
loaded off and run three steps, against the option off's run):

| scene | 60 | 90 | 120 |
|---|---|---|---|
| the title's play, Shibuya-cho | 0 | 0 | 0 |
| the title's play, Kogane-cho | 1 word (0x8C3D2E08) | the same | the same |
| the title's play, with Gum | 1 word (0x8C35F2A8) | the same | the same |
| the title's play, a fourth | 0 | 0 | 0 |
| the challenge's street, the player skating, 150 steps | 0 | 0 | 0 |
| the same from another start, with a dash, 150 steps | 0 | 0 | 16,237 words (below) |

(What the two single words are was not found out.)

**Where the oracle ends.** In the challenge's street with a dash through
it, the player's place, the level's clock, the random seed and the pads'
words are the option off's at every one of 600 steps at 60 and at 120,
and the whole of the game's memory is at 181 steps (120) and 200 steps
(60); from about step 0x478 at 120 some of the scene's objects are a
step apart from the option off's (6 words at first, the lists of
objects and the heap after that, 1,294 words three steps on). That is
not the option's stepping: three steps with the option at 60 and then
600 steps of the game's own code, loaded off, differ from the option
off's own run in the same way (0 words after 200 steps, 124,142 after
600), and neither moving nothing for the pictures nor leaving the traps
out changes it. (In the other start of the same street, with the dash
from its first second, it is there after 150 steps at 120 and not at 60
or 90.) What sets it off is that the steps fall at another time
against something the game does not count in steps; the one thing seen
to differ before the objects do is the music stream's place at a step
(by the samples of one vertical blank). Which of the game's objects
read it, or what else it is, was not found out. For this scene the
game's memory is therefore no oracle past a few seconds, at any rate.

So, per item:

* **Skating speed, acceleration, jump height and distance, collision**:
  the player's place is equal at every step through jumps, a dash and
  tricks: equal per second by construction.
* **Input windows** (tricks, spray motions, anything in frames): the
  logic reads the pads once a step, as with the option off. **"Pressed
  now"**: a button that goes down in any vertical blank is "pressed" at
  the next step that sees it, at every rate (measured at 120 for each of
  the four vertical blanks of a step, at 60 for both). Before the pads'
  server was put back to once a step, three of the four at 120 gave
  "held" without "pressed" (60 and 90 were not measured before the
  change): the menus, the pause and the title missed those presses.
* **The level's clock**: equal at every step; 30 a second at every rate.
* **Police, opponents, their damage**: not reached in play (see below).
* **Random numbers**: the seed is equal at every step.
* **Camera**: its object moves in the logic and is equal with the rest
  of the state; in the pictures between it is moved with everything
  else.
* **Animation**: poses and animation times are moved between steps;
  what the drawing advances for itself goes on once a step (above).
* **Menus, the title, loading, cutscenes**: the same loop.

## Soak

At 120, with moved pictures, three minutes of each of the six scenes
(21,600 vertical blanks; the two the player is in with a pad that
changes every few seconds, which also goes through GAME OVER and its
menu): no crash and no trap left untaken. Steps while the game draws:
30.03 to 30.09 a second in the title's four scenes (5404 to 5416 in the
three minutes; the two the player is in have turns in which the game
does not draw and steps every turn, as it does with the option off).
Turns found still running at a vertical blank: 1, 1, 1, 1, 5 and 19 of
the 21,600. The journal's most in one draw: 387 of 480; stores it had
no room for (LOST): 0; draws not taken back because the allocator was
called from elsewhere (ALIEN): 0. Words moved for a picture at once:
1997 at most, of 3160.

Words moved as numbers that later held what is not a number (the lab
counts them; the target is none), in one minute of each scene at 120:
370, 2936, 1759, 1430, 3371 and 4996 at any later time, which counts
every piece of the heap that was freed and used again; 9, 52, 27, 10,
104 and 51 (253 in the six minutes) at the word's very next change.
Of those looked at, some are numbers that fell below the smallest size
taken for one (0x33400000, 4.5e-8), the others small integers and
addresses in memory used again. A word that was moved and never was a
number has not been told apart from these: the count is an upper bound,
and it is not zero.

## Known not right, or not measured

* **A level with police was not reached.** A new game goes to the first
  challenge (the player has to copy what Gum shows); scripted presses
  did not pass it (dash and jumps end in GAME OVER), marking Gum and
  Tab as unlocked (0x8C10F3E1, 0x8C10F3E2) does not skip it, and a
  memory card's save could not be fetched or made. The title's own play
  shows three more scenes of two cities when left alone (after 5 and 10
  minutes), which were used; none has police. The player's own control
  was found (an object's mode at +0x84: 0 the pad, 2 a recording; its
  port at +0x88) but not a way into a mission. Police, rivals, taking
  damage, the spray motions: not played, not measured. The damage's
  subtraction is at 0x8C042BD0 (an object's word at +0x8B8); it runs in
  the logic, once a step.
* **What is counted in whole frames is drawn 30 times a second**: the
  passers-by's walk (a frame number), textures stepped by a count, the
  clock's digits. There is no frame between two to show: a limit of the
  method.
* **What interrupts count in vertical blanks goes 1.5 or 2 times as
  fast at 90 and 120.** The display driver's own counts do; whether the
  game or the sound library times anything by them was not found out
  (see "Where the oracle ends"). Sound was not listened to or measured.
* **The traps are the scenes' that were reached.** Another level's
  drawing may advance words of its own through stores that are not
  listed: those run 2, 3 or 4 times as fast, as before, and where they
  feed the logic the game is not the option off's there. The census
  finds them (the lab's tools are not in the repository).
* **The numbers are found by what they look like.** A packed word that
  is not a number but has an exponent in range, changes all of its
  upper half evenly and is not a pose, would be drawn wrong for the
  pictures between (never for the logic). The soak's count is above.
  A type for each field would need the game's structures, which 2.9 MiB
  of heap do not give.
* **The state's bounds are this pressing's** (variables to 0x8C2FE000,
  heap to 0x8C5E0000 where the display lists begin). A level that keeps
  objects above that draws them 30 times a second.
* **The lists hold 3160 words**; the most moved seen was 2643 (before
  the drawing's own variables were left out; 1997 since). Past that,
  words are left as they are after the step. The journal holds 480; the
  most seen in a draw was 387, and a draw that fills it is not taken
  back.
* **After a save or a load the pictures between steps are missing for
  two steps** (and always, with run-ahead or rewind): what is kept is
  megabytes, and is not put in a state.
* **An interrupt's wake-up missed by the sleep** (above): bounded, not
  seen.
