# Crazy Taxi (USA), MK-51035 V1.004: Code Optimizations

`core/patch/patch_ct.c`. Option `patch_ct_code_opt` (on by default,
shown only for this disc; no FPS Unlock). Tests:
`tools/patch/patch_manager_run.sh` (no disc) and
`tools/hle/katana_disc.sh` (the disc; skipped without it).

## The waits

The SH4 spends the rest of every frame in the display library's wait
(KAMUI Ver 1.11.0.1): a loop that calls a callback and looks at the flag `0x0C2E7E94` and the count `0x0C2E7E90`, which the interrupt
handlers set. The callback is `0x0C2E7D88`, which holds `0x0C156C30` (`rts`, `nop`) from frame 795 of a power-on to the end of a 9000-frame run; the library's resetter (`0x8C1566F8`) puts that function back, and no code of the program stores another through that address.

The table makes the call (`jsr`) at `0x8C1583FC` (the wait for the scene to be drawn, `0x8C1583A0`) and `0x8C15843C` (its second wait, up to 20 vertical blanks) a `sleep`: the SH4 stands still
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
| SH4 instructions a frame (the interpreter, one cycle an instruction) | 3.34 M | 662 K |
| host time a frame (the recompiler, 5 or 3 runs each, the machine shared) | 0.85 ms | 0.75 ms (-11 %) |
| pictures in 1200 frames | 1200 | 1200 |

The same vertices are drawn in every one of 1200 frames, from this state
and from one 3000 frames after power-on. Run-ahead with it on gives every
state back byte for byte, and a state saved with it on runs on with it
off. The game's memory after 600 frames is not word for word the option
off's: the patched words, the interrupt handlers' frames below the stack
(an interrupt now comes in the `sleep`, not in the callback) and a few
words the library counts by time.

## Not done

Left to the game: the wait at `0x8C02D4F0` (47 % of the frames at power-on: the disc's reads, through gdFs's status; the drive answers in its own time, so a sleep there changes nothing the host does but when the next look comes), and the game's own `0x8C07D7C4` (3.4 %) and `0x8C0750F0` (2.3 %).
