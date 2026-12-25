#!/usr/bin/env python3
"""cri_words.py ct|doa2 A.ram B.ram: whether two pictures of main memory
(HEADLESS_RAM) are the same game (tools/patch/cri_disc.sh,
tools/hle/katana_disc.sh).

Every word is compared but those that go by the time a load took and not
by the game, in ranges: the console's and the interrupt handlers' words
and stack, the options' own (the traps, the waits), the pads', the drive's, the
display's and the sound libraries' (their counts of vertical blanks, the
buffers they take in turn, the music's place and its last samples), the
clock. Printed: how many words were compared and how many differ there,
the first places of them; the exit status is 1 if any does."""
import array
import sys

# (from, to: not compared)
LEFT = {
    'ct': [
        (0x000000, 0x010000),   # the BIOS's words and the stack
        (0x02EDBC, 0x02EDC0), (0x081200, 0x081204), (0x150E30, 0x150E34),
        (0x1583FC, 0x158400), (0x15843C, 0x158440), (0x15E040, 0x15E044),
        (0x16DF40, 0x16DF44),   # the vertical blank's
        (0x1758C4, 0x1758C8), (0x175AF4, 0x175AF8),   # the drive's and the music's places
        (0x1A7780, 0x1B7000),   # the pads' and the cards' transfers
        (0x1EC05C, 0x1EC060),   # a count of vertical blanks
        (0x1EC544, 0x267818),   # what the game gives the sound library to work in
        (0x268F10, 0x268F14),   # a voice's place
        (0x2AC31C, 0x2AC324), (0x2B6808, 0x2B680C),   # counts, the clock
        (0x2E7DD0, 0x2E7DD4), (0x2E7E90, 0x2E7E98),   # the display's wait
        (0x2E9000, 0x2FC000),   # the display's, the sound's and the drive's libraries
    ],
    'doa2': [
        (0x000000, 0x010000),
        (0x114ACC, 0x114AD0), (0x1168F4, 0x1168F8),
        (0x12F998, 0x12F99C),   # Code Optimizations'
        (0x1343A8, 0x1343BC),   # an interrupt's stack
        (0x136398, 0x13639C),   # the vertical blank's
        (0x139000, 0x13B000), (0x150CA0, 0x150CA4),   # the pads', a count
        (0x1CAAE0, 0x1CAAE4),   # the music's place
        (0x1CB8C8, 0x1CB8D0), (0x2184A4, 0x2184A8), (0x21D7F8, 0x21D7FC),   # the clock's
        (0x2AE300, 0x2AE420), (0x2AEB00, 0x2AEC00),   # the drawing's counts, the stack
        (0x2B0344, 0x2B034C), (0x2B0900, 0x2B0A00),   # the lists' ends, which buffer is next
        (0x2B0A34, 0x2B0A3C), (0x2B0BCC, 0x2B0BD4),
        (0x2B6300, 0x2B6400),   # an interrupt's stack
        (0x2E1F00, 0x2E2200), (0x2F6000, 0x313000),   # the libraries'
        (0xE24000, 0xE2D000),   # the music's samples
    ],
}


def words(path):
    a = array.array('I')
    with open(path, 'rb') as f:
        a.frombytes(f.read())
    return a


def main(argv):
    a, b = words(argv[2]), words(argv[3])
    left = LEFT[argv[1]]
    assert len(a) == len(b) and len(a) >= 1 << 22
    bad = []
    count = 0
    at = 0
    for lo, hi in left + [(len(a) * 4, len(a) * 4)]:
        x, y = a[at // 4:lo // 4], b[at // 4:lo // 4]
        count += len(x)
        if x != y:
            bad += [at + i * 4 for i in range(len(x)) if x[i] != y[i]]
        at = hi
    print('%d words compared, %d not the same%s' % (count, len(bad),
          ''.join(' %08X' % (0x8C000000 + p) for p in bad[:8])))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
