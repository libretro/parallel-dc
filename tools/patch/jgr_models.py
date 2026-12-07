#!/usr/bin/env python3
"""The models MK-51058 draws, picture by picture, and what changes model
(tools/patch/jgr_disc.sh, Graphics Enhancements).

  jgr_models.py poke       the HEADLESS_POKE that makes the game log every
                           model its library draws (headless.c HEADLESS_LOG)
  jgr_models.py log        HEADLESS_LOG's and HEADLESS_WATCH's values for it
  jgr_models.py count RUN [--zero]  from a run's output: the pictures, the
                           objects a picture, the model changes and the extra
                           blocks taken away and drawn again; with --zero,
                           exit 1 if either is not 0 or Graphics Enhancements
                           kept no record of the blocks it drew

The log: the library's two entries for a model (0x8C234FC6, 0x8C235A5E, and
the two after them that share their literal pool) call 0x8C275734 first;
that literal is sent to a few instructions in memory the game never uses
(0x8C171000) that put the game's step, the model and where the model is
(the translation of the matrix it is drawn with, XMTRX) in a list at
0x8C110010 (its count at 0x8C110000), then go on to 0x8C275734. Every frame
the view (0x8C35ABC0) is read too, which turns where a model is in view
into where it is in the city; and Graphics Enhancements' block and
blocks drawn of the last picture (0x8C172210 to 0x8C172218).

An object is the models drawn within 8 units of one another. A model
change: an object drawn with a wholly other set of models from one step's
picture to the next, at the place it keeps, whose models do not come back
within 30 pictures; a place that changes more than twice is animated and
left out. An extra block taken away: a block Graphics Enhancements drew
beyond the lists, not drawn in a picture and drawn again within 60
frames, the camera's block the same all the while.
"""
import collections
import struct
import sys

HOOK = 0x8C171000
HOOK_WORDS = (0x6012D10F, 0x3022D20F, 0x62038916, 0x21227201, 0x42086203, 0x43086323,
              0xD30B323C, 0xD30B323C, 0x22326332, 0x22427204, 0xFBFD7204, 0x7204F2CA,
              0x7204F2DA, 0xFBFDF2EA, 0x402BD005, 0x00090009, 0x8C110000, 0x00001000,
              0x8C110010, 0x8C2C380C, 0x8C275734)
LITERALS = (0x8C235008, 0x8C235AA0)
VIEW = 0x8C35ABC0
VARS = 0x8C172210


def poke():
    out = ['0:0x%08x:0x%08x' % (HOOK + i * 4, w) for i, w in enumerate(HOOK_WORDS)]
    out += ['0:0x%08x:0x%08x' % (a, HOOK) for a in LITERALS]
    return ','.join(out)


def words():
    return ','.join(['0x%08x' % (VIEW + i * 4) for i in range(16)] + ['0x%08x' % (VARS + i * 4) for i in range(3)])


def f32(text):
    return struct.unpack('<f', struct.pack('<I', int(text, 16)))[0]


def inverse(m):
    a, b, c = m[0]
    d, e, f = m[1]
    g, h, i = m[2]
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    if det == 0:
        return None
    return [[(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det],
            [(f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det],
            [(d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det]]


def read(path):
    views, logs, blocks = {}, collections.OrderedDict(), []
    for line in open(path):
        p = line.split()
        if p and p[0] == 'w' and len(p) >= 21:
            v = [f32(x) for x in p[2:18]]
            r = inverse([[v[0], v[4], v[8]], [v[1], v[5], v[9]], [v[2], v[6], v[10]]])
            if r:
                views[int(p[1])] = (r, v[12:15])
            blocks.append((int(p[1]), int(p[18], 16), int(p[19], 16) | int(p[20], 16) << 32))
        elif p and p[0] == 'log' and len(p) >= 7:
            logs.setdefault(int(p[2], 16), []).append((int(p[1]), int(p[3], 16), [f32(x) for x in p[4:7]]))
    pictures = []
    for step, entries in logs.items():
        drawn = []
        for frame, model, t in entries:
            if frame not in views:
                continue
            r, tv = views[frame]
            d = [t[k] - tv[k] for k in range(3)]
            drawn.append((model, tuple(sum(r[i][k] * d[k] for k in range(3)) for i in range(3))))
        if drawn:
            pictures.append(drawn)
    return pictures, blocks


def cell(w, size):
    return tuple(int(x // size) for x in w)


def objects(drawn):
    """the models drawn within 8 units of each other, joined (a grid of 8)"""
    parent = list(range(len(drawn)))

    def root(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    grid = collections.defaultdict(list)
    for i, (model, w) in enumerate(drawn):
        c = cell(w, 8.0)
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for j in grid.get((c[0] + dx, c[1] + dy, c[2] + dz), ()):
                        x = drawn[j][1]
                        if (w[0] - x[0]) ** 2 + (w[1] - x[1]) ** 2 + (w[2] - x[2]) ** 2 < 64.0:
                            parent[root(i)] = root(j)
        grid[c].append(i)
    groups = collections.defaultdict(list)
    for i in range(len(drawn)):
        groups[root(i)].append(i)
    out = []
    for members in groups.values():
        at = [drawn[i][1] for i in members]
        n = len(at)
        out.append({'models': set(drawn[i][0] for i in members),
                    'c': tuple(sum(x[k] for x in at) / n for k in range(3))})
    return out


def changes(pictures):
    objs = [objects(p) for p in pictures]
    place = lambda o: tuple(int(round(x / 4)) for x in o['c'])
    seen = collections.defaultdict(set)
    for n, os_ in enumerate(objs):
        for o in os_:
            for m in o['models']:
                seen[(place(o), m)].add(n)
    raw = []
    for n in range(1, len(objs)):
        grid = collections.defaultdict(list)
        for q in objs[n - 1]:
            grid[cell(q['c'], 2.0)].append(q)
        for o in objs[n]:
            c = cell(o['c'], 2.0)
            near = [q for dx in (-1, 0, 1) for dy in (-1, 0, 1) for dz in (-1, 0, 1)
                    for q in grid.get((c[0] + dx, c[1] + dy, c[2] + dz), ())
                    if sum((o['c'][i] - q['c'][i]) ** 2 for i in range(3)) < 4.0]
            if len(near) == 1 and not (near[0]['models'] & o['models']):
                raw.append((n, o, near[0]))
    per = collections.Counter(place(o) for n, o, q in raw)
    out = []
    for n, o, q in raw:
        if per[place(o)] > 2:
            continue
        if any(any(n < g <= n + 30 for g in seen[(place(o), m)]) for m in q['models']):
            continue
        out.append((n, o, q))
    return out, objs


def toggles(blocks):
    # (frame, the camera's block, the blocks drawn); an extra block drawn,
    # then not, then again within 60 frames, the camera's block the same
    count = 0
    for i in range(1, len(blocks)):
        f, cur, now = blocks[i]
        pf, pcur, before = blocks[i - 1]
        if cur != pcur:
            continue
        gone = before & ~now
        b = 0
        while gone:
            if gone & 1:
                for j in range(i + 1, len(blocks)):
                    if blocks[j][0] - f > 60 or blocks[j][1] != cur:
                        break
                    if blocks[j][2] >> b & 1:
                        count += 1
                        break
            gone >>= 1
            b += 1
    return count


def main():
    if len(sys.argv) == 2 and sys.argv[1] == 'poke':
        print(poke())
        return 0
    if len(sys.argv) == 2 and sys.argv[1] == 'log':
        print('HEADLESS_LOG=0x8C110000:0x8C110010:5:4096 HEADLESS_WATCH=' + words())
        return 0
    if len(sys.argv) >= 3 and sys.argv[1] == 'count':
        pictures, blocks = read(sys.argv[2])
        found, objs = changes(pictures)
        flips = toggles(blocks)
        recorded = any(b[2] for b in blocks)
        print('%d pictures, %d objects a picture, %d model changes, %s'
              % (len(pictures), sum(len(o) for o in objs) // max(1, len(pictures)), len(found),
                 '%d extra blocks taken away and back' % flips if recorded
                 else 'no record of the blocks drawn'))
        for n, o, q in found[:8]:
            print('  picture %d at %.0f %.0f %.0f: %s <- %s' % (n, o['c'][0], o['c'][1], o['c'][2],
                  ' '.join('%08x' % m for m in sorted(o['models']))[:36],
                  ' '.join('%08x' % m for m in sorted(q['models']))[:36]))
        if '--zero' in sys.argv and (found or flips or not recorded):
            return 1
        return 0
    sys.exit(__doc__)


if __name__ == '__main__':
    sys.exit(main())
