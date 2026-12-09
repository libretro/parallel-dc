#!/usr/bin/env python3
"""hle_sigs.py BOOT_FILE NAME:ENTRY:BYTES:MASKED[,MASKED] ...

The lines of core/hle/hle.c's table for routines of a game's boot file
(1ST_READ.BIN, loaded at 0x8C010000): each routine's first instruction,
its length and its hash, with the relocated literal words at the offsets
given hashed as 0 (as pdc_hle_hash() does). Run on the boot files of the
games a routine is taken from: the lines have to be the same.

  hle_sigs.py --find BOOT_FILE: every place in the file where one of the
  table's routines (as hle.c has it) is."""
import sys, re, struct

def fnv(code, nbytes, masked):
    lo, hi = 0x811C9DC5, 0x050C5D1F
    for i in range(nbytes):
        b = 0 if any(m <= i < m + 4 for m in masked) else code[i]
        lo = ((lo ^ b) * 0x01000193) & 0xFFFFFFFF
        hi = ((hi ^ b) * 0x01000193) & 0xFFFFFFFF
    return lo, hi

def table(path):
    s = open(path).read()
    rows = []
    for m in re.finditer(r'\{"(\w+)", 0x([0-9A-F]+), 0x([0-9A-F]+), 0x([0-9A-F]+)u, 0x([0-9A-F]+)u, \{([^}]*)\}', s):
        masked = [int(x, 16) for x in m.group(6).replace(' ', '').split(',') if x != '0xFFFF']
        rows.append((m.group(1), int(m.group(2), 16), int(m.group(3), 16), int(m.group(4), 16), int(m.group(5), 16), masked))
    return rows

if __name__ == '__main__':
    if sys.argv[1] == '--find':
        import os
        data = open(sys.argv[2], 'rb').read()
        rows = table(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../core/hle/hle.c'))
        for i in range(0, len(data) - 2, 2):
            first = data[i] | data[i + 1] << 8
            for name, f, n, lo, hi, masked in rows:
                if f == first and i + n <= len(data) and fnv(data[i:i + n], n, masked) == (lo, hi):
                    print('%s 0x%08X' % (name, 0x8C010000 + i))
        sys.exit(0)
    data = open(sys.argv[1], 'rb').read()
    for spec in sys.argv[2:]:
        name, entry, nbytes, masked = spec.split(':')
        entry = int(entry, 16) - 0x8C010000; nbytes = int(nbytes, 16)
        masked = [int(x, 16) for x in masked.split(',')] if masked else []
        code = data[entry:entry + nbytes]
        lo, hi = fnv(code, nbytes, masked)
        mk = (masked + [0xFFFF] * 4)[:4]
        print('\t{"%s", 0x%04X, 0x%X, 0x%08Xu, 0x%08Xu, {%s}, ...},' % (name, code[0] | code[1] << 8, nbytes, lo, hi,
              ', '.join('0x%X' % m if m != 0xFFFF else '0xFFFF' for m in mk)))
