# Dead or Alive 2 (USA), T3601N V1.100: Code Optimizations and Fast I/O Enhancements

`core/patch/patch_doa2.c`. Option `patch_doa2_code_opt` (on by default,
shown only for this disc; no FPS Unlock). Option `patch_doa2_fast_io`
(below; off by default). Tests:
`tools/patch/patch_manager_run.sh` (no disc) and
`tools/hle/katana_disc.sh` (the disc, in a fight; skipped without it).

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

In two fights (the story's first, Kasumi and Helena; a team battle's
first, Kasumi and Hayabusa), the pad's buttons pressed at random (the same
in every run), and at the players' choice. SH4 instructions a frame, but
the waits' `sleep` (the interpreter, one cycle an instruction):

| | off | on |
|---|---|---|
| the story's fight | 3.08 M | 2.04 M |
| the team battle | 3.07 M | 1.85 M |
| the players' choice | 2.97 M | 562 K |

Host time a frame, measured as docs/patch-ct.md has it (1440 frames in
lockstep, the median of three runs):

| | off | the control | Code Optimizations | HLE Emulation alone |
|---|---|---|---|---|
| the story's fight | 3.16 ms | -0.2 % | -1.5 % | -0.4 % |
| the team battle | 3.60 ms | +0.4 % | -1.4 % | +0.1 % |
| the players' choice | 0.77 ms | -1.0 % | -7.3 % | -2.7 % |

One run is good to 1 or 2 %. So Code Optimizations is worth 1 to 2 % of a
fight, and HLE Emulation nothing. The 11 % this document had was measured
at the players' choice, where the test's buttons (START and B, not A) had
left the game: a fight takes the host over 4 times as long, and the SH4
waits less of it.

In 1920 frames of the story's fight and of the players' choice at each
setting the same vertices are drawn in every frame; at the end the 4.1
million words of main memory that `cri_words.py` compares (all but what
goes by the time) are the same but for the patched word and a few of the
interrupts' stack and the drawing's lists. The sound comes when it did (0
ms), its envelope 0.96 to 1.00 like the option off's, not the same sample
for sample. Run-ahead with it on gives every state back byte for byte, and
a state saved with it on runs on with it off.

## Not done

Left to the game: the game's own `0x8C01F0F6` (20 % of one menu), `0x8C10A7E0` and `0x8C101542` (2 to 4 %).

## Fast I/O Enhancements

Option `reicast_patch_doa2_fast_io`: OFF (default) / ON. The traps are
`core/patch/patch_cri.c`'s, and what they do is in docs/patch-ct.md: the
game has the same build of CRI's library, over gdFs Ver 1.09.

### How the game loads

- `0x8C015924`: a file whole by gdFsRead, everything waiting (the start's
  files, the players' choice's, a fight's common ones). One request for
  the whole file: the drive's time and nothing else.
- `0x8C0159BC`, looked at once a turn by `0x8C015A98`: one file at a time
  through CRI's library, while the game draws (stages, fighters, faces,
  voices), in the order its loader's states ask. 32 sectors a step, and
  two or three turns more a file.
- The music and the opening's sound are one file, OPN_SNG.ADX, by ADXT's
  streams.

With the option both end in the call; the loader's next turn finds the
file there. The states, one a turn and one for each lot of textures, are
the game's. The streams stay on the drive, and a load does not wait for
their requests.

### Measured

Frames, first request to last (the fight: to its first picture).

| screen | off | GD-ROM Fast Loading | Fast I/O |
|---|---|---|---|
| power on to the notice (from the game's first frame, 806) | 176 | 82 | 82 |
| the players' choice and its faces | 260 | 103 | 42 |
| the choice to the fight's first picture | 419 | 170 | 47 |
| and the fight's other files, behind that picture | 650 | 286 | 81 |

Of the fight's 419 frames 249 are the drive's time, 123 the library's
steps, and the 47 left the loader's turns. The start is what GD-ROM Fast
Loading gives already: its files are one request each.

The opening is played to its own clock: its loads end sooner behind the
scenes, and the scenes come when they did (each 372 frames sooner than
with the option off, from the first to the last), the sound with them (0
ms at nine places).

### The same game

The game draws its random numbers each turn (`rand()`, its word at
`0x8C1CA760`), so a load of fewer turns leaves another opponent and other
gestures, as pressing the button at another moment does. `cri_disc.sh`
makes that word the same at the first picture after the load in both:
600 frames later main memory is the option off's in all the words
compared (4.13 million; left out in `cri_words.py`: the counts of vertical
blanks, the clock, the pads', the libraries' and the music's words, the
stack), and all but two of the 600 frames draw the same vertices (three
more, or fewer, by the clock). States across the settings, run-ahead and
the sound as docs/patch-ct.md has them. The attract demos ran for 40,000
frames, and the menus and fights with the pad for 60,000, without a hang.

The title's music ends after its one play and is silent until the next
demo: so it is with the option off.
