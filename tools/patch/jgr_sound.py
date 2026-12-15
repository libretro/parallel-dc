#!/usr/bin/env python3
"""The sound after a load, in two runs of MK-51058 (tools/patch/jgr_disc.sh).

  jgr_sound.py A.raw FRAMES_A FROM_A B.raw FRAMES_B FROM_B SECONDS

A.raw and B.raw are headless.c's HEADLESS_SOUND (16 bits, two channels) of
runs of FRAMES_A and FRAMES_B frames; FROM_A and FROM_B the frame a load
ended at in each. Printed: how many milliseconds later than in A the
sound of the SECONDS after it comes in B, by the envelope (the loudness
of each 2 ms, the two laid over each other at every shift up to 500 ms),
and how alike the two envelopes then are (1 the same)."""
import array
import sys


def envelope(path, frames, start, seconds):
    pcm = array.array('h')
    with open(path, 'rb') as f:
        pcm.frombytes(f.read())
    if sys.byteorder == 'big':
        pcm.byteswap()
    per = len(pcm) / 2.0 / frames          # stereo samples a frame
    rate = per * 59.94
    step = rate / 500.0
    first = int(start * per)
    out = []
    for k in range(int(seconds * 500)):
        lo = 2 * (first + int(k * step))
        hi = 2 * (first + int((k + 1) * step))
        part = pcm[lo:hi]
        out.append(sum(abs(v) for v in part) / max(1, len(part)))
    return out


def main():
    a = envelope(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), float(sys.argv[7]))
    b = envelope(sys.argv[4], int(sys.argv[5]), int(sys.argv[6]), float(sys.argv[7]))
    n = min(len(a), len(b))
    ma = sum(a[:n]) / n
    mb = sum(b[:n]) / n
    a = [v - ma for v in a[:n]]
    b = [v - mb for v in b[:n]]
    best = (-2.0, 0)
    for lag in range(-250, 251):
        sab = saa = sbb = 0.0
        for i in range(max(0, -lag), min(n, n - lag)):
            sab += a[i] * b[i + lag]
            saa += a[i] * a[i]
            sbb += b[i + lag] * b[i + lag]
        if saa > 0 and sbb > 0:
            r = sab / (saa * sbb) ** 0.5
            if r > best[0]:
                best = (r, lag)
    print('%d %.3f' % (best[1] * 2, best[0]))


if __name__ == '__main__':
    main()
