#!/usr/bin/env python3
"""Where T1401N's disc may have streams packed for its decoder
(0x8C0EE76C; tools/patch/sc_test.c's "lz" mode decides which are).

   sc_lz_blobs.py DISC > MANIFEST

DISC is the disc's .cue or .gdi. Printed: "T path" its high-density
track; "R lba offset" the decoder in the boot file; then for each file
"F lba size name" and its places, "C offset length exact":

 - in the boot file, the streams the program names itself: a call of the
   decoder with r4 a constant of the program (exact 0: where it ends is
   the stream's own);
 - in an archive (its header "olnk": a count, the size of the header, a
   place and size for each part, the parts in turn archives or pieces),
   each piece, and each part of a piece that is a table of parts (a
   count, the size of the table, the end of each part); exact 1: the
   stream has to end where the piece or the part does;
 - any other file, all of it (exact 1). Sound (.P04, .P08, .P16) is not
   looked at.
"""
import os
import struct
import sys

BASE = 45000
LZ = 0x8C0EE76C
LOAD = 0x8C010000


def track(disc):
    """the high-density track's file"""
    here = os.path.dirname(os.path.abspath(disc))
    if disc.lower().endswith('.gdi'):
        for line in open(disc):
            f = line.split()
            if len(f) >= 6 and f[1] == str(BASE):
                return os.path.join(here, f[4].strip('"'))
    files = []
    for line in open(disc, errors='replace'):
        line = line.strip()
        if line.upper().startswith('FILE '):
            files.append(line[5:].rsplit(' ', 1)[0].strip('"'))
    return os.path.join(here, files[-1])


def tracks(disc):
    """the high-density area's data tracks: (first sector, file) each. (A
    disc with music tracks there has its files on the last one.)"""
    here = os.path.dirname(os.path.abspath(disc))
    if not disc.lower().endswith('.gdi'):
        return [(BASE, track(disc))]
    fields = [line.split() for line in open(disc)]
    return [(int(f[1]), os.path.join(here, f[4].strip('"'))) for f in fields
            if len(f) >= 6 and int(f[1]) >= BASE and f[2] == '4']


class Disc:
    def __init__(self, path):
        """path: a track's file at BASE, or tracks()'s list"""
        self.t = [(lba, open(p, 'rb')) for lba, p in ([(BASE, path)] if isinstance(path, str) else path)]

    def read(self, lba, size, at=0):
        out = bytearray()
        lba += at // 2048
        skip = at % 2048
        while len(out) < size + skip:
            first, f = [t for t in self.t if t[0] <= lba][-1]
            f.seek((lba - first) * 2352 + 16)
            sector = f.read(2048)
            if len(sector) != 2048:
                raise EOFError('sector %d is on none of the tracks' % lba)
            out += sector
            lba += 1
        return bytes(out[skip:skip + size])

    def files(self):
        pvd = self.read(BASE + 16, 2048)
        out = {}
        self.walk(struct.unpack_from('<I', pvd, 158)[0], struct.unpack_from('<I', pvd, 166)[0], '', out)
        return out

    def walk(self, lba, size, path, out):
        d = self.read(lba, size)
        i = 0
        while i < len(d):
            n = d[i]
            if n == 0:
                i = (i // 2048 + 1) * 2048
                continue
            el, sz, fl, nl = (struct.unpack_from('<I', d, i + 2)[0], struct.unpack_from('<I', d, i + 10)[0],
                              d[i + 25], d[i + 32])
            name = d[i + 33:i + 33 + nl]
            if name not in (b'\0', b'\1'):
                name = name.decode('latin1').split(';')[0]
                if fl & 2:
                    self.walk(el, sz, path + '/' + name, out)
                else:
                    out[path + '/' + name] = (el, sz)
            i += n


def table(data, at, size):
    """the ends of a piece's parts, if it is a table of them"""
    if size < 12:
        return None
    n, head = struct.unpack_from('<II', data, at)
    if n == 0 or n > 64 or head % 4 or not 8 + 4 * n <= head <= 8 + 4 * n + 32:
        return None
    if head > size:
        return None
    ends = struct.unpack_from('<%dI' % n, data, at + 8)
    last = head
    for e in ends:
        if e < last or e > size:
            return None
        last = e
    return head, ends


def pieces(data, at, size, out, depth=0):
    """the places in a piece of an archive"""
    if size >= 16 and data[at + 4:at + 8] == b'olnk' and depth < 4:
        archive(data, at, out, depth + 1)
        return
    t = table(data, at, size) if depth < 4 else None
    if not t:
        out.append((at, size))
        return
    head, ends = t
    start = head
    for e in ends:
        if e > start:
            pieces(data, at + start, e - start, out, depth + 1)
        start = e


def archive(data, at, out, depth=0):
    n, magic, head, _ = struct.unpack_from('<I4sII', data, at)
    for i in range(n):
        off, size = struct.unpack_from('<II', data, at + 16 + 8 * i)
        p = at + head + off
        if size == 0 or p + size > len(data):
            continue
        if data[p + 4:p + 8] == b'olnk' and depth < 8:
            archive(data, p, out, depth + 1)
        else:
            pieces(data, p, size, out)


def program(data):
    """the constants of r4 at the program's calls of the decoder"""
    out = []
    pool = lambda pc, op: ((pc + 4) & ~3) + (op & 0xFF) * 4
    for i in range(0, len(data) - 2, 2):
        op = struct.unpack_from('<H', data, i)[0]
        if op >> 12 != 0xD:
            continue
        a = pool(LOAD + i, op) - LOAD
        if a + 4 > len(data) or struct.unpack_from('<I', data, a)[0] != LZ:
            continue
        # (mov.l @(disp,pc),r4 near it, before the jsr's delay slot)
        for k in range(i - 16, i + 16, 2):
            if k < 0:
                continue
            o = struct.unpack_from('<H', data, k)[0]
            if o & 0xFF00 == 0xD400:
                b = pool(LOAD + k, o) - LOAD
                if b + 4 <= len(data):
                    v = struct.unpack_from('<I', data, b)[0]
                    if LOAD <= v < LOAD + len(data):
                        out.append(v - LOAD)
    return sorted(set(out))


def main(argv):
    if len(argv) != 2:
        sys.stderr.write(__doc__)
        return 2
    path = track(argv[1])
    disc = Disc(path)
    files = disc.files()
    print('T %s' % path)
    lba, size = files['/1ST_READ.BIN']
    print('R %d %d' % (lba, LZ - LOAD))
    for name, (lba, size) in sorted(files.items(), key=lambda x: x[1][0]):
        if name.rsplit('.', 1)[-1] in ('P04', 'P08', 'P16') or size == 0:
            continue
        data = disc.read(lba, size)
        places = []
        if name == '/1ST_READ.BIN':
            places = [(p, size - p, 0) for p in program(data)]
        elif data[4:8] == b'olnk':
            found = []
            archive(data, 0, found)
            places = [(p, n, 1) for p, n in found]
        else:
            places = [(0, size, 1)]
        print('F %d %d %s' % (lba, size, name))
        for p, n, exact in places:
            print('C %d %d %d' % (p, n, exact))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
