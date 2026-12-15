#!/usr/bin/env python3
"""The game's words in save states of MK-51058 (tools/patch/jgr_disc.sh).

  jgr_words.py step STATE           the game's count of steps, and whether its
                                    turn is over ("waiting") or not ("turning")
  jgr_words.py pick STATE STATE...  the first of the states whose turn is over
  jgr_words.py same A B             0 when the game's variables and heap are
                                    word for word the same in the two states;
                                    else 1, with how many words differ
  jgr_words.py same_loaded A B      the same, but for what goes on while the
                                    game waits for a load (LOADED): with
                                    Expansion RAM Enhancements' disc cache a
                                    load the game made before is done sooner
  jgr_words.py same_drawn A B       the same, but for the graphics library's
                                    matrix stack (DRAWN): what a picture
                                    that draws more leaves at each level

  jgr_words.py same_ram A B         0 when all of main memory is word for
                                    word the same in the two states but for
                                    Fast I/O Enhancements' own words (FAST)
  jgr_words.py near A B N           0 when at most N words of the game's
                                    variables and heap differ

A state holds main memory whole. The game's own state is its variables
(0x8C2B9000 to 0x8C2FE000), its heap below the display lists (0x8C35C000
to 0x8C5E0000), and words of its program's data that its drawing advances:
the seed of its random numbers (0x8C104540) and the garage's and the
character select's figures' animations and frames (0x8C105D44 to
0x8C105D90). Left out of the comparison, because interrupts and emulated
time write them, not the game's steps:
  0x8C2B91DC-0x8C2B91E4, 0x8C2BA2A8-0x8C2BA2E8   the libraries' interrupt handlers'
  0x8C2E9D28, 0x8C2EA128                         the pad's buttons, triggers and stick as last received (8 bytes), one
                                                 buffer for each vertical blank's parity
  0x8C2EFE00-0x8C2F0000, 0x8C2F2E00-0x8C2F3000   the pads' two receive buffers
  0x8C4A68E4, 0x8C4A68E8                         the music stream's place, in samples of
                                                 emulated time (the title's own play)
"""
import struct
import sys

STEPS = 0x8C2C380C      # the game's count of steps in a scene
WAIT = 0x8C32DA1C       # the display driver's count of vertical blanks to the next picture:
                        # 1 in the second vertical blank of a turn with the option off
PARTS = ((0x8C104540, 0x8C104544), (0x8C105D44, 0x8C105D90), (0x8C2B9000, 0x8C2FE000),
         (0x8C35C000, 0x8C5E0000))
SKIP = ((0x8C2B91DC, 0x8C2B91E4), (0x8C2BA2A8, 0x8C2BA2E8), (0x8C2E9D28, 0x8C2E9D30),
        (0x8C2EA128, 0x8C2EA130), (0x8C2EFE00, 0x8C2F0000), (0x8C2F2E00, 0x8C2F3000),
        (0x8C4A68E4, 0x8C4A68EC))

# What a load's length moves (Expansion RAM Enhancements' disc cache): the
# music's order, which the game draws with its random numbers while it
# waits at power-on (ten tracks), and the music stream's place
LOADED = ((0x8C2C2A0C, 0x8C2C2A34), (0x8C49BB10, 0x8C49BB14), (0x8C4A68BC, 0x8C4A68C4),
          (0x8C4A6A24, 0x8C4A6A28))

# The graphics library's matrix stack (the init's njInitMatrix(0x8C2FCE40,
# 32)): a level above the one in use holds what was last drawn there
# (Expansion RAM Enhancements' sections kept draw more of a city)
DRAWN = ((0x8C2FCE40, 0x8C2FD640),)


# Fast I/O Enhancements' own: its counts (memory the game never uses) and
# the two places of the file library its table writes
FAST = ((0x8C171000, 0x8C171040), (0x8C28527C, 0x8C285280), (0x8C2836CC, 0x8C2836D0))


def memory(path):
    """main memory in the state: where the boot file's header and the game's turn are"""
    data = open(path, 'rb').read()
    at = -1
    while True:
        at = data.find(b'SEGA SEGAKATANA', at + 1)
        if at < 0:
            sys.exit('%s: no main memory of this game in it' % path)
        base = at - 0x8000
        if base >= 0 and base + 0x1000000 <= len(data) \
                and data[base + 0x8040:base + 0x8048] == b'MK-51058' \
                and data[base + 0x1433A:base + 0x1433C] == b'\x22\x4f':
            return data[base:base + 0x1000000]


def word(ram, address):
    return struct.unpack_from('<I', ram, address - 0x8C000000)[0]


def differ(a, b, skip=SKIP):
    out = []
    for lo, hi in PARTS:
        for address in range(lo, hi, 4):
            if a[address - 0x8C000000:address - 0x8C000000 + 4] != b[address - 0x8C000000:address - 0x8C000000 + 4] \
                    and not any(s <= address < e for s, e in skip):
                out.append(address)
    return out


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == 'step':
        ram = memory(sys.argv[2])
        print('%d %s' % (word(ram, STEPS), 'waiting' if word(ram, WAIT) == 1 else 'turning'))
        return 0
    if len(sys.argv) >= 3 and sys.argv[1] == 'pick':
        for path in sys.argv[2:]:
            if word(memory(path), WAIT) == 1:
                print(path)
                return 0
        return 1
    if len(sys.argv) == 4 and sys.argv[1] in ('same', 'same_loaded', 'same_drawn'):
        a, b = memory(sys.argv[2]), memory(sys.argv[3])
        d = differ(a, b, SKIP + LOADED if sys.argv[1] == 'same_loaded'
                   else SKIP + DRAWN if sys.argv[1] == 'same_drawn' else SKIP)
        if d:
            print('%d words differ: %s' % (len(d), ' '.join('%08X' % x for x in d[:8])))
        return 1 if d else 0
    if len(sys.argv) == 4 and sys.argv[1] == 'same_ram':
        a, b = memory(sys.argv[2]), memory(sys.argv[3])
        d = [0x8C000000 + i for i in range(0, 0x1000000, 4)
             if a[i:i + 4] != b[i:i + 4] and not any(s <= 0x8C000000 + i < e for s, e in FAST)]
        if d:
            print('%d words differ: %s' % (len(d), ' '.join('%08X' % x for x in d[:8])))
        return 1 if d else 0
    if len(sys.argv) == 5 and sys.argv[1] == 'near':
        d = differ(memory(sys.argv[2]), memory(sys.argv[3]))
        print('%d words differ' % len(d))
        return 0 if len(d) <= int(sys.argv[4]) else 1
    sys.exit(__doc__)


if __name__ == '__main__':
    sys.exit(main())
