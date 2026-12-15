#!/usr/bin/env python3
"""The models MK-51058 draws, picture by picture, and what changes model
(tools/patch/jgr_disc.sh, Graphics Enhancements).

  jgr_models.py poke       the HEADLESS_POKE that makes the game log every
                           model its library draws (headless.c HEADLESS_LOG)
  jgr_models.py selftest   what counts as a model change, on made-up pictures
  jgr_models.py log        HEADLESS_LOG's and HEADLESS_WATCH's values for it
  jgr_models.py count RUN [--ram DUMP] [--zero]  from a run's output: the
                           pictures, the objects a picture, the model changes
                           and the blocks taken away and drawn again while
                           the lists reach them (the level's lists from DUMP,
                           a dump of main memory in the run); with --zero,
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
blocks drawn of the last picture (0x8C172810 to 0x8C172818).

An object is the models drawn within 8 units of one another. A model
change: an object drawn with a wholly other set of models from one step's
picture to the next, at the place it keeps, whose models do not come back
within 30 pictures, and whose new models are still there in the next
picture (an object going out of range is not a change) and which are not ones it had
within 30 pictures before, near it (a falling thing swapping back); a place that
changes more than twice is animated and left out. A block taken away: a
block Graphics Enhancements drew, not drawn in a picture although the camera's block's list or its lists' lists
still name it, and drawn again within 120 frames, named all the while
(it came and went in the distance as the camera went on). A block near
and left out: by where its models are (the log notes the block being
drawn, Graphics Enhancements' +44 at 0x8C17282C), not drawn while one of
them is in the view and within twice the distance of the farthest model
the camera's block and its list draw, then drawn, having stayed so all
the while, whatever the lists name. Pictures where the library's buffer
was short or the count of extra blocks was held for want of room are
counted apart.
"""
import collections
import math
import struct
import sys

HOOK = 0x8C171000
HOOK_WORDS = (0x6012D111, 0x3022D211, 0x6203891B, 0x21227201, 0x42086203, 0x63234200,
              0x323C4300, 0x323CD30C, 0x6332D30C, 0x72042232, 0x72042242, 0xF2CAFBFD,
              0xF2DA7204, 0xF2EA7204, 0x7204FBFD, 0x6332D307, 0xD0052232, 0x0009402B,
              0x8C110000, 0x00001000, 0x8C110010, 0x8C2C380C, 0x8C275734, 0x8C17282C)
LITERALS = (0x8C235008, 0x8C235AA0)
VIEW = 0x8C35ABC0
VARS = 0x8C172810
# (1: the picture's extra blocks held by their count, the buffer's room
# too little for one more)
HELD = 0x8C17283C


def poke():
    out = ['0:0x%08x:0x%08x' % (HOOK + i * 4, w) for i, w in enumerate(HOOK_WORDS)]
    out += ['0:0x%08x:0x%08x' % (a, HOOK) for a in LITERALS]
    return ','.join(out)


def words():
    return ','.join(['0x%08x' % (VIEW + i * 4) for i in range(16)] + ['0x%08x' % (VARS + i * 4) for i in range(5)]
                    + ['0x%08x' % HELD])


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


def read(path, with_blocks=False):
    """the pictures (the models drawn and where, in the city; with
    with_blocks, also the block each was drawn for and the picture's frame
    and view), and the record of the blocks drawn, frame by frame"""
    views, logs, blocks = {}, collections.OrderedDict(), []
    for line in open(path):
        p = line.split()
        if p and p[0] == 'w' and len(p) >= 23:
            v = [f32(x) for x in p[2:18]]
            m = [[v[0], v[4], v[8]], [v[1], v[5], v[9]], [v[2], v[6], v[10]]]
            r = inverse(m)
            if r:
                views[int(p[1])] = (r, v[12:15], m)
            blocks.append((int(p[1]), int(p[18], 16), int(p[19], 16) | int(p[20], 16) << 32, int(p[22], 16),
                           int(p[23], 16) if len(p) > 23 else 0))
        elif p and p[0] == 'log' and len(p) >= 7:
            logs.setdefault(int(p[2], 16), []).append(
                (int(p[1]), int(p[3], 16), [f32(x) for x in p[4:7]], int(p[7], 16) if len(p) > 7 else 0xFFFFFFFF))
    pictures = []
    for step, entries in logs.items():
        drawn = []
        frame = None
        for frame_, model, t, block in entries:
            if frame_ not in views:
                continue
            frame = frame_
            r, tv, m = views[frame_]
            d = [t[k] - tv[k] for k in range(3)]
            w = tuple(sum(r[i][k] * d[k] for k in range(3)) for i in range(3))
            drawn.append((model, w, block, tuple(t)) if with_blocks else (model, w))
        if drawn:
            pictures.append((frame, drawn) if with_blocks else drawn)
    if with_blocks:
        return pictures, blocks, views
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
    where = collections.defaultdict(list)
    for n, os_ in enumerate(objs):
        for o in os_:
            for m in o['models']:
                seen[(place(o), m)].add(n)
                where[m].append((n, o['c']))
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
        if n + 1 < len(objs) and not any((n + 1) in seen[(place(o), m)] for m in o['models']):
            continue  # gone next picture: it left the range, it did not change
        if any(n - 30 <= g <= n - 2 and sum((o['c'][i] - c[i]) ** 2 for i in range(3)) < 16.0
               for m in o['models'] for g, c in where[m]):
            continue  # a moving one that swaps back and forth: its own animation
        out.append((n, o, q))
    return out, objs


def area_lists(ram_path):
    """the level's lists of blocks (*0x8C2E2DF8), from a dump of main memory"""
    if not ram_path:
        return None
    ram = open(ram_path, 'rb').read()
    word = lambda a: struct.unpack_from('<I', ram, (a - 0x8C000000) & 0xFFFFFF)[0]
    table = word(0x8C2E2DF8)
    if not 0x8C000000 <= table < 0x8D000000:
        return None
    lists = {}
    for b in range(64):
        at = word(table + 4 + b * 8)
        if not 0x8C000000 <= at < 0x8D000000:
            break
        names = []
        while len(names) < 64:
            v = word(at)
            if v & 0x80000000:
                break
            names.append(v)
            at += 4
        lists[b] = names
    return lists


def reach(lists, cur):
    """the blocks drawn from cur's: its own, its list and their lists"""
    out = {cur} | set(lists.get(cur, ()))
    for b in lists.get(cur, ()):
        out |= set(lists.get(b, ()))
    return out


def toggles(blocks, lists):
    """(frame, the camera's block, the blocks drawn, the times the buffer
    was short); a block drawn, then
    not, while the camera's block's lists still reach it (or, without the
    lists, the camera in the same block), and drawn again within 120 frames
    without the lists ever leaving it out of reach"""
    count = short = 0
    for i in range(1, len(blocks)):
        f, cur, now, shorts = blocks[i][:4]
        pf, pcur, before, pshorts = blocks[i - 1][:4]
        held = tuple(blocks[i][4:5]) == (1,) or tuple(blocks[i - 1][4:5]) == (1,)
        gone = before & ~now
        if gone and (shorts != pshorts or held):
            # (the library's buffer was short, or the count of extra
            # blocks held for want of room: what was left out was so that
            # the frame's first polygons were not lost)
            short += bin(gone).count('1')
            continue
        b = 0
        while gone:
            if gone & 1:
                inside = (lambda c: b in reach(lists, c)) if lists else (lambda c: c == pcur)
                if inside(cur):
                    for j in range(i + 1, len(blocks)):
                        if blocks[j][0] - f > 120 or not inside(blocks[j][1]):
                            break
                        if blocks[j][2] >> b & 1:
                            count += 1
                            break
            gone >>= 1
            b += 1
    return count, short


def missed(pictures, blocks, views, lists):
    """(count, events): a block left out of pictures while in view and
    within twice the distance of the farthest model that the camera's
    block and its list draw (the blocks the option off draws), then drawn,
    having been in view and near all the while: by where the
    block's models are (from the pictures that drew it), whatever the
    lists name. Pictures where the library's buffer was short are left
    out."""
    record = {b[0]: b[1:] for b in blocks}
    # where each block's models are (a point a 16-unit cell), and which
    # way is ahead in view
    where = collections.defaultdict(dict)
    ahead = collections.Counter()
    for frame, drawn in pictures:
        for model, w, block, t in drawn:
            if block < 64:
                where[block][tuple(int(x // 16) for x in w)] = w
            if abs(t[2]) > 30:
                ahead[t[2] > 0] += 1
    if not ahead:
        return 0, [], 0
    front = 1.0 if ahead[True] >= ahead[False] else -1.0
    # the view's sides as the game's own tests of them have them (37.5
    # degrees either side, 0x8C0C32CC), and its top and bottom (3/4 of
    # that): a model's place, not all of it, has to be inside
    tx, ty = 0.767, 0.575
    events, pending, shorts_before, limited = [], {}, None, 0
    for frame, drawn in pictures:
        if frame not in record or frame not in views:
            continue
        cur, mask, shorts, held = record[frame]
        # (the first picture, from a state, is not judged: the library's
        # use of the buffer after the blocks is not known yet; a picture
        # whose buffer was short, or whose count of extra blocks was held
        # for want of room, marks the blocks waiting then as the buffer's)
        if shorts_before is None:
            shorts_before = shorts
            continue
        short = shorts != shorts_before or held
        shorts_before = shorts
        if short:
            for block in pending:
                pending[block][1] = True
            continue
        own = ({cur} | set(lists.get(cur, ()))) if lists else {cur}
        far = max([math.sqrt(t[0] ** 2 + t[1] ** 2 + t[2] ** 2)
                   for model, w, block, t in drawn if block in own] or [0.0])
        r, tv, m = views[frame]
        near = set()
        for block, points in where.items():
            if mask >> block & 1 or far <= 0:
                continue
            for w in points.values():
                t = [sum(m[i][k] * w[k] for k in range(3)) + tv[i] for i in range(3)]
                z = t[2] * front
                if z > 30 and abs(t[0]) <= z * tx and abs(t[1]) <= z * ty \
                        and math.sqrt(t[0] ** 2 + t[1] ** 2 + t[2] ** 2) <= 2 * far:
                    near.add(block)
                    break
        for block in list(pending):
            if mask >> block & 1:
                if pending[block][1]:
                    limited += 1
                else:
                    events.append((pending[block][0], frame, block, cur))
                del pending[block]
            elif block not in near:
                del pending[block]
        for block in near:
            pending.setdefault(block, [frame, False])
    return len(events), events, limited


def selftest():
    """what counts as a model change, on made-up pictures; 0 if as it should be"""
    def run(a, b, n, at=lambda i: (0.0, 0.0, 0.0)):
        return len(changes([[(a if i < n else b, at(i))] for i in range(60)])[0])
    bad = 0
    # one that keeps its place with another model from a picture on
    bad += run(1, 2, 20) != 1
    # nothing of the models' own coming back, and gone the next picture:
    # it left the range
    pics = [[(1, (0.0, 0.0, 0.0))] for i in range(20)] + [[(2, (0.0, 0.0, 0.0))]] + [[] for i in range(39)]
    bad += len(changes(pics)[0]) != 0
    # one that falls 1.3 units a picture, with its model swapped for two
    # pictures and back: its own animation
    pics = [[(2 if i in (1, 2) else 1, (0.0, -1.3 * i, 0.0))] for i in range(60)]
    bad += len(changes(pics)[0]) != 0
    # one that moves a unit a picture and keeps the new model: a change
    bad += run(1, 2, 20, lambda i: (float(i), 0.0, 0.0)) != 1
    return 1 if bad else 0


def main():
    if len(sys.argv) == 2 and sys.argv[1] == 'selftest':
        return selftest()
    if len(sys.argv) == 2 and sys.argv[1] == 'poke':
        print(poke())
        return 0
    if len(sys.argv) == 2 and sys.argv[1] == 'log':
        print('HEADLESS_LOG=0x8C110000:0x8C110010:6:4096 HEADLESS_WATCH=' + words())
        return 0
    if len(sys.argv) >= 3 and sys.argv[1] == 'count':
        pictures, blocks = read(sys.argv[2])
        found, objs = changes(pictures)
        ram = sys.argv[sys.argv.index('--ram') + 1] if '--ram' in sys.argv else None
        lists = area_lists(ram)
        flips, short = toggles(blocks, lists)
        recorded = any(b[2] for b in blocks)
        pics, blocks_, views = read(sys.argv[2], True)
        late, events, limited = missed(pics, blocks_, views, lists)
        named = any(e[2] < 64 for f, d in pics for e in d)
        print('%d pictures, %d objects a picture, %d model changes, %s'
              % (len(pictures), sum(len(o) for o in objs) // max(1, len(pictures)), len(found),
                 '%d blocks taken away and back (%d left out where the buffer was short), '
                 '%d in view and near left out and drawn later (%d where the buffer was short)'
                 % (flips, short, late, limited)
                 if recorded and named
                 else 'no record of the blocks drawn'))
        for since, frame, block, cur in events[:8]:
            print('  block %d left out from frame %d to %d (the camera in block %d)' % (block, since, frame, cur))
        for n, o, q in found[:8]:
            print('  picture %d at %.0f %.0f %.0f: %s <- %s' % (n, o['c'][0], o['c'][1], o['c'][2],
                  ' '.join('%08x' % m for m in sorted(o['models']))[:36],
                  ' '.join('%08x' % m for m in sorted(q['models']))[:36]))
        if '--zero' in sys.argv and (found or flips or late or not recorded or not named):
            return 1
        return 0
    sys.exit(__doc__)


if __name__ == '__main__':
    sys.exit(main())
