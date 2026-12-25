# HLE Emulation

`core/hle/`. Option `hle_emulation` (category Emulation Hacks, OFF by
default). Tests: `tools/hle/hle_run.sh` (no disc) and
`tools/hle/katana_disc.sh` (the discs; skipped without them).

With it on, routines of Sega's Katana SDK that a game has are done in C on
the host in place of the recompiled SH4 code, wherever the core finds
them, in any game. Phase 1 is a survey of six games (below) and the first
routines it showed safe and worth doing: the SH C compiler's run-time
division, which every Katana program links.

## How a routine is found and run

- **By its code.** A routine is every byte from its first instruction to
  the end of its literal pool, but the literal words the linker relocates
  (an address of the game's), hashed as 0: a FLIRT-style signature
  (`pdc_hle_sig_t`; `tools/hle/hle_sigs.py` makes a line of the table from
  a boot file and finds the table's routines in one).
- **By its library's version.** The library's version string has to be in
  main memory, at one of the versions the routine was checked with
  (`libs[]`). The run-time has no string of its own: Shinobi's, which every
  Katana program links, stands for it (1.43, 1.62, 1.62zr, 1.68, 2.25).
  Another version: the game's own code runs.
- **When the recompiler compiles it.** Nothing of the game's memory is
  written. `dec_DecodeBlock()` asks `pdc_hle_claim()` about each block's
  first address (the MMU off); a routine there is compiled as the trap
  (`PDC_PATCH_TRAP`, the Patch Manager's), one call of the hook, and the
  block is made to stand for the routine's every byte (`sh4_code_size`),
  so a write to any of them drops it as a write to compiled code does.
  A game that loads code later (an overlay) or writes over it is found
  again when the new code is compiled. A table of the Patch Manager's
  title that writes in the routine (`pdc_patch_manager_writes_in()`)
  leaves it to the title.
- **The interpreter is never involved.** The interpreter does not ask, and
  the trap is only in recompiled code. The claims are kept on the host
  only (a table of the addresses claimed), dropped with the option and at
  a load; a state holds nothing of them, and loads the same with it on or
  off.
- **The hook** (`pdc_hle_trap()`, from `reios_trap()` after the Patch
  Manager's titles) does the routine's instructions on the registers:
  every register, T, Q and M as the core's own steps leave them (the
  recompiler's `div1`, the interpreter's `rotcl`, `subc`, `addc`), the
  pushes' words below r15, the run-time's error word on a division by 0,
  and returns to pr. Where it does not take a call (the stack or the
  error word not in main memory, or the option turned off since the block
  was made), it does the routine's first instruction as the interpreter
  does and the SH4 goes on with the rest.
- **Emulated time.** The block is charged the instructions the routine
  runs on its usual path (`cycles`: the core's legacy timing, an
  instruction a cycle), so a game takes as long as without the option on
  nearly every call: a signed remainder's fix-up step (three more), a
  division by 0 (fewer) and the interrupts that can no longer come in the
  middle of the routine are the differences. With "Accurate" SH4 timing
  the same count is charged, not the issue model's. So the game is not
  held word for word to the option off's (a few hundred bytes in 600
  frames, most of them the interrupt frames below the stack; Soulcalibur,
  which takes its randomness from the timer, more); what is held is each
  call, exactly (below), and the pace.

## The survey

Six discs: Jet Grind Radio (MK-51058 V1.005), Soulcalibur (T1401N
V1.000), Ikaruga (T38706M V1.002), Crazy Taxi (MK-51035 V1.004), Dead or
Alive 2 (T3601N V1.100) and ChuChu Rocket! (MK-51049 V1.007).

**Libraries and versions** (the version strings in each boot file):

| | Ninja | Kamui | Shinobi | CRI | sound |
|---|---|---|---|---|---|
| JGR | Ninja 01100111 (Feb 2000) | KAMUI 1.11.0.0 | 1.68 | ADXT 5.78, ADXF 5.55, SJ 5.53, mwRna 1.33, mwSb 1.33, LSC 1.02 | sd 2.02.02 |
| SC | Ninja 01000086 (Apr 1999) | KAMUI 1.06 | 1.43 | none | sd 1.00.18 |
| Ikaruga | Ninja2 2.01.011 (Mar 2001) | kamui2 16,5,3,2, kmdk 1,5,1,2 | 2.25 | none | sd2 2.50.18 |
| Crazy Taxi | none (NAOMI library 0.8, City Library) | KAMUI 1.11.0.1 | 1.62zr | ADXT 5.66, ADXF 5.53, SJ 5.50, mwRna 1.26 | |
| DOA2 | none (NAOMI library 0.9) | kamui2 16,3,2,0, kmdk 1,3,0,0 | 1.62 | ADXT 5.66, ADXF 5.53, SJ 5.50, mwRna 1.26 | |
| ChuChu | Ninja 01100105 (Nov 1999) | KAMUI 1.11.0.0 | 1.62 | none | sd 2.01.04 |

**Signatures shared** (functions of 8 instructions or more, by the
signature above; `tools/hle/hle_sigs.py` and the survey's own mapper):
of 9,000 to 20,000 functions a program, 784 signatures are in two of the
six, 258 in three, 252 in four, 187 in five and 41 in all six. Pairs share
from 47 (Crazy Taxi and Ikaruga) to 985 (JGR and ChuChu, whose Ninja and
Kamui are a few months apart). The libraries are mostly *not* the same
bytes across games: every game has its own build, and a version a few
months apart changes enough of a function's code (a moved global, another
inlined call) that a signature is per version, not per library.

**Where the SH4's time goes** (the interpreter at one cycle an
instruction, every instruction's address counted, 300 frames a scene, the
display library's waits taken out; "SDK" is a function whose signature is
in another of the programs, or one among such):

| scene | work a frame (of 3.34 M) | in functions of one program | shared with others |
|---|---|---|---|
| JGR, play (Shibuya-cho) | 1.40 M | 45 % | 55 % (Ninja's model draw, Kamui's vertices) |
| JGR, character select | 0.67 M | 53 % | 47 % |
| SC, the first fight | 1.74 M | 97 % | 3 % |
| Ikaruga, play | 0.98 M | 60 % | 40 % (Ninja2's strip draw, two functions) |
| Ikaruga, menu | 0.90 M | 90 % | 10 % (division) |
| Crazy Taxi, a menu ("Press A to create a new file"; not a ride) | 3.34 M (spinning) | 99.5 % | 0.5 % |
| DOA2, menus and demo | 0.13 to 1.3 M | 68 to 93 % | 7 to 32 % |
| ChuChu, menus | 0.68 M | 61 % | 39 % |

The top shared functions: JGR's Ninja vertex transforms and Kamui vertex
submission (`0x8C23214C`, `0x8C232D60`, `0x8C232F84`, 128 to 629
instructions, 4 to 14 % of a frame each), the same code in Ikaruga
(`0x8C018F1C`, `0x8C0196FC`, 16 to 37 %) and ChuChu (`0x8C0FB8B0`); the
run-time's division (`__modls` 5 % of SC's menus, `__modlu` 7 % of
Ikaruga's); a few CRI and Shinobi routines at 1 to 4 % in a scene. No
`memcpy`/`memset` came above 1 % in any scene (the games' copies are by
the store queues or DMA, in the libraries' own code).

**The host's time** (the recompiler, 1800 frames, a sampling profile of
the core's thread):

| | ms a frame | SH4 (recompiled code, its memory) | sound (ARM7, DSP) | PowerVR (TA, renderer) |
|---|---|---|---|---|
| SC, fight | 2.9 | 71 % | 10 % | 17 % |
| JGR, play | 2.6 | 66 % | 17 % | 15 % |
| Ikaruga, play | 2.7 | 51 % | 30 % | 17 % |
| DOA2, the players' choice | 1.3 | 64 % | 19 % | 14 % |
| Crazy Taxi, that menu | 0.9 | 50 % | 34 % | 14 % |
| ChuChu | 0.5 | 37 % | 56 % | 3 % |

(SH4 includes the memory map's accesses. Nothing is drawn by headless's
OpenGL, so a real renderer's own share is not in these.)

## What is done

The SH C run-time's five division routines (`__divlu`, `__divls`,
`__modlu`, `__modls`, `__divws`), byte for byte the same in all six games
at different addresses. With `div_matching` off (the default) the
recompiler runs them as 32 steps of `rotcl`/`div1`.

**Proof.** A build of the core for it, not in the repository, where each
call is done by the hook into a log, put back, and run by the game's
routine on the recompiler (interrupts held off) to a second trap that
compares every register, T, Q, M, the FPU's registers, FPUL, MACL and
every byte the hook wrote: 1500 frames from each of nine states (JGR's
boot and play, Ikaruga's menu and play, Soulcalibur's fight, DOA2, Crazy
Taxi and ChuChu's menus), 2,320,000 calls (Ikaruga's menu alone 1,197,400
of `__modlu`, 800 a frame), none different, none left to the game. `hle_test.c` runs each routine (put
together by the test's own assembler and found by its hash) on a small
SH4 of the test's against the hook, 112,960 runs over edge and random
operands and every T, Q and M, the instructions counted against what the
block is charged, and checks the claims (the version string, another
version, a byte changed, a relocated word changed, a title's table); four
breakages of the hook each fail it.

**Measured.** From 25 calls a frame (JGR) to 800 (Ikaruga's menu, 7 %
of the SH4's work there; under 1 % in every other scene), each about 75
instructions. No host time measurable above the spread of a shared
machine: SC's fight 3.2 against 3.3 ms, Ikaruga's menu 1.9 against 1.8.
A trap is a call out of the recompiled code and a lookup, and the
recompiled division is already a straight run of host instructions; what
HLE saves is where a routine is long, which the division is not.
In Crazy Taxi's rides (six places) and Dead or Alive 2's fights (two),
measured in lockstep (docs/patch-ct.md): -0.9 to +0.1 %, as much as two
runs of the same settings differ.

## Not done, and why

- **Ninja's and Kamui's vertex code** (JGR, Ikaruga, ChuChu: 15 to 50 %
  of a frame) is the large win, but it is per version: JGR's and
  ChuChu's builds share it, Ikaruga's Ninja2 shares two functions with
  them, Soulcalibur's (Ninja of April 1999) none. It writes the store
  queues and sends them, as SC's strips trap does, and JGR's is the
  Patch Manager's title's (its geometry is another agent's work); a hook
  has to be checked against each version it claims. The next step.
- **memcpy, memset, the math library, ADX decode.** Below 1 % of every
  scene: the copies the games make are the libraries' own store-queue
  and DMA code, ADX is decoded by the AICA's ARM7 (no SH4 decode loop
  appears in any profile), and sin/cos are FSCA.
- **The display library's waits** are 50 to 90 % of the SH4's
  instructions in every game, the same Kamui 1 code in SC, JGR, Crazy
  Taxi and ChuChu (one signature) and Kamui 2's in Ikaruga and DOA2; but
  sleeping in a wait is a write to the game's code, which is what the
  Patch Manager's titles do (`idle_loops`), and those titles now cover
  all six games.

## Further work, and the games to test it with

Ninja's model draw and Kamui's vertex submission, version by version, are
what HLE can bring; each version needs a game that has it. Katana games
by SDK generation: 1999's Ninja 1.0 (Soulcalibur, Sonic Adventure,
Power Stone), 2000's Ninja 1.1 (JGR, ChuChu Rocket!, Space Channel 5,
Shenmue) and 2001's Ninja2 (Ikaruga, Sonic Adventure 2, Phantasy Star
Online ver. 2). A routine taken from one is claimed in another only with
the same bytes and version string, so testing it on the games that have
it is what makes it safe; a game with the same version and other bytes
runs its own code.
