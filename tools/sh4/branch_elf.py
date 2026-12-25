#!/usr/bin/env python3
"""Writes the SH4 conditional branch program as the ELF file a Dreamcast
program is built as, for headless.sh: a core runs it as content, with the
built-in BIOS.

    branch_elf.py out.elf      writes the program
    branch_elf.py --verdict    where in main memory its verdict is
    branch_elf.py --want       the verdict every core has to come to

A recompiler may branch at a block's end on what the comparison before it
left in the host's flags, or in a register, and not on T as it is in the
SH4's context. So: every instruction here that sets T, each followed by BT,
BF, BT/S and BF/S - at once, with instructions between that change the
host's flags, with more registers used between than a host has to hand out,
with a delay slot that changes the flags and with one that changes T - on
every pair of 14 values. For each, which way it went, what T is in the
block after, and what the delay slot did. And loops that go back on a
comparison, for the look at whether a block is waiting (wait_site.h).

What it has to come to is worked out here, from what the SH4 does, and not
taken from a run: the interpreter and every recompiler are held to it."""
import struct
import sys

import fpu_elf

LOAD_AT = fpu_elf.LOAD_AT
VERDICT = fpu_elf.VERDICT
PRIME = 0x01000193
BASIS = 0x811c9dc5
LOOPS = 100
M = 0xffffffff

# integers at the edges of signed and unsigned, equal bytes; as floats: the
# zeroes, ones, infinities and NaNs (none is a denormal, which FPSCR.DN
# would have its say about)
VALUES = (0x00000000, 0x80000000, 0x7fffffff, 0xffffffff, 0x3f800000,
          0xbf800000, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00001,
          0x3f8000ff, 0x12345678, 0x12005600, 0x40000001)


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


def nan(v):
    return v & 0x7fffffff > 0x7f800000


def bytes_equal(a, b):
    return any((a ^ b) >> s & 0xff == 0 for s in (0, 8, 16, 24))


def reg(base):                          # an instruction of r1 (Rn), r2 (Rm)
    return base | 1 << 8 | 2 << 4


# (the instruction, T after it for r1 = fr1 = a, r2 = fr2 = b; r0 is a too)
COMPARES = (
    (reg(0x3000), lambda a, b: a == b),                         # cmp/eq
    (reg(0x3002), lambda a, b: a >= b),                         # cmp/hs
    (reg(0x3003), lambda a, b: s32(a) >= s32(b)),               # cmp/ge
    (reg(0x3006), lambda a, b: a > b),                          # cmp/hi
    (reg(0x3007), lambda a, b: s32(a) > s32(b)),                # cmp/gt
    (0x4111, lambda a, b: s32(a) >= 0),                         # cmp/pz
    (0x4115, lambda a, b: s32(a) > 0),                          # cmp/pl
    (reg(0x200c), bytes_equal),                                 # cmp/str
    (reg(0x2008), lambda a, b: a & b == 0),                     # tst
    (0x88ff, lambda a, b: a == M),                              # cmp/eq #-1,r0
    (0xc87f, lambda a, b: a & 0x7f == 0),                       # tst #127,r0
    (reg(0xf004), lambda a, b: not nan(a) and not nan(b)        # fcmp/eq
        and (a == b or (a | b) & 0x7fffffff == 0)),
    (reg(0xf005), lambda a, b: not nan(a) and not nan(b)        # fcmp/gt
        and fpu_elf.u2f(a) > fpu_elf.u2f(b)),
    # (not comparisons)
    (0x4110, lambda a, b: a == 1),                              # dt r1
    (0x4100, lambda a, b: a >> 31 != 0),                        # shll r1
    (0x0018, lambda a, b: True),                                # sett
    (0x0008, lambda a, b: False),                               # clrt
)
# between the comparison and the branch (none touches T); r4 is what they add
BETWEEN = (
    ((), 0),
    ((0x7408,), 8),                                             # add #8,r4
    ((0x7340, 0x7541, 0x7642, 0x7743, 0x365c, 0x3678, 0x337c, 0x7410), 16),
)
NOP, SETT, CLRT = 0x0009, 0x0018, 0x0008
# the branch, whether it is taken on T set, its delay slot, what that adds
# to r4 and T after it (None: as it was)
BRANCHES = (
    ('bt', True, None, 0, None), ('bf', False, None, 0, None),
    ('bt.s', True, 0x7420, 32, None), ('bf.s', False, 0x7420, 32, None),
    ('bt.s', True, SETT, 0, 1), ('bf.s', False, SETT, 0, 1),
    ('bt.s', True, CLRT, 0, 0), ('bf.s', False, CLRT, 0, 0),
)
KINDS = {'bt': 0x8900, 'bf': 0x8b00, 'bt.s': 0x8d00, 'bf.s': 0x8f00}


class Asm(fpu_elf.Asm):
    def branch(self, kind, name):
        if kind == 'bra':
            fpu_elf.Asm.branch(self, kind, name)
            return
        self.fixups.append((len(self.words), 'cond', name))
        self.w(KINDS[kind])


def routines():
    """(what emits it, what it gives for a and b) of each"""
    out = []
    for op, t_of in COMPARES:
        for ops, added in BETWEEN:
            for kind, on, slot, slot_adds, slot_t in BRANCHES:
                def emit(a, n, op=op, ops=ops, kind=kind, slot=slot):
                    a.w(0x6013)                     # mov r1,r0
                    a.w(op)
                    for w in ops:
                        a.w(w)
                    a.branch(kind, 'taken%d' % n)
                    if slot is not None:
                        a.w(slot)
                    a.w(0x0529)                     # movt r5
                    a.w(0x7502)                     # add #2,r5
                    a.branch('bra', 'out%d' % n)
                    a.w(NOP)
                    a.label('taken%d' % n)
                    a.w(0x0529)                     # movt r5
                    a.w(0x7504)                     # add #4,r5
                    a.label('out%d' % n)
                    a.w(0x354c)                     # add r4,r5
                    a.w(0x000b)                     # rts
                    a.w(0x6053)                     # mov r5,r0

                def result(x, y, t_of=t_of, added=added, on=on,
                           slot_adds=slot_adds, slot_t=slot_t):
                    t = bool(t_of(x, y))
                    after = int(t) if slot_t is None else slot_t
                    return (4 if t == on else 2) + after + added + slot_adds
                out.append((emit, result))

    # back to their own start: on a comparison, and with a delay slot
    def back(a, n):
        a.w(0xe300 | LOOPS)                         # mov #LOOPS,r3
        a.label('back%d' % n)
        a.w(0x7401)                                 # add #1,r4
        a.w(0x73ff)                                 # add #-1,r3
        a.w(0x4315)                                 # cmp/pl r3
        a.branch('bt', 'back%d' % n)
        a.w(0x0029)                                 # movt r0
        a.w(0x000b)                                 # rts
        a.w(0x304c)                                 # add r4,r0

    def back_slot(a, n):
        a.w(0xe300 | LOOPS)
        a.label('back%d' % n)
        a.w(0x7401)
        a.w(0x2338)                                 # tst r3,r3
        a.branch('bf.s', 'back%d' % n)
        a.w(0x73ff)                                 # add #-1,r3
        a.w(0x0029)
        a.w(0x000b)
        a.w(0x304c)

    # and one that changes nothing on its way round but T, a while
    def back_two(a, n):
        a.w(0xe300 | LOOPS)
        a.label('back%d' % n)
        a.w(0x4310)                                 # dt r3
        a.branch('bt', 'done%d' % n)
        a.w(0x7401)
        a.w(0x2448)                                 # tst r4,r4
        a.branch('bf', 'back%d' % n)
        a.label('done%d' % n)
        a.w(0x0029)
        a.w(0x000b)
        a.w(0x304c)
    out.append((back, lambda x, y: LOOPS))
    out.append((back_slot, lambda x, y: LOOPS + 2))
    out.append((back_two, lambda x, y: LOOPS))
    return out


def program(list_at, count, values_at):
    a = Asm()
    # r8 the list of routines, r9 routines left, r10 the values, r11 FNV's
    # prime, r12 the hash, r13 and r14 the values' addresses, r15 left alone
    a.movl_lit(0x00040001, 0)
    a.w(0x406a)                                     # lds r0,fpscr
    a.movl_lit(list_at, 8)
    a.movl_lit(count, 9)
    a.movl_lit(values_at, 10)
    a.movl_lit(PRIME, 11)
    a.movl_lit(BASIS, 12)
    a.movl_lit(VERDICT, 1)
    a.w(0xe000)                                     # mov #0,r0
    a.w(0x2102)                                     # mov.l r0,@r1: no verdict yet
    a.label('routine')
    a.w(0x6da3)                                     # mov r10,r13
    a.label('first')
    a.w(0x6ea3)                                     # mov r10,r14
    a.label('second')
    a.w(0x61d2)                                     # mov.l @r13,r1
    a.w(0x62e2)                                     # mov.l @r14,r2
    a.w(0x415a)                                     # lds r1,fpul
    a.w(0xf10d)                                     # fsts fpul,fr1
    a.w(0x425a)                                     # lds r2,fpul
    a.w(0xf20d)                                     # fsts fpul,fr2
    a.w(0x6082)                                     # mov.l @r8,r0
    a.w(0x400b)                                     # jsr @r0
    a.w(0xe400)                                     # mov #0,r4
    a.w(0x2c0a)                                     # xor r0,r12
    a.w(0x0cb7)                                     # mul.l r11,r12
    a.w(0x0c1a)                                     # sts macl,r12
    a.w(0x7e04)                                     # add #4,r14
    a.movl_lit(values_at + 4 * len(VALUES), 0)
    a.w(0x3e02)                                     # cmp/hs r0,r14
    a.branch('bf', 'second')
    a.w(0x7d04)                                     # add #4,r13
    a.w(0x3d02)                                     # cmp/hs r0,r13
    a.branch('bf', 'first')
    a.w(0x7804)                                     # add #4,r8
    a.w(0x4910)                                     # dt r9
    a.branch('bf', 'routine')
    a.movl_lit(VERDICT, 1)
    a.w(0x21c2)                                     # mov.l r12,@r1
    a.label('end')
    a.branch('bra', 'end')
    a.w(NOP)
    a.pool()
    starts = []
    for n, (emit, _) in enumerate(routines()):
        starts.append(LOAD_AT + a.here())
        emit(a, n)
    return a, starts


def build():
    count = len(routines())
    size = len(program(0, count, 0)[0].resolve())
    list_at = (LOAD_AT + size + 31) & ~31
    code, starts = program(list_at, count, list_at + 4 * count)
    return (code.resolve().ljust(list_at - LOAD_AT, b'\0')
            + struct.pack('<%dI' % count, *starts)
            + struct.pack('<%dI' % len(VALUES), *VALUES))


def want():
    h = BASIS
    for _, result in routines():
        for x in VALUES:
            for y in VALUES:
                h = (h ^ result(x, y)) * PRIME & M
    return h


def main():
    args = sys.argv[1:]
    if args == ['--verdict']:
        print('0x%08x' % VERDICT)
        return 0
    if args == ['--want']:
        print('%08x' % want())
        return 0
    if len(args) != 1:
        sys.stderr.write(__doc__)
        return 2
    fpu_elf.write_elf(args[0], build())
    return 0


if __name__ == '__main__':
    sys.exit(main())
