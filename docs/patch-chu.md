# ChuChu Rocket! (USA), MK-51049 V1.007: Code Optimizations

`core/patch/patch_chu.c`. Option `patch_chu_code_opt` (on by default,
shown only for this disc; no FPS Unlock). Tests:
`tools/patch/patch_manager_run.sh` (no disc) and
`tools/hle/katana_disc.sh` (the disc; skipped without it).

## The waits

The SH4 spends the rest of every frame in the display library's wait
(KAMUI Ver 1.11.0.0 (the same code as Soulcalibur's and JGR's waits: one signature)): a loop that calls a callback and looks at the flag `0x8C2D1A38` and the count `0x8C2D1A34`, which the interrupt
handlers set. The callback is `0x8C2D192C`, which holds `0x8C0ECB50` (`rts`, `nop`) from frame 792 of a power-on to the end of a 9000-frame run.

The table makes the call (`jsr`) at `0x8C0FE59C` (the wait for the scene to be drawn, `0x8C0FE440`) a `sleep`: the SH4 stands still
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
| SH4 instructions a frame (the interpreter, one cycle an instruction) | 3.34 M | 682 K |
| host time a frame (the recompiler, 5 or 3 runs each, the machine shared) | 0.59 ms | 0.59 ms (the spread: ChuChu's frame is the sound's, 56 % of the host's time) |
| pictures in 1200 frames | 1200 | 1200 |

The same vertices are drawn in every one of 1200 frames, from this state
and from one 3000 frames after power-on. Run-ahead with it on gives every
state back byte for byte, and a state saved with it on runs on with it
off. The game's memory after 600 frames is not word for word the option
off's: the patched words, the interrupt handlers' frames below the stack
(an interrupt now comes in the `sleep`, not in the callback) and a few
words the library counts by time.

## Not done

Left to the game: a delay of 0x28870 microseconds on the system timer (`0x8C0DB4E6`, 8 to 10 % of the menus: it reads the timer, so a sleep would end it at the next interrupt, later than the game asks).
