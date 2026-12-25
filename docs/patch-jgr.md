# MK-51058 V1.005: FPS Unlock and Code Optimizations

`core/patch/patch_jgr.c`. Options `reicast_patch_jgr_fps_unlock`
(OFF / 60 / 90 / 120) and `reicast_patch_jgr_code_opt`; and
`reicast_patch_jgr_gfx` (Graphics Enhancements),
`reicast_patch_jgr_widescreen` (Widescreen), `reicast_patch_jgr_xram`
(Expansion RAM Enhancements) and `reicast_patch_jgr_fast_io` (Fast I/O
Enhancements), below.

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
  function, the game's allocator included. On the garage's map and the
  character select the drawing also animates the figures: their
  animation's frame (0x8C105D84, 0x8C105D88, 0x8C105D8C, in the program's
  own data, by the game's general advance at 0x8C0BDF30, frame += rate)
  and, when an animation ends, the next one, chosen with the game's own
  random numbers (rand at 0x8C013A3C, its seed at 0x8C104540).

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
  manager asks before it writes any table, at every setting, the idle
  loops' and the game's own words too, and before it calls the vertical
  blank's hook). The table's places are in use by the BIOS while it
  boots: with the traps written from power-on the game did not start.
  The idle loops' two words (`0x8C22623C`, `0x8C22627C`, the game's own
  `jsr` with the options off) were still written from power on, into
  the BIOS's memory, until the program came at 12.2 s (frame 731): no
  longer. The boot is now the boot without the Patch Manager at every
  setting but for five words that differ between two runs without it.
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
  DRAW, JOURNAL, LOST, TAINT, ALIEN, TEXT, four bytes each.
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
    the camera's object, matrices, animation times. The step and the step
    before are taken alone or, if that fails, each the largest of its own
    and of the two words on either side of it: a place's three numbers as
    one (below, "Turning round"). A word that jumps (a
    cut, a wrap of an animation, the first step of a movement) is drawn
    as it is after the step, and so is one that went back to what it was
    two steps before (a word that goes back and forth between two values
    a step). A number that went on alone is drawn as after the step
    when two of the four words beside it did not go on, each by more
    than it went: its place jumped (a cut of the camera, state 94: the
    eye's y and z jumped and its x went on the other way by as much, and
    was moved while they stood; at the step after the cut x went on
    again and y and z, whose step before was the cut, did not: the
    camera slid one way and back; `jgr_test.c` `fixture7_check`,
    `jgr_disc.sh` with `PDC_JGR_CUT`). A word whose lower half is zero in the last three
    states is moved with its lower half kept zero (below, "Halves"). Words that keep their lower 16 bits are left: packed fields.
    A word that is zero after the step is drawn as zero: zero is a null
    address as much as a number ("A link drawn as a float", below).
  * a rotation (three rows of a matrix, four words a row, each row of
    length 1 and square to the others, before the step and after it):
    its nine numbers together, each the same part of the way, if no
    number of it changed by more than 0.5 and it is not going back and
    forth between two rotations; otherwise all as after the step. Taken
    one by one, some of a turning object's numbers went on as they had
    been going and others not, and the picture had a matrix that is no
    rotation (below, "The tank").
  * the angles of a figure's pose: three 16-bit angles in a word and a
    half, 32 bytes a joint, three joints or more in a row, of which the
    step changed at least two. A joint is one whether the step changed
    both of its words or one: its third angle (the half word) often
    stays for a step while the other two turn, and the first joint of a
    figure has no joint before it. Each angle goes the short way round;
    more than an eighth of a turn is drawn as it is. A joint's first word
    that is a small count (below 0x10000) is not taken for one.
  and lists each with its word after the step, for the turn to put back
  when it has drawn. Never moved: the variables the drawing stores to
  (`jgr_drawn`, 17 ranges, 541 words, from the census) and the words the
  last draw advanced for itself (the journal's). The logic never runs on
  a word that was moved.
* **The journal.** Every store of the game's drawing that advances a
  word of its own is a trap (`jgr_sites`, 122 of them; the trap makes the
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
* **Text the logic draws.** The garage's SAVE? YES NO is drawn by the
  logic, not by the drawing (the maintainer's state 97): it is in the
  game's render after the step and in no other, and at 120 the pictures
  between two steps were black three in four (90: two in three). Every
  text goes through 0x8C0C0D60, a trap: called while the logic runs
  (TURN 1, DRAW 0) it sets TEXT to the step to come. For that step
  nothing is moved, and its renders after the first are not shown
  (`held()`, `pdc_patch_manager_held()`: the render is not drawn and the
  frontend keeps the picture before, as with a frame it does not show).
  Its pictures are the game's own, 30 a second, word for word the
  option off's. `jgr_test.c` (`text_check`) and `jgr_disc.sh` (with
  `PDC_JGR_TEXT`: every picture one of the option off's) hold it.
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

## Code Optimizations

The idle loops, and the models' geometry (below).

### The idle loops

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

### No decoder

The game unpacks nothing when it loads: an LZSS or another decoder
would be a place to make loads faster (Soulcalibur's is,
docs/patch-sc.md), and there is none. Looked for three ways:

- The disc: every AFS archive's entries are their data as they are
  (Ninja chunk models, `GBIX`/`PVRT` textures, the missions' `JMDc` and
  `JMSc` tables with the game's own addresses in them, `PLAY` and `PTEX`
  of PLAYER.AFS, ADX sound); none of them a packed stream.
- The program: no ring buffer's constants (`0xFEE`, `0x3DE` and the
  like) in 1ST_READ.BIN, and no loop that copies a byte from behind
  where it writes.
- Run: a lab build counting every instruction and store by pc, through
  power on to the title (3,000 frames), a stage's load from the
  garage's map (600 frames: the 4,776 sectors) and the stage after it:
  the stores of bytes made most are the ADX decoder's (0x8C297D80 on),
  memcpy and memset (0x8C2787C0, 0x8C0B2580, the loader's clear of its
  memory at 0x8C1840E0 before the program), and the maple driver's.
  The stage's load is the drive's time and the loading screen's: the
  SH4 runs its idle wait a quarter of it.

So a load here is made shorter by the disc cache (Expansion RAM
Enhancements), not by Code Optimizations.

### The models' geometry

**Where a frame goes.** The SH4 by the instruction (the interpreter at
one cycle an instruction, counting each instruction's address, the
clock pinned, Code Optimizations off), 300 frames from each of thirteen
states: the maintainer's 9, 26, 28, 40, 41, 42, 50 and 51 (streets of the
three cities, Benten-cho's railway, Shibuya-cho's elevated highway), the
starts of Gum's second and Tab's third runs, Kogane-cho, the title's own
play, and the garage's map with its figures (state 4). A frame is
3,336,420 instructions; the display driver's wait (0x8C22622A to
0x8C226264 and the function it calls, 0x8C224330) is 48 to 81 % of it,
and the game's own work 628,132 to 1,745,253 a frame (state 42 the
heaviest), 1,161,797 on average. By routine, the average of the thirteen
and the heaviest:

| | a frame (mean) | of the game's work | calls | instructions a call | heaviest |
|---|---|---|---|---|---|
| `0x8C29471C` the cel cut | 93,358 | 8.0 % | 174 | 536 | 230,001 (42) |
| `0x8C235D1C` a volume's triangles | 91,113 | 7.8 % | 24.6 | 3,703 | 255,297 (Tab's) |
| `0x8C23214C` a chunk's strips | 89,751 | 7.7 % | 126 | 710 | 226,830 (42) |
| `0x8C2337B4` a chunk's lit vertices | 71,798 | 6.2 % | 47.2 | 1,521 | 121,304 (Gum's) |
| `0x8C2944EA` the cel strips | 65,974 | 5.7 % | 33.4 | 1,974 | 138,973 (42) |
| `0x8C232F84` a triangle cut at the eye | 43,287 | 3.7 % | 64 | 675 | 69,410 (Gum's) |
| `0x8C23471E` the chunks' walk | 42,739 | 3.7 % | 70.8 | 603 | 95,352 (42) |
| `0x8C232D60` a chunk's strips, near the eye | 33,904 | 2.9 % | 25.5 | 1,329 | 88,644 (4) |
| `0x8C2956E0` the cel vertices | 32,598 | 2.8 % | 28.9 | 1,127 | 53,943 (42) |
| `0x8C297D1C` the music's ADX | 30,187 | 2.6 % | 1 | 30,241 | |
| `0x8C235DF8` a volume's vertices | 19,815 | 1.7 % | 18.0 | 1,102 | 46,554 (Tab's) |
| `0x8C29436C` the cel strips of a colour | 18,777 | 1.6 % | 6.0 | 3,115 | 31,998 (Kogane-cho) |
| `0x8C2335D4` another chunk vertex type | 12,040 | 1.0 % | 19.0 | 633 | 70,838 (42) |
| `0x8C294E18` the cel strips, another | 11,435 | 1.0 % | 7.5 | 1,518 | 27,153 (the title's) |
| `0x8C233934` another chunk vertex type | 9,730 | 0.8 % | 3.7 | 2,602 | 52,989 (26) |
| `0x8C2336BC` a chunk's plain vertices | 3,323 | 0.3 % | 0.9 | 3,879 | 41,906 (4) |

**How the models are drawn.** On the SH4 entirely: the tile accelerator
is given vertices already transformed, lit and projected, written
through the store queues to the graphics library's buffer of polygons.
Three kinds of model:

- **Ninja's chunk models** (the city and most objects). The
  chunks' walk (0x8C23471E, the vertex chunk's type through a table of
  twelve routines at 0x8C234D8A) transforms a chunk's vertices into a
  table of 16 bytes a vertex (x and y on the screen, 1/z, an intensity),
  written through the store queues (to 0x8CE00000 on, each pair of
  vertices sent by a `pref` with an `ocbi` of the line), and returns how
  many are behind the eye; then its strips go out by 0x8C23214C, or by
  0x8C232D60 if any vertex is behind, which tests each triangle and cuts
  those through the near plane (0x8C232F84).
- **Shadows**: modifier volumes, each one's vertices
  projected (0x8C235DF8) and its triangles sent (0x8C235D1C), 64 bytes a
  triangle, the volume's last triangle after a polygon header of its own
  (0x8C276384, which marks the volume's end).
- **The cel-shaded models** (the characters): a library of the game's
  own (0x8C2936xx to 0x8C2957xx).

**The light, and the cel shading.** Neither a ramp nor a texture: the
chunk models' light is one FIPR, the light's direction taken into the
model by XMTRX's three columns (FIPR again, at the routine's start) and
scaled, dotted with the vertex's normal, the ambient added (the FIPR's
fourth, 1 times it), kept no lower than the ambient, and sent as a
floating intensity (vertex type 7: the intensity and the intensity less
one, the polygon's colours in its header). The cel shading is two colours
and a cut: the cel vertices (0x8C2956E0) are given the light (one FIPR,
the same way, its second parameter added) and a word, 1 where it is over 0 and 0
where not; the strips (0x8C2944EA) give each vertex the colour of its
word from a table of two (0x8C344EC8: unlit, lit) as a packed colour
(vertex type 3), and a triangle whose three are not all one or all the
other is cut where the light is 0 (0x8C29471C): along each edge whose
two words differ, the point at t = l0 / (l0 - l1) of the light, its x, y
and z in view, u and v interpolated (FMAC), projected again by the
view's scale and middle (0x8C344E8C to 0x8C344E98), and the two parts
sent as strips of their own, a triangle and a quad (its fourth vertex
before its third), each in its colour. So the line between light and
shade is exact on the screen, not a vertex's colour blended across a
triangle. The cel strips leave out the triangles facing away, by the
sign of a triangle's cross product on the screen, the strip's winding
taken in turn.

**The routines built** (Ninja's chunk routines in
`core/patch/patch_ninja.c`, which ChuChu Rocket!'s Ninja has too and
shares, docs/patch-chu.md; the volumes and the cel-shaded models in
`core/patch/patch_jgr.c`, "the models' geometry" and "the cel-shaded
strips"):

- `0x8C2336BC` (a chunk's plain vertices: 16 bytes in, x, y, z and a
  word kept) and `0x8C2337B4` (with normals: 24 bytes in): their
  parameters at r4 (0x8C32EDA8: the light, its scale and the ambient,
  the count, the vertices, the line to `ocbi`, the table, the view's
  scale and middle); 16 bytes out; r0 the vertices behind the eye.
- `0x8C23214C`: r4 the strips (a count a strip, its sign the winding;
  for each vertex an index and u and v as halfwords, and after each
  past the second the halfwords bits 14 and 15 of r6 say), r5 the table,
  r7 the store queue, fr4 u's and v's scale; 32 bytes a vertex.
- `0x8C235DF8`: its parameters at r4; 12 bytes in, 16 out (x, y, 1/z
  or 100000 behind the eye, z).
- `0x8C235D1C`: three indices a triangle (and the halfwords bits 14 and
  15 of r6 say), 64 bytes a triangle sent in two blocks.
- `0x8C2956E0`: as `0x8C2337B4`, 32 bytes out (the word, x, y, 1/z, the
  light, and x, y and z in view).
- `0x8C2944EA` with `0x8C29471C`, and `0x8C29436C` (one colour, 0x8C344ECC,
  no cut): r4 the strips (an index and u and v a vertex), r5 the table of
  32 bytes a vertex, r6 how many, r7 the store queue, fr4 the scale.
- `0x8C232D60` with `0x8C232F84` (a chunk's strips near the eye, and the
  cut of a triangle through the near plane): the strips' parameters;
  each triangle whose three vertices have 1/z in (0, 1] goes on the strip
  as `0x8C23214C` sends one (the strip cut where one has not, its last
  vertex an end), and one with a vertex in front of the plane (1/z in (0,
  1)) is cut: the cut takes its three vertices back into view (x and y
  by z over the view's scale, from 0x8C32E0F8, 0x8C32E12C and
  0x8C32E130, 36 bytes each in its frame of 264 bytes below the stack),
  clips the polygon at z = 1 edge by edge (each crossing at t = (1 - z0)
  / (z1 - z0), x, y, u, v and the colour interpolated by FMAC, the
  colour four bytes each as a float and packed again by FTRC where the
  library's colours are packed, 0x8C32EE28 = 35), projects the points
  again, and sends the three or four as a strip of their own (the
  fourth before the third; the third's colour for all where 0x8C2AD434,
  flat shading, says), counting them at 0x8C32E170. Nothing is cut where
  0x8C32E140 has bit 16.
- `0x8C2335D4` (12 bytes in: x, y and z; x and y by the scale with FMUL,
  over z, the middle added; 1/z and 1 out) and `0x8C233934` (28 bytes
  in, a word of them kept; FMAC as `0x8C2336BC`): their parameters at r4
  as the other vertices'.

Each is written again as the SH4 runs it, instruction by instruction
where the registers it leaves depend on it: the same reads and writes in
the same order, the same store queue words sent at the same places,
every register, both FPU banks, FPUL, MACL, T and FPSCR as the routine
leaves them, and the words its pushes (and the cut's two lists, below
the strips' stack) leave below r15. The arithmetic is the core's own, as
Soulcalibur's (docs/patch-sc.md): FTRV's and FIPR's products summed in
turn in doubles and rounded once, FMAC rounded once (`sh4_fmac()`, as
FPSCR.RM rounds), a NaN made the core's one NaN, FTRC's limits; the C
is built with no contraction (`-ffp-contract=off`). Every backend, the
32-bit ARM recompiler's included, does FTRV and FIPR in doubles and FMAC
rounded once, so all eleven are traps on every host.

Left to the game (the trap does the routine's first instruction and the
SH4 goes on): Code Optimizations off; FPSCR's PR or SZ set; memory not
main memory in P1 or P2 (the tables, the stack, the strips' stream and
every index's reach); a table or strip not to the store queues where the
routine sends them, or the MMU emulated in full; a
count of 0 or over 65536; a strip of fewer than three vertices (the
routines would count 2^32 down); a cel vertex whose word is neither 0
nor 1 (its colour's place would be anywhere); the strips near the eye
whose literal is not the cut's address, or whose stack (392 bytes, the
cut's frame with it), counts and the cut's words are not main memory,
or whose store queues have not room for six vertices a triangle. All
are checked before the first write.

**With the other options.** The traps are a code table of their own
(`code()`): the routines' own first halfwords off, written once whether
Code Optimizations or FPS Unlock puts it in force, only after
`ready()` (which looks at a word of each routine besides). No routine
built has one of FPS Unlock's store traps (`jgr_sites`) or is one of
Widescreen's or Graphics Enhancements' places: their tests of what is in
view (0x8C0C32CC, 0x8C0C3344, 0x8C0C33BC, the circles, the model
library's cone at 0x8C0C9D50 and 0x8C0C9DD0) and the polygon library's
copy (0x8C272844) choose what is drawn before these draw it, so with
them on the traps draw more (twice as far: more calls) and nothing else
changes. FPS Unlock's pictures between two steps run the game's drawing
again, and with it the traps. With Expansion RAM (the library's buffer
in the upper 16 MB) the traps are the same: the store queues send where
the game set them to.
Nothing is kept on the host: a state, run-ahead and rewind see only
memory and registers the game's routine would have left.

**Proof.** A build of the core for this, not in the repository (the
lab, as Soulcalibur's): each trap does its routine into a log, puts
memory back, and lets the game's routine run on the recompiler with the
interrupts held off, returning to a second trap (in the padding at
0x8C23372A) that compares every register and every byte the hook wrote,
and the store queues' 32-byte blocks the game sent (the store queue's
send wrapped) against the hook's, block for block. Runs, the clock
pinned: power on with A and START pressed through the title into play
(9000 frames, 2,252,701 calls); the title's own play from power on (6000
frames, 1,089,815), again at 120 with Graphics Enhancements (2x, no LOD)
and Widescreen 32:9 (1,014,037); ten states walked (the stick held
forward) at 120 with Graphics Enhancements and Widescreen 32:9 (2400
frames each, 20,305,926 calls) and at 60 (1200 frames each, 2,733,957);
the garage's map with A pressed into its stage (3000 frames, 642,161),
at 120 with the two (6000 frames, 4,223,816) and its figures idle (1500
frames, 222,269); and Expansion RAM on, from power on, the title's play
at 60 and at 120 with the two (2,100,404). In all, 34,585,086 calls
(6,925,714 of the lit chunk vertices, 41,444 of the plain, 17,650,580
of the chunk strips, 1,707,993 and 2,034,492 of a volume's vertices and
triangles, 2,719,191 of the cel vertices, 3,032,230 of the cel strips
and 473,442 of the strips of a colour; 1,252,357,863 blocks of 32 bytes
sent): none different, none left to the game. (On x86-64; the other
backends' FTRV, FIPR and FMAC are the same sums by their code, AArch64's
and the 32-bit x86's in doubles and fused, not run here.) And 40
frames of three states with the whole of main memory compared after
each call (40,888 calls): the same but for one call of the cel strips
in state 42, during which 10 KB at 0x8CE7A080 that neither the routine
nor the hook writes changed (a disc read's DMA).

**Measured** (the game's instructions a frame, the interpreter, the
thirteen states above; 300 frames each, Code Optimizations off, then on):

| | before (the idle loops only) | with the models | |
|---|---|---|---|
| the game's instructions a frame, mean of the thirteen | 1,161,797 | 675,405 | -41.9 % |
| state 42 (the heaviest) | 1,745,253 | 1,006,501 | -42.3 % |
| Tab's third run (the most shadows) | 1,462,489 | 731,225 | -50.0 % |
| state 9 (the least) | 685,066 | 520,828 | -24.0 % |
| traps a frame (100 cycles each) | 0 | 54 to 577 | |

Host time a frame (the recompiler, no screen: `headless.c`'s OpenGL
that does nothing; the core's processor time, 1860 frames less 60 of
the same start, ABBA, four runs each, the medians), the core before
with Code Optimizations (its idle loops) against the core with the
models:

| | before | with the models | |
|---|---|---|---|
| state 42, 60 | 3.03 ms | 2.66 ms | -12.3 % |
| state 42, FPS Unlock 120 | 5.03 ms | 4.42 ms | -12.1 % |
| Gum's second run, 60 | 2.74 ms | 2.27 ms | -17.1 % |
| Gum's second run, FPS Unlock 120 | 4.77 ms | 3.81 ms | -20.1 % |

(At 120 every picture is drawn by the game's models again, so the traps
save twice as often; the rest of a frame is the sound's ARM7 and DSP,
the accelerator's lists and the recompiler's other blocks.) The traps
take the SH4's time out of the frame and nothing more: nothing the game
does waits on it.

Pace: `jgr_disc.sh`'s, with the option alone and at 120 with Graphics
Enhancements and Widescreen, from the Benten-cho railway's state: 300
steps and 300 pictures in ten seconds (1200 at 120), as with the option
off; and its title's play, its states at 90 and 120 and its run-ahead
with the traps in force.

**The strips near the eye, and two more kinds of vertices.** A second
step built `0x8C232D60` with the cut `0x8C232F84` (6.6 % of the game's
work together, 13 % and 8.5 % on the garage's map), and `0x8C2335D4` and
`0x8C233934` (1.8 %), as the routines above, and moved Ninja's chunk
routines to `core/patch/patch_ninja.c`, shared with ChuChu Rocket!
(docs/patch-chu.md), whose Ninja has them byte for byte but for their
literals: a title traps them at its own addresses and the routines' own
literals (the counts, the cut's address, its view, its flags) are read
from the game's memory there, as the code reads them. The cut is
written again as the SH4 runs it, its frame of 264 bytes and its
pushes in memory below the strips' (so what it reads back of the frame,
written or not by this call, is what the game's would read), its
packed colours turned into floats and back by the core's FTRC.

Proof, as above (the lab, now for both titles: `0x8C23372A` returns to
the check for this one), the clock pinned: power on with A and START
pressed (9000 frames), the title's play (6000) and again at 120 with
Graphics Enhancements and Widescreen 32:9, the ten states walked at 120
with both (2400 frames each) and at 60 (1200), the garage's map with A
pressed at 60 and at 120 with both (3000 and 6000 frames), and
Expansion RAM's title play at 60 and at 120 with both: 41,351,494 calls
of the eleven routines (3,859,493 of the strips near the eye, 2,315,689
and 772,464 of the two new kinds of vertices; 1,425,416,158 blocks of 32
bytes sent): none different, none left to the game. And 40 frames of
three states with the whole of main memory compared after each call:
the same but for disc reads' DMA into the buffer at 0x8CE7A080 to
0x8CE8B07F, during a cel strip's call in state 42 (10 KB) and during two
calls of the strips near the eye on the garage's map (10 KB and 4 KB,
whole sectors), bytes neither the routine nor the hook writes.

Measured, the thirteen states above, 300 frames each, Code
Optimizations on (the core before this step, a5ab5adc, against it):

| | before | after | |
|---|---|---|---|
| the game's instructions a frame, mean of the thirteen | 666,256 | 563,839 | -15.4 % |
| state 42 (the heaviest) | 1,006,501 | 812,766 | -19.2 % |
| the garage's map (state 4) | 375,517 | 229,704 | -38.8 % |
| state 26 | 880,227 | 689,368 | -21.7 % |
| Gum's second run | 659,300 | 546,462 | -17.1 % |
| Tab's third run (the least) | 731,225 | 683,190 | -6.6 % |

Host time a frame (the recompiler, no screen, the core's processor time,
1860 frames less 60 of the same start, ABBA, the medians; the machine
shared, so a run strays by 10 % either way): state 42 at 60 2.12 ms
before, 2.09 after (-1.4 %), at 120 3.70 and 3.78 (+2.2 %); Gum's second
run at 60 2.19 and 2.12 (-3.3 %), at 120 2.94 and 2.98 (+1.4 %); the
garage's map at 60 1.05 and 1.00 (-4.8 %, 16 runs). Within the spread:
the routines are a few percent of the SH4's time, and the SH4 a third of
the host's. In the lab each call of the strips near the eye takes the
hook 4.9 to 5.1 microseconds and the game's routine on the recompiler
6.8 to 10.1, the 12-byte vertices 0.7 against 1.3.

Pace: `jgr_disc.sh`'s, as above, and the same vertices drawn in every
one of 600 frames with Code Optimizations as with it off on the street
and on the garage's map.

**Not built.** The chunks' walk (`0x8C23471E`, 3.7 %) is a switch over
the chunks' types that calls the routines above, the work of a few
instructions a chunk. The third cel strip routine (`0x8C294E18`, 1.0 %,
the most in the title's play) and the music's ADX decoder (`0x8C297D1C`,
2.6 %, a steady 30,000 instructions a frame, for its sample rate, not
the scene) were left.

**Tests.** `jgr_test.c` runs the eleven routines' own instructions (as
the disc has them; `jgr_disc.sh` holds them to its boot file) by a small
SH4 of the tests' (`tools/patch/gt_sh4.h`, ChuChu Rocket!'s test's too) with the core's arithmetic, against the traps: the
first 8 MB of memory compared whole (the routines, their tables and
stack), registers, both banks, FPUL, MACL, T, FPSCR and the
store queues' sends, 60 random calls a routine (NaNs, infinities,
denormals and the largest floats among the inputs, negative indices,
tables to the store queues and to memory, both windings, lit, unlit and
cut triangles), the cases left to the game (the routine on from its
first instruction the same), and broken results (a register, a byte, an
FPU register, T, FPUL, a block sent) found. Each of these breakages of
the hooks fails it: FMAC rounded twice, FTRV's or FIPR's products
rounded to floats, an odd vertex's last `pref` left out, a volume's last
header not sent, a strip's end not an end, the cut's colours swapped,
the cut's pop of r14 left out, the winding not turned, FPUL of the chunk
strips not left; and of the strips near the eye and their cut: a
strip's end sent with a vertex's header, the flat shading's fourth
colour left out, the quad's vertices in their order, r12 kept at the
wrong word of the frame, the packed colour's bytes, FMAC rounded twice,
the cut's pop of r14 left out, FPUL not left; the 12-byte vertices' 1
not stored, the 28-byte vertices' word not kept. `patch_manager_test.c`
holds the code table to the rules (no other table's place, not a page
told as hooked).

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
| the second challenge, the player's: a dash, the jump onto a rail, 300 units of grind, the jump off, "CLEARED" | 299 | 319 / 2295 / 628 | none new (eleven sites, all listed) |
| the first mission (Shibuya GG): the terminal, a can, a bus's tag painted with four strokes | 1798 | 313 / 2176 / 143 | an object's count of its pictures at +116 (0x8C0E901C) |
| the garage's map, its three figures (census from 0x8C010000 on, below) | 180 | 738 / 2078 / 0 | the figures' frames (0x8C0BDF30's stores: 0x8C0BDF38 and its wraps), the next animation and its frame put back to 0 (0x8C0226F2 to 0x8C022704), rand (0x8C013A54), a texture's count (0x8C2C2C74: 0x8C02226E, 0x8C022292) |
| the character select, Beat idle; then right, right, left (the camera's flights to Gum, Tab, Gum) | 179, 299 | 389 / 2163 / 0 | the same advance, the next animation (0x8C025E12 to 0x8C025E46, 0x8C0260B2 to 0x8C02611C), a frame put back to 0 (0x8C02528C), a texture's count (0x8C2C2CE4: 0x8C025C4A, 0x8C025CF4) |
| the character select, a figure chosen (A) to the loading | 581 | 389 / 1300 / 0 | a texture's count (0x8C2C2CEC: 0x8C026436, 0x8C0264AC) |
| a graffiti prompt on a wall (two stick motions, then four strokes taken) | 147, 441 | 389 / 2318 / 51 | a scroll (0x8C2FAC4C, 0x8C2FAC50: 0x8C0C36A4, 0x8C0C36A6) |
| Benten-cho's opening (a skater's tricks on a roof) | 478 | | none |

The census looked at 0x8C2B9000 up until the character select, whose
figures' frames and the random numbers' seed are in the program's own
data (0x8C10xxxx). From there it looks at 0x8C010000 up; again over
twelve scenes of the table above (the title's four, the challenges, the
mission's cans and its police, the menu, Tab's runs, Gum's second), 480
vertical blanks each at 120, it found nothing new below 0x8C2B9000 but a
library's word (0x8C2AD478, from 0x8C27683E, once in the first scene).
The library's own words a draw writes between 0x8C2FE000 and
0x8C35C000 (its display lists' places, a count of what was drawn, reset
each draw) are left as they were.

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

The garage and the character select, per real second over six seconds
(frames are the game's animation frames; "before" is the commit before
these sites, whose draws between two steps advanced them too). The
option off's numbers are per 60 vertical blanks, which are 1.001 s:

| | off | 60 | 90 | 120 | 120 before | 90 before | 60 before |
|---|---|---|---|---|---|---|---|
| the character select (Gum chosen, the maintainer's state): Gum's frame (0x8C105D88) | 29.9 | 29.9 | 30.1 | 30.0 | 119.2 | 89.5 | 59.7 |
| the same, Beat's and Tab's (0x8C105D84, 0x8C105D8C) | 29.7, 29.9 | 29.7, 29.9 | 29.9, 30.1 | 29.9, 30.0 | 119.0, 119.2 | 89.3, 89.5 | 59.8, 59.8 |
| the character select, Beat (a state of the lab's): the three frames | 29.7, 29.4, 29.6 | 29.9, 29.6, 29.7 | 29.9, 29.6, 29.7 | 29.9, 29.5, 29.7 | 119.5, 119.7, 119.5 | 89.7, 89.5, 89.3 | 59.8, 59.7, 59.8 |
| the same, with the camera's flights to Gum, Tab and Gum | 29.7, 29.6, 29.4 | 29.9, 29.7, 29.6 | 29.9, 29.7, 29.6 | 29.9, 29.7, 29.5 | 119.5, 119.5, 119.7 | 89.5, 89.3, 89.7 | 59.8, 59.7, 59.8 |
| the select's figure (0x8C2C3850) and its texture's count (0x8C2C2CE4) | 29.6, 29.6 | 29.7, 29.7 | 29.7, 29.7 | 29.7, 29.7 | 120 a second each (moved between, 109.5 seen) | 90 | 60 |
| the garage's map: its three figures, a figure (0x8C2C3850), its texture's count (0x8C2C2C74) | 29.7, 29.6, 29.6, 29.6, 29.6 | 29.9, 29.7, 29.7, 29.7, 29.7 | 29.9, 29.7, 29.7, 29.7, 29.7 | 29.9, 29.7, 29.7, 29.7, 29.7 | 119.5 (and 120 a second) | 89.5 (90) | 59.8 (60) |
| a figure chosen: its frame (0x8C105D84), the texture's count (0x8C2C2CEC) | 20.2, 24.7 | 20.4, 24.9 | 20.4, 24.9 | 20.4, 25.0 | 12.9, 28.9 (the loading came sooner) | 15.4, 9.9 | 17.9, 13.7 |
| the graffiti prompt: the scroll (0x8C2FAC50) | 300.7 | 300.7 | 300.5 | 300.4 | 1200.0 | 900.0 | 600.0 |

From the lab's character select state, 150 steps on at every rate, the
three frames, the figures' animations and the seed are the option off's
to the word; the game's state, loaded off and run until its turn is
over, is the option off's own word for word (`jgr_disc.sh`'s character
select, with `PDC_JGR_SELECT`). Before, the seed, an animation and 113
words of the variables were another.

**The figures' poses step in whole frames.** The drawing advances a
figure's frame by its rate (1, a whole frame) and poses it from that;
the pictures between two steps are drawn from the frame of the last
draw before the step, as the game has it, so the pose changes 30 times
a second at every rate, as with the option off. The pose is computed in
the drawing from the frame, not kept in the state, so the joints'
rule above does not reach it; the camera's flights between the figures
are the logic's and are moved between steps.

(The trails, the fades and the float counted down do not go evenly, so
a rate says little of them: they are in the equality below, where every
word of them is the option off's at every step looked at.)

## Measured: the game is the game

The oracle is the game's memory: its variables and its heap, every
word, and the words of its program's data its drawing advances (the
random numbers' seed, 0x8C104540, and the garage's figures, 0x8C105D44
to 0x8C105D90), less what interrupts and emulated time write (the libraries'
interrupt handlers' words at 0x8C2B91DC and 0x8C2BA2A8 to 0x8C2BA2E8,
the pad's buttons, triggers and stick as last received, 8 bytes at
0x8C2E9D28 and at 0x8C2EA128, the pads' two receive buffers at
0x8C2EFE00 and 0x8C2F2E00, and a sound's place in its stream as its
object last asked, 0x8C4A68E4 or 0x8C4A68C0). Since the turn's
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

**Where the oracle ends: a sound that ends.** In the challenge's street
with a dash through it, the player's place, the level's clock, the
random seed and the pads' words are the option off's at every one of
600 steps at 60 and at 120, and the whole of the game's memory is at
181 steps (120) and 200 steps (60); at step 0x478 at 120, 54 words are
not, 700 more a step later. What reads the time there was traced:

* Every sound that plays has an object (its turn is 0x8C0E69A4; the one here is
  made at step 0x46B, the step after the jump button went down). Its state (+0x6C) is chosen each step from what the sound
  libraries say of the sound now: 0x8C0E73D4 asks 0x8C2A24B8 (a shot),
  0x8C29F250 (a sequence) or 0x8C29A7E2 (a stream) by the sound's kind,
  0x8C0E7528 compares the stream's time, and 0x8C0E8804 notes the
  stream's place (the words at 0x8C4A68E4 and 0x8C4A68E8, through
  0x8C0B218C; nothing read them back in 15 seconds of two scenes).
  State 7 is "playing", 9 "ended".
* With the option off the object goes from 7 to 9 at step 0x479; at 120
  it does at 0x478: the sound driver said "ended" one step sooner, and
  the count at +0x84 stopped at 11 where it reaches 12. What hangs on
  the object follows: the two objects the drawing links at 0x8C2C9E1C
  (0x8C0D94E8) are made at step 0x478 with the option off and not at
  120, and the heap after them is another.
* The sound's end is a matter of emulated time (the AICA's samples), and
  the object looks once a step. So it is the game's own dependence on
  when its steps fall against the sound's clock, at any setting: three
  steps with the option at 60 and then 600 steps of the game's own code,
  loaded off, differ from the option off's own run in the same way (0
  words after 200 steps, 124,142 after 600); moving nothing for the
  pictures, or leaving the traps out, changes nothing. The SH4's speed
  alone does not set it off (the option off at 110 % and at 250 %: 0
  words at steps 0x474 to 0x47B): it is the steps' time, which the
  option moves in two ways (below, "Sound").
* The same in the second challenge (below): the whole memory is the
  option off's for 60 steps (the dash, the jump to the rail), and from
  step 0x786, eleven steps into the grind and its sound, 1,332 words are
  not, among them the same words as in the street (0x8C2E4FE4,
  0x8C2E51C8, 0x8C2F6204, 0x8C2F6208) and the table at 0x8C2E99A4 the
  sound object's code reads (that this one is a sound's end was not
  traced, only that it is the same words). The player's place, the
  clock, the seed and the pads' words are the option off's at all 219
  steps of that challenge at 120, through the grind and the jump off it.

So the oracle is narrowed: the whole of the game's memory until the
first step at which a sound's object sees its sound end at another step
than with the option off (seconds, in play with sound effects); after
that, the words the player has (place, clock, seed, pads), which were
equal wherever they were compared. The sound objects and what they make
cannot be left out by address: they are in the heap.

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

## Sound, interrupts, late turns

**Sound** (`HEADLESS_SOUND`, 130 seconds from the first challenge's
start with no pad: its music for 100 seconds, a voice of ten seconds
every thirty, the time running out and GAME OVER's sound; against the
option off, whose two runs are the same sample for sample):

| | off again | 60 | 90 | 120 |
|---|---|---|---|---|
| the music's lag, each of ten windows of 10 s to 100 s | 0 ms | 0 ms | 0 ms | 0 ms |
| samples of the music that are the option off's, outside the voice | all | 97-98 % | not counted | 95-96 % |
| the voice at 30 s / 60 s / 90 s, sooner by | 0 | 29 / 60 / 88 ms | 45 / 76 / 104 ms | 77 / 108 / 136 ms |
| GAME OVER's sound (the clock runs out at 101 s), sooner by | 0 | 100 ms | 132 ms | 164 ms |

* The music's tempo is the option off's: no drift at any rate (the
  stream is fed by interrupts in emulated time; what its interrupt
  writes above 0x8CE50000 has the same count a second at every rate).
* **The game runs 1.001 times as fast as with the option off.** The
  console's vertical blank is 59.94 Hz (7800 of them are 130.13 s of
  sound with the option off) and the option's is 60, 90 or 120 exactly
  (130.00 s): 30 steps a second where the game has 29.97. Whatever the
  steps start comes 1 ms a second sooner against the music, which is
  what the voice shows (30 ms more every 30 s, at every rate) and 101 ms
  of GAME OVER's 100 to 164. It is the groundwork's (`spg_set_unlock_hz`)
  for every title; 59.94, 89.91 and 119.88 would take it away. Not
  changed here.
* On top of that a sound that a step starts is heard 0, 16 and 47 ms
  sooner at 60, 90 and 120 (the voice), or 0, 32 and 63 ms (GAME OVER's;
  the measure's step is 4 ms): one and two steps at most. Where between
  the step and the sound that time goes was not found out.
  (Which way the voice is moved is taken from GAME OVER's, whose sign
  was measured; the voice's own was not.)

**What interrupts store** (the lab's interpreter, at the recompiler's
speed; every store made between an interrupt's entry and its `rte`, a
count a second for each word, with the option off, at 90 and at 120;
and every read, outside interrupts, of a word an interrupt stored):

| scene | words stored (not the stack) | with another count at 90 or 120 | read outside interrupts by the game's own code (below 0x8C21C000) |
|---|---|---|---|
| the first challenge's street | 10,845 | 1,994 | none |
| the menu (NEW GAME / LOAD) with DOWN held | 10,817 | 1,350 | none |
| the title's own play, first city | 10,823 | 1,350 | none |

The words that go 1.5 and 2 times as fast are the display driver's
(0x8C32D9F0 to 0x8C32E32C: its count of vertical blanks 0x8C32DBAC, its
flags), the pads' library's (0x8C337158 on, 0x8C338D64 on, the receive
buffers), the stream library's ring (0x8C2FFA44 to 0x8C2FFA9C) and the
run-time's saved registers; those that go as often as a picture is drawn
(4 times at 120) are the driver's per-render words. Outside interrupts
they are read by the libraries alone: the driver's two waits
(0x8C226230, 0x8C22624E), the pads' server and what it calls (0x8C2891E6
to 0x8C2894AE, once a step since stage 2; 0x8C28F718 from the object at
0x8C0DB9FC that asks what is plugged in), the memory card's screen
(0x8C286402 from the drawing's object at 0x8C0B004A, whose counts are
trapped) and the stream's place (0x8C21D6D0, above). No counter has to
be held: the game times nothing by a count of vertical blanks. Checked
apart: the menu with DOWN held for 200 steps (its cursor's repeat), and
START in the menu with the fade that follows up to the loading, are the
option off's word for word at 90 and 120 (0 words differ).

**Late turns with the option off**: 0 of 900 turns in each of the six
scenes (the four of the title's play, the challenge's street with and
without a dash); every turn ends within its two vertical blanks in this
core. The title owes the console no slowdown there.

**A core that has just loaded a state**: at 90 and 120, a state saved
two seconds into the second challenge, loaded by a new process and run
four seconds (the jump onto the rail, the grind), is byte for byte the
state the first process has four seconds on; `jgr_disc.sh` has the same
on the title's play.

## The challenges and the first mission, played

A new game is three runs that Gum shows and three that Tab shows, each
repeated by the player, then the story, the garage and the first mission
(Shibuya-cho, "Shibuya GG"). The lab plays them with pictures and a
steering loop: `drive.py` steers along the places a demonstration went
through (a short run for each stretch of stick, each from the state the
one before left), `demo.py` notes those places, `solve.py` tries stick
motions at a spray prompt until one is taken. All of it was played with
the option off. States kept (in the lab, `/home/claude/work/jgr`, not
the repository), each reached from the one before:

| state | what it is, and how it is reached |
|---|---|
| `st_chal.bin` | Gum's run 1 starts: R to dash across the square and the road, along the shops, A onto the ledge past the crossing |
| `st_gum1_cleared.bin` | "CLEARED!!" |
| `st_gum2_start.bin` | run 2: dash, A onto the green rail at the shops, grind it, A off its end |
| `st_gum2_cleared.bin` | "CLEARED!!" |
| `st_gum3_start.bin` | run 3: L at each of the two taxis with a red arrow, A onto the first rail (a can over it), off its end, A onto the second, L in passing the lorry beside it, A off its end. (Without the taxis first, the first rail ends in GAME OVER.) |
| `st_gum3_cleared.bin` | "GUM has joined you!" |
| `st_tab1_start.bin` | Tab's run 1: two dash jumps from roof to roof (A held), to the billboard |
| `st_tab1_roof.bin`, `st_tab1_spray.bin` | on the billboard's roof; L pressed there, the first prompt (a stroke down) up |
| `st_tab1_cleared.bin` | the billboard painted (four strokes), "CLEARED!!" |
| `st_tab2_start.bin` | run 2: up the hill (1300 units; a car's back can be held), cans at the top, down again, A onto the rail at the corner shop, L in passing the wall's tag |
| `st_tab2_top.bin`, `st_tab2_down.bin`, `st_tab2_rail.bin` | four cans at the top; back at the bottom; before the jump to the rail |
| `st_tab2_cleared.bin` | "CLEARED!!" |
| `st_tab3_start.bin` | run 3: rail, A (held) to the next rail, A to the footbridge's stair rail, over the bridge on its railing, down the far stair rail, A (stick in the middle) to the bus terminal's roof |
| `st_tab3_rail2.bin`, `st_tab3_overpass.bin` | on the second rail; at the top of the far stair rail |
| `st_tab3_cleared.bin` | "TAB has joined you!" |
| `st_garage.bin` | the garage's map: START through the story, "SAVE?" answered NO (right, A) |
| `st_mission.bin` | Shibuya GG, the player's first moment on the terminal's roof (A on the map, A on the stage, A on Beat) |
| `st_mission_cans.bin` | three cans taken on the roof |
| `st_mission_spray1.bin` | at the first bus's rival tag, L pressed, the first prompt up |
| `st_mission_tag1.bin` | that tag painted over ("Finish!!", 550 points) |
| `st_mission_tag2.bin` | the second bus's tag painted (round the first bus to the bay behind it). From here on the cans are not the game's: the lab wrote 20 into the count (0x8C48B0A8 and the three words at 0x8C48431C), the cans within reach being used up |
| `st_mission_tag3.bin` | the third bus's tag painted (round the terminal to its far side; L while the tag's bubble shows); the police's arrival begins |
| `st_mission_police.bin` | the arrival's scene over, the player free again |
| `st_mission_police_near.bin` | back in the terminal's middle, the police a second away |
| `st_mission_police_on.bin` | "RUN!!", an officer holding the player |

**The police.** They come when the third of the buses' tags is painted
(a scene of patrol cars and officers with batons), run at the player and
hold on. From `st_mission_police_near.bin` with no pad, 40 seconds, the
player's health (the object at 0x8C48ACE0, +0x8B8, 110 there), the
count a hit sets (+0x880) and the player's place at every step:

| | off | 60 | 90 | 120 |
|---|---|---|---|---|
| steps a second of emulated time | 30.00 | 30.00 | 30.00 | 30.00 |
| a hit takes | 5 | 5 | 5 | 5 |
| hits, at the step from the state | 124, 303, 483, 663, 843, 1023 | the same | the same | the same |
| from one hit to the next | 180 steps (6.0 s) | 180 | 180 | 180 |
| the count set at a hit (0x8C042BF2: 120, one less a step) runs | 120 steps (4.0 s) | 120 | 120 | 120 |
| steps of 1201 at which health, that count or the place differ from off | | 0 | 0 | 0 |
| the whole memory after 30 steps: words that differ | | 0 | 0 | 0 |
| after 100 steps | | 273 | 273 | 273 |
| after 300 steps | | 3 | 94 | 325 |
| a state loaded by a new process, 10 seconds on: bytes that differ | | | 0 | 0 |

Damage is not a matter of the rate: the subtraction (0x8C042BD0) is in
the logic and takes 5 a hit at every setting, and the officers' hits
fall on the same steps. (Seconds are the game's: 0.1 % shorter with the
option on, "Sound".) What the count at +0x880 does was not looked at
beyond its code (set at a hit, counted down a step); it is the time
after a hit, 4.0 s. The words that differ after 100 steps are, again,
those of the sounds' objects (0x8C2F6204, 0x8C2F6208 among them); the
officers' own places were not picked out of the heap, so "the police's
AI is the option off's" stands on the whole memory for 30 steps and on
their hits falling on the same steps for 1200. The census with the
police on the screen (1498 draws): no new site. At 120 for three
minutes from that state, no pad: no crash, the health from 110 to 0 and
the game's end of the mission gone through, the journal's most 56, LOST
0, ALIEN 0, no turn still running at a vertical blank. Not reached: the
captain and his shots, gas, the rival's chase (the red skater is in the
scene from its start and was not followed).

**A spray motion's window.** A prompt is a stroke: the stick has to be
seen on its way, not only at its end. A push straight to full, held ten
vertical blanks, is not taken (with the option off); the same push
through a quarter, a half and three quarters is. Measured on the first
prompt of Tab's billboard and of the mission's bus (a stroke down): the
stick goes from the middle to full in D sixtieths of a second, given in
real time at each rate (a value a vertical blank), begun at each of the
vertical blanks of a step; Y where the game takes it. Both scenes gave
the same table but for the 33 ms row with the option off, which was
taken at the other of its two vertical blanks in the mission.

| the stroke lasts | off | 60 | 90 | 120 |
|---|---|---|---|---|
| 17 ms | n n | n n | n n n | Y n n n |
| 33 ms | n Y | Y n | Y n Y | Y n Y Y |
| 50 ms to 3.2 s (15 lengths at Tab's, 4 in the mission) | Y Y | Y Y | Y Y Y | Y Y Y Y |

The game wants one step that sees the stick between the middle and the
end, at every setting: a stroke of 50 ms or more is always taken, and
there is no upper bound up to 3.2 s. Below 50 ms it depends on where the
steps fall, as with the option off; at 90 and 120 the pad is read at
more vertical blanks, so a shorter stroke has a middle value more often
(a 17 ms stroke has none at 60 vertical blanks a second and one at
120). Nothing is narrower with the option on.

**The mission's scene** (`st_mission_cans.bin`, inputs by the count of
steps: across the terminal, a can, to the bus, L, four strokes, 440
steps):

| | off | 60 | 90 | 120 |
|---|---|---|---|---|
| the player's place, the clock, the pads' words, cans, points: steps of 439 that differ | | 0 | 0 | 0 |
| the whole memory after 60 steps: words that differ | | 0 | 6,906 | 6,906 |
| after 400 steps | | | | 140,121 |
| a state loaded by a new process, 8 seconds on: bytes that differ | | | 0 | 0 |

(The 6,906 begin with the table at 0x8C2E99A4, as in the second
challenge: the sounds' objects, "Where the oracle ends".) The census
there (1798 draws, with the interpreter at the recompiler's speed) gave
one new site, 0x8C0E901C: an object that is there from the tag's
"Finish!!" on adds one to a float at +116 in every draw. Trapped now:
its count goes on by 30 in 30 steps at 120, where it went on by 90
without (the interpreter's run). At 120 for three minutes from the same
state: no crash, 5400 steps, the journal's most 45, LOST 0, ALIEN 0, no
turn still running at a vertical blank.

Gum's run 2 with its inputs by the count of steps (cleared at every
rate): the census above (no new site); the equality above (whole memory
60 steps, the player's words all 219); at 120 for three minutes on from
it: no crash, 4290 steps, the journal's most 272, LOST 0, ALIEN 0, 4
turns of 21,600 still running at a vertical blank.

## A figure's joints, and a graffiti prompt

**Benten-cho's opening** (a skater doing tricks on a roof, far off): at
120 the pictures between two steps showed the skater folded or turned
over, the steps' own pictures right. Moving nothing as a number took it
away, moving no joint did not; halving the range of addresses found the
words: the skater's first joint (0x8C45FBF4, its angles; its place at
0x8C45FBE8 to 0x8C45FBF0). Its third angle (the half word at 0x8C45FBF8)
stayed for that step, so it was not a pair of changed words, and the
word was moved as a number: a number's halves are not angles, and the
lower angle, going through zero, was drawn the long way round (the body
turned over). It happens to any joint whose third angle stays a step,
and to the joints beside it, which then had no row of changed joints
(0x8C45FC34's third angle stays at 0x3A for a step there). The rule is
now the joints' layout, not which of their words changed (above): of
the steps' changes in ten seconds at 120 of each scene, the joints that
are taken for one now and were not before (every one of them a word at
a joint's place in its 32 bytes, +0x14 or +0x18, in rows of joints):

| scene | moves | words |
|---|---|---|
| Benten-cho's opening | 3591 | 60 |
| the title's play, Shibuya-cho | 1782 | 55 |
| Kogane-cho | 2181 | 48 |
| with Gum | 2532 | 69 |
| the first challenge's street | 9417 | 138 |
| the police on the player | 22404 | 130 |
| Tab's second run | 7485 | 108 |

Words at a joint's angles (+0x14, +0x18 of a row of joints) moved as
numbers, five seconds at 120: in the opening 177 before, 0 now; in the
street, the police and the title's play 0 before and now (there the
missed joints were not moved at all: drawn as after the step, 30 a
second; now they are moved). A small count in a joint's place beside
joints (0x8C45F984, 0x56) was taken for a joint by the layout alone, and
is not, by the rule that a joint's first word is not below 0x10000.
`jgr_test.c` holds the opening's first three joints at four steps.

**A graffiti prompt** (the maintainer's state: a wall, two stick motions
shown, the timer counting): four strokes (the stick round three
quarters of a turn from up, solve.py's "arc 90 -270") given at the same
real times at every rate were taken at the same times (0.80, 2.47,
4.13, 5.80 s with the option off; 0.82, 2.48, 4.15, 5.82 s at 120); the
cans left (6 to 2), the level's clock (30 a second), the prompts'
object's count (0x8C48BA30, trapped already: 30 a second) and its second
count (9.3) are the option off's at 60, 90 and 120. One thing ran fast:
a scroll the drawing adds to (0x8C2FAC50, by the word at 0x8C2E2CDC, 10
a draw here; 0x8C2FAC4C beside it by 0x8C2E2CE0, 0 here), which went
600, 900 and 1200 a second where the game has 300; it is a trap now and
goes 300. What it moves was not seen: it is handed to a library call
(0x8C27A36C) with the two words beside it, and holding it at another
value changed no pixel of that scene. The census of the prompt found
nothing else.

## The tank

**A night street with a tank firing at the player** (the maintainer's
state): at 90 and 120 the tank's shading darkened for one or two
pictures between steps, every second step or so. Moving no number took
it away, moving no joint and leaving the traps out did not; halving the
range of addresses (by the brightness of the tank's body on 32 pictures)
found two kinds of word in the tank's object (0x8C3EBE2C to 0x8C3EC0D4):

* words that go back and forth between two values a step (0x8C3EBECC
  -11.20 and -7.63, 0x8C3EBED0, 0x8C3EBEEC, 0x8C3EBEF0, 0x8C3EBF2C to
  0x8C3EBF50): as the old rule looked at the size of a step and not its
  way, they were drawn halfway, a value the game never has;
* the tank's rotation (0x8C3EBFCC, three rows of four words, its
  translation after them): as it turned back, some of its numbers went
  on as they had been going and were moved, the others were drawn as
  after the step, and the matrix of the picture was no rotation.

The rules above take both. The tank's body (a box of 120 by 60 pixels on
it), on the pictures between two steps against the two steps' own
pictures (taken from the state, every picture of 48 at 120 and 36 at 90;
the steps' pictures are those the turn's code draws last before a step):

| | 90 before | 90 | 120 before | 120 |
|---|---|---|---|---|
| pictures whose brightness is outside its two steps' by over 0.5 (of 22, 33) | 6 | 0 | 13 | 0 |
| most outside | 3.89 | 0.17 | 3.92 | 0.20 |

With one of the two rules alone, at 120: the rotation's alone 12, the
back and forth alone 3. In three other scenes (the first challenge's
street, the title's play, the police holding the player), the same
measure on whole pictures is the same before and after (0, and pixels
outside their steps' range 0.14, 1.99, 2.49 before and after). A census
of the tank's scene at 120 (142 draws) found no store of the drawing that
is not one of the traps or of the variables the drawing stores to. The
scene is a later level's and is not reached by `jgr_disc.sh`;
`jgr_test.c` holds a rotation turning back and a word going back and
forth.

## Turning round

**A skater turning round while she speeds up** (the maintainer's state: a
night street; the stick held forward 1.5 s, then back): at 90 and 120 the
camera that follows her jumped on one picture between two steps and stood
on the others. Each number of a place was judged alone: the axis she
speeds up on from nothing went from a step of almost nothing to one many
times as large, was taken for a jump and drawn as after the step, while
the place's other numbers were moved. The numbers beside a word now count
with it when it alone would not be moved: a place whose numbers go on as
a whole is moved whole, and one that jumps whole (a cut) is not.

The phone box on the left of the picture (a 60 by 60 pixel patch tracked
from picture to picture), its height in pixels at each picture of the
turn:

| | pictures | the step the turn's first falls in |
|---|---|---|
| 120 before | 180, 185, 185, 185, 185, 186, 187 | 5 pixels on one picture, 0 on three |
| 120 | 180, 181, 182, 183, 184, 185, 186 | 1 a picture |
| 90 before | 180, 185, 185, 185, 186 | 5 on one, 0 on two |
| 90 | 180, 182, 183, 185, 186 | 2, 1, 2 |

Numbers drawn as after the step beside one that is moved in the same
picture (in ten seconds of the turn at 120, two ways of turning): 33,685
and 39,254 before, 6,132 and 8,354 now. In four other scenes (the first
challenge's street, the title's play, the police, the tank) the pictures
between two steps against their steps' own are as before (0 out of range;
pixels outside 0.14, 1.99, 2.49 and 0.58, before 0.55).
`jgr_test.c` holds a place turning round and a place that jumps.

## A link drawn as a float

**A street at 120, frozen with the music playing on** (a state saved
frozen: it is frozen at every setting, from its first frame, with Code
Optimizations on or off). The game's turn was in a draw between two
steps (TURN 1, PHASE 0, TURNS 4, DRAW 1), walking a list of the scene's
nodes (0x8C0B305C: each node's function at +20, its first child at +28,
the next node at +36). The next node of 0x8C446560 was 0x40E4374C, the
float 7.13: the draw took it for a node, called the word at its +20
(0x08898289), and the SH4 never came back to the game; only the
interrupts' code ran (62,000 instructions a vertical blank, the sound's
among them). The state's list of words to put back has 0x8C446584 (that
node's +36) and 0x8C446588 (its +40, the first child) to be put back as
zero: the step had made them a node's null links, where the two steps
before had numbers going on (the block of the heap was an object's
before it was the node's). Moved a quarter of the way at 120, a number
of about 9.51 going to zero is 7.13.

A word zero after the step is now drawn as zero, as one that jumps is.
A rotation's zeros are still moved with the rest of it (they are
numbers before the step and after), and so are a joint's angles in the
half word. How often the old rule moved a word that was zero after the
step, counted in the pictures between steps (each such word is in
three at 120): in ten seconds of each of two scenes of play, 59 and 180
numbers, and 1148 and 1101 rotations'; in 330 vertical blanks of the
police holding the player, 6 numbers and 820 rotations'. The rotations'
are moved as before: 48 vertical blanks of two of those scenes are the
same pictures, pixel for pixel, as the old rule's. `jgr_test.c`
holds a node's two links going to zero where numbers were going on.

## Halves

**An opposing skater on a street** (the maintainer's state 30): at 90 and
120 she was missing from the pictures between two steps, or lying on the
ground, now and then (three pictures in a row at 120). Moving nothing took
it away and the zero rule did not; halving the range of addresses found
one word of her object, 0x8C45A634, whose lower half is always zero: a
16-bit value in the upper half (it went 0x4B27, 0x4683, 0x434F, ...,
0x4000, 0x3F8D, ... a step) and another, zero, in the lower. Taken as a
float it passed for a number going on, and moved, its lower half was
0xC000 or 0x3C00. Moved now with its lower half kept zero (the nearest
such word), it lies between its steps' words and the lower value stays
zero; a count of frames kept as a float (51.0, 52.0) is moved as before
(51.5 is such a word).

Her crop (110 by 160 pixels), each picture between two steps against its
two steps' own, pixels outside their range, mean over the crop, over
four seconds:

| | in-between pictures | over 4 | most |
|---|---|---|---|
| 120 before | 177 | 10 | 9.3 |
| 120 | 177 | 3 | 4.3 |
| 90 before | 118 | 7 | 7.7 |
| 90 | 118 | 2 | 4.3 |

(What remains over 4 is her own movement: no picture without her or
with her on the ground.) The pictures of seven earlier scenes (the first
street, the title's play, the police, the tank, turning round,
Benten-cho's opening, the character select) are the same as before to
the pixel. `jgr_test.c` holds such a word.

Of the maintainer's state 28 (tricks in a halfpipe), the pictures at 120
with no pad and with the stick forward and jumps were looked at against
the option off's: nothing was found that the steps' own pictures do not
have (the most out of range are the pictures after a cut of the camera),
and this change leaves them as they were.

## A replay

**A grind up a crane's boom, shown again** (the maintainer's state 42:
Benten-cho, letterboxed, the camera off to the side): at 60, 90 and 120
it was 30 pictures a second, as with the option off. It is the game's
replay. While the word at 0x8C2E9994 is set the drawing (0x8C0B2FB2)
calls the camera's node in the table at 0x8C2E99A8 and draws the list
in the table at 0x8C2E9B10 (0x8C0B334C), both at the index at
0x8C2E99A0, which the logic steps by one a step (51, 50, 49, ... 0,
then the word is cleared and the game's own camera cuts back). What is
drawn are blocks recorded when the trick was made (0x8C0B35DC, into the
game's pool of 128-byte blocks at *0x8C2E9D08, 0x2800 of them): the
camera's node (its function 0x8C01E238; its eye and target in two more
blocks of the pool, at +76 and +80), and for every object drawn an entry
(its function, a link, the next of the list, a matrix of 16 words, words
of its own), the skater's with a copy of her pose (0x8C0BDE90: a byte of
its kind, a byte of its count of joints, the joints; 968 bytes here).
None of it changes while it is shown: a step changes the index alone,
and an index is not a number to move. So nothing was moved, and every
picture between two steps was the step's own.

The blocks of the index after the step are now moved from those of the
index before it (`jgr_replay()`), by the rules a step's changes have
(numbers, rotations, joints, zeros, halves), the index before those
being the step before: the camera's node and the blocks of the pool it
points to, and the two lists entry by entry where they draw with the
same function, with the blocks of the pool and the poses (same kind,
same count of joints) they point to. Only when the replay is shown
before the step and after it and the index went on by one: its start,
its end (the cut back) and an index that jumps are drawn as they are.
Every word moved is in the list the turn puts back, as any other.

State 42 at 120 (2x draw distance + no LOD pop-in, Code Optimizations),
the replay's 1.9 seconds:

| | master | now |
|---|---|---|
| pictures that are another than the one before, a second (at 60 / 90 / 120) | 30 / 30 / 30 | 60 / 90 / 120 (but the first two steps after the load) |
| the picture's pan, pixels a picture (from 0.33 s) | 0, 0, 0, 12 | 3, 3, 3, 3 |
| the picture's mean difference from the one before, a step of four (from 1.25 s) | 0, 0, 0, 32.6 | 16.9, 16.7, 16.6, 16.6 |
| words moved for a picture between two steps: of the replay | 0 | 66 (26 of the pool, 40 of the pose) |
| the cut back to the game's camera | one picture | one picture |

Graphics Enhancements off: 30 (master) and 120 (now) a second. The
letterbox's bars slide out as before (the drawing's own, every picture
at every rate). From the replay's end on, and in the scenes of the
sections above, the pictures are the master's, checksum for checksum.
At 120 and 90 from the state: run-ahead with the same pad and with
another one the plain run's game, byte for byte frame for frame; a state
saved a second on and loaded by a new process the first process's own,
byte for byte, three seconds later; and loaded with the option off after
45 steps of the replay, the option off's game (`jgr_disc.sh`, with
`PDC_JGR_REPLAY`). `jgr_test.c` holds the replay at four indexes.

The flag is the game's one replay: it is set by its logic (0x8C0B2AB2
and around, 0x8C0B095A, 0x8C0E816A) and read by the drawing, the
recording (0x8C0B35F4) and the scene's loop alone, so every replay the
game shows (a trick's, in any level) is drawn this way. The other
scenes measured (the maintainer's 4, 9, 20, 21, 25, 26, 28, 30, 40 to 43,
50, 51 and the lab's title play, Gum's second run, Kogane-cho and Tab's
third run) have no replay in their first two seconds.

## Graphics Enhancements

Option `reicast_patch_jgr_gfx`: OFF, "2x draw distance" (`2x`), "2x
draw distance + no LOD pop-in" (`2x_nolod`), "no LOD pop-in" (`nolod`).
The manager's third table (`gfx()`): written at every vertical blank
once the game's program is there, the game's own words at OFF, written
at once when a state is loaded whatever FPS Unlock is at. No variable
is written: a state holds the option off's game.

**The census.** Every place the program cuts by distance or picks a
model by distance, found by their routines and tables, not by level: the
calls of the distance to the camera (0x8C0C2B7C, 45 places), of the
three circle tests (0x8C0C3498 A, 0x8C0C34C0 B, 0x8C0C3470 C), of the
block in view (0x8C0C2224) and of the model library's test of a node
(0x8C0C9DD0). Each was run, where a state reaches it, with a breakpoint
at the logic's entry (0x8C0B2A60) and the drawing's (0x8C0FC8DC) to tell
whose it is; the rest was read. The states: the maintainer's 4, 9, 20,
21, 25, 26, 27, 28, 30, 40 to 43, and the title's play, the first street,
Gum's second and Tab's third runs and Kogane-cho's title play.

There are five cities' drawings, each the same loop (draw the block the
camera is in, then each block its list in the level's table at
*0x8C2E2DF8 names): Shibuya-cho 0x8C030EAA, Kogane-cho 0x8C03923C,
Benten-cho 0x8C0482B6, and two later cities 0x8C0F4516, 0x8C0F5452
(no state reaches these two: read only).

| what | where | whose | the option |
|---|---|---|---|
| the blocks a block's list names | the five loops | drawing (the table is also asked by the logic, 0x8C0C2CF8) | 2x: the lists' lists drawn too, each block once, while the graphics library's buffer has room (below); the table is not changed |
| circle A, B | 0x8C0C3498, 0x8C0C34C0; called from 16 and 5 places run in the states (the cities' lists, kinds of object) | drawing | 2x: twice as far ahead, twice the radius |
| circle C | 0x8C0C3470; Benten-cho's per-block table of tests (0x8C17F958) and 18 more places run in the states | drawing, but for Benten-cho's signs (called from 0x8C058B3A, 0x8C05AD76) | 2x, but the game's own test when called from those two (the signs are drawn by the option: "Widescreen", "Sides") |
| past 650 | 0x8C031370 (a list of Shibuya-cho) | drawing | 2x: 1300 |
| past 1200 | 0x8C03EA30 (an object of every city) | drawing | 2x: 2400 |
| the detailed model within 600, 600, 300 | 0x8C0310E0, 0x8C031230, 0x8C03137C (Shibuya-cho) | drawing | no LOD: past everything |
| within 300, 400 | 0x8C039624, 0x8C039474 (Kogane-cho) | drawing | no LOD |
| within 400, 500 or 707, by block | Benten-cho's table of 46 at 0x8C17FAC8 | drawing | no LOD |
| within 250, 250, 250, 400; 400, 250 (not squared) | the later cities' tables 0x8C2045F8, 0x8C2045FC, 0x8C204600, 0x8C204608; 0x8C20BB48, 0x8C20BB50 | drawing (read) | no LOD: 1e18 |
| an object's model (and texture list) within 300; 500; 250 | 0x8C091FA6, 0x8C0F875E, 0x8C0FC7F6 | drawing; the first keeps the pick in the object (0x8C091FC4 stores it at +0xA8: the game's state), the other two in registers (r13/r12; r14/r12) | no LOD: the branch of the two registers' pick (0x8C0F876A, 0x8C0FC802) always goes the near way (a `bra` for the `bt`), and the first's two reads of the pick (0x8C091FD4, 0x8C091FF4) read +0xAC (the near model, a literal of the drawing's own) instead of +0xA8, which the game still writes as its own. Where the far model is none (an object not drawn past the distance) it is drawn: no pop-in either |
| Kogane-cho's objects of three kinds: their model within a distance of their own (+0xA8, +0xB8, +0xB0) | 0x8C04D540, 0x8C057950 | their own update, in the logic's pass; the pick is kept in the object (+0x90, +0x9C; +0x9C, +0xA8; +0x98, +0xA4), which the drawings (0x8C04D484, 0x8C0578C4, 0x8C04CE68, 0x8C05A730) read back | the detailed pair the object holds (+4, +16 from the pick) goes to the drawing's calls (the texture list's, the model's, 0x8C0B8B1C's) by their literals (0x8C04D514/20, 0x8C057930/3C, 0x8C04CED0/DC, 0x8C05A7BC/C8/D4): a tail jump from 0x8C173440 (not written: the object is the game's) |
| near-camera fade 25 to 60 | 0x8C06B9A6 | drawing | left (not a distance cut) |
| a prompt within 600 | 0x8C08E328, 0x8C0FC254 (0x8C0B35DC) | drawing, sets up an object's prompt | left |
| 22 others (0x8C02FBC6, 0x8C04DF12, 0x8C057950 ...) | | logic | left |
| a node past its far | 0x8C0C9DD0 | drawing | nothing to do: the far it is given is a circle's radius squared or 160000 to 250000 in view z, past the far plane (60000) |

No fog: no word of the program names the PowerVR's fog registers. The
far plane is 60000 (0x8C32E128).

**What it writes.** The option's code is in memory the game never uses
(0x8C10F800 to 0x8C173800: zero in every state, and no word of the
program points into it), 455 words at 0x8C172000: the test of a circle
at half the distance from the camera (the circle twice as far ahead with
twice the radius, which holds the game's own), noting where a block's
objects are as it is drawn, the drawing of the blocks, and circle C's
guard; its variables at 0x8C172800 and the blocks' places at
0x8C172900. The circles' tests jump to them (four words
each); the five loops call the drawing of the blocks with their level's
drawing of a block (12 halfwords each). The distances are the words in
the table above. The first version's test, at 0x8C004180, is cleared.

**Pedestrians, police, cars (what is not popping and what is).** A
walker (`0x8C08A2C0`, `0x8C08A62C`: pedestrians, police and the other
people) is made with the level and its logic (`0x8C08A144`) runs at
every step whatever its distance (62 of them from the first step to the
last in a 900-step walk of the first Shibuya-cho street, none made on
the way): it is only its drawing that cuts it, past a depth of 300
(`0x8C2C5B70`, read by `0x8C08B608` for the cone test `0x8C0C9D50`, and
in the option off the same 300 with or without the circles'), so it is
fixed as the blocks were, by widening the test, with no variable the
game keeps written. The walkers' test is run by `ge_walk`
(`0x8C173500`, 41 words) twice, for the game's own figures and for
twice the figures, and the second is returned; r3 is 1 where the first
found the walker out of view and r1 is ~1, which the drawing's
`and r1,r2 / or r3,r2` (put there for the walker's bit, +0x98 bit 0:
the walker's logic reads it) makes the bit the game's own. The figures
(far 300, near 20, middle 170 and the fade's scales 0.05 and 1/130, set
by the game at the level's start from the table at `0x8C1B9638`) are
only read; the test's three are copied for each run to `0x8C173700` (far,
near, middle) and put back, as the test's literals (`0x8C08B668`,
`0x8C08B678`, `0x8C08B67C`) point there, and the drawing's three of the
fade (`0x8C08A4A4`, `0x8C08A4AC`, `0x8C08A4B0`, `0x8C08A788`,
`0x8C08A794`, `0x8C08A798`) to the doubled (+16, +20, +24; the factor
2 at +12). So the pedestrians appear at 600, and fade in over 340 to 600
(the blob, the plainer drawing, within 40 and past 340), as the
blocks do. With Widescreen the second run is also its wider cone
(`lodw`'s flag, 1 then 0). This is on with "twice as far" (and "twice as
far and no LOD"), not with "no LOD" alone. Measured (the first runs of
the walks of `ev.sh`, a picture counted an appearing walker where none
had been within 60 of it in the last three pictures, in view, with its
camera depth over 100): the first street 164 appearings at a median
depth of 314 before and 66 at 604 after; the second Tag street 233 at
325 before and 3 after; the game's memory is word for word the
option off's but for the graphics library's matrix stack.

**The fade tests (police cars, riot police, rivals, Onishima, the
tank).** Two routines of the game's (`0x8C06DCF0`: a distance where the
fade begins and a limit; `0x8C06DD7C`: a nearer distance too) run the cone
test `0x8C0C9D50` and return a class: 0 out of view, 1 near, 2 middle, 3
fading out to the limit. Eighteen drawings ask them, each by one literal
of its own (no branch goes to them). All do the same with the answer: on
0 they set "out of view" in the object's flags, or its parent's, and
return (an object told to go, flag 0x10, then ends itself: 0x20); on any
other they clear it and draw. The logic reads that flag: with the test
simply widened, 684 words of the heap differed in state 26.

`fade` (`0x8C1735A4`, 86 words; its entries, one for each drawing, at
`0x8C173720` and its variables at `0x8C1737A0`) is put in place of the test
in seven of the drawings. It asks the cone for the game's own limit first.
In view, the class is the game's: nearer than its fade the game's test is
run as it is; past that with the fade moved out, from twice its distance to
twice the limit (and up to there from the object's own depth: solid). Out
by twice the limit too: 0. Between the two the drawing is called again
from its start, its test this time the moved fade, and when it is back 0 is
returned to the first call, which then does all the game does for an
object out of view. So the flag, and whatever hangs on it, is the game's
own, and so are the models: the near ones, a car's lights and a figure's
outline as far as the game has them, the plain one from there to twice the
limit (1200; 1600 the tank, 800 a rival). With Widescreen the sides are
the picture's in the second test (below, "Sides"); with a shape alone,
"no LOD" or this option off, the distances are the game's. What a drawing
run again would keep, or move on, is seen to:

* the marker over a head (`0x8C06E074`) steps its animation (+0x110 of
  the parent) each time it is drawn: in the second drawing it steps a copy;
* Onishima's drawing keeps the model of his class (+0xF8): it is put back
  after the second drawing, as is the time of the animations
  (`0x8C2F6834`);
* a police car's two lights (`0x8C0D97C0`), drawn when it is near for
  another object to draw, are not lit by the second drawing (lit, the heap
  is another): beyond the 4:3 sides a car near has its red lamp but not
  their glare.

An object with the flag 0x100 (done with) is not drawn again: the drawing
in view would end it. On with "twice as far", like the walkers. (A first
form doubled every class's distance. It drew the near models farther, but
a car's lights then changed the heap, and had to be held back.)

| drawing | what (from pictures with and without it) | limit | the option |
|---|---|---|---|
| `0x8C0933AC` | the police's cars (states 9, 25, 26) and grey buses (the first street's police): "the enemy cars" | 600 | twice |
| `0x8C0778B4` | the riot police | 600 | twice |
| `0x8C0DFA7C` | a rival on skates | 400 | twice |
| `0x8C085E5C` | Onishima | 600 | twice |
| `0x8C0A1CA0`, `0x8C0A01F4` | the tank and its gunner (state 25) | 800 | twice |
| `0x8C0A20FC` | an object with the tank's data and model, seen far off (states 9, 25, 26) | 800 | twice |
| `0x8C07D1F4`, `0x8C07FD8C`, `0x8C083698`, `0x8C094BF4`, `0x8C09C2D0`, `0x8C0ACF98`, `0x8C0FD4E4`, `0x8C07BCD8`, `0x8C092FB4`, `0x8C099ED4`, `0x8C0F9814` | not known: no state reaches them | | left: nothing to prove them by |

Read, of those left: `0x8C0FD4E4` also moves an array of places on
(+0xD8 on) in every call, and `0x8C09C2D0` draws a second part even on 0, so
those two could not be called twice as they are.

The other traffic is not drawn through these: Shibuya-cho's buses
(`0x8C09146C`, `0x8C091F64`) are cut by circle A alone and are there from
the level's start. With the option off it brought them into view 20 times
(seven walks, at 420 to 750); at 2x never.

Measured: 26 walks of 3000 frames (15 states that reach the drawings, the
stick ahead, back, aside and changing), main memory compared at 1000, 2000
and 2998 against the same run without `fade`: the variables and the heap
word for word the same, all 78 times, and with the whole option at 120 and
at 32:9. The tank and its gunner were never between the two limits, so
their distances (and Onishima's and the rival's) were also made small in
both runs. In that, and with the option at "2x + no LOD", state 25 parts
from the option off's at frame 124: by when the drawing ends, not by what
it writes. A loop of 1500 turns put at the police cars' test, with nothing
else changed, gives the same count of words at frames 124, 500 and 1000
(7, 2,909 and 158,045).

Coming into the middle of the view undrawn in the three pictures before
(22 walks, 1800 frames, 2x before and after, the same input):

| | before | after |
|---|---|---|
| police cars and buses | 19, at a median of 598 | 4, all at two cuts of the camera |
| riot police | 6, at one cut of the camera | the same 6 |
| a rival | 3, at 399 | 2, at 775 and 781 |
| Onishima | 3, at 599 | 0 |
| the tank's data, far off | 1, at 800 | 0 |

The graphics library's buffer never filled (at most 961,088 bytes of
1,000,128 before, 904,128 after, in state 9) and every step came as before.
The title's own plays (24000 frames, 12,086 pictures) are the same vertex
for vertex. Where the buffer is short, the blocks the option adds are as
many on the whole: over 3000 frames of states 9, 25 and 26, 15.6 to 20.8
blocks a picture before, 16.2 to 20.8 after. They are not the same ones in
every picture: in 24 pictures of 900 of state 9's walk there were fewer.

What is made by the game's logic at a radius: the objects the game
makes in its steps (`0x8C0E6810`, `0x8C047BE8` and the like: the
spawns in the task table `0x8C2E7114`) are made at 1,600 to 2,500 from
the camera, farther than any drawing's cut, so they exist before they
can be seen, and nothing in the logic's radius is what makes any of them
pop into view; they are cut only by their drawings' (circles, the
cone), which the option widens.

**Models picked by distance (cars and the like).** The three drawings
that pick an object's near or far model by the distance (`0x8C091FA6`
300, `0x8C0F875E` 500, `0x8C0FC7F6` 250, squared) were left because the
pick was thought kept in the object. Two keep it in registers (the
model and the texture list: `0x8C0F8724`, `0x8C0FC7C4`) and the first
keeps its model at +0xA8 (`0x8C091F64`). Where the far model is none the
object is not drawn past the distance, which is also a popping. With
"no LOD" the branch of the two registers' pick (`0x8C0F876A`,
`0x8C0FC802`: `bt` made `bra`, its delay slot a harmless load) goes the
near way always, and the first drawing's two reads of the pick
(`0x8C091FD4`, `0x8C091FF4`) read +0xAC, the near model, a literal the
drawing has, in place of +0xA8, which the game writes as ever. (Texture
lists too: the near pair is taken together.) Measured: the second Tag
street's 14 appearings of the objects of `0x8C09200A` were 2.

**The library's buffer.** The graphics library keeps a frame's opaque
polygons in a buffer of a megabyte (0x8C5E6B40 to 0x8C6DAE00, the next
one's place at 0x8C32EE98). Filled past its end the frame's first
polygons are lost: the street under the player went, and the far city
stayed (state 26 with the lists' lists and Benten-cho's detailed models:
31,489 vertices a picture against the option off's 42,625). So the blocks the option adds
are drawn up to a count kept from picture to picture, and while the
buffer has room (the variables at 0x8C172800: the count at +0, the last
picture's block and blocks at +16 to +24, a count of the times the buffer
was short at +32, the block being drawn at +44, and +60 1 while the
count is held for want of room):

* the blocks the option adds, after the camera's block and its list:
  the blocks the lists of its list name; then every block of the level
  near the camera (its place reaching into a circle ahead as the option
  has them, or it put something in the buffer when last drawn so); then
  the blocks the lists of those near blocks name (what the game draws
  with the camera there);
* a block's place: the least and most x and z of its objects as the
  circles' tests saw them while the block was drawn (forgotten when the
  level's table moves). A block no test has seen is drawn only when a
  list names it (a block can have parts no circle tests, drawn however
  far);
* a block the option adds stands with its surroundings: every block its
  list names loaded (the level's own test of a block's part, which its
  drawing of a block starts with), and its lowest object (as the circles'
  tests saw it) not 200 above the level the camera is at (the camera's
  y, or the lowest point of its block or its list where higher). From
  state 50's highway the lists of the near blocks brought in Shibuya-cho's
  elevated road (blocks 54, 56, 58: 300 above the highway, its supports
  blocks of a part not loaded from there), hanging in the sky; with the
  camera in block 44 the lists' lists did the same (the third version
  too). `tools/patch/jgr_float.py` counts what the option draws over the
  option off's sky with that sky right below it: 23,071 pixels over 30
  pictures of state 50's walk before, 138 now (buildings beside sky);
* the spare: 64 KB and twice what the pictures put in the buffer after
  the blocks (measured from the library's sizes of its last four opaque
  lists, 0x8C32DC0C, against where the last picture's blocks left off),
  at most half the buffer; a quarter while nothing is measured;
* before a block, without the spare and the most a block took of late
  left, no more blocks, and the count is the blocks counted so far, at
  once (the buffer never overfills); a near block that put nothing in
  the buffer is not counted;
* with the count reached, once a game step, room for more is when the
  buffer has that left; two steps in a row with room, one more block;
* the camera in another block than the last picture's: the count let go,
  the room alone deciding.

The first version drew extra blocks while a quarter was left, picture by
picture: a far block came and went as the buffer's use crossed that
(state 26 walked, 900 pictures: seven pictures whose vertices jumped by
2,000 and came back the next picture; one with the count). The second
grew the count only with room for twice the most an extra block had
ever taken, eight steps in a row, and kept it across blocks: after one
dense street it stayed low for good, and on Shibuya-cho's elevated
highway (a state of the maintainer's, the count at 3 of 9) a row of
tall buildings at its far end came and went as the camera passed from
block 36 to 37 and on (the blocks the count let in were the first three
the new block's lists named). Walked ahead from there, 1,200 frames:
5 blocks left out and drawn again (fe65bf8d), 0 with the third.

The third (3e262080) kept a quarter of the buffer spare. On the
highway again (the maintainer's states 50 and 51: Shibuya-cho, the
camera in block 48, whose lists' lists name 13 blocks) the count stood
at 9 and could not grow: after nine extra blocks 252 KB were left, and
growing wanted a quarter and the dearest block of late (68 KB). The
tenth, block 55 (18 KB a picture: the building at the highway's far
end), stayed out until the camera came into another block; 51 and 52
put nothing in the buffer. What a picture draws after the blocks there
is 14 KB; in the other states 2 KB (Benten-cho, dark) to 22 KB (state
42), and 101 KB in state 21 (Benten-cho's opening, its figures); so the
spare is now measured. And the lists do not name every block within
reach: walking on from state 50, blocks 58 and 59 (1,600 to 2,000 units
ahead, in view) were drawn only when the camera came into block 44,
whose lists name them; so blocks are now also drawn by where they are,
and the lists of the blocks near the camera are drawn too.
The option off draws block 55 in neither state: it is not in block 48's
list.

State 26 draws 86,000 vertices a picture, the street there, and where
the buffer is short there the blocks left out are counted apart. At
120, the least a picture left of the buffer (1,800 frames each, standing
and walking): state 26 107 KB (f951518a: 121 KB), state 42 129 KB (152
KB), state 25 80 KB (285 KB), state 50 143 KB (237 KB). A block
of a part of the level that is not loaded is left out by the level's
own drawing of a block.

**Measured** (the states at 120 with Code Optimizations, a picture after
five frames; pixels of 307,200 that change against the option off):

| scene | 2x | 2x + no LOD | no LOD | vertices a picture, off / 2x / 2x + no LOD / no LOD |
|---|---|---|---|---|
| the title's play | 505 | 4,325 | 3,838 | |
| Gum's second run | 2,519 | 34,062 | 31,938 | |
| Tab's third run | 1,263 | 26,851 | 25,927 | |
| Kogane-cho's title play | 0 | 0 | 0 | 27,970 / 30,375 / 31,909 / 28,110 |
| state 20 (a wall, up close) | 0 | 0 | 0 | 16,757 / 28,038 / 30,229 / 16,757 |
| state 21 (Benten-cho's opening) | 0 | 3,812 | 3,812 | |
| state 25 | 86 | 1,442 | 1,356 | |
| state 26 | 4,452 | 8,654 | 3,523 | 42,625 / 70,713 / 79,843 / 48,318 |
| state 28 (a ledge) | 0 | 0 | 0 | 32,656 / 34,335 / 40,574 / 38,609 |
| state 30 | 1,915 | 6,150 | 5,499 | |
| state 40 (the railway) | 20,027 | 18,879 | 0 | |
| state 41 | 856 | 1,463 | 1,259 | |
| state 42 | 0 | 5,954 | 5,954 | 57,187 / 77,188 / 84,708 / 63,451 |
| state 43 | 0 | 2,112 | 2,112 | |
| state 4 (the character select) | 0 | 0 | 0 | 23,463 at each: no city |
| state 9 (Benten-cho, dark) | 0 | 0 | 0 | 12,980 / 16,021 / 16,361 / 12,980 |

Where no pixel changes more is drawn behind what is near (more
vertices), or there is no city.

State 40: the camera is in Benten-cho's block 35, whose list names 2, 3,
4, 5 and 36; the buildings beyond the railway's wall are blocks 10, 11
and 13, which block 36's list names (state 41 is in 36). With the
option they are drawn in state 40 (20,027 pixels).

State 42 to 43: what changed model was Benten-cho's lists' detailed
models (its table of a distance a block, 0x8C17FAC8), which the first
version did not know.

**Model changes while walking** (`tools/patch/jgr_models.py`). The game
is made to log every model its library draws (`HEADLESS_POKE`: the
literal its two entries, 0x8C234FC6 and 0x8C235A5E, call first is sent
to a few instructions at 0x8C171000 that note the step, the model and
where the model is, then go on; `HEADLESS_LOG` prints the log after
each frame). With the view (0x8C35ABC0) that is where in the city. An
object (models within 8 units) drawn with a wholly other set of models
from one step's picture to the next, at a place it keeps, whose models
do not come back within 30 pictures and which are still there in the next
picture (one going out of range is not a change), is a model change; a place that
changes more than twice is animated. From the block record above and the
level's lists (a dump of main memory in the run), a block left out while
the camera's block's list or its lists' lists name it, and drawn again
within 120 frames, named all the while, is counted too (but where the
buffer was short or the count held for want of room). And, whatever the
lists name, by where things are: the log notes with each model the block
being drawn (the option's +44), which gives each block's place (its
models'); a block not drawn while one of its models is inside the view
(37.5 degrees either side, as the game's own tests of the view's sides
have it, three quarters of that up and down) within twice the distance
of the farthest model the camera's block and its list draw (what the
option off draws), and drawn later, having stayed so all the while, is
counted (apart where the buffer was short or the count held in the
while; the first picture from a state is not judged). The real core,
held ahead for 1,800 frames (900 pictures):

| state | OFF | 2x + no LOD (74caeef) | 2x + no LOD |
|---|---|---|---|
| 42 (Benten-cho) | 17 | 0 | 0, 0 taken away |
| 40 (the railway) | 13 | 0 | 0, 0 |
| 26 | 30 | | 0, 0 |
| the title's play | 104 | 0 | 0, 0 |
| Gum's second run | 52 | 0 | 0, 0 |
| Tab's third run | 42 | | 0, 0 |
| 28 | 8 | 0 | 0, 0 |
| 30 | 13 | | 0, 0 |
| Kogane-cho's title play | 159 | | 20 |
| 50 (Shibuya-cho's elevated highway) | | | 0, 0, 0 near and drawn later |
| 51 | | | 0, 0, 0 |

74caeef keeps no record of the blocks it draws, so `jgr_disc.sh` fails
it; f951518a notes no block with its models, and fails it too. Its
blocks drawn, judged by the places and views of this version's walk
from state 50 (the same walk: the option writes nothing of the game's):
5 blocks near and in view left out and drawn later, block 55 among them
(frame 3 to 319), and 57, 49, 58 and 59, which the lists named only from
other blocks. Every walk in the table (and 26, 40, 42 with their
shortages counted apart): 0 at "2x draw distance + no LOD pop-in". The 20 in Kogane-cho are shortages of the buffer, counted apart. (Numbers of
the first measure, in the interpreter, were of its slow pictures; these
are the real core's.)

**The SH4's work** (the interpreter's instructions a picture, the
driver's waits left out): state 26 +38 % (2x), +49 % (2x + no LOD);
state 42 +22 %, +26 %; state 40 +35 %, +63 %; the title's play +5 %,
+8 %. The pace holds: 300 steps in ten seconds walking in states 26, 40
and 42 with the option off and at 2x + no LOD, FPS Unlock off (with and
without Code Optimizations) and 120. FPS Unlock's SH4 speeds are left
as they are.

**The game is the game.** From each of the 13 states, walking 300
frames at the option off and at 120, then a turn with it off: the
game's variables and heap are the option off's, word for word, in all
26. (The first try left the objects' picked models in: three words of
Shibuya-cho's objects differed, 0x8C091FC4; those distances are left.)

`jgr_test.c` holds the tables and runs the option's code by its
instructions: the circles against the circle they stand for, circle C
the game's own when called from the logic, and a level's loop drawing
the block, its list and the lists' lists each once, only the first when
the library's buffer is nearly full, and from then on no extra block,
picture after picture, until eight game steps in a row had room for one
more; Kogane-cho's two wrappers run (the detailed pair where the object
has one, the game's own pick where not, the object never written).
`jgr_models.py selftest` (in `jgr_run.sh`) holds what a model change is.
`jgr_disc.sh` holds the pace,
more vertices, the game the option off's, a state saved with it on
loaded off, run-ahead, no texture missing in the pictures of the title's
play, the character select and `PDC_JGR_SCENES`, with `PDC_JGR_AREA`
(state 40) the buildings beyond the wall drawn, and walking the title's
play, `PDC_JGR_AREA` and `PDC_JGR_WALKS` no model change and no extra
block taken away and back.

## Widescreen

Option `reicast_patch_jgr_widescreen`: OFF, `16:9`, `21:9`, `32:9`. The
manager's fourth table (`wide()`), written as the others are (at every
vertical blank once `ready()` finds the game's program, the game's own
words at OFF, at once when a state is loaded); the title has no
`wide_ready()` of its own. With a shape the core draws the game's own
projection that much wider (Soulcalibur's way, `docs/patch-sc.md`:
853, 1120 and 1707 pixels at 1x, the aspect told at load, no Widescreen
Hack option needed), so the 3D is right and the 2D stays 4:3 in the
middle. No variable of the game's is written: a state holds the option
off's game, and run-ahead and states are as with it off. It goes with
FPS Unlock at every rate, Code Optimizations and Graphics Enhancements.

**Sides.** No block, backdrop or street is missing at 16:9, 21:9 or 32:9;
where the game has nothing there, nothing is drawn. What keeps in the game
that it was out of view is drawn at the sides by a second drawing, the
game's own 4:3 answer still the one it keeps, at every setting of Graphics
Enhancements (off and "no LOD" at the game's distances):

* the seven drawings with a fade that the states reach (police cars and
  buses, the riot police, rivals, Onishima, the tank, its gunner): "The
  fade tests", above. Their cone is 45 degrees either side, wider than 4:3
  (37.5) and a little less than 16:9 (45.6), so at 16:9 they were cut in a
  strip at the edge, at 21:9 (53.3) and 32:9 (63.9) in much of the sides.
  The game's own test is asked with Widescreen's flag set, the second with
  it clear: a call from the option's own code, past the map's end, is
  widened;
* Benten-cho's signs on the pavement (methods `0x8C0586D0`, `0x8C05A9E0`),
  cut at the 4:3 edge. Their update, in the logic's pass, tests circle C
  and the sides, and only for a sign in view finds where it stands (+0x2C),
  sets its drawing (+0x14) and lets it be run into. `sign` (`0x8C171800`,
  105 words) notes the signs tested in a step (up to 64, 13 in the states),
  and after the drawing's list (`0x8C0B305C`) draws those left out which
  the drawing's circle and the picture's sides have in view: the update run
  again from a unit matrix, its tests passed and nothing to run into, the
  sign drawn as the list draws one, its words put back. So they are drawn
  as far as circle C at "2x" too. A sign beyond the 4:3 sides still is not
  run into: that is the game's.
* the neon tower of Benten-cho's square (`0x8C09609C`) keeps nothing: its
  call is in the map.

Pedestrians were right already (`0x8C08B632` is in the map, and their bit
the game's), and so are the city's own objects.

At the 4:3 sides the game also does the rest of what it does out of view:
an object told to go (0x10) goes at once, and a car done with (0x100) is
let back, in sight of a wide picture. Neither happened in the walks: every
object that vanished in the picture before stays.

An object's middle in the wide picture beyond the 4:3 one, all seven
drawings, 22 walks:

| | pictures of them | not drawn before | after |
|---|---|---|---|
| 16:9, Graphics Enhancements off, 1800 frames | 6205 | 42 | 0 |
| 16:9, 2x, 1200 frames | 5917 | 54 | 0 |
| 21:9, off, 1200 frames | 9436 | 2777 | 0 |
| 32:9, 2x, 1200 frames | 13623 | 6322 | 0 |

The signs, nine walks of 1200 frames in Benten-cho: 1365 times one the game
left out had its middle in the picture at 16:9 (off and at 2x), 8138 at
32:9; none after.

Memory, against the core before at the same settings: 26 walks of 1500
frames at each of the three shapes with Graphics Enhancements off, at 2x and
at "2x + no LOD", three dumps a walk (702 comparisons), and eight walks at
120: the variables and the heap are word for word the same but for words of
the frame's time (`0x8C2FAC44`, `0x8C48BA30`), two dumps taken in the
middle of a picture (the same words once the turn is over), and two walks
which part by when the drawing ends: state 25 (above) and state 50, where a
loop put in the drawing of the core before, and nothing else, gives the same
counts of words (86,911 at frame 499 at 21:9, 163,589 at 1498 at 32:9).
The polygon buffer held at most 913,568 of 1,000,128 bytes, as before (five
walks at 16:9 and 32:9, "2x + no LOD"), and no step was lost.

Not reached by any state, and left the game's: 11 drawings with a fade and
the 26 other calls of the sides' and cone's tests the program has outside
the map. `0x8C0D85D6`, reached, starts and stops something by what is in
view (`0x8C049D70`): left.

**What the game leaves out past 4:3.** Found with the hack alone at
16:9: whatever stayed black at the sides with it and not with every
limit below at 1e6 (a build made for it), in every city, turning; then
each place read.

| where | what it does | widened |
|---|---|---|
| `0x8C0C32CC`, `0x8C0C3344`, `0x8C0C33BC` (sides at `0x8C2E2D90`, `0x8C2E2D64`, `0x8C2E2D38`) | the view's sides on the ground: two edges from a point behind the camera, 37.5 degrees either side; the city's objects outside are not drawn | the edges k times wider in tangent (k the shape's width in 4:3's: 4/3, 7/4, 8/3): with a and b the point's sides of the two edges, visible when (a + b) + (a - b)/k and (a + b) - (a - b)/k are both below 0 |
| `0x8C0C9D50`, `0x8C0C9DD0` | the model library's cone a node is drawn in (the far its caller gives) | the node's x in view taken 1/k as far across |
| Graphics Enhancements' circles (`0x8C172E00` to `0x8C172E08`) | the circles ahead an object or block is drawn in | an object's place across the circle's axis taken 1/k as far (and 1/2 along it at 2x), the blocks near the camera found k (2k) as far |

**Only the drawing's calls.** The game's drawing is not only drawing:
some of it keeps what it saw, and its logic asks the same tests for
itself. Every call of the five tests was logged (where it returns to)
in the states below, and each widened alone, the state then run for
ten seconds with the stick held, a turn with the option off and its
variables and heap compared word for word with the option off's own.
What is widened is a list of 41 calls (a bit each in a map of the
program's first MiB at `0x8C110000`, the table's words); every other
call, and every call while the logic runs (the logic's first call and
the drawing's, both of a timer's read at `0x8C28A9B6`, made to set and
clear a flag), gets the game's own test. Left as the game's:

* the logic's calls (Benten-cho's signs, `0x8C058B4A`, `0x8C05AD82`,
  drawn by the option: "Sides", above; and the drawing of Kogane-cho's
  objects run in the logic's pass);
* the calls of `0x8C06DCF0` and `0x8C06DD7C` (a level of detail with a
  fade, asked by 18 kinds of object's drawing): widened, theirs puts things
  in the heap (state 40: 49 words, state 26: 684). Seven are drawn at the
  sides by a second drawing ("Sides");
* the labels drawn by the sprite text at `0x8C0C0FB0`, whose test of a
  point on the screen (`0x8C0C1B5C`, -24 to 640 across) decides which
  sprites go in a list in the game's variables (`0x8C2F6838`): what it
  labels on the screen, and the arrows at a screen edge, stay within
  the 4:3 picture, as the game's 4:3 view decides what is off screen.

Two kinds of drawing are widened with what they keep put as the game's:

* the walkers (`0x8C08A2C0`, `0x8C08A62C`): their test (`0x8C08B608`,
  through the cone `0x8C0C9D50`) is run twice, the game's own and then
  widened, and the walker drawn by the second; the bit the drawing
  keeps in the walker (+0x98, bit 0, out of view, which its logic
  reads) is set by the first (the drawing's `shlr r2 / shll r2` made
  `and r1,r2 / or r3,r2`);
* two kinds of object (`0x8C09146C`, `0x8C091F64`; Shibuya-cho's buses
  among them), whose drawing keeps the model it picks by distance at
  +0xA8: run whole, then +0xA8 put back where the game's own circle A
  and side test find the object out of view.

**2D that fills the screen.** The game's 2D is drawn in 0..640, so it
stays 4:3 in the middle: the bars, the points, the timer, the graffiti
arrows and prompts, the garage's menus and map, the tag design, the
character select's figures and names. What is meant to cover the
screen is drawn by the graphics library's polygon of plain colours
(`0x8C2727FC`, njDrawPolygon's way: an array of x, y, z, colour): the
fades (`0x8C0210B8`, `0x8C0F31CE`), the film-like scenes' black bars
(`0x8C026F68`), the bands at the top and bottom of the garage and the
character select. Its copy of the vertices to the store queue
(`0x8C272844`) is sent to the option's (three words), which, where
every x of the polygon is 0 or 640, writes them a unit past the
picture's sides (-107.67 and 747.67 at 16:9, -241 and 881, -534.33 and
1174.33): a fade, a letterbox and a band fill the picture, and every
other polygon is copied as the game has it. The arrays are the game's,
on its stack, and are not written. Left 4:3 (pillarboxed black at the
sides, as with the hack): the title's logo screen and what is drawn as
a 4:3 picture.

**The code** is at `0x8C173000`, 239 words, in the memory Graphics
Enhancements' is in (zero in every state): the side test, the two node
tests, the fill, the walkers' and the models' wrappers and the pass
flag's two calls; at `0x8C173400` 1/k and the fills' left and right
(the table's), at `0x8C173410` and `0x8C173414` the walkers' flag and
the pass flag (the code's own). The sites jump to it (three or four
words each); single words: the logic's and the drawing's first calls. (The walkers'
two calls and their bit's two places are Graphics Enhancements' to
write, at each shape: Widescreen's here, or with the circles farther
its own code, next to the circles' above.)

**Measured.** Holes: the pixels near black (each channel below 12) at
the sides of the picture (outside its 4:3 middle) that are not near
black with every limit at 1e6 (the tests' 1/k at 0, every call widened,
Graphics Enhancements' circles taking everything), four pictures a
state (20, 60, 100 and 140 frames on, the stick held up and left),
Graphics Enhancements off:

| state | 16:9 | 21:9 | 32:9 |
|---|---|---|---|
| 25, 26, 28, 30, 40, 41, 42, 43, Kogane-cho's play | 0 | 0 | 0, but 26: 47 |
| the title's play (Shibuya-cho) | 0 | 0 | 3 |
| Gum's second run | 0 | 4 | 78 |

of 102,240, 230,400 and 512,160 side pixels a picture (before the police
cars were drawn at the sides: state 26's is one). What is left: in the
title's play and Gum's run the bollards and bicycles at the far right, which the game does not draw that far away
even straight ahead (with Graphics Enhancements' circle test made a
test of the distance alone they are still out: past the game's own
reach for them, which the 1e6 build lifts in the middle too).

The cost (Code Optimizations, the interpreter counting the SH4's
instructions, frames 10 to 130) and the pace (steps in ten seconds,
the stick held), and the vertices a picture (the dynarec, ten seconds):

| state | off | 16:9 | 21:9 | 32:9 |
|---|---|---|---|---|
| title's play: instructions a step | 2,864,476 | 3,259,219 | 3,310,974 | 3,493,598 |
| state 42 | 4,002,916 | 4,489,722 | 4,029,146 | 4,043,428 |
| state 40 | 1,531,658 | 1,543,532 | 1,543,532 | 1,556,417 |
| title's play: vertices a picture (off; 120) | 45,814; 45,791 | 48,811; 48,809 | 51,920; 51,917 | 56,263; 56,251 |
| state 42 | 56,495; 56,456 | 57,639; 57,600 | 57,859; 57,820 | 58,269; 58,230 |

The pace was 300 steps in ten seconds (state 42: 301) at every shape,
with the option off, at 120, and at 120 with Graphics Enhancements at
"2x draw distance + no LOD pop-in" and Code Optimizations, in two
states of the title's play and states 26 and 42.

**Tested.** `jgr_test.c`: the tables at each shape (the game's words at
OFF, a jump to the code at each site on, 1/k; the map's bits for calls
of the list and none for the logic's or the ones left as the game's),
the fill run by its instructions (a band of 0 and 640 across comes out
at the picture's sides at 32:9, a polygon of other x as it was, the
vertices' y, z and commands as the game's), Graphics Enhancements'
circles at the shape, and no `wide_ready`. `visible_run.sh`: the
option shown for this disc alone, and the picture told 853x480,
1120x480 and 1707x480 at the shapes (2240x960 at 21:9 and 2x).
`jgr_disc.sh`: the pace at 32:9, alone and at 120 with Graphics
Enhancements and Code Optimizations; more vertices a picture at each
wider shape, off and at 120; the game the option off's after ten
seconds in the title's play (at 32:9 with Graphics Enhancements, off
and at 120) and from every state given (the character select, the
scenes, the railway and the walks, held up and left); a state saved
with it on at 120 loaded off; run-ahead the plain run's; and, with
EGL, every shape's picture of the scenes its width, no texture missing
and its sides no darker than its middle but by a twentieth.

## Expansion RAM Enhancements

Option `reicast_patch_jgr_xram`: OFF (default) / ON. Read when the
content starts.

### The machine

ON makes the Dreamcast a NAOMI 1 in what the core models of it, with
the Dreamcast's own GD-ROM drive:

| | Dreamcast | ON (NAOMI 1) |
|---|---|---|
| main RAM | 16 MB (0x0C000000, mirrored 4 times in area 3) | 32 MB (mirrored twice) |
| video RAM | 8 MB | 16 MB |
| sound RAM | 2 MB | 8 MB |
| PowerVR2 drawing time (render-done interrupt) | 450,000 + 100 cycles a 32-byte TA block, at most 1,500,000 (7.5 ms) | half of that |
| SH4 | 200 MHz | 200 MHz (the NAOMI's is the same) |
| GD-ROM | stock | stock: same timing, no seek or transfer change |

The sizes are the core's own NAOMI ones (`dc_prepare_system()`); the
address map, its mirrors, the recompilers' fast memory, the fpcb table
(sized for `RAM_SIZE_MAX`), the texture cache, the VRAM page locks and
every renderer were already sized by `RAM_SIZE`/`VRAM_SIZE`/`ARAM_SIZE`
for the NAOMI, and are used as they are. The disc's IP.BIN is read
from the image before the machine is made (`DiscPeekIp()`), so only
this disc, with the option on, gets it.

The drawing time: Sega Retro's NAOMI 2 page says NAOMI's PowerVR2
revision "had twice the rendering performance of the Dreamcast, as
NAOMI revision has dual ISP cores", and its NAOMI page that NAOMI's
VRAM runs at 125 MHz against the Dreamcast's 100 MHz. The core models
the chip's drawing only as the delay before the render-done interrupt
(`SetREP()`, the same for the Dreamcast and the NAOMI 1 until now):
it is halved. The VRAM clock has nothing in the core to act on: CH2
DMA and PVR DMA are done at once, and no SH4 access to VRAM or the
Holly bus is charged time. The core's NAOMI 1 games are not changed.

Measured, the game unpatched on that machine (the option's table
taken out): power-on to 70 s of the title's play, main RAM's first
16 MB identical byte for byte to the Dreamcast's (the clock pinned),
the upper 16 MB never written, video RAM's first 8 MB identical and
its upper 8 MB never written, the sound identical. The game reads no
address of a mirror.

### States

Since V32 a state carries its machine's three memory sizes ahead of
everything laid out by them; a state of another machine is refused
before any of it is put in place, with a log_cb message saying both
machines' memory. (Before, a state with another size was found out only
after its video and main memory had been read into the machine.)
A Dreamcast state without the option (V32, or any older, which were
all a Dreamcast's 16/8/2 MB) loads on the machine with it: each memory
in the start, the rest zero, the recompilers' code and the textures
made again. On the smaller machine the rest was a mirror the game
never used. A state of the machine with the option, loaded with it
off, is refused: what is in the upper memory cannot be put anywhere.
Measured: state 26 loaded with the option on and off, 1,200 frames,
the game's 16 MB the same but for the option's words; sound the same.
Run-ahead (`HEADLESS_AHEAD`, every frame's state compared) holds with
the option on, with Graphics Enhancements, at 120.

### What the game does with memory, idea by idea

The memory: the game fills its 16 MB (its program and data to
0x8C2B9000, variables, its heap 0x8C35C000 to 0x8C5E0000, the
graphics library's polygons at 0x8C5E6B40 to 0x8C7DA000, a city's
data to the top), and uses about half of its video memory (3.5 to
3.9 MB of the 64-bit area non-zero, in the title's play and state 26).

* **The library's polygon buffer: built.** The game's init
  (0x8C0141C8) asks the graphics library (njInitVertexBuffer,
  0x8C27C5F6) for 250,000 words of opaque polygons, 150,000 of opaque
  modifiers, the translucent sent straight to the TA, 100,000 of
  translucent modifiers and 50,000 of punch-through, which it allocates
  (2,200,624 bytes). Graphics Enhancements draws its extra blocks only
  while the opaque list (1 MB) has room. The call is sent to `xram_vb`
  (0x8C170000, 24 words in memory the game never uses): it makes the
  library's own allocation as the init would (kept: the heap is the
  game's, measured word for word), gives the library a buffer at
  0xAD000000 through the two words njSetVertexBuffer sets (0x8C2AD498,
  0x8C2AD49C: 8 MB) and asks for 1,000,000 words of opaque polygons
  (4 MB), 400,000 of each list of modifiers and 200,000 of
  punch-through (the library writes past a list's end; a city's
  sections, below, draw more of each); the translucent as the game
  asked. (The first version gave it 5 MB and the other lists as the game
  asked: a state of it keeps that.) The init runs once, at power-on,
  about 160 vertical blanks after the program is loaded (frame 803;
  the table is in from frame 732); the room is not changed while the
  game runs (re-pointing the library mid-game, by its 58 words that
  depend on the buffer, drew nothing: its kmSetSystemConfiguration has
  more). So a Dreamcast state loaded on the machine keeps its 1 MB
  until the content is started again.
  Measured, power-on through the title's play to frame 24,000 with
  Graphics Enhancements (2x + no LOD), without and with
  (`jgr_disc.sh`, the clock pinned): the option's count of times the
  buffer was short 64 and 0; 196 pictures with more vertices (up to
  42,046 more: the blocks held back, drawn), none with fewer. (A lab
  run, frames 4,000 to 24,000: the count held for want of room 144
  frames and 0; the most of the opaque list used 880 KB and 927 KB.)
  The game's words the same.
  The maintainer's states 26, 42, 25, 50 (where the doc above found the
  buffer short) are Dreamcast states: they load, with the 1 MB buffer.
* **The drawing time: built (the machine).** The library keeps the
  time it measured its last picture to take (0x8C32DD88): 5,862 of its
  units in the title's play and with Graphics Enhancements, 2,932 with
  the option. The game is paced by the vertical blank and never waited
  on the PowerVR: 300 steps in ten seconds either way, at OFF and at 120
  with Graphics Enhancements; its variables and heap are the same.
* **Full-level pre-caching, no mid-level loads: built for the
  textures (a city's sections, below).** The city, its collision and
  its objects are resident from the level's load; the textures of three
  cities' parts are swapped as the player goes (the maintainer's states
  80 and 81: Benten-cho's railway, the buildings beyond the wall popping
  in). The rest of the walks counted read the music alone.
* **Loads the game made before: built (the disc cache, below).** A
  stage started from the garage map reads 4,776 sectors (STAGE3.AFS
  1,463, its textures 938 + 505, PLAYER.AFS 489, the sound effects 363,
  U_GAME.AFS 200, ENEMY.AFS 163); going back to the garage reads
  U_GARAGE.AFS (2,499) and more again; and a stage plays with a few
  small reads of ENEMY.AFS and the sound effects.
* **Resident music and sound effects: built as far as it fits (the
  disc cache).** The music is ADX streamed and decoded by the SH4; no
  bank is swapped during play (the only reads are the music). The sound
  effects' bank is loaded once a stage, and kept. The sound driver (MANATEE.DRV) keeps to its 2 MB; with 8 MB
  it runs and sounds as before (measured), and nothing it does is short
  of room.
* **Bigger entity pools: not built, on purpose.** More passers-by,
  police or cars change the game (its difficulty, its police chases).
* **Bigger replay/demo buffers: does not apply.** A replay is a trick's
  blocks, an index a step (Replay above); nothing in it is short.
* **Texture residency in 16 MB of VRAM: built (a city's sections,
  below).** Half of the 8 MB is used; what changes during play is a
  section's textures.

### The disc cache

The game reads the disc only through the BIOS's GD-ROM calls, each by a
wrapper (0x8C282808 gdGdcReqCmd, 0x8C28281C gdGdcGetCmdStat, which jump
through the vector at 0x8C0000BC), from its file library (0x8C2830FA,
0x8C2831B8): one command a file's piece, 0x11 (DMA read: first sector,
how many, where to), its id polled with GetCmdStat until 2 (done; the
status 0, 0, the bytes moved, 0; while it goes 1, and the bytes so far, 1).
Logged through a stage's load: 59 reads, no DMA transfer requests of the
game's own, one G1 DMA end. The cache (`patch_jgr.c`, "the disc's
sectors kept"):

* ReqCmd's wrapper's first instruction is a trap. A read whose sectors
  are all kept is copied to where the game wants it, at once, and the
  game is given an id of the cache's (0x7FFF0000 and up): the drive is
  not used. Any other read goes to the BIOS as the wrapper sends it, the
  place it returns to pushed on the game's stack and the BIOS made to
  return through a second trap (0x8C170060), which notes the BIOS's id
  and the read.
* GetCmdStat's wrapper jumps (its word of the vector's place, 0x8C28282C,
  pointed elsewhere) to 12 words at 0x8C170080 that call the BIOS and go
  on as the wrapper would; when the BIOS says done, a trap there keeps
  the noted read's sectors, as the BIOS left them; an id of the cache's
  is a trap that reports it done (status 0, 0, the bytes, 0; 2) once,
  and no request (0) after. A trap is 100 of the SH4's cycles: on every
  poll, the game's turns in a load came out otherwise (the random
  numbers' seed differed after a first load); with the code, a poll
  costs a few instructions, and a first load is the option off's, word
  for word.
* Which files are music the disc's own directory says: the list of the
  disc's files the core makes when a disc is put in (ISO9660, from the
  image: Fast I/O Enhancements, below, where the walk the title had of
  its own went), copied at the first vertical blank to 0x0D80F000 (the
  .ADX files' runs and the cities' seven archives; no other position is
  taken on trust). A real disc in a drive has no list: nothing of it is
  known to be music, and no unit is found.
* Where (all of it the machine's memory, in a state): the files' ring,
  7,904 sectors (15.4 MB: main memory past the polygons, 0x0D810000 to
  0x0E000000; video memory from 8 MB to the units; sound memory 2 to 6
  MB), the music's ring, 1,024 (sound memory from 6 MB), and the cities'
  units (below, 4.5 MB). Each ring filled in turn, the oldest given up
  first; a read served from the older half of its ring is kept again at
  its head (what the game reads again stays); a read across the ring's
  end, or across entries, is served too. The list at 0x0D800000 (2,048
  entries: first sector, how many, where, a ring's or a unit's; the
  reads at the BIOS; the cache's ids; counts at +240). A state with
  nothing kept (one of the Dreamcast without the memory, converted) has
  an empty cache. The disc does not change: a sector kept is the disc's.
* What does not fit: the music. 231 tracks, 504 MB; one plays at about
  1,450 sectors a minute. A track of up to 2 MB (138 of them: jingles,
  short loops) is read once; a stage's track (2.7 to 8.3 MB) is read
  again each time round. The files a session reads outgrow 15.4 MB in
  time (a stage's archives are 5 to 9 MB, the garage 5.4 MB); the
  oldest not read again go first.
Measured from the maintainer's state 4 (the garage's map, Benten-cho's
first stage next), each part from a state saved where the last ended (the
level's clock set), presses so many frames after it (`jgr_disc.sh`,
`PDC_JGR_GARAGE`):

| | without | with |
|---|---|---|
| the stage from the map (first time) | 453 frames, 4,386 sectors read | 453, 4,849 (the units, once) |
| leaving it for the garage and on to the next stage (Kogane-cho's, first time) | 2,056, 8,319 | 2,036, 8,036 |
| leaving that for the garage and on to the same stage again | 2,058, 8,573 | 1,652, 1,437 (950 of them music) |

Sectors read from the image (the drive's and the core's), each part
from its state to the state of the next; with the option, nothing of a
file the game read before is read again. Play (state 50, Shibuya-cho,
held ahead two minutes): 1,453 sectors a minute without and with, all
of it music (three tracks, none played twice), and with the option, in
the first minute, Shibuya-cho's units and the directory once (798).

The first load is the option off's game word for word. Power-on is not
quite a first load: the game reads some sectors more than once while it
starts (11 reads served before the title), and while it waits for them
it draws the music's order (ten tracks, 0x8C2C2A0C to 0x8C2C2A34, with
its random numbers, 0x8C013A3C): with the cache the title's play has
another order of the music, and the music's place differs by a few
samples. At the same step of the title's play everything else of the
game (its variables, its heap, the allocator's layout) is the option
off's: `jgr_disc.sh` compares the two there (`jgr_words.py
same_loaded`), and, with the cache and the sections taken out (the value
`no_cache`, the tests' own, which no frontend is told of; `no_sections`
takes out the sections alone), the title's play and
Graphics Enhancements' blocks word for word at the same frame, as
before. A build serving the sector after the one asked for fails the
first, one that allocates the library's buffer otherwise fails both.

After a load made sooner the game's words are not the option off's at
the same event: what goes on with time while a load waits (the music's place, the
random numbers the game draws while it waits, the loading screen's
animation) has gone on less. The stage then plays the same; the small
reads during play (ENEMY.AFS, the sound effects) are served too, and
2,000 frames of play from a load with them served differ from the option
off's in one word, the file library's flag of a read under way. Run-ahead
through a load served from the cache holds (every frame's state
compared), and a state saved in it and loaded by a new process runs as
the process that saved it.

Not measured: the music during a load served from the cache (its reads
are the drive's, as ever; nothing is in their way); a stage's reload by
the game's own retry (none in its menus: the pause menu has the garage
and the game).

The maintainer's heavy scenes (26, 42, 25, 50) for the polygon buffer:
not reached with the option on from power-on here (a new game's first
street was reached: Graphics Enhancements is never short of room there,
with or without).

### A city's sections

Shibuya-cho, Kogane-cho and Benten-cho are drawn in parts whose textures
the game swaps in video memory, one section in at a time: the table of
sections (0x8C2C52B8 while 0x8C2C5280 is 1), each a list of units, a
file each of STAGEnTXP_*.AFS (Benten-cho: ZONE1's five, ZONE2's four;
Shibuya-cho: AREA2 to 4, its first section always in; Kogane-cho: AREA1
and AREA3, sections 0, 1 and 3 the same units). The game's loader reads
a unit to 0x8CF00000, puts its textures in video memory and sets the
texture lists' entries; a section's status at 0x8C2C52A0 (2 loaded, 1
loading, 0 not), the units in video memory in the registry at
0x8C2C2A44. A section holds textures alone: the models, collision and
objects are the city's. Its status is read by the drawing's test of a
block's part (five calls: the three cities' blocks, two objects of
Shibuya-cho's) and by the logic (the loader, the swaps, and the wait
when the player's own part is not loaded).

With the option every unit of the three cities has a place of its own in
the top 4.5 MB of video memory (2,193 sectors; a small VQ texture's
codebook copied 2 KB before its indices, as the chip reads it), found
in its archive's table where the disc's directory says the archive is.
A unit is kept once a content session: from the game's own read of it,
or from the files' ring, else read by the core, 16 sectors a vertical
blank, once the game has begun loading its city's sections, never one
the game is loading. The cache serves the game's later loads of it from
there (it is not kept twice). The graphics library's entries for its
textures are made at 0x8D809000 (header 0x8D808800; all in a state). The game's logic is the game's: its status words,
loads, swaps, heap and timing are its own. A section not loaded has its
texture lists' entries set to the kept ones (but those a unit in video
memory has); a load the game begins overwrites them, one it stops gets
them again. The five drawing calls go to traps that answer the city's
test with a kept section as loaded. Where two sections' units give one
entry two textures (Shibuya-cho: 91 entries), the entry is set for a
block of the section drawn and put back at the end of the loop of
blocks (a trap at 0x8C030EDA), at a vertical blank and before a state is
saved; an object of such a section is left as without. A block kept is
drawn while an eighth of each of the library's lists is left. With the
Dreamcast's 1 MB lists (a state of the machine without the memory)
Shibuya-cho's are drawn only where the camera's list names them: its
three areas and Graphics Enhancements' far blocks do not fit there
(measured: near blocks left out for frames). The core's room for a
frame's modifier volumes' triangles is four times as large on the
machine (a frame with the three areas drawn had more than 16,384 and
was not drawn). Video memory: Benten-cho's units take 1.9 MB.

Measured, held ahead 900 frames with Graphics Enhancements (2x + no
LOD), against the tests' own value `no_sections` (the units kept and
served, nothing set or drawn): state 80 (Benten-cho's 951 sectors read
once by the core, 17 of the directory and tables), 111 objects a
picture against 26 (blocks 10, 11 and 13 and the rest of section 0
from the first frames), state 81 the same as without (its far section
not in view); the title's play from power-on 213 against 111; no model
changes, no block taken away and back, none near left out
(`jgr_models.py --zero`); the game's words at the same step word for
word but for the library's matrix stack (what the last picture drew at
a level above the one in use), at 60 and at 120 with Code Optimizations,
through the game's swap (frames 72 to 174 of state 80); 300 steps in
ten seconds; once the game loads the section itself, its 41 entries the
kept ones and their data the same bytes; run-ahead through the swap; a
state saved during it loaded by a new process runs as the process that
saved it; a Dreamcast state (80, 81) loads and gets its sections within
some 80 vertical blanks (the directory, then 16 sectors a vertical
blank); the walk is measured from two seconds on.

### How the references do it

beetle-psx: "Enable 8 MB RAM" is a system option (RAM size at init,
the 2 MB mirrors made 8 MB views, lightrec's maps); patches that need it
are flagged `PATCH_MANAGER_EXPANSION_RAM`, their option Auto, and are out
on a 2 MB console. Wipeout's Expansion RAM Enhancements keeps the
disc's sectors the game reads in the 6 MB past its 2 MB and serves a read
found there at once; its LZSS is done faster. States carry RAM at its
size (a section of another size is skipped). parallel-n64: "Enable
Expansion Pak RAM" at start (rdram_size); Super Mario 64's and Killer
Instinct Gold's Expansion Pak Enhancements keep what the game
decompresses (segments, sprites) in the 4 MB the Pak adds, the part out
without the Pak (`pmt_min_words`); states always carry the 8 MB. Here
the memory comes with the title's option (no separate system option:
the machine is the title's), and the game's patch is the table every
title has, the game's own words at OFF, written only after ready().

### Tests (the disc cache)

`jgr_test.c` runs the cache's traps against a BIOS it plays: a read to
the BIOS (the wrapper's registers, the return trap), kept when done, the
same again served (the buffer, the cache's id reported done once, then
no request), part of it served, past it not, one across entries
served, the disc's directory read from a fake ISO9660, music kept in a
ring the files do not take, past the room the oldest given up first and
never served stale (a build that does not give up what is written over
fails it), and a read served from the older half kept again.
`jgr_disc.sh` with `PDC_JGR_GARAGE`: the trip above, the first load the
option off's, the repeat some hundreds of frames sooner with under 1,000
sectors of files read from the disc and none by the core, run-ahead and
states in it.

### Tests

`tools/patch/jgr_test.c` runs `xram_vb` by its instructions against a
recording library (the allocation once at 2,200,624 bytes, the
arguments with the larger lists, stack and pr the game's,
njSetVertexBuffer's words: the upper 16 MB, large enough, short of the
disc cache's list); the cities' tests of a part by their instructions
(the boot file's, with the disc) against every status, the traps the
same with nothing kept; a city of its own (units from a disc it plays,
its directory and the archives' tables read, each unit read once: the
entries, a small VQ texture, the section not loaded set, a load
stopped, a unit the disc lacks, the room) and Shibuya-cho's shared
entries (set for a block, put back for the game's, at the loop's end and
before a save; an object as without; the 1 MB lists);
`patch_manager_test.c` holds the manager to writing the table only on a
machine with the memory, the game's own words otherwise and before the
program; `visible_run.sh` the option shown for the disc alone and the
machine's memory (32/16 MB with the option on this disc only);
`jgr_disc.sh` the pace, the game the option off's, states across the
sizes, run-ahead, the library's halved drawing time and the blocks;
and with `PDC_JGR_SECTIONS` (state 80) the sections, as measured above.

## Fast I/O Enhancements

Option `reicast_patch_jgr_fast_io`: OFF (default) / ON. Read when the
content starts.

The disc's image is on fast storage, so a drive's pace for every load
costs time and buys nothing: with the option a load of the game's is done
at once. It is apart from the core's `reicast_gdrom_fast_loading` (which
makes every piece of a GD-ROM DMA transfer take 512 cycles for every
game, streams and BIOS included, and "can cause compatibility issues"):
neither needs the other, and this one changes nothing of the drive.

### The memory card

The option covers the memory card as well as the disc. What a card costs
is not what the drive costs, and it is worth saying where it goes before
what the option does to it.

A card is read and written over the maple bus, a command at a time. Sega's
file library in the game builds one maple frame for each card it is
waiting on and gives the bus one transfer a vertical blank: that is the
shape of the bus, not of the drive, and the library takes the answer at the
next vertical blank. So a card command costs a vertical blank, and nothing
in the core can make it cost less: the library steps at the vertical blank.

What the core did cost more than that. A card answers a block read with
512 bytes, and the library asks every port at once while it looks for its
file. Four such answers, at the card's measured 740 kbit/s, are 24.0 ms of
transfer where a vertical blank is 16.7 ms, so the answer is not there when
the library looks, and every command costs two vertical blanks instead of
one.

With the option (and only with it, and only for this disc: a real disc in
a drive or a disc with no list leaves the bus as it was) a card's answers
are taken at the bus's own speed, 2 Mbit/s, which is the least the wire can
carry them in with the card's microcontroller left out. The four answers
are 9.7 ms, the library finds them where it looks, and a command is one
vertical blank - the library's own floor
(`core/hw/maple/maple_if.c`; a controller's answers, a microphone's and
every other device's are the measured figures whatever the option says).

The game's look at the four ports at the start, in vertical blanks:

| the start's look at the four ports | off | Fast I/O |
|---|---|---|
| its commands (the media information, then the directory's 15 blocks) | 16 | 16 |
| vertical blanks, the first command's to the last, at the game's own rate | 30 | 16 |
| the same at FPS Unlock 120 | 44 | 30 |

Nothing of the start comes sooner for it: the look runs behind the logos,
whose own counts are longer than it, so power-on to the title's play is
2,748 frames with the option off and 2,594 with it on either way
(`jgr_disc.sh`). What the 14 vertical blanks are is the library's cadence,
and where a game waits on a look at the four ports with nothing else
running they are the wait.

The commands are the library's own, in the library's own order, and the
card answers them byte for byte as it did: a card is given nothing the
game did not send it, and a write is never left half done, because nothing
of the card's path is left out. At 120 the four answers (9.7 ms) still
outlast a vertical blank (8.3 ms), so a command is two there; in time that
is what one is at 60.

Nothing else of the card is shortened. The game writes its own file in the
garage a phase at a time, four phases and a complete to a block, one
command a vertical blank: those commands are short (a write carries its
128 bytes from the console, which the console was always sending at
2 Mbit/s), they were one vertical blank each already, and no change of the
bus can make the library send two in one.

The tests of the card are `tools/maple/maple_time_test.c`
(`sh tools/maple/maple_time_run.sh`): the console's and the devices'
measured speeds for every device and every disc, a card's answers at the
bus's speed with the option in force and at the card's without it, a
controller's and a microphone's at the device's either way, four cards'
blocks over a vertical blank at the card's speed and inside one at the
bus's, and the cap at a second.

### The disc's files (the core's side)

`core/patch/patch_disc.c`, for every title. When a disc is put in the
drive (the content's start, a disc changed, a state's disc put back:
`DiscChanged` in `core/imgread/common.c`, per disc) the core reads the
disc's own directory once, straight from the image: ISO9660's volume
descriptor 16 sectors into the volume (a GD-ROM's high-density area,
45150; a CD's last session), the root and every directory under it, to
a list of names, first sectors and sizes (`pdc_patch_disc_find()`,
`pdc_patch_disc_at()`). Nothing is read or allocated for it during play,
and it is not in a state: the same disc gives the same list. There is no
list, and so no Fast I/O, for a real disc in a drive (the frontend's
`cdrom://`, `DiscPathIsDrive()`: every read of it is the emulated
drive's), for content whose volume is not in a data track with an image,
and for a disc with no ISO9660 volume. A disc put in while the game runs
is another disc: a title's hook asks `pdc_patch_fast_io()` at every call.
A damaged directory is read to an end (2,048 sectors, 8,192 names).

`pdc_patch_fast_io_read(address, fad, offset, bytes)` is the read: the
image's sectors to main memory in one copy (the reader converts each
sector straight out of the image to where the game has it; only a first
or last sector not wanted whole goes through a sector's buffer), inside
the call, nothing kept. It refuses, with nothing written, sectors the
volume does not have and memory that is not main memory.

### What the game does

Every file of the game's is read by CRI's file library (ADXF), whose
server runs from the vertical blank's interrupt and asks Sega's file
library for the sectors with gdFsReqRd32 (0x8C2851F8: handle, sectors,
buffer). That asks the drive (the BIOS's ReqCmd, a DMA read) and returns;
the library's own server asks the BIOS at each vertical blank how the
request goes, and when it is done moves the handle on (0x8C2836AA: no
request, its place on by the sectors, the bytes read, status done). The
music is read the same way by CRI's stream player (another caller).
Logged from the character select to Benten-cho's first stage: 26 reads
of files, 4,221 sectors (STAGE3.AFS 1,463 in one, its textures 938,
PLAYER.AFS 393 ...), at the drive's 1.8 MB/s, and 25 of the loading
screen's and the stage's music. A read is under way through nearly all
of that load's 411 frames.

### The hook

`patch_jgr.c`, "Fast I/O Enhancements". One word of the game is written:
the instruction of gdFsReqRd32 that takes the drive's read from the
library's table (0x8C28527E, `mov.l @(4,r3),r1`) is a trap. There, a read
by DMA to main memory, of sectors the volume has, of a handle with no
function to call at the end, that does not begin in a stream, is done in
the call: the sectors from the image to the game's buffer in one copy,
and the handle left as the library's server leaves it when the drive has
done. Then the library's purge of the SH4's cache over the buffer (its
own routine, 0x8C28BB32 or 0x8C28BD8E, which the drive's read ends with),
and gdFsReqRd32 from past its request: the BIOS's server called once, the
interrupts' mask put back, the sectors asked for returned. Nothing is
under way when it returns: no request's id, nothing for a state to be
saved in the middle of. Anything else is the game's own instruction and
so the drive's read.

A read done at once still took four vertical blanks: CRI's file library
(ADXF, a read begun by 0x8C298C16) is taken a step at each vertical blank
by its own server (0x8C298DA4) and the one below (0x8C29A174: the
request, at the next what it read), and the game's loader (0x8C0166F4)
looks once a turn, which is two. So the instruction of ADXF's read past
its start, the interrupts still masked (0x8C298CE4), is a trap too:
there the two servers' own steps for that handle are called, in the
vertical blank's order, each coming back to the trap, until the handle
reads done; the read's routine then goes on. Every word of the three
libraries is written by their own code, and a function the handle has is
called by it. A step that leaves its request to the drive (a stream, the
tests' `verify`, anything the first hook refuses) ends it there: the
vertical blank does the rest, as before. A state saved between two steps
and loaded with the option off comes back to the game's own instruction,
and the vertical blank goes on from the handles.

A read is ended in the call only under the loading screen (object 11 of
the game's table, 0x8C2E7114), where the loader takes twenty steps a turn
and not one, and not while a stage is being built (object 28). Behind a
picture that moves, and while the builder makes the stage's figures by
the clock, a load that ended sooner than any drive ends it came before
what the game does by the clock meanwhile, and the game's memory was
laid out otherwise (4,370 words of its variables and heap were not the
option off's after Benten-cho's load, the same figures at other
addresses): there a file keeps its four vertical blanks.

The notice of no memory card at the start asks the two cards once
(0x8C02464A), and a card still being read into the library's tables
does not answer. The drive's pace always had that over; with the load
before it shortened the game asked 38 vertical blanks sooner, in the
middle of it, and showed the notice for five seconds with a card in.
While a card is being read (0x8C33C73C, 0x8C33C77C) the question waits a
turn. As the option is now that load is not shortened (no loading screen
is up) and the question comes 13 vertical blanks after the card is read.

The streams stay on the emulated drive, at its pace: the 231 .ADX files
(the music) and the 358 ADX pieces of the sound archives (SND_DJTALK,
SND_MUSEN, E_SND_MUSEN, and five each of SND_SE and E_SND_SE: the DJ's
talk, the police radio, jingles), which the game plays from the disc.
Their sectors are listed when the content starts, from the disc's list
and the archives' tables (589 runs; a piece is ADX by its first two
bytes); a read is a stream's if it begins in one. The list is the disc's,
the same on every machine, and not in a state. The game has no video
files.

A state has nothing of the option but its counts (0x8C171000, in memory
the game never uses: reads done at once, their sectors, reads left to the
drive). One saved with it on loads with it off and the other way: the
game's own word is back before the game runs, and a read under way in a
state saved with it off is the drive's to finish. Run-ahead, rewind,
replays and netplay need the same setting on both sides, like any option
that changes when the game's turns come.

With Expansion RAM Enhancements: a read whose sectors its cache keeps
(a city's units, what a state brought) is copied from where they are
kept; any other from the image, and not kept: the files' ring is not
filled with what the image gives at once. A city's unit read whole is
still put in its place in video memory, for the drawing. The music is the
drive's and the music ring's as before. The cache's own traps (ReqCmd,
GetCmdStat) see only what Fast I/O leaves to the drive.

### Measured

Frames are vertical blanks, 60 a second (120 with FPS Unlock at 120: in
60ths here too). Code Optimizations on. "Before" is the option off;
loads are from the first request to the stage's clock set (a stage) or
the last read (a menu). Played from power-on: the boot, the title, the
menu, a new game's opening run (Shibuya-cho) and the load screen. The
garage has no memory card to be reached with here: its loads are from
the maintainer's state at the character select (`PDC_JGR_GARAGE`),
Benten-cho's stage started, left for the garage, the map, the character
select again and Kogane-cho's stage.

| load | before | Fast I/O | at 120: before | Fast I/O |
|---|---|---|---|---|
| power-on to the title's play (no button) | 2,747 | 2,593 | 2,591 | 2,438 |
| of which the "NOW LOADING" before the title (Shibuya-cho) | 80 | 8 | 74 | 8 |
| NEW GAME to the opening run in Shibuya-cho (the story pressed through) | 799 | 305 | not measured | |
| character select to Benten-cho's stage | 411 | 143 | 384 | 126 |
| the stage left for the garage | 237 | 4 | 229 | 6 |
| the garage's map to the character select | 17 | 16 | 15 | 14 |
| character select to Kogane-cho's stage | 385 | 133 | 364 | 118 |

With Expansion RAM Enhancements the frames with Fast I/O are the same to
the frame (2,593, 143 and so on: nothing waits for the drive either way);
without Fast I/O its cache alone makes the trip's loads 20 frames sooner
(2,055 to 2,035), the first load of anything none. A stage loaded a
second time has nothing more to gain from what is kept: what is left of
its load is not work on the files (below).

Where Benten-cho's 143 frames go (194, counted so, with the reads alone done at once,
every file then four vertical blanks: 26 files, 104):

| frames | what | with the reads alone |
|---|---|---|
| 71 | the character select's own exit (its object goes at frame 78 from the button, the loading screen comes at 82); behind it six files, the loader one step a turn, 12 to 14 frames a file (open, read, CRI's four vertical blanks, unpack, next) | 71 |
| 6 | the load's sequencer (0x8C0EF094): a state a turn | 6 |
| 2 | six files (STAGE3's 938 sectors of textures among them) | 24 |
| 6 | the sequencer ends, the scene asks for the next | 6 |
| 4 | six files, then one | 32 |
| 2 | the stage's builder made (0x8C0CA2AC) | 2 |
| 52 | the builder: 24 states, a state a turn, three loads of its own (seven files, four vertical blanks each) | 53 |

The loading screen is up for 72 frames (123 before). What is left of it
is the game's turns: the sequencer's and the builder's states, one a
turn of two vertical blanks, and the builder's files. Those are not
shortened: the builder's files for the reason above, and a state a turn
is the game's own order of things (other objects have their turn between
two states), which running it faster would change. At 120 the vertical
blank, and with it the game's turn, comes twice as often, which is why
the loads are shorter still there. From power-on the logos and the
notice have their own lengths (the files of the title are read behind
them, a step a turn).

Nothing but the reads is shortened: no logo, notice, fade or loading
screen's own wait is cut, and the story before a new game is the
player's to press through.

### The game is the game

The read is the drive's read's bytes by construction (both come from
`libGDR_ReadSector()`), and on the disc: with the tests' own value
`verify` (no frontend is told of it) each read is made at once and then
by the drive as well, and when the library finds the drive has done, what
the drive left is compared with what was there. From power-on to the
title's play 139 reads, from the character select through the trip 69:
none differs, every load ends at the option off's frame, and all 16 MB of
main memory at the end of each is the option off's word for word but for
the option's own (its counts and the two places its table has).

With the option, a load ends sooner, so what goes on with time while a
load waits has gone on less: the random numbers the game draws, the
figures' animations, the loading screen's own (its fade, its figure's
frame), the music's place. After the stage's load the game's variables
and heap (880,640 words) differ from the option off's in 31 words, all
of those kinds (13 with the reads alone done at once); two loads with
the option off begun seven frames apart differ in 19. (The title's own
play is not compared so: it draws its random numbers by how long the
loads were, with the reads alone done at once as well.) The sound of the
eight seconds after the stage's
start comes 34 ms sooner after it than with the option off (36 with the
reads alone: the stage's own files are out of the music's way).

### Tests

`patch_manager_test.c`: the list from a disc it makes (two sectors of
root, directories in directories, names in either case, a file by its
sector), a real disc and no disc (no list, no read), damaged directories
read to an end; the read's bytes from any offset and length, across
files, nothing beside them, and every refusal; a title's table in force
only with the option and a list, the game's own words otherwise and
before the program. `jgr_test.c`: the trap against a handle and a disc
it plays - the handle as the library's server leaves it, the buffer the
disc's bytes, the purge called, the routine sent on; the streams (an
.ADX file, an archive's ADX piece), no sectors, sectors past the disc, a
buffer that is not main memory, a read not by DMA, a handle with a
function, the option off, no disc and a real disc all left to the game's
instruction with nothing touched; the tests' own value; with Expansion
RAM's cache, kept sectors served without a read of the disc and others
not kept; a read ended in the call (the servers' steps in their order,
what ends them, every case left to the vertical blank with nothing
touched, a state saved between two steps), and the memory card's notice.
`tools/imgread/disc_test.c`: which content is a real disc, and
what is told when the drive's disc changes. `visible_run.sh`: the option
shown for this disc alone. `jgr_disc.sh`: the pace, the comparison with
the drive's reads from power-on and through the trip, the loads sooner,
run-ahead through the loading screen, a state saved in it loaded by a
new process, and saved with the option either way and loaded the other;
the reads ended in the call counted, the stage in at most half the
option off's frames, the game's words after the stage's load the option
off's but for what time moves (a load ended
where it must not be fails here), and the sound after the stage's start
within 50 ms of the option off's (`jgr_sound.py`).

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

* **Of the police, the first wave on foot is what was measured**
  (their hits' damage and cadence, the time after a hit). The captain,
  shots, gas, later waves, the rival's own behaviour, another mission:
  not played. The cans for the second and third tag were written into
  memory by the lab.
* **The count at 0x8C0E901C has no number with the option off**: the
  run meant to give it showed none (the object's address in that run
  was not checked). That it is one a step there is read from the code.
* **The runs were played with the option off.** Gum's second run and the
  mission's first tag, whose inputs are kept by the count of steps, end
  at 120 with the player's words those of the option off at every step
  (the place the game puts the player at "CLEARED!!", the points, the
  cans); the other runs' inputs were not kept in that form and were not
  played at 120.
* **What is counted in whole frames is drawn 30 times a second**: the
  passers-by's walk (a frame number), textures stepped by a count, the
  clock's digits. There is no frame between two to show: a limit of the
  method.
* **The game is 0.1 % fast against the sound's clock** at every rate
  (60 where the console has 59.94), and a sound a step starts comes up
  to two steps sooner at 120: "Sound", above.
* **The interrupts' census is of three scenes.** In them nothing of the
  game's own reads what interrupts count faster; a level not reached
  may.
* **The whole memory is an oracle only until a sound ends at another
  step** ("Where the oracle ends").
* **The garage's map and the character select are measured from a
  state of the lab's** (`PDC_JGR_SELECT` in `jgr_disc.sh`): the screen
  is reached from power-on only after a new game's six runs, so the
  disc test cannot make the state itself and skips it without one.
* **The figures on those screens pose in whole frames** (30 poses a
  second, as with the option off): their pose is made in the drawing.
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

## For the maintainer's eyes and ears

Stays at 30 a second at every rate, by the method (there is no frame
between two steps to show):

* passers-by's and cars' animation where it is a frame number, and
  textures that step (signs, the loading screen's rings);
* the HUD: the clock's digits, the points, "CLEARED!!", GAME OVER;
* text and the faces in the talks (Gum's mouth);
* sparks, the skates' trails and what a sound's object makes: they are
  made once a step, and the pictures between show them where the step
  left them;
* everything for two steps after a state is saved or loaded, and all the
  time with run-ahead or rewind;
* a cut of the camera (drawn as it is after the step, on purpose).

Scenes, each against OFF:

1. Title, left alone 70 s: the game plays itself in Shibuya-cho. At
   120: the skater, the camera and the other skaters should move
   smoothly; passers-by walk at 30. Look for a limb or the camera
   jumping for one picture (a word moved as a number that is none: 253
   at most in six minutes were counted, none seen).
2. NEW GAME, Gum's first run (dash with R, jump with A; the square, the
   road, the row of shops, the ledge past the crossing): the dash's
   sparks and the high jump's trails. Judder at 90 (three pictures a step) is the
   thing to judge.
3. Gum's second run: jump onto the green rail at the shops and grind to
   its end. Sparks under the skates, the grind's sound against them, the
   camera behind. The sound should start with the landing (it may be up
   to two steps early at 120).
4. Stand still in the first run for 100 s, at 60: the music must not
   change its tempo; a voice comes every 30 s (it drifts 1 ms a second
   early), and GAME OVER's sound 0.1 s early.
5. The menu with a direction held: the cursor's repeat is the option
   off's (measured equal).
6. Tab's first run, or the first bus in Shibuya GG (from the terminal's
   roof take the cans, drop to the bus on the right, L): the prompts'
   arrows fill at 30 a second (whole frames); the strokes should be
   taken as with the option off (measured: any stroke of 50 ms or
   more). After "Finish!!" something counts its pictures (trapped
   here): if anything there runs fast, it is another count of the kind.
7. Tab's second run: holding a car's back up the hill, the cars and
   passers-by (30 a second), the camera on the slope.
8. Tab's third run: rail to rail, the stair rail, the footbridge.
9. Shibuya GG, the police: paint the three buses' tags (the bay's two
   and the one on the terminal's far side); the cars arrive, officers
   run in and hold on. Measured the same at every rate: 5 a hit, a hit
   every 6 s while held, 4 s after one. To judge: the officers' run and
   their batons between steps (their poses are moved like the player's),
   the shake while held, "RUN!!" (30 a second).
10. Not reached and so wholly yours: the captain with his gun, gas,
   the rival skater's chase, any other mission.
11. The garage: the map's three figures, A on a stage, the character
   select with left and right (the camera's flights), A on a figure.
   Each figure's idle animation is at the option off's speed; its pose
   changes 30 times a second (whole frames, as the game draws it), the
   camera smoothly.
12. Benten-cho's opening: the skater's tricks on the roof, at 90 and
   120; the body should never fold or turn over between two pictures.
13. A graffiti prompt: the strokes, the cans, the timer, the paint.
14. The tank in the night street, at 90 and 120: its shading should not
   flicker as it turns and fires.
15. Skating fast and turning round (stick forward, then back) at 90 and
   120: the camera should follow without a jerk.
16. A rival skater next to the player: she should never vanish or lie on
   the ground for a picture. And the halfpipe's tricks (state 28): if a
   character still glitches there, which picture and which part.
17. Graphics Enhancements, in every city: signs and props far off that
   were not there, police cars, riot police and rivals fading in twice as
   far off, the buildings' detailed models at every distance, and
   in Benten-cho the buildings beyond the railway's wall (state 40);
   nothing should switch model as you come near with "no LOD pop-in"
   and no far block should come and go.
18. A trick's replay (state 42, the crane): the camera, the skater, her
   pose and the sparks should move every picture, as smoothly as in play;
   the cut back to the game's camera is one picture.
