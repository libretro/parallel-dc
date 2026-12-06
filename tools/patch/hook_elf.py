#!/usr/bin/env python3
"""Writes the program that calls the Patch Manager's port, as the ELF file
a Dreamcast program is built as, for fps_unlock_run.sh: a core runs it as
content, with the built-in BIOS and the tests' own title
(pdc_patch_manager_start_test(), with its hook).

    hook_elf.py out.elf     writes the program
    hook_elf.py --verdict   where in main memory its verdict is

A title's code in a game writes to the port, the title's call() changes
words of the game's memory, and the code goes on to read them: its
variables are beside it, in the page it runs from, and it reads them as
it reads its constants, relative to the program counter. The program is
that, and nothing else:

    start: mov.l port,r1 ; mov.l counted,r2 ; mov.l verdict,r5
           mov.l good,r6 ; mov #0,r3
    loop:  add #1,r3            what the count has to be now
           mov.l r2,@r1         the port: the hook makes the count one more
           mov.l count,r0       read back, in the block that called
           cmp/eq r0,r3
           bt ok
           add #1,r6            it was not: the verdict is no longer good
    ok:    mov.l r6,@r5
           bra loop ; nop

The verdict is GOOD while every pass has read the count the hook left.
A recompiler that takes what a block reads of its own page for a constant
reads the count as it was when the block was compiled: once in a core that
has run the program from its start, and once more in every core a state
of it is loaded into."""
import struct
import sys

LOAD_AT = 0x8c010000          # where a program is linked
VERDICT = 0x8c00f800
GOOD = 0x600d0000
PORT = 0xfff00008             # PDC_PATCH_PORT

CODE = struct.pack('<16H',
                   0xd107,    # 00 mov.l @(0x20),r1
                   0xd208,    # 02 mov.l @(0x24),r2
                   0xd508,    # 04 mov.l @(0x28),r5
                   0xd609,    # 06 mov.l @(0x2c),r6
                   0xe300,    # 08 mov #0,r3
                   0x0009,    # 0a nop
                   0x7301,    # 0c loop: add #1,r3
                   0x2122,    # 0e mov.l r2,@r1
                   0xd007,    # 10 mov.l @(0x30),r0
                   0x3300,    # 12 cmp/eq r0,r3
                   0x8900,    # 14 bt ok
                   0x7601,    # 16 add #1,r6
                   0x2562,    # 18 ok: mov.l r6,@r5
                   0xaff7,    # 1a bra loop
                   0x0009,    # 1c nop
                   0x0009)    # 1e
PROGRAM = CODE + struct.pack('<5I', PORT, LOAD_AT + 0x30, VERDICT, GOOD, 0)


def main():
    if sys.argv[1:] == ['--verdict']:
        print('0x%08x' % VERDICT)
        return 0
    if len(sys.argv) != 2:
        sys.stderr.write(__doc__)
        return 2
    # one loadable segment, where the program also starts, with a page of
    # zeroes asked for after it
    offset = 0x100
    header = struct.pack('<4s5B7xHHIIIIIHHHHHH',
                         b'\x7fELF', 1, 1, 1, 0, 0,   # 32-bit, little-endian
                         2, 42, 1,                    # executable, SuperH
                         LOAD_AT, 52, 0, 0,           # entry, program headers
                         52, 32, 1, 40, 0, 0)
    segment = struct.pack('<8I', 1, offset, LOAD_AT, LOAD_AT,
                          len(PROGRAM), len(PROGRAM) + 4096, 5, 4)
    with open(sys.argv[1], 'wb') as f:
        f.write((header + segment).ljust(offset, b'\0') + PROGRAM)
    return 0


if __name__ == '__main__':
    sys.exit(main())
