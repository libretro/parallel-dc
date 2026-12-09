# Dead or Alive 2 (USA), T3601N V1.100: Code Optimizations

`core/patch/patch_doa2.c`. Option `patch_doa2_code_opt` (on by default,
shown only for this disc; no FPS Unlock). Tests:
`tools/patch/patch_manager_run.sh` (no disc) and
`tools/hle/katana_disc.sh` (the disc; skipped without it).

## The waits

The SH4 spends the rest of every frame in the display library's wait
(kamui2 Ver 16,3,2,0 (the same dispatcher as Ikaruga's, one signature)): a loop that calls a callback and looks at the count at `0x8C2F5E80 + 0x940`, with a time-out of 0x100000 turns (taken 0x100000 interrupts later with the sleep: it never comes in the scenes measured), which the interrupt
handlers set. The callback is the dispatcher's slot 7, `0x8C30C778`, which holds `0x8C12BE60` (`rts`, `nop`) from frame 791 of a power-on to the end of a 9000-frame run; the dispatcher leaves r0 to r4 and the words below r15 as the loop then sets them again before it reads them.

The table makes the call (`jsr`) at `0x8C12F99A` (the wait for the vertical blank, `0x8C12F960`: a call of the library's dispatcher `0x8C12D2C0` with r4 7) a `sleep`: the SH4 stands still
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
| SH4 instructions a frame (the interpreter, one cycle an instruction) | 3.34 M | 571 K |
| host time a frame (the recompiler, 5 or 3 runs each, the machine shared) | 1.33 ms | 1.18 ms (-11 %) |
| pictures in 1200 frames | 1200 | 1200 |

The same vertices are drawn in every one of 1200 frames, from this state
and from one 3000 frames after power-on. Run-ahead with it on gives every
state back byte for byte, and a state saved with it on runs on with it
off. The game's memory after 600 frames is not word for word the option
off's: the patched words, the interrupt handlers' frames below the stack
(an interrupt now comes in the `sleep`, not in the callback) and a few
words the library counts by time.

## Not done

Left to the game: the game's own `0x8C01F0F6` (20 % of one menu), `0x8C10A7E0` and `0x8C101542` (2 to 4 %).
