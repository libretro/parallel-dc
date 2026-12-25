#!/usr/bin/env python3
"""Writes the SH4 floating-point conformance program as the ELF file a
Dreamcast program is built as, for headless.sh: a core runs it as content,
with the built-in BIOS.

    fpu_elf.py out.elf             writes the program
    fpu_elf.py --no-flush out.elf  the same, with denormals never flushed
    fpu_elf.py --verdict           where in main memory its verdict is
    fpu_elf.py [--no-flush] --want the verdict every core has to come to

The program runs FTRV, FIPR, FMAC, FADD, FSUB, FMUL, FDIV, FSQRT, FSRRA,
FABS, FNEG, FCMP/GT, FCMP/EQ, FTRC, FLOAT and FSCA on 2048 sets of operands
(random ones; denormals, infinities, NaNs, the largest and smallest numbers;
sums that cancel; products a sum takes back), in each of the four modes of
FPSCR.DN and FPSCR.RM (--no-flush: the two with DN clear, for a processor
the core cannot have flush denormals to zero), keeps every result, and then hashes them all (FNV-1a,
a word at a time) into its verdict. The interpreter and every recompiler
(x86-64, x86, AArch64, 32-bit ARM with VFPv4 and without, the portable one)
have to come to the same verdict: the same bits for every result.

The results are kept from OUT_TOP down, 40 words a set, for a look at
which differ (headless.c's HEADLESS_RAM)."""
import random
import struct
import sys

LOAD_AT = 0x8c010000          # where live_prog.ld links a program
VERDICT = 0x8c00f800
OUT_TOP = 0x8c400000
CASES = 2048
# FPSCR: DN (bit 18) and RM (round to nearest, to zero)
MODES = (0x00040001, 0x00040000, 0x00000001, 0x00000000)
NO_FLUSH_MODES = (0x00000001, 0x00000000)
# what tools/threads/headless.sh checks for, with MODES and NO_FLUSH_MODES
WANT = 0x02ba21bc
WANT_NO_FLUSH = 0x700ac02b

SPECIAL = (0x00000000, 0x80000000, 0x7f800000, 0xff800000, 0x7fc00000,
           0x7f800001, 0xffc00001, 0x7fbfffff, 0x00000001, 0x007fffff,
           0x80000001, 0x807fffff, 0x00800000, 0x80800000, 0x7f7fffff,
           0xff7fffff, 0x3f800000, 0xbf800000, 0x3f000000, 0x40000000,
           0x4effffff, 0x4f000000, 0xcf000000, 0xcf000001, 0x00800001,
           0x7f7ffffe, 0x34000000, 0x33800000)


def f2u(f):
    return struct.unpack('<I', struct.pack('<f', f))[0]


def u2f(u):
    return struct.unpack('<f', struct.pack('<I', u))[0]


def value(rnd):
    k = rnd.random()
    sign = rnd.getrandbits(1) << 31
    if k < 0.30:      # coordinates: where sums lose their low bits
        return sign | (rnd.randint(100, 160) << 23) | rnd.getrandbits(23)
    if k < 0.42:      # any bits
        return rnd.getrandbits(32)
    if k < 0.54:
        return rnd.choice(SPECIAL)
    if k < 0.62:      # a denormal
        return sign | rnd.randint(1, 0x7fffff)
    if k < 0.72:      # small: products below the floats, not the doubles
        return sign | (rnd.randint(1, 40) << 23) | rnd.getrandbits(23)
    if k < 0.82:      # large: products and sums past the floats
        return sign | (rnd.randint(200, 254) << 23) | rnd.getrandbits(23)
    return f2u(float(rnd.randint(-1000, 1000)) / rnd.choice((1, 2, 3, 7, 1024)))


def finite(u):
    return (u & 0x7f800000) != 0x7f800000


def case(rnd):
    w = [value(rnd) for _ in range(32)]
    # FIPR FV4,FV0 and the like: a product that the third takes back,
    # leaving what the first sum rounded away
    if rnd.random() < 0.3:
        w[2] = w[0] ^ 0x80000000
        w[6] = w[4]
    if rnd.random() < 0.3:
        w[14] = w[12] ^ 0x80000000
        w[10] = w[8]
    # FTRV: the third column taking back the first in some rows (FV0's
    # third element made the first's negative above, or here)
    if rnd.random() < 0.4:
        if rnd.random() < 0.5:
            w[2] = w[0] ^ 0x80000000
        for row in range(4):
            if rnd.random() < 0.6:
                w[16 + 8 + row] = w[16 + row] if w[2] == w[0] ^ 0x80000000 else w[16 + row] ^ 0x80000000
    # FMAC FR0,FR9,FR8: FR8 the product rounded and negated, so that only
    # its rounding error is left of a fused sum, and nothing of another
    if rnd.random() < 0.3 and finite(w[0]) and finite(w[9]):
        p = u2f(w[0]) * u2f(w[9])
        if abs(p) < 3.0e38:
            w[8] = f2u(-p)
    # FADD and FSUB of nearly the same numbers
    if rnd.random() < 0.3:
        w[1] = w[0] ^ 0x80000000 ^ rnd.getrandbits(3)
    if rnd.random() < 0.3:
        w[3] = w[2] ^ rnd.getrandbits(3)
    # FCMP of the same
    if rnd.random() < 0.2:
        w[15] = w[14]
    return w


class Asm:
    def __init__(self):
        self.words = []
        self.labels = {}
        self.fixups = []
        self.literals = []

    def here(self):
        return len(self.words) * 2

    def label(self, name):
        self.labels[name] = self.here()

    def w(self, v):
        self.words.append(v & 0xffff)

    def branch(self, kind, name):
        self.fixups.append((len(self.words), kind, name))
        self.w({'bra': 0xa000, 'bt': 0x8900, 'bf': 0x8b00}[kind])

    def movl_lit(self, value, n):
        self.fixups.append((len(self.words), 'lit', len(self.literals)))
        self.literals.append(value)
        self.w(0xd000 | n << 8)

    def pool(self):
        if self.here() & 2:
            self.w(0x0009)
        self.label('pool')
        for v in self.literals:
            self.w(v & 0xffff)
            self.w(v >> 16)

    def resolve(self):
        pool = self.labels['pool']
        for at, kind, ref in self.fixups:
            pc = at * 2
            if kind == 'lit':
                disp = (pool + ref * 4 - ((pc & ~3) + 4)) // 4
                assert 0 <= disp < 256, 'literal out of reach'
                self.words[at] |= disp
            else:
                disp = (self.labels[ref] - (pc + 4)) // 2
                if kind == 'bra':
                    assert -2048 <= disp < 2048
                    self.words[at] |= disp & 0xfff
                else:
                    assert -128 <= disp < 128
                    self.words[at] |= disp & 0xff
        return b''.join(struct.pack('<H', v) for v in self.words)


def program(data_at, modes):
    a = Asm()
    # r6 where results go (down), r7 modes left, r8 sets, r9 the sets,
    # r10 OUT_TOP, r11 FNV's prime, r12 the next mode, r13 this set, r14
    # sets left, r15 the verdict's address
    a.movl_lit(OUT_TOP, 6)
    a.movl_lit(CASES, 8)
    a.movl_lit(data_at + 16, 9)
    a.movl_lit(OUT_TOP, 10)
    a.movl_lit(0x01000193, 11)
    a.movl_lit(data_at, 12)
    a.movl_lit(VERDICT, 15)
    a.w(0xe000 | 7 << 8 | len(modes))           # mov #modes,r7
    a.w(0xe000)                                 # mov #0,r0
    a.w(0x2002 | 15 << 8)                       # mov.l r0,@r15: no verdict yet
    a.label('mode')
    a.w(0x6006 | 0 << 8 | 12 << 4)              # mov.l @r12+,r0
    a.w(0x406a)                                 # lds r0,fpscr
    a.w(0x6003 | 13 << 8 | 9 << 4)              # mov r9,r13
    a.w(0x6003 | 14 << 8 | 8 << 4)              # mov r8,r14
    a.label('case')

    def load():                                 # fr0-fr15 from r1 on
        for n in range(16):
            a.w(0xf009 | n << 8 | 1 << 4)        # fmov.s @r1+,frn

    def keep(n):
        a.w(0xf00b | 6 << 8 | n << 4)            # fmov.s frn,@-r6

    def from_set():
        a.w(0x6003 | 1 << 8 | 13 << 4)           # mov r13,r1

    # XMTRX, the second half of the set
    a.w(0xfbfd)                                 # frchg
    from_set()
    a.w(0x7000 | 1 << 8 | 64)                   # add #64,r1
    load()
    a.w(0xfbfd)
    # FTRV of each vector
    from_set()
    load()
    for v in range(4):
        a.w(0xf1fd | v << 10)                   # ftrv xmtrx,fv(4v)
    for n in range(16):
        keep(n)
    # FIPR: of two vectors, of one with itself, and of one already changed
    from_set()
    load()
    a.w(0xf0ed | 0 << 10 | 1 << 8)              # fipr fv4,fv0
    a.w(0xf0ed | 2 << 10 | 2 << 8)              # fipr fv8,fv8
    a.w(0xf0ed | 1 << 10 | 3 << 8)              # fipr fv12,fv4
    a.w(0xf0ed | 3 << 10 | 0 << 8)              # fipr fv0,fv12
    for n in (3, 7, 11, 15):
        keep(n)
    # the rest
    from_set()
    load()
    a.w(0xf00e | 8 << 8 | 9 << 4)               # fmac fr0,fr9,fr8
    a.w(0xf000 | 0 << 8 | 1 << 4)               # fadd fr1,fr0
    a.w(0xf001 | 2 << 8 | 3 << 4)               # fsub fr3,fr2
    a.w(0xf002 | 4 << 8 | 5 << 4)               # fmul fr5,fr4
    a.w(0xf003 | 6 << 8 | 7 << 4)               # fdiv fr7,fr6
    a.w(0xf06d | 10 << 8)                       # fsqrt fr10
    a.w(0xf07d | 11 << 8)                       # fsrra fr11
    a.w(0xf05d | 12 << 8)                       # fabs fr12
    a.w(0xf04d | 13 << 8)                       # fneg fr13
    a.w(0xf005 | 14 << 8 | 15 << 4)             # fcmp/gt fr15,fr14
    a.w(0x0029 | 2 << 8)                        # movt r2
    a.w(0xf004 | 14 << 8 | 15 << 4)             # fcmp/eq fr15,fr14
    a.w(0x0029 | 3 << 8)                        # movt r3
    a.w(0xf03d | 14 << 8)                       # ftrc fr14,fpul
    a.w(0x005a | 4 << 8)                        # sts fpul,r4
    for n in range(14):
        keep(n)
    for r in (2, 3, 4):
        a.w(0x2006 | 6 << 8 | r << 4)           # mov.l rN,@-r6
    # FLOAT and FSCA, of the set's 14th word
    a.w(0x5000 | 5 << 8 | 13 << 4 | 13)         # mov.l @(52,r13),r5
    a.w(0x405a | 5 << 8)                        # lds r5,fpul
    a.w(0xf02d | 0 << 8)                        # float fpul,fr0
    a.w(0xf0fd | 2 << 8)                        # fsca fpul,dr2
    for n in (0, 2, 3):
        keep(n)
    a.w(0x7000 | 13 << 8 | 64)                  # add #64,r13 (twice: a set)
    a.w(0x7000 | 13 << 8 | 64)
    a.w(0x4010 | 14 << 8)                       # dt r14
    a.branch('bt', 'cases_done')
    a.branch('bra', 'case')
    a.w(0x0009)
    a.label('cases_done')
    a.w(0x4010 | 7 << 8)                        # dt r7
    a.branch('bt', 'modes_done')
    a.branch('bra', 'mode')
    a.w(0x0009)
    a.label('modes_done')
    # the hash of every result, from where the last went to OUT_TOP
    a.movl_lit(0x811c9dc5, 1)                   # FNV's basis
    a.label('hash')
    a.w(0x6006 | 2 << 8 | 6 << 4)               # mov.l @r6+,r2
    a.w(0x200a | 1 << 8 | 2 << 4)               # xor r2,r1
    a.w(0x0007 | 1 << 8 | 11 << 4)              # mul.l r11,r1
    a.w(0x001a | 1 << 8)                        # sts macl,r1
    a.w(0x3002 | 6 << 8 | 10 << 4)              # cmp/hs r10,r6
    a.branch('bf', 'hash')
    a.w(0x2002 | 15 << 8 | 1 << 4)              # mov.l r1,@r15
    a.label('end')
    a.branch('bra', 'end')
    a.w(0x0009)
    a.pool()
    return a


def build(modes):
    rnd = random.Random(0x5e4f9a)
    sets = [case(rnd) for _ in range(CASES)]
    # the code's length first, for where the data goes after it
    size = len(program(0, modes).resolve())
    data_at = (LOAD_AT + size + 31) & ~31
    code = program(data_at, modes).resolve()
    data = struct.pack('<%dI' % len(modes), *modes).ljust(16, b'\0')
    for s in sets:
        data += struct.pack('<32I', *s)
    return code.ljust(data_at - LOAD_AT, b'\0') + data


def write_elf(path, image):
    """The program at LOAD_AT, as a file a core runs as content"""
    offset = 0x100
    header = struct.pack('<4s5B7xHHIIIIIHHHHHH',
                         b'\x7fELF', 1, 1, 1, 0, 0,   # 32-bit, little-endian
                         2, 42, 1,                    # executable, SuperH
                         LOAD_AT, 52, 0, 0,           # entry, program headers
                         52, 32, 1, 40, 0, 0)
    segment = struct.pack('<8I', 1, offset, LOAD_AT, LOAD_AT,
                          len(image), len(image) + 4096, 5, 4)
    with open(path, 'wb') as f:
        f.write((header + segment).ljust(offset, b'\0') + image)


def main():
    args = sys.argv[1:]
    no_flush = args[:1] == ['--no-flush']
    if no_flush:
        args = args[1:]
    if args == ['--verdict']:
        print('0x%08x' % VERDICT)
        return 0
    if args == ['--want']:
        print('%08x' % (WANT_NO_FLUSH if no_flush else WANT))
        return 0
    if len(args) != 1:
        sys.stderr.write(__doc__)
        return 2
    image = build(NO_FLUSH_MODES if no_flush else MODES)
    write_elf(args[0], image)
    return 0


if __name__ == '__main__':
    sys.exit(main())
