#!/usr/bin/env python3
"""Geometry hanging in the sky (tools/patch/jgr_disc.sh, Graphics
Enhancements): of two pictures of the same moment, the option off's and
the option's (tools/gl/gl_frames.c's raw files), the pixels the option
draws over the option off's sky that have at least 12 pixels of that sky,
unchanged, right below them in their column.

  jgr_float.py OFF.raw ON.raw   prints the pixels and the columns
"""
import struct
import sys


def pixels(path):
    data = open(path, 'rb').read()
    w, h = struct.unpack_from('<II', data, 8)
    return data[16:16 + w * h * 4], w, h


def hanging(off, on, w, h):
    def sky(i):
        return off[i + 2] > 140 and off[i + 2] >= off[i] + 15 and off[i + 2] >= off[i + 1]
    n = cols = 0
    for x in range(w):
        run = c = 0
        for y in range(h - 1, -1, -1):
            i = (y * w + x) * 4
            d = abs(off[i] - on[i]) + abs(off[i + 1] - on[i + 1]) + abs(off[i + 2] - on[i + 2])
            if sky(i) and d < 8:
                run += 1
            elif sky(i) and d > 24 and run >= 12:
                c += 1
            else:
                run = 0
        n += c
        cols += c > 0
    return n, cols


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    off, w, h = pixels(sys.argv[1])
    on, w2, h2 = pixels(sys.argv[2])
    if (w, h) != (w2, h2):
        sys.exit('jgr_float.py: the pictures differ in size')
    print('%d %d' % hanging(off, on, w, h))
    return 0


if __name__ == '__main__':
    sys.exit(main())
