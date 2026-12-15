# Patch Manager: T1401N V1.000

`core/patch/patch_sc.c`. Four options, shown while this disc runs:
FPS Unlock (off, 60, 90, 120), Code Optimizations (off, on),
Widescreen (off, 16:9, 21:9, 32:9) and Fast I/O Enhancements (off, on).
The tests are `tools/patch/sc_run.sh` (no disc) and `tools/patch/sc_disc.sh`
with `tools/patch/sc_words.py`, `tools/patch/sc_fast.py` and
`tools/gl/gl_frames.c` (the disc, skipped without one).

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
  at +4). But the step sends to those lists first: the weapons' trails,
  the 2D (bars, clock, texts), and to the first list the shadow volumes
  of the stage's creatures (the rats of the first stage: a parameter
  `0x81800040` and 19 to 30 triangles each). The fighters' own shadows
  are the picture's: four volumes (`0x81800031`, 130 to 200 triangles)
  it sends after the step's, made from the memory it is drawn from.
  The scenery far off (the snow, the mountains) is sprites the step
  sends to the second list, as many as are in view (43 to 72).
- **The step and the fade draw straight to the accelerator, too.**
  Windows of the menus (the pause menu's panel behind CANCEL, COMMAND
  LIST, OPTIONS, QUIT: 15 opaque polygons, 81 blocks) go through the
  same function as the lists (`0x8C0EF6C0`, writing where the slot at
  the descriptor's +0 points: the accelerator itself, `0x10000000`).
  The fade (`0x8C02014C`, called after the picture) adds a sprite over
  the whole screen to the second list while a fade is on (into and out
  of the command list, the options, between rounds).
- **Each fighter's pose is kept twice** (`0x8C25F134` and `0x8C260BB4`
  for the first, `0x8C263710` and `0x8C265190` for the second, 0x1A80
  bytes each): a step writes the new pose into the copy the word at
  `0x8C250704` (`0x8C258DE0` for the second fighter) names, and the
  other copy, named at +8, keeps the pose of the step before. The
  picture draws a fighter from the copy the step wrote.
- **Its handler of the vertical blank** (`0x8C031740`) counts the blanks
  in `0x8C24A904`, keeps that count with its lowest bit turned over in
  `0x8C24A908`, writes two of the graphics chip's fog registers, and
  calls the music's stream (`0x8C0A76BC`) and the file system
  (`0x8C21CD10`), which look whether the sound chip has played a piece
  and read the next.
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
  for word each step, the rest are looked at 256 pages a step (all of
  them in 13 steps), kept the first time and compared from the second. The
  lists' buffers are left out, and so is the libraries' own memory
  between the game's variables and its heap (`0x8C27D000` to
  `0x8C392000`: the buffers the music is read into from the disc, the
  stream's and the file system's words, the display library's and the
  pad's), which no picture of the game is drawn from, and the effects'
  pool in the heap (found through `0x8C27D988`), which the step alone
  writes and reads. So is a packed
  colour: the word after the four of a sprite's parameter for the tile
  accelerator (`0xA0` at the top of the first), and the one after it,
  as each spark of a fight keeps one. After the picture every such word
  is the step's again, to the bit.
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
  them. Where two steps sent a list of the same shape (the 2D) the
  corners of what it draws are put between the two as well: x y z of
  each vertex, a sprite's corners, a volume's triangles, and nothing
  else of it. Texture coordinates (two 16-bit numbers to a word),
  packed colours and the parameters can look numbers and are not: they
  are the newer step's (a fire the opening scrolls through its texture
  came out smeared on the pictures between two steps). Where two steps'
  lists are not of one shape, the sprites in it and the strips of
  polygons of 32-byte vertices (the scenery far off: trees, flags,
  clouds, the far shore): one the newer step sent that has a like one
  (the same parameter, about its size, as many corners) in the step
  before's list, nearest where it would be now, 12 pixels at most from
  there, and is that one's nearest too, is put between the two. Where
  it would be now: where the newer step's view shows the place, at its
  depth, that the step before's view showed it at (`0x8C266D24`; the
  game's projection, 576.7 to the screen and its middle at 320, 240),
  or where it would be had it moved as the sprites sure to be the same
  moved (each the other's nearest, 64 pixels at most apart: the middle
  of their moves), the nearer of the two. And one with no such match
  that is the only one like it within 64 pixels of the only one like it
  in the other step (the parts of a lens flare, laid out from where the
  sun is) is put between the two too. The view turns as the fighters
  circle each other, and all the scenery with it, by 20 to 40 pixels a
  step: before, only what moved as most of the list did (much of it
  stands still on the screen) was matched, and the scenery jumped once
  a step.
- **What is put between two steps in the lists stays there until the
  lists are sent**, at the end of the turn (`0x8C2246A0` sends them to
  the accelerator after the picture and the fade); the next turn's
  start puts them back (call 1), and so does a vertical blank or a
  state saved before. (Before, they were put back right after the
  picture, before they were sent: nothing put between two steps in a
  list was ever drawn. See Measured.)
- **What the step sends straight to the accelerator** is taken from
  the accelerator's input as the game gives it, between the turn's
  start and its picture (`pdc_patch_ta_input`, the core's), and kept
  in memory the game never uses (`0x8C277800`, 16 KB): before the
  picture of a turn that does not step it is given to the accelerator
  again (`pdc_patch_ta`), where the input has nothing of the turn's
  yet, and the game's slot is moved on as sending it would have. The
  opening's steps send much more: 73 KB a step in the flight through
  the clouds (all of the clouds), 30 to 100 KB in other shots, 565 KB
  in the light before the title. More than 16 KB is kept in video
  memory (`pdc_patch_ta_keep`, the core's): at the top of where the
  console's tile accelerator puts the parameters of the frame being
  written (`TA_ISP_BASE` to `TA_ISP_LIMIT`; here `0x400000` to
  `0x4DBB00` of the 32-bit view, 879 KB, and the frame before at
  `0x000000`), which the core's accelerator never writes, clear of the
  background's parameters (at the bottom, `0x40` bytes) and the region
  array; up to 2 MB. The header (`0x8C277808`) has its place and a sum
  of it, and it is given again (`pdc_patch_ta_kept`) only where the sum
  still holds; where it does not (video memory written over since)
  nothing is sent and the slot stays, in a core that loaded a state as
  in the one that saved it. Before, those pictures were without them:
  in the flight through the clouds every picture without a step was
  black but for the smoke in front (mean brightness 3, the step's own
  120).
- **The fade's way** (`0x8C27C800`, 48 bytes after the game's
  variables; the loop's call at `0x8C031518` goes there): it tells the
  core before the fade (4) and, on a turn that steps, calls the fade
  and tells the core after (5). What the fade sent straight and to the
  lists in between is kept (`0x8C27B800`, 4 KB), and on a turn that
  does not step it is given again where the fade would have: straight
  to the accelerator, and at each list's end.
- **The poses' copies**: the copy a step wrote is put between two steps
  from the other copy (the step before's pose), not from what it held
  itself (the pose of two steps ago, which put the fighter at the step
  before's place on the picture between); and the other copy from the
  pose of two steps ago to the step before's (what reads it, if
  anything, was not found). Only where the two words
  that name the copies have changed places since the last step.
- **The fighters' bones** (both copies of each pose): put between two
  steps as bones, not word by word. See "The fighters' bones between
  two steps" under Measured.
- **Memory the game never uses**, `0x8C277800` to `0x8C27D000`: after
  the last of its variables any of its code names (an array from
  `0x8C27565C` reaching `0x8C277658`) and before the libraries' first
  (`0x8C27D6E0`); zero in every one of 11 memory images from the boot,
  menus, fights, two stages and the screen between, and neither read
  nor written by the game in the scenes traced (fight, menus, a fight
  of two players). Off, it is never touched. A picture's record for the
  tests is at `0x8C27CF00`: the count of pictures, each fighter's root
  as drawn (x, z), the view's place, the view's turn (3 by 3), and each
  fighter's hips and head (x y z, the second and fifth of its bones).
- **The shadows the step sent** (the first list): where two steps sent
  the same volumes (as many, with the same parameters; their triangles
  are as many as face the light and seldom the same number twice), each
  volume is moved whole for a picture between the two, by the part
  still to go of the way the middle of its corners came over the step.
  A volume whose middle came more than 64 pixels is taken for another
  and left as the step sent it. Once the lists are sent the list is the
  step's again.
- **The game's count of vertical blanks** (`0x8C24A904`) goes up sixty
  times a second: at a blank that is not a sixtieth's it is put back by
  the one the game's handler added, and the word after it, the count
  with its lowest bit turned over, is made of it again. Nothing else an
  interrupt writes is touched (see Measured).
- **Bounds.** 32768 words put between two steps (`SC_BLEND_MAX`), 32768
  words of a list kept from a step (`SC_SENT_MAX`), a megabyte from a
  list's start taken for its buffer (`SC_LIST_BYTES`), 4096 words a
  picture writes of the game's variables (`SC_UNDO_MAX`), 16 volumes of
  the shadows' list (`SC_VOLUMES_MAX`). Past the first or the third the
  picture is the step's own; past the second the list is the step's;
  past the fifth its volumes are not moved; past the fourth the next
  picture is drawn over what the first left. Nothing is written past any of them. What they were put
  to is under Measured.

## States, run-ahead and rewind

All that a turn of the loop goes by is in the game's memory: what the
step and the fade sent straight and the fade to the lists, kept at
`0x8C277800` to `0x8C27C800` with the count of the step they are of
(what a step sent straight past 16 KB, in video memory, which a state
has as well), and six words after the code (`0x8C010188` to `0x8C01019C`): whether the turn
steps, the count that says which turns do and its like for the two
counts of vertical blanks, those counts' lowest bytes at the last
blank, the count of steps, and where the last step left the four
lists' ends. A state carries them; nothing else of the title decides
anything.

What is kept on the core's side is for the pictures: the memory as the
last step left it, the lists the last two steps sent, which words a
picture writes itself. It is 18.3 MB of static memory, touched only
while this title runs at 90 or 120, and none of it is in a state
(megabytes copied into every state a frontend that runs ahead or
rewinds saves would be the price).

It is not for the pictures alone, though: the game takes its
randomness from a timer, and a picture drawn between two steps takes
another time than the step's own. So what is kept may never tell two
cores apart that hold the same state: it is dropped whenever a state
is saved, as it is whenever one is loaded, and the core that saved and
goes on draws what a core that loads the state draws.

- **Before a state is saved** (`settle`) whatever stands changed for
  the picture being drawn is the step's again, and everything kept is
  dropped. Memory is changed for a
  picture between the loop's call of the picture and the call after it,
  and nowhere else; a run of the core can end there (at line 0, or at
  the core's backstop, when a turn has taken more than a vertical
  blank's time; a render to the screen and the pad's transfer, where a
  run ends in the lines after the vertical blank, both come after the
  picture is done, and the vertical blank's own hook has put the
  picture back before those lines begin).
- **After a state is loaded** (`loaded`, at every setting) everything
  kept is dropped.
- **In the middle of a step or of the fade** a state saved or loaded
  leaves nothing of that step's (or fade's) blocks kept: the turns
  without a step that follow it are without them, in the core that
  goes on as in one that loads the state.
- **After either**, for 16 steps (a quarter of a second) the pictures
  are the steps' own and nothing a picture wrote is taken back; then
  they are drawn between two steps again from the game's variables, and
  from each page of its heap once that page has been looked at twice
  (13 steps a round: within another half second). What was kept of a
  page before is never looked at. 16 is more steps than a frontend runs
  between two saves or loads when it runs ahead or rewinds: with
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

**The waits.** All thirteen are the display library's and have one
shape: the count (`0x8C379E34`) is made 0, and while a flag is not 0
the wait's function is called (`0x8C379D34`, with the word after it)
and the wait is given up once the count is over a limit. Nothing else
is read: no register of the hardware, and nothing counted by the pass.

- The function called does nothing (`0x8C22346C`: `rts`, `nop`). The
  library puts it there when it starts (`0x8C222F22`); the function
  that would put another (`0x8C2233E2`, the eighth of the library's
  nine callbacks) is called from nowhere, and no word of memory holds
  its address. The word held `0x8C22346C` at every call counted.
- The count is made one more by the vertical blank's handler
  (`0x8C23B6E6`), once a vertical blank, and by nothing else: a wait
  given up after N vertical blanks is given up after the same N.
- The flags: a scene ended and not yet shown (`0x8C379E38`: set by the
  end of the scene at `0x8C2246FE`, cleared in the vertical blank's
  handler at `0x8C23BA06`); a picture being drawn (`0x8C379CD4`: set in
  the vertical blank's handler when it starts one, `0x8C23B4C8`, cleared
  at the render's end, `0x8C23BD60`); the lists being sent
  (`0x8C379CD8`: set at `0x8C2246EE` and `0x8C23B1E4`, cleared when the
  last list's end comes, `0x8C23BB22`). The vertical blank's handler
  also gives up on the last two by itself after as many vertical blanks
  as the limits say (`0x8C23B802`, `0x8C23B858`, `0x8C23B97E`;
  `0x8C23B89A`, `0x8C23B9B8`).
- All of those are in the library's one handler (`0x8C23BD10`, put in
  place at `0x8C23B024`), which reads the interrupts' word and calls
  them: the vertical blank's (bit 3), the render's end (bit 2), a
  list's end (bits 7 to 10 and 21).

While the SH4 is in a wait, the only code that runs is the wait, the
function that does nothing and interrupt handlers: whatever ends a wait
is done by a handler, so an interrupt has come first. The core's
`sleep` (`core/hw/sh4/interpr/sh4_opcodes.c`, the recompilers call the
same) lets time pass a slice at a time (448 cycles) until an interrupt
is pending that SR lets in, takes it, and goes on after the `sleep`:
the wait then looks at its flag and its count as it does after the
call. With interrupts shut out (SR.BL, or SR's mask at 15) it never
goes on; neither does the wait as the game has it, whose flag and
count no handler can then change.

What is not the same: an interrupt taken between the look at the flag
and the `sleep` is one the `sleep` does not see, and the wait goes on
at the next one instead (at most a vertical blank later, the vertical
blank's own being let in whenever a wait was entered; other interrupts
come sooner). Not met in any run: none of more than 250,000 `sleep`s
counted began with its flag already clear.

| | where | flag | limit (vertical blanks) | |
|---|---|---|---|---|
| 1 | `0x8C2247FC` the end of a scene (`0x8C2246A0`) | shown | 21 (`0x8C379CF0` + `0x8C379CF4` + 1) | **run** |
| 2 | `0x8C22483C` the same, after the first was given up | shown | 20, then the library's error call (`0x8C23AFE0`) | by code; **forced** |
| 3 | `0x8C224A62` in `0x8C2249E0` | lists | 10 (`0x8C379CF4`) | by code; nothing calls it |
| 4 | `0x8C22529C` in `0x8C2251B2` | lists | 10 (`0x8C379CF4`) | by code; nothing calls it |
| 5 | `0x8C2253EA` in `0x8C2251B2` | picture | 10 (`0x8C379CF0`) | by code; nothing calls it |
| 6 | `0x8C225512` in `0x8C2251B2` | picture | 10 (`0x8C379CF0`) | by code; nothing calls it |
| 7 | `0x8C2256D2` in `0x8C2251B2` | picture | 10 (`0x8C379CF0`) | by code; nothing calls it |
| 8 | `0x8C225852` in `0x8C2257B6` | lists | 10 (`0x8C379CF4`) | by code; nothing calls it |
| 9 | `0x8C225888` in `0x8C2257B6` | picture | 10 (`0x8C379CF0`) | by code; nothing calls it |
| 10 | `0x8C22591E` in `0x8C2257B6` | picture | 10 (`0x8C379CF0`) | by code; nothing calls it |
| 11 | `0x8C228E40` setting the display (`0x8C228E20`) | lists | 10 | by code; **forced** |
| 12 | `0x8C229F66` the library's reset (`0x8C229F2E`) | picture | 10 | by code; **forced** |
| 13 | `0x8C229F92` the same | lists | 10 | by code; **forced** |

- **1** is the wait of every turn. With the option off, 21,989,633
  passes in the 1911 waits of 3000 frames (the interpreter: boot, the
  memory card's file made, menus, a stage read, the fight). With it on,
  2.9 `sleep`s a wait: 38,961 in 14,000 frames at 60 and 79,247 in
  28,000 at 120. SR let every interrupt in at each of them (mask 0, BL
  0). What woke them: the vertical blank's interrupt, the horizontal
  blank's, the render's end, and the ends of the pad's and the disc's
  transfers; the wait ends at the vertical blank's.
- **2** runs only when a scene has not been shown 21 vertical blanks
  after it ended, which no run met. Forced (the count made 1000 in the
  handler of a render's end, the same moment off and on): 16,286 passes
  off, 2 `sleep`s on (the horizontal blank's interrupt, then the
  vertical blank's, which ended it), and the game's memory the same
  after it.
- **3 to 10** are in two functions (`0x8C2251B2`, `0x8C2257B6`) and one
  only they call (`0x8C2249E0`). No call, branch or word of memory
  leads to either, in the program as loaded or in memory taken in the
  menus, a fight, the continue screen and the demonstration fights:
  they are the library's, linked in and not used, and writing them
  changes nothing the game runs. They cannot be made to run.
- **11, 12, 13** are passed at the start (once, and twice) with their
  flags clear: the loops do not turn. Forced (the flag set as the loop
  is reached, so that nothing clears it): 11, and 12 and 13 at their
  second time, are given up after 11 vertical blanks, 313,876 passes
  off and 32 `sleep`s on, the game's memory the same after. 12 and 13
  at their first time are reached with SR's mask at 15: forced there,
  the game stands in the wait for good with the option off (6,285,695
  passes in 420 frames, no picture) and with it on alike.

**Off against on.** A turn with the option on ends within two slices
(896 cycles, 4.5 millionths of a second) of where it ends with it off,
in 926 of 927 turns measured (the other, while a stage is read, 7616
cycles). So the game's memory is compared with
both of its clocks held: the timer its randomness is read from (below),
and timer 0, which the libraries read as a clock, made a function of
the count of vertical blanks (a build of the core for this, not in the
repository, which also counts the waits). Word for word the same, by
the ranges of `tools/patch/sc_words.py`:

- from power on with an empty memory card: its file made, the title,
  the menus, the character chosen, the first stage read from the disc
  and 1197 steps of the fight (2600 frames, compared at 5), and the
  card's file as the run leaves it;
- the first fight to its end, from a state of it with a pad (6000
  steps, compared at 5; here with timer 0 held and without);
- from power on with a card that has the file: the title, the opening
  and the demonstration fights, with no pad (8000 frames, compared at
  7);
- from power on with no pad in port A (3000 frames);
- from power on with no memory card: the same to the first stage's
  read, which takes one frame more with the option on (1404 frames
  with no step, not 1403), and the fight after it step for step (1150
  steps).

With timer 0 running, the first of those reads the stage in one frame
more as well, and leaves four words the fight does not go by another
number (`0x8C24A4DC`, `0x8C24A51C`, `0x8C24A52C`, `0x8C2521D8`: 3, not
4, in their upper half); the fight is otherwise the same, step for
step. And the third is the same for 3700 frames, to where the opening
makes numbers from timer 0. The frame is the game's own race: the turn
that asks the disc for the next piece and the vertical blank's handler
that sends the request, a few millionths of a second apart.

**Soak**, the core as built, its timers running: power on, the card's
file made, the menus, the first stage and its fight with a pad that
presses at random for 233 seconds (on the build that counts, that pad
loses the fight and goes on through the continue screen and the
ranking to the demonstration fights; a run's fight is its own). With Code Optimizations alone:
13,177 pictures in 14,000 frames, a new one every frame after the
start but the same 3 frames as with the option off. At 120: 26,548
pictures in 28,000 frames, a new one every frame after the start.
Only the first wait ran, in both.

It does not let the SH4 be run slower at 90 and 120: the speed is for
the turn that steps, which takes the same part of a blank's time as at
the game's own rate, not for the wait.

### The decoder

The game keeps much of its data packed: the program's own (two streams
unpacked at power on), CINIT.DAT's (the character select), and the
fighters' and stages' parts in HUMAN.DAT, STAGE.DAT, HOPEN.DAT,
ENBU.DAT and CDATA.DAT. One routine unpacks all of it, `0x8C0EE76C`
(r4 the packed bytes, r5 where to), called from a dozen places
(`0x8C064580`, `0x8C0C0F5E`, `0x8C02EC1A`, `0x8C04246E`, `0x8C042010`
and others), straight through: it polls nothing and plays nothing; the
music and the drive's reads go on in interrupts around it.

**The format.** An LZ77 with no window of its own: copies are from the
bytes it has written (and before where it started, if a copy reaches
back past that: what memory has there).

- A flag byte, read from its lowest bit up and ended by its highest 1
  (so up to seven items a flag): 1 a byte as it is, 0 a copy.
- A copy is two bytes, `hhhhhooo oooooooo` big-endian: h bytes (0 is
  32), o back (0 is 2048), copied a byte at a time, so a copy may run
  into what it writes (a run of one byte is back 1).
- A flag of `0xFF` is seven bytes as they are (four read and written
  from the last, then three); a flag of `0x01` has no items; a flag of
  `0` ends the stream.
- It returns the bytes written rounded up to a word in r0 (and r5), r4
  past the end; r1, r2, r3 and r7 as its last instructions left them, T
  set; it pushes and pops r8 to r12 (their words below r15 are written).

**Code Optimizations** writes the trap opcode (`0x085B`) over its first
instruction (`mov.l r8,@-r15`, `0x2F86`, the game's own word at OFF;
`sc_code_on`, a title's new `code` table, in force with Code
Optimizations or FPS Unlock and written once, only after ready(), which
looks at `0x8C0EE770` too). The trap is one call in the recompiled
block; the title's hook (`sc_trap`) does all of the routine's work at
once in C: the same reads and writes in the same order (the packed and
unpacked bytes may overlap), the same registers, T and stack words, and
returns to pr. For memory it does not take (anything not main memory in
P1 or P2), and with the option off (a state saved with it on, loaded
with it off, before the next vertical blank writes the game's word), it
does the instruction the trap stands for and the routine goes on: the
SH4 runs the game's own decoder. Nothing is kept on the host and no code
is written (the table's page is not one the recompiler is told a hook
writes in). The output goes to main memory as the routine's stores do:
a page the recompiler compiled code from is found written to and its
blocks dropped, as with any store.

**What the emulated time costs.** The trap is charged as one
instruction of 100 cycles, the routine's work nothing more. The
recompilers keep the slice's count in a register of their own and do
not take it back from a hook, so charging a chosen amount there would
take each of the five backends; and nothing in the game waits on the
decoder's time: every caller calls it, uses its result and goes on.
So the load is as much shorter as the routine took.

**Options weighed.** The routine runs 6.6 SH4 instructions a byte it
writes on the loads traced (7.8 over the whole disc's streams, which
have more copies). A hand-written SH4 routine in a cave (no per-bit
test of the sentinel, two bytes a turn where a copy does not overlap)
was estimated from those counts at no better than about 4.5 a byte:
the copy loop is already four instructions a byte (load, `dt`, store,
`bf.s` with the add), and the core does not model the SH4's dual issue
(every instruction is a cycle), so the instruction count is the time.
That saves about a third of the routine's time; the trap saves all of
it, and the host's time too.

**Measured** (the recompiler, the clock pinned, from a state saved on
the way to the arcade mode's first fight with the option off, 29.8 s
from power on, the same presses after it):

| | Code Optimizations off | on (idle loops only, before) | on (with the decoder) |
|---|---|---|---|
| frames to the fight's first step | 299 | 299 | 296 |

Traced through the interpreter (one cycle an instruction), power on to
that fight: 44 calls, 1,196,257 bytes packed, 2,642,348 unpacked,
17,445,423 instructions (about 6 frames of the SH4's time); the fight's
load (both fighters, their weapons and the stage) is 24 calls,
1,854,244 bytes unpacked, 12.8 M instructions. Measured, the load is 3
frames of 299 shorter (1%): the rest of it is the drive. The host's time
for the whole load (0.37 s with the core's start) is the same within
its spread (medians 0.377 and 0.374 s over 20 runs each); the trap
unpacks the whole disc's 33 MB in 62 ms, so a fight's 1.9 MB costs the
host about 4 ms. The two fighters' unpacked data (`0x8C8D6C80` to
`0x8C8FB000`, `0x8CA95C80` to `0x8CD8B000`) is the same word for word at
the first step. Past it the fight is not word for word the option off's
from this state, any more than with the idle loops alone: the stage's
creatures and the camera move by the clock while the load waits.

**Tests.** `sc_test.c` runs the routine's own instructions (the
disc's, by a small SH4 of the test's) against the trap, memory compared
whole: empty and one-byte streams, literals of either sign, every
rounding of the end, copies of 32 and from 2048 back, runs, copies from
before the output, `0xFF` and empty flags, P2 addresses, the output
just behind the input, 300 random streams and 100 places that are not
streams; with the option off and for memory not taken, the trap does
the routine's first instruction and the routine goes on (the same
memory). Each of four breakages of the trap (a register, the order of
a `0xFF`'s reads, T, the stack) fails it. `patch_manager_test.c` holds
the code table to the idle loops' rules. With the disc, `sc_disc.sh`
finds every packed stream (`sc_lz_blobs.py`: the archives' pieces and
tables of parts, the program's own; a place is a stream where the
routine ends at its end, but for padding): 869 streams, 20,474,055
bytes packed, 33,464,068 unpacked, every one the routine's from the
trap, memory and registers (the 44 traced calls are among them); and
the first fight's load sooner, the fighters' data the same.

Jet Grind Radio (MK-51058) and Ikaruga have no such decoder: their
files are their data as it is (Ninja models and PVR textures in AFS
archives or loose), and profiles of their loads find nothing but copies
and clears (docs/patch-jgr.md, docs/patch-ika.md).

**Namco's LZSS.** Tekken Tag Tournament's (SLUS-20001, parallel-ps2's
`docs/patch-ttt-code.md`, its routine at `0x00364448`) is the same
format, bit for bit: flag bytes read from the lowest bit and ended by
their highest 1, 1 a literal and 0 a copy, a copy two bytes big-endian
with its length in the top 5 bits (0 is 32) and its distance in the low
11 (0 is 2048), copied forwards a byte at a time from what was written,
no window of its own (no 4 KB ring, no `0xFEE` start), a flag of 0 the
end. Namco's one LZ, in two games of 1999 and 2000. What differs is
code, not format: Soulcalibur's routine takes a flag of `0xFF` (seven
literals) in a path of its own and returns the length rounded up to a
word. Tekken Tag's copy loop was rewritten in place there (eight
instructions a byte to five); here the whole routine is the trap above.
Soulcalibur has no other decompressor that runs: the program has no
`0xFEE` (an LZSS ring's start) among its constants, and by the
instruction, power on through the menus to the first fight's load (3000
frames) is the display library's wait, polls (the memory card's at
`0x8C0BA4FE`, a delay of 10,000 turns at `0x8C0084F0`, the BIOS's at
`0x8C000776`), the models' routines below, the compiler's division
(`0x8C0FE858`) and this decoder; a fight (below) has one stream of bits,
the motion's, and no other loop that unpacks.

### The models' geometry and the fighters' motion

**Where a fight's frame goes.** The SH4 by the instruction (the
interpreter at one cycle an instruction, counting each instruction's
address), 300 frames of the first fight from a state, the timer the
game takes its randomness from held (`sc_words.py`'s 48 places), the
option off: 3,336,420 instructions a frame, 1,750,332 of them the
game's (the rest the display library's wait, `0x8C2247EA` and the
function it calls). By function:

| | per frame | of the frame | |
|---|---|---|---|
| `0x8C2247EA` and `0x8C22346C` | 1,586,088 | 47.5 % | the wait for the picture |
| `0x8C03CC1A` | 380,994 | 11.4 % | the strips into the store queues |
| `0x8C03CA9C` | 181,964 | 5.5 % | the lights into colours |
| `0x8C03C9EC` | 175,114 | 5.2 % | the light on the vertices |
| `0x8C03AB1C` | 99,372 | 3.0 % | of the scenery's models' pipeline (`0x8C03A9CC`'s) |
| `0x8C03C920` | 97,376 | 2.9 % | the bones' vertices (skinning) |
| `0x8C03C998` | 76,114 | 2.3 % | the projection |
| `0x8C03A9CC` | 63,898 | 1.9 % | the models' cull (Widescreen's) |
| `0x8C03CD18` | 55,015 | 1.6 % | the shadows' strips (a facing test, pair moves) |
| `0x8C046C5C`, `0x8C046D1C` | 54,976 | 1.6 % | the motion: its stream of bits |
| `0x8C0C37B2` | 44,769 | 1.3 % | a grid of bytes cleared and marked |
| `0x8C0497AC`, `0x8C049350` | 51,447 | 1.5 % | the bones' matrices, one at a time |
| the rest | 469,293 | 14.1 % | |

The models are drawn on the SH4 entirely, the accelerator given
vertices already lit and projected: the routines of `0x8C03C6xx` to
`0x8C03CDxx` are 31 % of the frame and 58 % of the game's own work.
There is no run-length or delta coding of geometry: the vertices are
floats, the normals floats, an index of 12 bits in the low half of w; it
is the strips that are packed (an entry of 8 bytes: two indices of 14
bits, the second's sign the strip's end, u and v as the high halves of
two floats, or a float u and an offset of the strip's). The motion is
delta-coded: no run-length. No quaternions, angles or `fsca`/`fsrra` in
any of it.

**The routines** (`core/patch/patch_sc.c`, "the models' geometry"):

- `0x8C03C920`, a bone's vertices: `(x, y, z, w)` by XMTRX into a table
  of 16 bytes a vertex, from the index in the first one's w on; then the
  vertices two bones share, each with its own index, the bone's part
  added to what is there. 219 calls a frame, 444 instructions a call.
- `0x8C03C9EC`, the light: each normal by a matrix of four lights, a part
  below 0 made 0, into another table (the low byte of the normal's z
  kept in the first byte); the shared ones added. 152 calls, 1,152.
- `0x8C03CA9C`, the lights into colours: by a matrix of their colours,
  each channel with a base added, cut at 255 and what is over made a
  highlight (its square, over 256, times the vertex's byte, over 256),
  two packed words a vertex. 4 calls, 45,491.
- `0x8C03C998`, the projection: x and y over z about (320, 240), 1/z
  kept; behind the eye all three by infinity. 8 calls, 9,514.
- `0x8C03CC1A`, the strips: a header of 4 bytes a strip (the group,
  drawn if its bit is set in the caller's mask, the offset of u and v,
  the count of entries), a vertex of 32 bytes an entry, written to the
  store queues and sent (`pref`) one at a time, the strip's last with
  its word 0 the end of strip. 20 calls, 19,050.
- `0x8C046D1C`, a pose of a motion: for every eighth frame the pose in
  halfwords, then for each frame after it a change for each halfword in
  a stream of bits read lowest first (`0x8C046C5C`, a call for each
  field): 2 bits saying 4, 8, 12 or 16 more, the change those as a
  signed number. 2.2 calls, 24,989, nearly all of it the reader: 58
  instructions a field.

**What was weighed.** The core charges one cycle an instruction, so a
routine in a cave is as much faster as it has fewer instructions. The
strips are loads and stores the store queues take a word at a time (a
pair move cannot write their word at 4, 12 or 20 of the 32): a few
instructions an entry come off of 23. The skinning and lighting loops
are already the SH4's FTRV with little around it. The reader of bits
could be inlined, a third of its cost. A trap does all of each at once,
in C on the host, the recompiler's 1.0 M instructions a frame gone; so
all six are traps.

**Exact.** Each routine is written again as the SH4 runs it, instruction
by instruction, every register kept: the same reads and writes in the
same order, the same words in the store queues sent at the same places,
every register, the FPU's banks, FPUL, MACL, T and FPSCR as the routine
leaves them, the words its pushes leave below r15. The arithmetic is the
core's own: FTRV's four products summed in turn in doubles and rounded
once (the interpreter's, `shil_canonical.h`'s, and the x86-64, 32-bit x86
and AArch64 recompilers', in that order; a float times a float is exact
in a double, so fused or not is the same), a NaN made the core's one NaN
(the x86 hosts'; the ARM hosts' default NaN), FTRC's limits; the C is
built with no contraction of a multiply and an add (`-ffp-contract=off`,
the Makefile) and runs in the SH4's thread, under the rounding and the
denormals the SH4's FPSCR set there. Every backend, the 32-bit ARM
recompiler's included, does FTRV and FIPR in doubles and FMAC rounded
once, so every routine is a trap on every host. With the
traps every backend that has them gives what its own recompiler gives,
so a state saved on one host goes on alike on another as it did before.

Left to the game (the trap does the routine's first instruction and the
SH4 goes on): Code Optimizations off; memory not main memory in P1 or
P2, or not aligned as the routine reads it; a count of 0 or over 65536;
FPSCR's PR or SZ set; the strips not to the store queues, or with the
MMU emulated in full, or a stream that does not end within 65536
entries; the trap's pushes are made again by the routine, as they were.

**Proof.** A build of the core for this, not in the repository, where
each trap does its routine into a log, puts memory back, and lets the
game's routine run on the recompiler with the interrupts held off,
returning to a second trap that compares: every register and every byte
the hook wrote, the store queues' 32-byte blocks the game sent (the
store queue's send wrapped) against the hook's, block for block. From
power on to the first fight and on (9000 frames), from power on with
the card's file through the title, the opening and the demonstration
fights (12,000 frames), and the first fight at FPS Unlock 120 (12,000
frames): 2,628,000 + 833,158 + 1,492,128 calls of the vertices,
1,824,000 + 621,714 + 1,008,568 of the light, 48,000 + 16,724 + 27,632
of the colours, 96,000 + 24,048 + 55,264 of the projection, 240,000 +
81,527 + 131,252 of the strips (289,990,624 blocks of 32 bytes sent) and
14,388 + 10,326 + 17,396 of the motion: none different, none left to
the game. And 20 frames with the whole of main memory compared after
each call (8,110 calls): the same but for a byte of the music's buffer
(`0x8C285C00`) the sound's DMA wrote while one call ran.

**Measured** (the first fight from a state, the timer held):

| | Code Optimizations before | with the geometry |
|---|---|---|
| the game's instructions a frame (interpreter) | 1,750,333 | 784,081 |
| traps a frame | 0 | 405 (100 cycles each) |
| the SH4's busy cycles a frame | 1,750,333 | about 824,600 (47 %) |
| host time a frame, the recompiler, 60 (ABBA, 8 runs each, 1800 frames) | 2.26 ms | 1.98 ms (-12 %) |
| host time a frame, FPS Unlock 120 | 2.20 ms | 1.81 ms (-18 %) |

(Host times with no screen: `headless.c`'s OpenGL that does nothing; the
rest of a frame is the sound's ARM7 and DSP, the accelerator's lists and
the recompiler's other blocks.) At 120 each picture is drawn by the
game's models again, 20 strip calls a frame, so the traps save twice as
often. The fight is the game's: `sc_disc.sh`'s "equal", "phases",
"ahead" and "fresh", with FPS Unlock and its traps, at 60, 90 and 120;
600 steps and 600 pictures in ten seconds with Code Optimizations
alone, as without. The traps take the SH4's time out of the frame and
nothing more; nothing the game does waits on it, and the randomness the
game reads from its timer is, as with the idle loops, another number at
another moment (held still, the fight is word for word the same).

**Not built.** The scenery's own pipeline (`0x8C03A9CC` the cull and
projection, which Widescreen writes again, `0x8C03AA3C` its light,
`0x8C03AA84` its colours, `0x8C03AB1C`), 5.7 % of the frame, and the
shadows' strips (`0x8C03CD18`, 1.6 %, `fschg` pair moves and a facing
test in floats), are the next of the same kind, not done here. The
bones' matrices (`0x8C049xxx`) are many small functions of a few
thousand instructions each.

**Tests.** `sc_test.c` runs the six routines' own instructions (as the
disc has them, checked against its boot file by `sc_disc.sh`) by a small
SH4 of the test's, with the core's arithmetic, against the traps:
memory compared whole, registers, FPUL, MACL, T, FPSCR and the store
queues' sends, 60 random calls a routine (NaNs, infinities, denormals
and the largest floats among the inputs), the cases left to the game
(the routine on from its first instruction the same), and broken
results (a register, a byte, an FPU register, T, FPUL, a block sent)
found. Each of these breakages of the hooks fails it: FTRV's products
rounded to floats, the allocate's store left out, FPUL from the wrong
channel, the shared light's byte left out, a strip's send left out, the
reader of bits' r1 off by one.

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

**What goes by the vertical blank.** At 90 and 120 every handler of
the vertical blank runs 1.5 and 2 times as often. Every store made
while an interrupt was being served was counted, a word and a second,
with the option off, at 90 and at 120 (the interpreter at the SH4's
real speed, 5 s of the first fight; two menus besides, off and 120),
and the readers of every word whose rate changed were traced.

- 2031 words of main memory are stored to by interrupts in the fight;
  for 793 the rate is the same at every setting. Among those is all
  the music's stream writes (`0x8C28DC00`-`0x8C28DE28`,
  `0x8C28FD74`-`0x8C290790`, `0x8C328A1C`-`0x8C329E70`: 5.4 to 64.8 a
  second, the sound chip's own pace) and all the disc's.
- Of the game's own code two stores change rate, and no other in the
  menus: the handler's count of blanks (`0x8C24A904`, held at sixty a
  second) and the word it makes of it (`0x8C24A908`, made of the held
  count again). The game reads the second in two places (`0x8C0C9450`
  sixty times a second at every rate, `0x8C0AE0C4`), both to see
  whether it is 0.
- The rest that change are the libraries' and the system's: the
  interrupts' own entry (`0x8C00198C`-`0x8C001ACC`), the display
  library (`0x8C31C9E0`-`0x8C31FB08`, `0x8C33C854`-`0x8C33DFCC`,
  `0x8C3409F0`-`0x8C34E9AC`, `0x8C379C80`-`0x8C37A1E8`,
  `0x8C37E034`-`0x8C391528`) and the pad's (`0x8C37CF50`-`0x8C37E008`,
  `0x8C21EEB8`). No code of the game reads any of them. The libraries
  read them from the game's turn in three places: the wait of every
  turn (`0x8C2247F0`-`0x8C22481A`), the display library once a picture
  (`0x8C237D2C`-`0x8C237E26`), and the pad's own reading
  (`0x8C240402`-`0x8C240628`, `0x8C241110`), sixty times a second at
  every rate: once a step, since the loop's call of the pads is left
  out of a turn that does not step.
- To the chips an interrupt writes at the blank's rate from the
  display library and the pad's alone (the graphics chip's registers,
  the pad's transfer). The sound chip is written to at the same rate
  at every setting.
- The menus: the main menu with a direction held (the cursor's
  repeat), START, the fade to the character select and directions held
  there were compared word for word, 480 turns: the same at 60, 90 and
  120 as with the option off, but for the music's words.

**Sound.** From a state of the first fight, the same pad given to the
same steps, the timer held: 151 s through the first stage, the screen
between and into the second, captured at every setting.

- The music's place in its stream (`0x8C28DDA4`, bytes) against
  emulated time over the 61 s it plays through with no pad: 88200.15
  bytes a second with the option off and at 60, 88200.30 at 90,
  88199.89 at 120: 2 and 3 parts in a million, 0.4 ms in two minutes.
  (What plays after the fight is lost does not play at one pace with
  the option off either, and tells nothing.)
- The sound's envelope (`drift.py`, windows of 10 s) at 90 and at 120
  against 60: no lag, to 4 ms, through the 85 s of the first stage;
  then 0.15 s (90) and 0.2 s (120) sooner in one step, where the next
  stage is read from the disc and the read takes that much less; and
  steady from there through the second stage's 55 s (148 to 160 ms at
  90, 204 ms in every window at 120). No tempo in either music.
- Against the option off the same captures drift by a thousandth: at
  60, 90 and 120 the fight's steps are 1/60 s and with the option off
  1/59.94 s, so its sounds (hits, voices, the announcer) come a
  millisecond earlier each second, while the music, which the sound
  chip paces, stays where it is: at 60 the windows the music fills
  show no lag (at 20 s and at 50 s) and those the fight fills show 16
  ms at 10 s, 40 at 40 s, 80 at 80 s. That is the display of exactly
  60 Hz, at `60` as at 90 and 120.
- Two runs with the option off: no lag, in any window.

**Turns that take more than a vertical blank's time, with the option
off** (the console's slowdown, as this core has it): none in 9000
frames of arcade mode from the first fight (attacks, throws, K.O.s,
their replays, the screen between two stages, the second stage), and
none in the 7990 frames from the opening film's start through the
title and the demonstration fights. The 758 frames from power on that
show no new picture are the logos and the disc being read. The title
owes no slowdown.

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

| scene (arcade mode, Kilik, but the last two) | steps compared | 60 | 90 | 120 |
|---|---|---|---|---|
| first fight, 37 presses | 1, 2, 3, 5, 50, 300 | same | same | same |
| guard and attack together every 1.25 s: a throw, hits, being put out of the ring, "Out of the ring", its replay, the lose pose | every 150 to 1800 | - | same | same |
| an attack every second through the first stage to its end (K.O.s, their replays), the screen between and the second stage | every 300 to 6600 | same | same but the clock | same but the clock |
| two players, Kilik and Xianghua, each pad an attack or a guard every 0.7 and 0.9 s and a direction held now and then | every 200 to 2400 | same | same but a picture's numbers | same |
| the main menu, a direction held; START; the character select, a direction held | every 20 turns to 480 | same | same | same |

"The clock": the sound chip's clock of seconds as a library keeps it
(`0x8C33C854`, read at every blank) is one second apart after the
screen between the stages, where the next stage is read from the disc
in 0.15 s less; nothing else differs. "A picture's numbers": at 90 one
step in three has no picture of its own, and the 74 numbers the
picture makes for that stage (`0x8CD82550` to `0x8CD82BF8`, as
`0x8CB35CC0` on the first stage) are then its one picture's, drawn
between two steps; the picture alone writes and reads them (traced).
The stage of the two players' fight was the game's choice, and it and
the scenes above stand for a soak as well: nothing stopped.

Between the first stage and the second the next stage is read from the
disc (the "VS" screen): the fight's count stands still for 238 turns
with the option off. The read takes about the same time at every rate
(4.0 s off, 3.8 s at 120).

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
- (Not run again since a save came to drop what is kept.) A run ended
  in the middle of every third picture, as the core's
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

- **A core that has not run the game**: a state saved in the fight
  with pictures being drawn between two steps, loaded into a new
  process, reaches 900 frames on at 90 and 1200 at 120 the state the
  run that saved it reaches, byte for byte (`sc_disc.sh`, with the pad
  in it; so it does with no pad and the timer running). Before what is
  kept was dropped at a save, 644591 and 544509 bytes differed: the
  core that went on drew its next picture between two steps and the
  one that loaded drew the step's own, the picture took another time,
  and the step after it read another timer: the generator's state
  (`0x8C159060`) was another's from the first step on.

**The bounds** (the most seen, of the bound):

| at 120 | throw, ring out | both stages and the screen between | two players | menus |
|---|---|---|---|---|
| steps | 2715 | 7350 | 3015 | 555 |
| words put between two steps, of 32768 | 5776 | 7358 | 6303 | 8008 |
| words of a list a step sent, of 32768 | 4448 | 20560 | 4336 | 12984 |
| bytes a list reached, of 1048576 | 17824 | 82272 | 17376 | 51968 |
| words a picture wrote of the game's variables, of 4096 | 19 | 19 | 25 | 0 |
| views that jumped (cuts) | 4 | 16 | 1 | 1 |

No bound was reached in these, nor the 16 volumes. The opening was not
run again for them: at the last stage of this work it sent a list of
38400 words, more than is kept of one, at 174 of its 2415 steps (those
lists' numbers were the steps'), and reached no other.

**The pause menu** (a state of the maintainer's: stage 2, Xianghua and
Sophitia, 1P PAUSE open). What is drawn of each frame
(`HEADLESS_DRAWN`: the vertices the core draws), from the state with
the menu walked through (pause, COMMAND LIST and back, OPTIONS and
back, 11 s): frames whose drawing is unlike both frames beside it,
which agree with each other:

| | off | 90 | 120 |
|---|---|---|---|
| 4275b10 | 2 | 287 | 1158 |
| now | 2 | 1 | 0 |

(The 2 with the option off, and the 1 at 90, are the game's own: a
frame with 24 vertices more, once.) The panel's box on the pictures
(mean grey level inside it, 0 to 255) on frames 20 to 27 after the
state: off 55 54 54 54 54 53 53 53; 4275b10 at 120 178 54 178 55 178
55 177 55; now at 120 54 54 54 54 55 55 55 55, at 90 55 55 55 55 55 55
55 55. The command list's fade in (the whole screen's mean, from black
to 49): 4275b10 at 120 every second picture at 49 throughout the fade
(47.2 2.1 47.5 7.6 47.6 13.5 ...); now as with the option off. The
pause window is 2.6 KB sent straight; the command list's fade, 96
bytes to the second list.

**Running**, from memory: each fighter's root as drawn (the pose copy
the step wrote, +0x70 and +0x78: x, z) and the view's place, how far
each moves into the pictures of a step, by the picture's place (the
part of the way it is drawn at), as a share of the most. Three scenes
with the timer held: the maintainer's (his state, the menu closed,
RIGHT held 5 s; Xianghua in a hit reaction), and from the first
fight's state RIGHT held (a walk) and RIGHT tapped then held (a run).

| | parts | 4275b10: fighters 1 and 2 | now: fighters 1 and 2 | view, both |
|---|---|---|---|---|
| 120, his | 1/2, 1 | 0.10 : 1, 0.09 : 1 | 1.00 : 1.00, 1.00 : 0.99 | 1.00 : 1.00 |
| 120, walk | 1/2, 1 | 0.12 : 1, 0.06 : 1 | 1.00 : 1.00 both | 1.00 : 1.00 |
| 120, run | 1/2, 1 | 0.09 : 1, 0.06 : 1 | 1.00 : 1.00 both | 1.00 : 1.00 |
| 90, his | 2/3, 1/3, 1 | 0.29 : 0.25 : 1, 0.28 : 0.24 : 1 | 1.00 : 0.96 : 0.95, 1.00 : 0.98 : 0.95 | 1.00 : 1.00 : 0.99 |
| 90, walk | 2/3, 1/3, 1 | 0.29 : 0.26 : 1, 0.27 : 0.23 : 1 | 1.00 : 0.94 : 0.95, 1.00 : 0.97 : 0.94 | 1.00 : 0.99 : 0.99 |
| 90, run | 2/3, 1/3, 1 | 0.29 : 0.24 : 1, 0.28 : 0.23 : 1 | 1.00 : 0.98 : 0.96, 1.00 : 0.96 : 0.93 | 0.98 : 0.99 : 1.00 |

So on a picture between two steps a fighter stood where the step
before had it (at 120, a tenth of the way), and the view moved on: a
fighter running forward was dragged back by the view on one picture
and jumped on the next. At 90 the parts are uneven by what moves on a
curve between two steps' places (the third and two thirds of the way
are of the line between them). `sc_disc.sh` holds the walk at 90 and
120 to 0.9 at least (`motion`); it reads `0x8C27CF00`, which 4275b10
has not.

On the screen (the accelerator's input, a build that writes it out):
the move of the fighters' polygons (`0x808C000E`, the textured ones
the fighters are made of) from a step's own picture into the next and
from there into the next own, his scene with the timer held, at 120:
4275b10 2978 and 6283 pixels (0.47 : 1), now 2858 and 2826 (1.01 :
1); the fighters' shadows 0.45 : 1 then, 1.04 : 1 now; the scenery's
sprites only on the steps then (19 685 and 0 pixels), 1 : 0.70 now.
In the first fight's walk the fighters' polygons are 0.86 : 1 now:
some of them (which was not found) are drawn from what is not put
between two steps.

**What was measured of the lists before was not what was drawn.** The
lists are sent to the accelerator at the end of the turn, after the
picture and the fade; what was put between two steps in them was put
back right after the picture, before they were sent. So the shadows
of the creatures (below), the 2D of the same shape, and everything
else put between two steps in a list, were measured in the game's
memory as the picture left it and never drawn: on the screen they
followed the steps. They stay until the lists are sent now. The
numbers below are of the memory as it is sent now; they were not taken
again from the accelerator's input.

**The shadows the step sends**, first stage (the rats'), 7.5 s of
walking, running round and attacks. The number: the middle of a
volume's corners on the screen, less where the creature it belongs to
is drawn (its place in memory as the picture had it, `+0x20` of its
object among the effects', through the view the picture had,
`0x8C266D24`, a length of 576.7 and the middle of the screen: found
from the volumes themselves, which lie on the floor to 0.0006), on a
picture between two steps against the same on its two neighbours that
are steps' own.

| | 90 | 120 |
|---|---|---|
| volumes on pictures between two steps | 900 | 936 |
| as the step sends them: mean, 95 of 100, most (pixels) | 3.00, 10.0, 33.5 | 2.83, 9.2, 28.4 |
| moved: mean, 95 of 100, most | 0.78, 3.5, 15.6 | 0.014, 0.06, 0.92 |
| the creature itself, from between its two steps' places | 1.30 | 0.014 |

At 120 a picture between two steps has a step's own on each side. At
90 two of three have one a step and a third away, and what moves on a
curve is that far from the line between them (the last row): the 0.78
is the measure's, not the shadow's.

**The fighters' shadows** were said by this document to follow the
steps. They do not: the picture makes them, from the memory it is
drawn from. Of 391 pictures between two steps at 120 none had the
volumes of the step's own picture; and where a volume had the same
triangles in a picture between two steps and in both its neighbours
(138 volumes), its corners were 0.61 pixels from the step before's
and 0.74 from the step's, which were 1.11 apart: half way.

**Words put between two steps that were no numbers**: counted when a
word that has been one later holds what cannot be a number.

| at 120 | first stage, 2700 steps | throw, ring out, 2715 | both stages and the screen between, 7350 | two players, 3015 | opening, 2400 | menus, 555 turns |
|---|---|---|---|---|---|---|
| an integer or a packed word, before | 216 | 253 | not counted | 307 | 748 | not counted |
| now | 0 | 1 | 425 | 19 | 78 | 1183 |
| an address (memory given to another use), before | 1011 | 1815 | not counted | 1402 | 109 | not counted |
| now | 0 | 7 | 39 | 7 | 44 | 25 |

What they were, one by one, and what was done:

- the sparks' colours (`0x8C8B6874` every 0x100, 86 of the 216): the
  word after a sprite's parameter is left out, by what stands before
  it;
- the libraries' words (`0x8C31CA24`, `0x8C33CD60`, `0x8C37C...`, a
  few in each scene): the libraries' memory is left out;
- the effects' pool (all the rest of the first stage's and all its
  addresses, at `0x8C68A000` to `0x8C693000`): records of numbers,
  counts and addresses the step makes anew each time, not in the same
  places. Left out, from its head, whose address the game keeps at
  `0x8C27D988` (`0x8C689C40`, beginning with the word `0x6666656F`), to
  the end the head names at +0x10 (`0x8C697828`). No picture reads a
  word of it (the picture's reads traced, 5 s of attacks). A fight of
  two players, 1500 steps: 0 and 0 as well;
- a number that becomes the largest there is (`0x7F7FFFFF`, for none)
  was a number, and is no longer counted.

What is left has no rule here:

- the screen between two stages: of the long run's (361 when its pad
  is given in real time, where they were looked at), 350 fall in the
  460 steps in which the next stage is read from the disc and the heap is
  given to its pictures and tables (`0x8C8B6000` to `0x8C8BF000`, the
  effects' objects made anew; `0x8C433C44`-; `0x8C78A000`-). They are
  what the count is for: memory given to another use;
- in the fights, the other 11, looked at one by one: eight "addresses" that are numbers grown small (a number
  between -2^-38 and -2^-36 has `0xAC` or `0xAD` at its top, as an
  address of main memory's other mirror has: `0x8C2522E0`,
  `0x8C25A9F8`, `0x8C263A74`), which the count takes for addresses and
  which are then never put between two steps again; two numbers grown
  past 2^24 (`0x8C8BE020`); and one colour of an effect that is not a
  sprite's (`0x8C8B8F38`, `0xA7FFFFFF` to `0xACFFFFFF`). The two
  players' 26 were not looked at;
- the menus': bytes of a picture the character select's step unpacks
  at `0x8CC6F000` to `0x8CC7C000`, where its dark parts look numbers.
  No picture reads them (traced): what is put between two is put back
  unread;
- the opening's: 25 colours of nothing but their top byte
  (`0x8C64B5D4` every 0x30, `0xCA000000` to `0xCC000000`), 39 words of
  `0x8C60F000` to `0x8C616000` that were 0 and become flags, and what
  the film gives to another use. Whether a picture reads them was not
  traced.

**Pictures** (not taken again since the last stage of this work). Mean difference of consecutive pictures (grey levels) in
a stretch of attacks at 120: 4.3 4.7 3.8 4.5 5.1 4.7 5.2 4.9 5.7 4.9
(even; with nothing put between two steps every second one is 0). At a
cut of the view: 16 15 32 0 13 13 13 (the cut, then the step's two
pictures alike, none between two views).

**The opening's pictures** (`tools/gl/gl_frames.c`: llvmpipe, the
mean brightness of each picture, 0 to 255). The maintainer's state of
the flight through the clouds, 150 frames in at 60 (300 at 120): with
the option off 121, 120, 120, 121; before, at 120, 120.5, 3.2, 120.8,
3.3, 120.5, 3.2 (every picture without a step had the smoke in front
and none of the clouds); now 122.8, 121.6, 121.7, 121.3, 121.3, 121.0.
The whole attract loop from power on with the game's file on the card
and no pad (the logos, the opening, the title, the demonstration
fights: 200 s): pictures outside the range of the two beside them where
those agree (to 3%; outside by 2 grey levels and 5%), and darker than
half of both:

| | pictures | outside | darker than half |
|---|---|---|---|
| off | 12000 | 5 | 7 |
| 120 | 24000 | 1 | 0 |
| 90 | 18000 | 2 | 2 |
| 120, the straight blocks kept but the lists' texture coordinates put between two steps | 24000 | 39 | 0 |
| 90, the same | 18000 | 41 | 2 |

The film's own cuts and flashes are what off has; at 90 its two dark
pictures and two bright ones are those (a cut to black, a flash), and
the one at 120 is the model of another shot (Not right yet). Before,
the drawing alone (`HEADLESS_DRAWN`, no screen) had a picture drawing
less than half of both beside it 1950 times at 120 and 974 times at 90
in the same loop (off: 10, the film's cuts), and none now but the film's
cuts at 90 (4). The fire (Mitsurugi before it, 102 s in at 120): some pictures
between two steps 9 to 14 grey levels darker than both beside them
(105.8 between 117.6 and 116.5; 109.1 between 119.8 and 121.4) and
smeared, its texture's coordinates put between two steps as numbers;
the same pictures now 116.5 and 121.4. `sc_disc.sh` holds three
stretches of the opening to it (the
flight, the fire, the light before the title), 4 s each from states
made from the disc, against the option off from the same state:
before, 440 of 450 pictures (flight, 120), 15 (fire) and 334 (light)
were unlike the two beside them; with the straight blocks kept alone,
the fire's 15 (14 at 90); now none.

**Circling** (the maintainer's state of Xianghua and Mitsurugi on the
wooden deck, at the next round's start; the timer held, so off, 90 and
120 are the same fight: UP held 4 s, DOWN held 4 s, UP tapped and held
4 s; the pad given at the same steps). From the game's memory, before
and now alike: each fighter's root, the view's place and the view's
turn about the upright move as much into every picture of a step (1.00
: 1.00 at 120; 1.00 : 1.00 : 0.99, 0.98 : 1.00 : 0.98, 1.00 : 1.00 :
1.00 at 90); the turn on every picture between two steps is the part of
the short way round from the step before's that the picture is drawn
at (751 pictures at 120, all at 0.500; at 90 at 1/3 and 2/3); the view
stays a turn (its rows' lengths 0.9993 at the least); the floor between
the fighters on the screen moves 1.00 : 0.99 and 1.00 : 0.98 : 0.99
(cuts left out); a fighter's length on the screen, hips to head, is
outside its two steps' by more than they are apart on 3 of 1502 at 120
(5.2 pixels at most). What did not move with them is what the step
sends, from the accelerator's input (a build that writes out each
frame's polygons: the middle of each on the screen, matched to the
nearest like one of the frame before), into the picture between two
steps against into a step's own:

| | before, 120 | now, 120 | before, 90 | now, 90 |
|---|---|---|---|---|
| the scenery far off, sprites (`0xA0840109`/`0x8491...`) | 1 : 0.41 | 1 : 0.98 | 0.88 : 0.46 : 1 | 0.98 : 0.96 : 1 |
| the scenery far off, strips (`0x80880009`/`0x94B1...`) | 1 : 0.00 | 1 : 0.99 | 1 : 0.00 : 1 | 0.99 : 0.99 : 1 |
| the far shore (`0x80880009`/`0x0C91...`) | 1 : 0.00 | 1 : 0.99 | | |
| a lens flare (`0xA084010D`) | 1 : 0.15 | 1 : 0.72 | 0.99 : 0.19 : 1 | 0.93 : 0.75 : 1 |
| the fighters and the stage (`0x808C000E`) | 1 : 1.00 | 1 : 1.00 | 0.99 : 0.99 : 1 | 0.99 : 0.99 : 1 |

The reprojection was checked against the option off first: a far
sprite where the next frame's view shows the place the frame's showed
it at is 0.40 pixels from where the next frame has it (2.28 moved), the
far shore's strips 0.55 (15.4 moved). `sc_disc.sh` holds the first
fight's circling to the memory's numbers (`motion`); `sc_test.c` holds
the scenery that turns with the view (`view_turn`), the 2D's texture
coordinates (`packed_uv`) and the straight blocks past 16 KB
(`big_direct`), each failing on the code before.

**The menus and a fight to the continue screen**, the same measure:
from power on with the game's file on the card, START at the opening
and the title, A through the main menu, ARCADE and the character
select (Kilik), the VS screen, the stage's introduction, then no pad:
both rounds lost, the opponent's win pose, the continue screen (175
s): off 8200 pictures, 1 outside, 0 darker than half; 120 16400, 0
and 0; 90 12300, 0 and 0. Not run: the ending (arcade mode won), time
attack, survival, team battle, mission, the museum, two players.

**The SH4's instructions a vertical blank** (the interpreter, the fight
standing): off 3,336,427 (all of them: the wait spins); Code
Optimizations 1,731,587; 90: 1,570,003; 120: 1,488,730, of the same
3,336,427 a blank has at each rate's speed. Steps and pictures made
were the same with and without.

### The fighters' bones between two steps

A fighter's pose copy is 106 matrices of 4 by 4, one a bone, in the
world: three rows of its turn (with scale: the weapons' are 0.93 and
0.98), a row of its place, the fourth column 0 0 0 1; bones the fighter
has not are all 0, and a few are a place alone (no turn, the fourth
word 0 or 1). The game builds them from the motion's halfwords
(`0x8C046D1C`) through many small functions (`0x8C0497AC`,
`0x8C049350` and the ones they call through a table at `0x8C156500`),
then blends motions, turns the head and arms toward the opponent and
joins two fighters in a throw before the picture's skinning
(`0x8C03C920`) reads the matrices. Putting the decoded halfwords between
two steps and running the game's own bone code again for each picture
(the cleaner way in principle) would miss all of what comes after the
decode, and would run game code a second time a picture inside the
step's state; so, as Tekken Tag Tournament's parallel-ps2 helper does,
the final matrices are taken apart.

Word by word, a bone that turns far over a step shrinks (its rows grow
shorter, to nothing at 180 degrees half way) and limbs come out shorter
or longer than at either step. Measured from every picture of 270 steps
(the title's record of both copies, the timer held; ref = the two steps
either side; "segment" = a bone to the one it hangs from):

| | word by word, 90 | 120 | bones, 90 | 120 |
|---|---|---|---|---|
| attacks and throws: segments off both steps' lengths by more than 1% (5%) | 2049 (247) of 49441 | 2462 (304) of 46561 | 0 (0) | 0 (0) |
| the same, the most | 41.7 % | 44.3 % | 0.3 % | 0.3 % |
| a bone's turn shrunk by more than 1%, of 74881 | 5634 (to 0.21) | 6597 (to 0.41) | 0 | 0 |
| circling (the maintainer's state): segments off by > 1% (5%) | 1942 (289) of 68865 | 4836 (998) of 69403 | 0 (0) | 0 (0) |
| the same, the most | 45.6 % | 76.7 % | 0.1 % | 0.2 % |
| circling: bones' turns shrunk > 1%, of 98455 | 4051 (to 0.05) | 9671 (to 0.08) | 0 | 0 |

How: each bone is hung from the bone before it that it keeps stillest
against (its place in that bone's frame the most nearly the same at
both steps, within half the reach and no more than the bone moved in
the world: found from the two steps alone; the skeleton a fighter has
is not read anywhere). Its turn against that bone is split into a turn
and a lower triangle (scale and shear); the turns become quaternions,
the newer flipped onto the short arc, and are put between the two by a
normalized line whose part is corrected to the arc's (within a
thousandth of a radian of a spherical blend, no sine or arc cosine, the
same on every host); the triangle and the place go in a line; the bone
is set on its parent as drawn, in order. A bone with no parent that
keeps still is put between the two in the world; one that jumped by
more than the word-by-word rule allows, or turned more than 150
degrees, or has a turn at one step only, is the newer step's. A copy
with anything but numbers to 2^24, or bones whose fourth column is not
0 0 0 1, goes word by word as before, and so does what comes out if
any of it is not such a number. Both copies of a pose are done (the
step's, and the other, which the weapons are drawn from); the newest
copy's words are left out of the word-by-word pass.

The work is split: what depends on the two steps alone (the bones'
kinds, which each hangs from, the jumps, the quaternions on the short
arc, the triangles, the local places) is made once a step, when the
step's pose is taken; the other copy's is the one the step before made
for its newest, kept while its words are the same (536 of 538 times).
A picture only blends the turns, four bones at once (SSE2 on x86, NEON
on AArch64, the scalar path elsewhere, the same operations in the same
order: `sc_test.c` runs both and they agree to the bit), and chains
each bone onto its parent in order. Host cost on x86-64 (a 2.1 GHz
Xeon, both fighters, medians of five runs over 270 steps; the machine
was loaded, the spread is wide):

| | 90 | 120 |
|---|---|---|
| all made at each picture (the first form) | 351 us a picture | 243 us a picture |
| made once a step | 109 us a step | 147 us a step |
| a picture between, SSE2 | 18 us | 31 us |
| a picture between, scalar | 28 us | 29 us |
| host instructions a picture between (callgrind) | 1,201,846 before, 99,378 now | 454,923 before, 74,389 now |

The blend is a small part of a picture's work (most is chaining onto
the parent and writing the words), so four lanes at once save little
there; the candidates' distances a step are four at once too. The whole
run (1800 frames at 120, ABBA, host CPU seconds) was within the noise
of the word-by-word build in the first form already (2.38 against 2.40
ms a frame).

Nothing of this is in a state or decides anything: the step's memory
is the same after it (`sc_disc.sh`'s "equal", "phases", "ahead",
"fresh"); at OFF and 60 none of it runs. `sc_test.c`'s `bones` holds
it (fails 9284 times on word by word), and `sc_words.py`'s `bones`
holds the disc's fight to it at 90 and 120 from the title's record:
word by word 324 and 345 of 449 pictures had shrunk bones and 210 and
234 limbs were off both steps' lengths (by up to 25.8 %); now none.

Left as it was, or new: a joint that turns more than 150 degrees in
one step is the newer step's on the picture between (19 of about
125,000 bone-steps in three fights); and since a bone is now carried
round its parent's arc, a joint's place can fall off the straight line
between its two steps' places: in 961 pictures of the attacks at 120, 8
had a joint farther from both steps' places than those are from each
other by more than 0.01 (the most 0.38 of the game's units, a wrist in
a throw whose elbow turned 144 degrees). Word by word has none of
those, being the line.

## Widescreen

Option `reicast_patch_sc_widescreen`: OFF, `16:9`, `21:9`, `32:9`. The
manager's fourth table (`wide()`, written at every vertical blank while
`ready()` finds the game's program, the game's own words at OFF,
and at once when a state is loaded, whatever FPS Unlock is at). With a
shape in force the core draws the picture that wide (the widescreen
hack's way, `settings.rend.WideScreenNum` / `WideScreenDen`: 4/3, 7/4 and 8/3 of 4:3's
width, so 853, 1120 and 1707 pixels at 1x), tells the frontend that
aspect at load, needs neither the Widescreen Hack nor the widescreen
cheats option, and turns the game's widescreen cheat off (`cheats.c`).

**Why not the cheat's projection.** The cheat writes 0.75 to
`0x8C266C28`, the horizontal scale the camera (`0x8C03E9C0`) puts into
the view at `+0x194` and the projection at `+0x54` (base `0x8C266C10`:
640, 480, 320, 240, 614.71, 55, the scale, 0.92). That squeezes the
3D into 640 to be stretched again by the frontend, and stretches the 2D
with it. The hack draws the game's own projection with the picture
wider instead (Hor+): the 3D is right and the 2D stays 4:3 in the middle
without telling them apart. It is also the only one of the two that
leaves the game alone: with the scale written, the fight's memory after
one step differs in 103 words (`sc_words.py wide`, tried); the views are
read by the step. FPS Unlock's pictures between two steps project with
the game's own focal length (`SC_FOCAL`) and need the scale at 1.

**What the game leaves out past 4:3, and what the table writes.**

| where | what it does | written |
|---|---|---|
| `0x8C03A9CC` (27 words) | projects a model's vertices; counts those with abs(x - 320) < 320 (`fcmp/gt fr3,fr8`, fr8 = 320 the middle and the limit); nine callers leave the model out at 0 | written again in place with the limit in fr11 from a fourth word of its table, `mova` for the literal, without the `movca.l` (a cache hint) that took the room: 426.67, 560, 853.33 |
| `0x8C070528`, `0x8C07052C` | the scenery far off (`0x8C070476`): a sprite left of -100 or right of 740 is left out | -240, 880; -415, 1055; -800, 1440 |
| `0x8C070854`, `0x8C070858` | sprites of `0x8C070778`: -80, 720 | -213.33, 853.33; -380, 1020; -746.67, 1386.67 |
| `0x8C08D97C`, `0x8C08D980` | sparks of `0x8C08D90E`: x below -100 or above 740 (the -100 is the top's too) | as the scenery's |

Each limit is as far from the middle as the game's, times the width in
4:3's (the cull's 320 x 4/3, 7/4, 8/3). The other two `fabs`/`fcmp`
pairs found near the camera, `0x8C03D2E4` and `0x8C03D328`, are no
culls: they compare an angle's speed with 0.0001 (`0x8C03D2C4`) and stop
it.

**2D that fills the screen.** The game draws its 2D in 0..640, so the
hack leaves it 4:3 in the middle. What is meant to cover the screen is
drawn across the whole picture, a unit past each side:

- the fade (`0x8C02014C`): its rectangle 0, 0, 640, 480 (z 3333) at
  `0x8C020388` (`fldi0`, `mova` of 640, 480, 3333) is taken from a table
  of four words in the padding after the function (`0x8C020408`: -107.67,
  -241, -534.33; 855.33, 1122, 1708.67; 480; 3333). The registers at the
  call are the game's (r3, fr3 3333, fr4 0).
- every rectangle of colour the game draws as wide as its screen, by
  its rectangle function `0x8C0632BE` (x, y, w, h, z at r4; w of 639 or
  more): one hook (`0x8C063334`, a `bra` whose delay slot is the copy of y)
  to a routine in the padding at `0x8C0630E4` that puts x at the picture's
  left (-107.67, -241, -534.33 with a unit to spare) and takes it from
  x + w, with its two literals at `0x8C0631B0` (639.0 as an integer, x).
  It is the options' green and their help band (also the main menu's),
  the character select's band, the band behind NEW CHALLENGER!!, the
  versus screen's two bands, the black of the logos (the flight through the
  clouds showed at the sides of a 4:3 box) and the red of the opening.
  This replaces a table entry a band: a rectangle the game draws narrower
  is the game's.
- the black bars of the game's film-like scenes (`0x8C126970`,
  `0x8C126984`: 0, 0, 640, 48 and 0, 432, 640, 48, drawn by `0x8C0631D0`
  from `0x8C093B34`): their left and width; the game reads them and never
  writes them.
- the stage's opening (a window that opens out of a line, white fading)
  sets a pixel clip smaller than 640x480 for about a second. A title's
  wide picture (`settings.rend.WideScreenWindow`, set with the hack's
  numbers by the Patch Manager) draws that window as wide as the picture
  is wider: an edge at the game's side goes to the picture's, the others
  move out from the middle by the same ratio as the 3D's
  (`transform_matrix_clip_x`, all the renderers).

Left 4:3, centred, because the art is 4:3 and wider would be made up: the
title, the main menu, the museum, the versus screen's portraits and
background, the mission map, briefing and mission versus's pages, the
options' tile pattern (a grid of 64-unit sprites, which would need a
wider grid) and the opening's film strip (a sprocket column drawn at
x 600). The HUD (life bars, timer, names, counters, round marks, replay
and K.O. words) is drawn in 0..640 and is left in the middle at every
shape, as Jet Grind Radio's: pictures at each shape show it legible and
level, and edge-anchored bars at 32:9 would be 1700 units apart.

`ready()` looks for the game's program (see "The film player first",
below).

**Measured.** Holes: pixels in the sides past 4:3 black with the table
and not black with every limit of the table at 1e6 (a build made for it),
ten pictures over 280 frames, the timer held still
(`sc_words.py`'s literals):

| scene | 16:9 | 21:9 | 32:9 | the hack alone, 16:9 |
|---|---|---|---|---|
| Valentine Mansion (fight) | 0 | 0 | 0 | 13,809 |
| Money Pit | 0 | 0 | 0 | 0 |
| Money Pit, the view turning (UP held) | 0 | 0 | 0 | 29,757 |
| Takamatsu Castle | 0 | 0 | 0 | 0 |
| the lake (the attract's Kilik) | 0 | 0 | 0 | 0 |

Run at 32:9 and looked at (arcade from the character select with a pad
that attacks and moves at random, 26,000 frames, every 350 to 400th
picture): the first fight's Money Pit, Valentine Mansion, Maxi's stage
(third: ruins, ships and a grey sky), the Emperor's Garden (fourth) and
Palgaea Shrine (fifth, Astaroth's, in lava), with their K.O.s and
replays. No backdrop ends inside the view in any of them. The black in
them is the stage's own: the Money Pit's doors (31 % of the side pixels
at most, in a frame where the view turns to them) and the corridor and
dark arches of Valentine Mansion (26 %, against 2.8 % in the still).
The Money Pit's wall at the right is a panel of its own, past which the
next is darker.

Against the build with no limits the side pixels differ by more than 24
levels in none of Valentine Mansion's, Takamatsu's or the turning Money
Pit's pictures, and 6 and 4 in Money Pit's at 16:9 and 21:9 (a spark).
Black that is the scene's own: Valentine Mansion's dark beyond its
floor (2.8 % of the side pixels at 32:9), Money Pit's dark doors.

The SH4's instructions a picture (the interpreter, Code Optimizations
on, 600 frames from each state, the timer held still) and the vertices
the tile accelerator is given a picture:

| scene | OFF | 16:9 | 21:9 | 32:9 |
|---|---|---|---|---|
| Valentine Mansion | 1,677,779 / 15,724 | +1.2 % / +3.6 % | +2.6 % / +6.8 % | +3.1 % / +7.9 % |
| Money Pit | 1,727,814 / 16,361 | -0.2 % / +0.1 % | -0.1 % / +0.3 % | +1.8 % / +4.6 % |
| Money Pit, turning | 1,731,895 / 15,852 | +0.6 % / +1.8 % | +1.3 % / +3.6 % | +2.9 % / +7.3 % |
| Takamatsu | 1,669,595 / 15,182 | -0.1 % / +0.1 % | +0.0 % / +0.1 % | +0.1 % / +0.2 % |
| the lake | 1,374,242 / 9,718 | -0.2 % / 0 | +1.4 % / +4.4 % | +1.6 % / +4.7 % |

(The rewritten cull runs three instructions fewer a vertex, which is
where a shape draws no more and costs less.) Pace: 600 steps and 600
pictures in ten seconds with FPS Unlock off, 600 steps and 1200 pictures
at 120, at every shape, in Money Pit, Valentine Mansion, Takamatsu and
the turning Money Pit; FPS Unlock's SH4 speeds are left as they are.

Pictures were looked at, at every shape, of those scenes, the character
select, NEW CHALLENGER!!, a fight of two players (Kilik and Xianghua in
the Emperor's Garden, joined with the second pad's START), FPS Unlock at
90 and 120 with the view turning, and the main menu's modes.

**The game is the game.** `sc_words.py wide`: at 16:9, 21:9 and 32:9,
FPS Unlock off and at 120, the fight's variables and heap after 1, 2, 3,
5, 50 and 300 steps are the option off's; a state saved at 32:9 and
loaded with it off goes on as the option off's fight; running ahead at
32:9 every frame run from a state loaded is the frame it was. A table
that writes one of the game's variables (the cheat's scale, tried)
fails it. `sc_disc.sh` also holds that each wider shape draws more in
the fight (vertices in two seconds: 3,690,011 OFF, 3,692,429, 3,969,389,
3,972,833; with the limits left at the game's they are all the same).
`sc_test.c` runs the rewritten cull and the fade's code by their
instructions against the game's: the same vertices to the bit, the
count those inside each limit, a model past 320 and inside the limit
left out OFF and kept wide; the fade's rectangle and registers at the
call; the rectangle hook against the game's words around it (a rectangle
of 640 or 639 as wide as the picture, a narrower one and every register
the game's). `sc_disc.sh` checks the Namco logo's black across each
wider picture and the versus screen's bands at 32:9, and `tools/rend/clip_x_test.sh` the pixel clip's window. `visible_run.sh` holds the option shown for this disc alone and
the size and aspect the frontend is told; `tools/rend/wide_shapes.sh`
draws the test disc at each shape with OpenGL and Vulkan, its 640 in
the middle.

**Not done, or not right at the wider shapes.** The black bars of the
film-like scenes (the function that draws them, `0x8C0928FC`) were never
reached from any state run (menus, the opening, the missions' first
fights, arcade to the fourth stage): their table words are written and
unseen. At 32:9 the sides are far off the game's view (54 degrees either
side of straight ahead, against 28 at 4:3): in Valentine Mansion the dark
beyond the floor fills much of them when the view turns, which is the
stage's own, and the Money Pit's right wall is a separate panel past the
view's edge. The opening's second scene (Sophitia against the sky, state
at 6050 of the run with a memory card) draws its sky as one quad from x
-226 to 764: black strips beyond it at 21:9 and at 32:9, the scene's own
geometry and not widened.

The background plane (`ta_vtx.c`) was drawn from x -256 to 896 whatever the
picture's width, and a pixel it does not cover keeps the last frame's colour:
at 32:9 the versus screen's additive bands added up there frame after frame,
to white (3 times the colour, then blown out). The plane now reaches the wide
picture's sides, as the game's own picture would, and the bands' ends keep
their colour with every alpha sorting mode (`sc_disc.sh` holds it).

## Fast I/O Enhancements

Option `reicast_patch_sc_fast_io`: OFF, ON; off by default. The disc's
image is on fast storage, and a drive emulated at its own speed for
every load buys nothing: with the option the game's loads end in the
call that asks for them. It is apart from `reicast_gdrom_fast_loading`
(which shortens the emulated drive's transfers and needs no title), and
does nothing with a real disc in a drive (`cdrom://`: the manager
leaves the game's own words in place, and every read is the drive's).
A state, a netplay session or a frontend's run-ahead needs the same
setting on both sides: the game is the same game, at another moment of
its clock.

### How the game reads

Katana's file system (GDFS, Shinobi 1.43) under a layer of the game's
own. All addresses are the SH4's.

- **Ten archives**, opened once and kept open (`0x8C290790`, sixteen
  bytes each: the file system's file at +4, the archive's table at +8):
  CINIT, VCSEL, STAGE, HUMAN, ENBU, HOPEN, CDATA, KENDING, KGALLERY and
  KMISSION.DAT, their names at `0x8C1F6424`. An archive begins `olnk`,
  a count, and a place and size for each part; a part is read by
  `0x8C0AC666` (archive, part, where to, how much), much of it packed
  for the decoder (Code Optimizations).
- **One routine reads** for all of them, `0x8C0AC9BE`: r4 the file,
  r5 where in it in bytes, r6 where to, r7 how many bytes, and on the
  stack a counter and flags. It cuts the read into up to three pieces:
  the rest of a sector begun, read into a buffer of one sector (2048
  bytes, the word at `0x8C2909A4` names it) and copied from there;
  whole sectors, straight to where they go; the part of a last sector,
  through the buffer again. Each piece is queued (`0x8C0ACBC0`): two
  queues of 64 pieces (`0x8C28F358` and `0x8C28FD74`, named at
  `0x8C27D978` and `0x8C27D97C`).
- **The drive's interrupts empty the queue**, a piece at a time
  (`0x8C0ACD00`, which the file system calls when a read has ended, in
  the vertical blank's handler through `0x8C21CD10`): the piece just
  read is copied out of the buffer if it came through it and its
  counter made one more, and the next is begun, a seek (`gdFsSeek`,
  `0x8C21E2EA`) and a read of sectors (`gdFsReqRd32`, `0x8C21E4F4`).
  So a read ends on a vertical blank at the soonest, whatever the
  drive's speed, a piece after a piece.
- **The callers wait for the counter**: most in a loop that draws
  nothing (`0x8C031C46` until the word is not 0, the screen standing
  still), some from one turn to the next.
- **The music is in the same queue.** The stream (GBGM and SBGM,
  `.P16`, `.P08` and `.P04`, a file each for left and right) queues its
  own pieces (flag 2) by `0x8C0ACBC0` itself. While it plays (the word
  at `0x8C27D974` not -1: how many bytes of the others go between two
  of its pieces, `0x4000`) every other piece waits in the second queue
  and is moved on eight sectors at a time (`0x8C0AD040`), each lot
  counted in the piece's counter, or in a word kept for that
  (`0x8C1F6488`) if it has none.
- **No film** is played from the disc by the game: the opening is drawn
  (HOPEN.DAT) to the music's clock. The film player the disc runs
  first is not the game's program (below).

### What the option does

- **The read** (`0x8C0AC9BE`): its first instruction is a trap, and the
  hook (`sc_fio`) does the whole read inside the call, one copy from
  the image a piece (`pdc_patch_fast_io_read()`): the same pieces in
  the same order, a sector not wanted whole into the game's own buffer
  and from there as the game does it, whole sectors straight to where
  they go. Then what the game's routine and the last piece's end
  leave: the read's size where the layer keeps it (`0x8C27D910` to
  `0x8C27D918`), the file's place past the last sector read (the file
  system's word, +20), the counter made one more (with the music
  playing, once for each lot of the last piece's sectors, and the
  other lots in `0x8C1F6488`, as the game counts them), whether the
  queue's next read seeks first (+0xA14), and r0. Nothing is queued
  and nothing is in flight when it returns: a state can never hold
  half a read of the hook's. No buffer of the core's is between the
  image and the game's memory for whole sectors, and nothing is
  allocated.
- **Left to the game** (the trap does the instruction it stands for,
  `mov.l r14,@-r15`, and the routine goes on): the option off; a real
  disc; flags of any kind (the music's is 2); a file that is not open,
  or whose first sector and size are not a file's of the disc's
  directory, or one of the music's by its name; a read past the file's
  end, of no bytes, or to memory that is not main memory; a counter
  that is negative (which asks the queue for a seek alone); a piece of
  the game's own still in a queue; a sector the image cannot give
  (whatever was copied by then the game's own read writes again).
- **On the emulated drive as ever**: the music's stream, every piece of
  it (it never passes the hooked routine); the BIOS's own reads and the
  film player's, before the game's program is in memory (`ready()`);
  the drive's other commands (its table of contents, its status).
- **The screen before a fight** ("VS", scene 17; `0x8C039EE0`, run once
  a turn) goes by the scene's count of turns (`0x8C24A588`): it stands
  for 42 turns, readies the load at 42, loads the first fighter at 44,
  the second at 46 and the stage at 48, starts the music at 50 and goes
  to the fight at 52. The 42 turns are a wait and nothing else: the
  screen is silent all through (measured: the sound is at 1 of 32768
  from the character's call to the fight's first step) and nothing
  moves but the background's scroll and, in its first turns, the
  picture's own wipe in. The routine's first instruction is a trap as
  well, and a count from 2 to 40 is made 42 (41 if it is odd): the
  load begins in the screen's third turn, 40 turns sooner. Always an
  even number of turns: which of a fighter's two copies of its pose a
  step writes goes by the count of turns, and stays as it is with the
  option off. The game's own numbers are not written, so a state saved
  on this screen at either setting goes on at the other.
- **Nothing else is shortened.** The logos and the memory card's
  screens run by their own counts (the logos end 39 turns sooner
  because the read they wait for does); the character's call when it
  is chosen (53 turns, with its voice) is the game's; the fight, its
  timers and its randomness are not touched.

The table (`fast_io()`) is two words, the two traps, and the game's own
words at OFF; `ready()` looks at a word beside each. The hook asks
`pdc_patch_fast_io()` at every call, keeps nothing on the host, and so
has nothing to put back before a state is saved or to drop after one
is loaded.

### What "the same" means here

The game takes its randomness from a timer, so no two runs are alike,
and a load that ends sooner moves every later read of the timer: with
the option the opponent the game picks, and the fight, are not the ones
a run with the option off would have had from the same presses. No
test can show a fight "as it would have been". What is shown instead:

- **The read**: every word of memory after the hook is what the game's
  own routine, queue and interrupt leave after the same read, run by
  the test's SH4 from the game's own code (`sc_test.c`'s "fast i/o":
  the boot file's words from `0x8C0AC9BE` to `0x8C0AD14C`, a file
  system and a drive of the test's behind them), but the queues' own
  places for their pieces. 21 places and sizes in a file (whole
  sectors, a sector begun, a last one not whole, less than a sector
  within one and across two, a byte, the file's last bytes), each with
  a counter at 0, one that has counted and none, with the music
  playing and without: 126 reads.
- **The loads** (`sc_fast.py`, on the disc): with the timer held still
  (`sc_words.py`'s way: the 48 places that name the function reading it
  given a return of 0) the game is the same every time, and memory at
  the first step of the fight is compared with the option off and on,
  from one state saved at the character select: the game's variables
  and its heap (`0x8C24A000` to `0x8C379000`, `0x8C392000` to
  `0x8CD90000`), word for word, less what `sc_words.py` leaves out for
  the fight (the pictures', the libraries' and the music's own words)
  and the counts of turns (`0x8C24A580`, its copy at `0x8C24A5E8`, its
  low bits kept as flags at `0x8C24A598` to `0x8C24A5AC`, two counts
  of the libraries' at `0x8C336E50` and `0x8C33A9CC`: 40 turns fewer)
  and the sound chip's clock (`0x8C33C854`). Nothing else differs: the
  fighters, the stage and everything unpacked from them are where they
  are with the option off, the same bytes. So for the load of the next
  stage after a fight won, for the boot (the heap at the memory card's
  screen, without the timer held), and at FPS Unlock 120.
- **The fight** after such a load is a run of the game like any other:
  the same program on the same data, started 40 turns and some frames
  sooner. Starting it at another moment is what pressing a button a
  little earlier or later at the character select does with the option
  off. That it plays right is `sc_disc.sh`'s older tests' to hold, and
  they are run with the option's table in place (its game's own words).

### States

- **Saved with the option on**: nothing of a read is in flight, ever,
  and the queue's and the file's words are as a finished read leaves
  them. Loaded with the option off it goes on by the game's own
  routine (`sc_fast.py` "cross": saved 12 frames into the screen before
  the fight, the fight's first step 71 frames on, memory there the
  same as the run that saved it reaches).
- **Saved with the option off in the middle of a load**: the pieces
  queued are the game's and end as they began, by the drive. A read
  asked for while one is queued is left to the game, behind it; when
  the queues hold nothing but the music's the hook reads again. A
  count of the screen's wait is moved on ("cross": saved 80 frames in,
  a read on its way, and 20 frames in, the wait not over: the fight
  reached, memory at its first step the same).
- **A new process** ("state"): a state saved on the screen before the
  fight with the option on, loaded into a core that has not run the
  game, is the run that saved it to the byte, 43 frames on.
- **Run-ahead** ("ahead"): through the load, each frame run from a
  state loaded leaves the state it left before, byte for byte.

### The memory card

The option covers the card as well as the disc, and what it can do there
is smaller, so what the card costs is worth setting out.

A card is read and written over the maple bus, a command at a time, and
Sega's file library in the game gives the bus one transfer a vertical
blank and takes the answer at the next one. A card command is a vertical
blank, and no change of the core's makes it less: the library steps at the
vertical blank.

What the core did cost more. A card answers a block read with 512 bytes,
and the library asks every port at once while it looks for its file: four
such answers at the card's measured 740 kbit/s are 24.0 ms where a vertical
blank is 16.7 ms, so the library found nothing where it looked and every
command cost two vertical blanks.

With the option - and only with it, and only for this disc - a card's
answers are taken at the bus's own 2 Mbit/s, the least the wire can carry
them in: the four answers are 9.7 ms, and a command is one vertical blank,
the library's own floor (`core/hw/maple/maple_if.c`; a controller's
answers and every other device's keep the measured figures, which is what
Silent Scope needs, and so does every other disc and a real disc in a
drive). In vertical blanks:

| the start's look at the four ports | off | Fast I/O |
|---|---|---|
| its commands (the media information, then the directory's 15 blocks) | 16 | 16 |
| vertical blanks, the first command's to the last, at the game's own rate | 31 | 17 |
| the same at FPS Unlock 120 | 45 | 30 |

Nothing of the start comes sooner for it: the look runs behind the logos,
whose own counts are longer, and the memory card's screen is reached 1,079
frames from power on with the option off and 1,019 with it on either way
(`sc_disc.sh` "boot"). What the 14 vertical blanks are is the library's
cadence, and where a game waits on a look at the four ports with nothing
else running they are the wait.

**The game's file is not shortened.** It is written a phase at a time, four
phases and a complete to a block, 14 blocks and then 12 of them read back:
82 commands, 82 vertical blanks, at either setting. A write carries its
128 bytes from the console, which the console always sent at 2 Mbit/s, so
those commands fitted a vertical blank before; what is left is the
library's one command a vertical blank, and nothing of the core's can make
it send two in one. So the card written when QUIT is pressed in the pause
menu is 215 frames at either setting (296 at 120), of which 82 are the
library's commands and the rest the screens' own.

**What is written.** The commands are the library's own and the card
answers them byte for byte as it did; nothing of the card's path is left
out, so no write is left half done. What the game puts in the file is its
own and is not the same in two runs that reach the save at different
moments: the file made at the start by two runs with the option off whose
presses are three frames apart differs in 4,373 of its 6,144 bytes, and
off against on in 4,362 - the game's heap and its timer, as everywhere in
this title (see "What 'the same' means here"). The file is held against the
run that made it at the same setting instead (`sc_disc.sh`, below).

### Measured

Frames from power on or from a press, the vertical blank's (60 Hz; at
FPS Unlock 120, 120 Hz), Code Optimizations on, the game's file on the
memory card, the same presses at each setting. "At once" is a press as
soon as the screen is there.

| frames | off | on | off, 120 | on, 120 |
|---|---|---|---|---|
| power on to the first logo | 837 | 816 | 1450 | 1430 |
| the logos, to the memory card's screen | 242 | 203 | 485 | 399 |
| the memory card's screen to the title's film | 150 | 131 | 285 | 249 |
| power on to the title's film, no pad | 1229 | 1150 | 2220 | 2078 |
| the film, START, to the main menu | 18 | 18 | 23 | 23 |
| the main menu, START, to the character select | 36 | 36 | 71 | 72 |
| the same, START at once (10 frames into the menu) | 124 | 36 | 246 | 72 |
| the character chosen (A) to the screen before the fight: its call | 53 | 53 | 106 | 106 |
| the screen before the fight (the first fighter of the row) | 344 | 35 | 667 | 46 |
| A to the fight's first turn (the first fighter of the row) | 397 | 88 | 773 | 152 |
| the same, the fourth of the row | 394 | 88 | 772 | 153 |
| the same, the eighth of the row | 395 | 89 | 768 | 153 |
| the same, A at once (half a second into the character select) | 378 | 88 | 745 | 152 |
| a fight won, the screen before the second stage | 249 | 33 | 425 | 48 |
| the demonstration's screen before its fight, no pad | 337 | 34 | 662 | 45 |
| pause, QUIT, to the title screen (the card is written) | 215 | 215 | 296 | 296 |
| the title's film to its end, no pad (the music's clock) | 9011 | 9011 | 17996 | 17996 |

A fight lost and continued (START at the count) has no load at either
setting: the same turns, the same frames. The third stage on, the other
modes (mission, versus, survival, practice, the gallery) and the ending
were not timed; they read through the same routine.

The opponent, and so the stage read, is the game's choice by its timer
and is not the same in two columns; the first fight's load from one
state with the timer held still (`sc_fast.py` "load") is 391 frames off
and 98 on, 746 and 174 at 120.

What is left of the screen before a fight (35 frames of 344): the
scene's own start, 10 or 11 frames that make no turn (the fighters'
and the stage's memory given back and made ready); 13 turns of the
screen; and 11 or 12 frames in which a turn takes more than a frame,
the unpacking and the models' and textures' setting up (the decoder's
routine at `0x8C0EE76C` where its trap leaves it to the game, the
routines at `0x8C0EEEDA`, `0x8C0EF232` and `0x8C041D7A`). That work is
the game's on the SH4 and is not Fast I/O's to take.

With the option the drive is the music's alone, and the stream never
waits behind a load.

### Tests

- `sc_run.sh` (`sc_test.c`, "fast i/o"): the table and the game's own
  words; the 126 reads above; the comparison itself (a byte read wrong,
  one past the read, the buffer, the counter, the seek's flag and the
  file's place each found when changed); what is left to the game,
  with not a word of memory written (24 cases); a read behind one of
  the game's own; a read while a piece of the music's is being read; a
  sector the image cannot give in the middle of a read; the screen's
  count at each side of its bounds, option on and off; the option off,
  a real disc, a disc changed for a real one while the game runs.
- `maple_time_run.sh` (`tools/maple/maple_time_test.c`): how long a maple
  transfer takes - the measured speeds for every device and every disc, a
  card's answers at the bus's speed with the option in force and at the
  card's without it, a controller's and a microphone's at the device's
  either way, four cards' blocks over a vertical blank at the card's speed
  and inside one at the bus's, and the cap at a second.
- `sc_disc.sh` (the card): the file made on a blank card at each setting,
  read back at the next start and not made again; a state saved in the
  middle of the write loaded in a new process at either setting, and
  run-ahead over the write, each ending with the card of the run that
  made it; and the file of a run three frames later, which differs too.
- `sc_disc.sh` (`sc_fast.py`): "load", "boot", "next", "state",
  "cross", "ahead" and "rate", as above; each load has to come in less
  than half the frames.
- Broken on purpose, each found by `sc_test.c`: whole sectors read
  from one sector on, the counter not counted, a queued piece of the
  game's not looked for, a last sector's part read straight to its
  place with the buffer left as it was, the next read not told to
  seek, the file's place not moved, the screen's wait skipped by an
  odd number of turns and past the turn that readies the load, the
  music's flag taken, a read past the file's end taken, the lots moved
  on while the music plays counted as one, a sector begun read from
  its start. On the disc (`sc_fast.py`), of six of them tried: the
  sectors one on and the counter not counted leave the fight not
  reached; the wait skipped by an odd number of turns, or past the
  turn that readies the load, leaves 4,609 and 4,626 words of "load"
  not the same (the two copies of each fighter's pose have changed
  places); the queued piece not looked for and the seek not asked for
  are not found there, only by `sc_test.c`.

## The film player first

The disc runs a film player first (`SIMPLE PLAYER VER. 1.00`, loaded at
`0x8C010000`), from power on until the game's program is loaded over it
at 10.85 s (frame 651 at the console's rate, 899 at 90, 1149 at 120).
Where FPS Unlock's turn goes (`0x8C010118` to `0x8C010187`) is the
player's code, and the other places the tables write are its memory.

Every table of the title (FPS Unlock's and its game's own words, the
idle loops', Widescreen's) waits for `ready()`: ten words of the game's
program no table writes, next to each place one does (`0x8C03A9A0`,
`0x8C070460`, `0x8C08D8F0`, `0x8C0203B0`, `0x8C1366DC`, `0x8C13C744`,
`0x8C031440`, `0x8C031510`, `0x8C2247F8`, `0x8C229F8C`), and so does the
vertical blank's hook. Before, the manager wrote the tables from power
on, the game's own words with every option off too: 28 words of the
player's code were zeros (or, at 60 to 120, FPS Unlock's turn), and 51
words of its memory in all differed from a core without the Patch
Manager (46 at 60, 64 at 90 and 120; besides five that differ between
two runs without it), from the first vertical blank until the game's
program was loaded. The film's pictures (541 frames,
and 1007 at 120 against the same rate with nothing written) and its
sound were the same: the player does not run the code it had there
again. Now the boot is the boot without the Patch Manager at every
setting (off, Code Optimizations, Widescreen 32:9, 60, 90, 120; at the
rates against the same rate with nothing written), but for five words
that differ between two runs without it as well (`0x8C000078`,
`0x8C2049BC`, `0x8C2049F8`, `0x8C3007D0`, `0x8C30080C`). With FPS Unlock
on the film plays under the chosen vertical blank, as before: the
display's rate is the frontend's from the load.

`sc_disc.sh` holds the player's words at `0x8C010118` and `0x8C03144C`
five seconds in, at every setting; `patch_manager_run.sh` and
`sc_run.sh` hold that nothing is written before the program's words are
there.

## Not right yet, or not measured

- **What is still drawn at the steps' rate**: the 2D the steps send in
  lists of another shape (the bars, the clock); what came into view or
  went out of it over the step; the effects' sprites that are made anew
  each step (dust, afterimages: `0xA0800109`/`0x8491A0ED`, 1 : 0.63 at
  120 and 0.88 : 0.69 : 1 at 90 circling); a lens flare's parts that
  move more than 64 pixels a step (the flare 1 : 0.72 at 120, 0.93 :
  0.75 : 1 at 90); texture coordinates and colours in lists two steps
  sent of one shape (above). Some of the fighters' polygons in the
  first fight's walk (0.86 : 1, above).
- **One picture of the opening** (at 120, 86 s from power on with the
  game's file on the card; at 90 the same moment) shows, over the
  silhouette of a fighter, part of the model of another shot (a
  shoulder and a sword) for one picture between two steps. Not found:
  something of the next shot the step moves into place, put between
  where it was put away and where it is shown.
- **A state from a build before this one**, loaded on a turn that does
  not step, has the pause window on none of its pictures until the
  next step (one picture at 120).
- **A state saved with the option off and loaded at 90 or 120** has the
  second picture after it without what its first step sent straight
  (the title's code is written at the first vertical blank, after that
  step began): one black picture in the flight through the clouds.
- **More than 2 MB sent straight by one step**, or more than the
  frame's parameters have room for at their top, is not kept: those
  pictures are without it. Not met (the most is 565 KB).
- **The weapons' trails follow the steps.** The step sends them from
  buffers of past places, which a picture between two steps has no
  entry for: on such a picture a trail is the newer step's, up to one
  step ahead of the blade. There is no number to hold a change to;
  see the last section.
- **The shadows of what the step sends** are moved whole: a creature
  that turns or changes its shape over a step has the newer step's
  shape on the picture between. Other stages' creatures and other
  things with shadows of the step's were not looked for; the rule is
  the same for any.
- **What a picture counts itself** (a flicker and a fade of each
  fighter at `0x8C25E2A0` and `0x8C262880`, and at `0x8C262914` to
  `0x8C262950` on the stage the two-player fight drew) moves once a
  step, and twice a step at 120 for a quarter of a second after a
  state is saved or loaded and all the time with run-ahead or rewind,
  where nothing a picture wrote is taken back. At 90 one step in three
  has no picture of its own, and these words are then left as its one
  picture, drawn between two steps, made them: no step reads them
  (traced).
- **After a state is saved** the pictures are the steps' own for a
  quarter of a second, and the heap's part of them for up to half a
  second more: a frontend that saves a state by itself now and then
  shows it as sixty pictures a second for that long.
- **The fight is not the fight with the option off**, at 90 and 120,
  as the disc runs: its randomness is a timer's, and a turn's time is
  not the same. It is the same fight given the same timer (the tests
  hold it still). No two runs of the console are alike either.
- **Words put between two steps that are no numbers**, in the menus
  and the opening, as above.
- **Two players**: one fight of two pads was run (Kilik and Xianghua,
  2400 steps), in a frontend made for it; the repository's has one
  pad. Time attack, survival, team battle, mission and the museum were
  not run; they make their steps through the same loop.
- **The opening** and the screen between two stages are not compared
  word for word (above).
- **The sounds of the fight** come with its steps, a thousandth sooner
  than with the option off at every setting (above). Nobody listened.
- **Twelve of the thirteen waits** made a `sleep` do not run in the
  game as played: four were made to (in the interpreter), eight have no
  way in (Code Optimizations, above). The second stage of the arcade
  mode, the options' own saving and loading, and the pictures
  themselves were not compared off against on.
- **A turn that takes more than a vertical blank's time** was not met
  on the disc at any setting. When one comes at 90 or 120 the picture
  being drawn is finished from the step's own memory.
- **Fast I/O Enhancements**: run from power on through the arcade
  mode's first two stages, a fight lost, the rankings and the
  demonstration, at 60 and at FPS Unlock 120, and compared at the
  loads named above. Not run: the third stage on and the ending
  (KENDING.DAT), mission, versus, survival, team and practice modes,
  the gallery (KGALLERY.DAT) and the options' screens; a disc changed
  while the game runs, on the machine (the hook's answer to it is
  `sc_test.c`'s); a real disc in a drive (the core's check is the
  manager's test's); netplay. What was read with the music playing on
  the disc was never a read of the hook's in those runs (the game
  stops its stream before it loads): the lots a waiting piece is moved
  on in are `sc_test.c`'s alone, from the game's own code. The
  file system's own words of a file (+24 on: what it has read of the
  last request, its state) are left as the last read of the drive's
  left them; the game reads none of them.

## For the maintainer's eyes and ears

Nothing here was seen moving or heard. Each of these is a scene, the
setting, and what to hold it to.

1. **Pause in a fight (START), 90 and 120**, then COMMAND LIST and
   back, OPTIONS and back: the dark panel behind the menu's words, the
   band of "Closes this window." and the fades into and out of each
   screen should be there on every picture, as with the option off.
2. **Run forward in a fight (RIGHT held, and tapped then held), 90 and
   120**: the fighter should move with the view, no stepping back and
   forth against the stage. Look at the snow and the mountains far off
   too (sprites put between two steps where they can be matched) and
   the bars and the clock, which stay at the steps' rate.
3. **Arcade, stage 1 (Voldo's, the Money Pit), 120.** The rats on the
   floor and their shadows: a shadow should stay under its rat while it
   runs, as with the option off. (Put between two steps in memory to
   0.06 pixels, and sent so now; before this change the shadows were
   the steps'. The shape of a turning rat's shadow is the newer step's.)
4. **Any fight, 90 and 120: a wide slash** (Kilik: Y or X held with a
   direction). The trail behind the blade is one step ahead of the
   blade on every second picture at 120 and two of three at 90: look
   for a gap or a flutter where the trail meets the weapon. Known, not
   mended.
5. **Hit sparks and guard sparks, 120.** Their places are between two
   steps and their colours follow the steps: they should fade as
   smoothly as with the option off, and never flash another colour.
6. **A K.O., its replay and the win pose, 90 against 120.** The view
   cuts several times: no picture should show a view half way between
   two cuts. At 90 the pictures between are a third and two thirds of
   the way, so a steady pan can judder where at 120 it does not.
7. **The character select, 90 and 120.** The cursor's repeat with a
   direction held and the count down are the game's own, to the
   word. Look at the portraits and the moving background for specks
   (bytes of a picture are put between two steps there; no picture was
   seen to read them).
8. **Two players, every stage in turn, 90.** The stage the tests'
   fight drew (by chance; which was not looked at) counts something
   for itself each picture (`0x8C262914`): see that nothing of a stage
   (a light, water, a flag) runs fast or unevenly.
9. **Save a state in a fight at 120 and keep playing.** For up to
   three quarters of a second the fight is shown at sixty pictures a
   second, then at 120 again: this is how it is made, and it is what
   keeps a state loaded later the same game.
10. **By ear, any stage, 60 against the option off, then 120.** The
   music should be at pitch and in time at every setting (its stream
   keeps its tempo to 3 parts in a million). Hits, voices and the
   announcer come with the steps. Listen for the music's stream
   breaking up or repeating a piece where a stage is read from the
   disc, the one place its reading moved (by 0.15 to 0.2 s).

11. **The opening, 90 and 120, from power on with the game's file on
   the card.** The flight through the clouds should be as bright and
   whole on every picture as with the option off (before, every second
   picture at 120 was black but for the smoke); the fire behind
   Mitsurugi should flicker as it does off, never smear in columns; the
   light before the title whole. One picture in the opening has a
   piece of another shot on it (Not right yet).
12. **Circling in a fight (UP or DOWN held, UP tapped then held), 90
   and 120, on a stage with scenery far off (the wooden deck).** The
   trees, the flags and the far shore should turn with the stage, not
   jump once a step; a lens flare when the sun is in view should follow
   it. Dust kicked up and afterimages still move once a step.
13. **Fast I/O Enhancements on, arcade mode.** The screen before a
   fight ("VS") is there for about half a second (35 frames; a third
   of a second at 120) where it stood for four to six: its picture
   wipes in and the fight opens over it. Is that long enough to read,
   and does the stage's music begin as it should? The logos, the
   memory card's screens and a character's call when chosen are as
   long as ever. Then START at the main menu the moment it shows, and A
   at the character select the moment it shows: neither should stall.

What stays at the game's own rate at 90 and 120: the fight's steps and
all they count (frame data, the clock, the opponent, the pads, once a
step); the menus' cursors and fades; the game's count of vertical
blanks; the music; the weapons' trails, the 2D where two steps sent it
in another shape, the sprites that cannot be matched and what a
picture counts for itself, which all move sixty times a second while
the fighters, the view, the sparks' places, the shadows and the
scenery's sprites move at the rate.
