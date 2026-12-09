#!/usr/bin/env python3
"""T1401N's FPS Unlock on the disc, word for word (tools/patch/sc_disc.sh).

The fight is stepped sixty times a second at every rate, so the game's
memory after a step has to be what it is with the option off after the
same step, given the same pad at each step. Two runs of the game are
never alike as the disc is: it takes its randomness from a timer. The
48 places of its program that hold the address of the function reading
that timer (0x8C220060) are given the address of a return of 0 instead
(0x8C031856), written into a state's memory before any of its program
has run in the process: the fight is then the same every time, and can
be compared at every rate.

   sc_words.py HEADLESS CORE DISC SYSTEM WORK STATE [test ...]

HEADLESS is tools/threads/headless.c built, STATE a state saved in a
fight with the option off, WORK a directory to write in. The tests, all
of them without one named:

   equal    the fight after some steps at 60, 90 and 120 is what it is
            with the option off
   phases   a state saved at every vertical blank of some steps at 90
            and 120, loaded with the option off and with it on: the
            fight goes on as with the option off from the start. And
            what each of those states holds is the steps' own memory.
   ahead    a frontend's run-ahead at 90 and 120: each frame run from a
            state loaded leaves the state it left before, byte for byte;
            and with a pad guessed wrong for every frame run ahead, the
            fight is what the same pad gives without running ahead
   pause    the pause menu opened in the fight (START), at 90 and 120:
            what is drawn of a frame (headless.c's HEADLESS_DRAWN, the
            vertices) is never one thing on a frame between two that
            agree, as the window behind the menu's words was before; and
            so it is with the option off
   motion   a fighter run forward (RIGHT held) at 90 and 120: each
            fighter's root as drawn and the view's place, as the title
            notes them for each picture, move as much into every picture
            of a step's; and circling the opponent (UP and DOWN held, UP
            tapped and held): the view's turn and the floor between the
            fighters on the screen as well, the turn on a picture between
            two steps between theirs, a fighter's length on the screen
            not off theirs
   bones    the fighters' bones on the pictures between two steps, in a
            fight of attacks and throws, at 90 and 120: none of their
            turns shrunk, no limb longer or shorter than at both steps
   fresh    a state saved in the fight at 90 and 120 and loaded into a
            core that has not run the game: the state it reaches some
            frames on is, byte for byte, the state the run that saved
            it reaches
   wide     Widescreen (SC_WIDE_KEY) at 16:9, 21:9 and 32:9, with FPS
            Unlock off and at 120: the fight after some steps is what it
            is with both off; a state saved with it at 32:9 and loaded
            with it off goes on as the fight with it off; and with a
            frontend that runs ahead and the option at 32:9, each frame
            run from a state loaded leaves the state it left before
"""
import array
import math
import os
import struct
import subprocess
import sys

# What a step is counted by: the game's own count of the fight's steps.
# (It stands still while the next stage is read from the disc, for as
# long as that takes, which is not the same number of turns twice: the
# fight after it is the same fight, and is found again by this count.)
STEPS = 0x8C24A3D4
ACC = 0x8C01018C        # the title's: below 60 in its lowest byte after a turn that stepped
# Outside a fight that count does not go. There (Lab.turns) a step is a
# turn of the loop: with the option off or at 60 a frame, by the display
# library's count of the scenes it has shown, and at 90 and 120 a turn
# the title's code has stepped, by its count of them. Good for as long
# as no turn takes more than a vertical blank's time.
PICTURES = 0x8C33DD14
SEQ = 0x8C010190
TIMER = 0x8C220060
ZERO = 0x8C031856
LITERALS = (
    0x8C05FD8C, 0x8C05FF4C, 0x8C06032C, 0x8C0607C8, 0x8C060A84, 0x8C063A44,
    0x8C063C0C, 0x8C068EE8, 0x8C069278, 0x8C069680, 0x8C06C33C, 0x8C06CB1C,
    0x8C076738, 0x8C077B08, 0x8C07856C, 0x8C0789D8, 0x8C07B930, 0x8C07BD2C,
    0x8C07BFCC, 0x8C07CA0C, 0x8C07D1AC, 0x8C07E7E8, 0x8C07E9B8, 0x8C07EC6C,
    0x8C07FF3C, 0x8C080328, 0x8C081D04, 0x8C082734, 0x8C083AB8, 0x8C086184,
    0x8C086D8C, 0x8C0899A4, 0x8C08A364, 0x8C090A7C, 0x8C090EE8, 0x8C095044,
    0x8C0952A4, 0x8C0956E8, 0x8C098EEC, 0x8C099014, 0x8C099A6C, 0x8C099ED4,
    0x8C09A000, 0x8C09A160, 0x8C09A1A8, 0x8C09EB84, 0x8C09EC28, 0x8C09FE3C)
FREEZE = ','.join('0:0x%08x:0x%08x' % (a, ZERO) for a in LITERALS)

# What is compared: the game's variables and its heap.
RANGES = ((0x8C24A000, 0x8C379000), (0x8C392000, 0x8CD90000))
# What is not the fight's, and may differ:
ONLY_PICTURES = (
    (0x8C24A840, 0x8C24A844),   # a count the pad's library keeps of its turns, of 16
    (0x8C24A904, 0x8C24A90C),   # the two counts of vertical blanks
    (0x8C25E2A0, 0x8C25E378),   # a flicker of each fighter, counted by the picture
    (0x8C262880, 0x8C262894),   # a fade of each fighter, counted by the picture
    (0x8C262914, 0x8C262950),   # what the picture of some stages counts for itself: no step reads or writes it
    (0x8C28DC00, 0x8C28DE80),   # where the music's stream is
    (0x8C31C000, 0x8C320000),   # the display library's: its buffers,
    (0x8C33C880, 0x8C33E000),   #   its lists and their ends, its counts
    (0x8C34E800, 0x8C34F000),   #   of pictures and of blanks
    (0x8CB35CC0, 0x8CB36800),   # numbers a picture makes from what it is drawn from
    (0x8C277800, 0x8C27D000))   # the title's, in memory the game never uses: what a step sent straight and its fade sent, the fade's way, what a picture shows

# And the music, which the game reads from the disc as it plays, by the
# clock and not by the steps: its samples, and the file system's and the
# stream's own words. With the option off a step is 1/59.94 s and at the
# rates 1/60 s, so a piece of it is read a step earlier or later; and
# with a state saved along the way (or only its size asked for), at 90
# and 120, a piece earlier or later again, which is the core's doing
# with or without this title's code.
STREAM = (
    (0x8C27DC00, 0x8C28DC00), (0x8C28F000, 0x8C291000),
    (0x8C310000, 0x8C311000), (0x8C316000, 0x8C317000), (0x8C328000, 0x8C32A000))
NOT_THE_FIGHT = ONLY_PICTURES + STREAM
WITH_STATES = NOT_THE_FIGHT

# A pad for the fight: (step, button, steps), RetroPad's numbers
PRESSES = (
    (20, 9, 1), (25, 6, 1), (26, 11, 5), (27, 9, 5), (28, 6, 1), (29, 0, 3),
    (34, 0, 1), (35, 6, 3), (36, 11, 5), (37, 1, 8), (54, 7, 1), (63, 7, 3),
    (64, 1, 1), (73, 11, 1), (76, 4, 1), (85, 0, 5), (88, 6, 20), (105, 1, 1),
    (114, 7, 8), (116, 9, 1), (125, 7, 1), (134, 0, 5), (136, 5, 8),
    (145, 4, 20), (148, 5, 5), (153, 9, 2), (155, 10, 1), (172, 10, 1),
    (173, 7, 2), (182, 5, 2), (199, 5, 2), (208, 0, 1), (217, 4, 1),
    (247, 9, 1), (252, 4, 1), (269, 0, 20), (278, 7, 20))


class Lab:
    def __init__(self, headless, core, disc, system, work, key=None, env=None):
        self.headless, self.core, self.disc = headless, core, disc
        self.system, self.work = system, work
        self.key = key or 'parallel_dc_patch_sc_fps_unlock'
        self.env = env or {}
        self.freeze = True
        self.failed = 0
        self.at = int(os.environ.get('SC_WORDS_AT', '0'))
        self.turns = False
        self.extra = []    # more options, key=value

    def run(self, state, rate, frames, press='', ram=(), dump=None, env=None, watch=True):
        """Frames of the fight from a state at a rate (0: the option off).
        Returns the steps made since the state after each frame, and the
        run's output."""
        e = dict(os.environ)
        e.update(self.env)
        e['HEADLESS_DIR'] = self.system
        at = self.at
        e['HEADLESS_UNDUMP'] = '%d:%s' % (at, state)
        if self.freeze:
            e['HEADLESS_POKE'] = FREEZE.replace('0:', '%d:' % at)
        if press:
            e['HEADLESS_PRESS'] = ','.join('%d:%s' % (int(p.split(':', 1)[0]) + at, p.split(':', 1)[1])
                                           for p in press.split(','))
        if watch:
            e['HEADLESS_WATCH'] = '0x%x,0x%x' % (
                (PICTURES if hz(rate) == 60 else SEQ) if self.turns else STEPS, ACC)
        if ram:
            e['HEADLESS_RAM'] = ','.join('%d:%s' % (f + at, p) for f, p in ram)
        if dump:
            e['HEADLESS_DUMP'] = '%d:%s' % (dump[0] + at, dump[1])
        frames += at
        if env:
            e.update(env)
        args = [self.headless, self.core, self.disc, str(frames)]
        if rate:
            args.append('%s=%d' % (self.key, rate))
        args += self.extra
        r = subprocess.run(args, env=e, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           universal_newlines=True, errors='replace')
        counts = []
        for line in r.stdout.splitlines():
            if line.startswith('w ') and int(line.split()[1]) >= at:
                w = [int(x, 16) for x in line.split()[2:4]]
                if not counts:
                    # (the first frame's turn stepped, or did not)
                    first = w[0] - (1 if hz(rate) == 60 or (w[1] & 0xFF) < 60 else 0)
                counts.append(w[0] - first)
        return counts, r.stdout + r.stderr

    def path(self, name):
        return os.path.join(self.work, name)

    def fail(self, text):
        print('FAIL: ' + text)
        self.failed += 1


def hz(rate):
    return rate or 60


def first_last(counts):
    first, last = {}, {}
    for frame, count in enumerate(counts):
        first.setdefault(count, frame)
        last[count] = frame
    return first, last


def pad(presses, counts, base):
    """The pad as HEADLESS_PRESS has it, for a run whose frames left those
    counts of steps: a press of step n (counted from base) is held from
    the frame the step before it is made in to the frame before the one it
    is made in itself, where its pad is read. (At the game's own rate
    that is one frame; a state saved between the two has the press in it
    whichever rate it is loaded at.)"""
    first, _ = first_last(counts)
    out = []
    for step, button, steps in presses:
        frames = []
        for n in range(step, step + steps):
            if base + n in first:
                frames += range(first.get(base + n - 1, 0), first[base + n])
        if frames:
            out.append('%d:%d:%d' % (frames[0], button, frames[-1] - frames[0] + 1))
    return ','.join(out)


def words(path):
    with open(path, 'rb') as f:
        return array.array('I', f.read())


def differ(a, b, allowed=NOT_THE_FIGHT):
    """The words of the fight that differ between two memories"""
    out = []
    for lo, hi in RANGES:
        i0, i1 = (lo - 0x8C000000) >> 2, (hi - 0x8C000000) >> 2
        if a[i0:i1] == b[i0:i1]:
            continue
        for i in range(i0, i1, 1024):
            if a[i:i + 1024] == b[i:i + 1024]:
                continue
            for k in range(i, min(i + 1024, i1)):
                if a[k] != b[k]:
                    at = 0x8C000000 + k * 4
                    if not any(l <= at < h for l, h in allowed):
                        out.append((at, a[k], b[k]))
    return out


def tell(lab, what, d):
    if os.environ.get('SC_WORDS_SHOW'):
        for at, x, y in d[:int(os.environ['SC_WORDS_SHOW'])]:
            print('    %08x: %08x, not %08x' % (at, y, x))
    if d:
        lab.fail('%s: %d words differ, the first at %08x (%08x, not %08x)'
                 % (what, len(d), d[0][0], d[0][2], d[0][1]))
    return not d


def padded(lab, state, rate, frames, presses, done=0, env=None):
    """The pad for a run, and the steps made after each of its frames
    with that pad. Which frame a step is made in can depend on the pad
    before it (a round that ends sooner, a stage read sooner), so the pad
    is made from the run with no pad, then from the run with that pad,
    until it stays as it is."""
    press = ''
    for _ in range(6):
        counts, _ = lab.run(state, rate, frames, press, env=env)
        again = pad(presses, counts, -done)
        if again == press:
            break
        press = again
    return press, counts


class Fight:
    """The fight from a state with the option off: the memory each step
    leaves, to hold the other runs to. Steps are counted from the state."""

    def __init__(self, lab, state, presses=PRESSES, steps=320, rate=0, tag='off', slack=0):
        # (slack: turns that do not step the fight, as while a stage is read)
        self.lab, self.state, self.presses, self.slack = lab, state, presses, slack
        self.press, counts = padded(lab, state, rate, steps + 12 + slack, presses)
        if len(counts) < steps or counts[-1] < 1:
            raise SystemExit('sc_words: the state does not run, or its fight does not step')
        self.base = 0
        self.rate = rate
        self.tag = tag
        self.frames = steps + 12 + slack
        self.counts = counts
        self.kept = {}

    def memory(self, steps):
        """The memory after each of those steps"""
        want = [n for n in steps if n not in self.kept]
        if want:
            lab = self.lab
            press, counts = self.press, self.counts
            _, last = first_last(counts)
            ram = []
            for n in want:
                if n not in last:
                    raise SystemExit('sc_words: step %d is not reached' % n)
                ram.append((last[n], lab.path('%s_%d.ram' % (self.tag, n))))
            lab.run(self.state, self.rate, self.frames, press, ram)
            for n, (_, p) in zip(want, ram):
                self.kept[n] = words(p)
                os.remove(p)
        return [self.kept[n] for n in steps]

    def other(self, state, rate, steps, env=None, tag='run', done=0):
        """Another run of it, from a state of it that has made done steps,
        at a rate, with the same pad at the same steps: its memory after
        each of those steps (None for one it does not reach), what the
        last run said, its pad and the steps made after each frame."""
        lab = self.lab
        frames = (max(steps) - done + 12 + self.slack) * hz(rate) // 60 + 8
        press, counts = padded(lab, state, rate, frames, self.presses, done, env)
        _, last = first_last(counts)
        ram = [(last[n - done], lab.path('%s_%d.ram' % (tag, n)))
               for n in steps if n - done in last]
        _, out = lab.run(state, rate, frames, press, ram, env=env)
        got = {}
        for frame, p in ram:
            got[frame] = words(p)
            os.remove(p)
        return [got.get(last.get(n - done)) for n in steps], out, press, [c + done for c in counts]


def test_equal(lab, fight, rates=(60, 90, 120), steps=(1, 2, 3, 5, 50, 300)):
    ref = fight.memory(steps)
    for rate in rates:
        got, _, _, _ = fight.other(fight.state, rate, steps, tag='equal%d' % rate)
        ok = True
        for n, a, b in zip(steps, ref, got):
            if b is None:
                lab.fail('%d: step %d is not reached' % (rate, n))
                ok = False
            else:
                ok = tell(lab, 'the fight at %d after %d steps' % (rate, n), differ(a, b)) and ok
        print('equal: %d, after %s steps: %s' % (rate, ', '.join(str(n) for n in steps),
                                               'the fight is the same' if ok else 'not the same'))


def test_phases(lab, fight, rates=(90, 120), at=40, blanks=None, later=(60, 120)):
    for rate in rates:
        n_blanks = blanks or (rate * 4 // 60 + 2)     # four steps, and over
        frames = (at + 12) * rate // 60 + n_blanks + 8
        press, counts = padded(lab, fight.state, rate, frames, fight.presses)
        first, _ = first_last(counts)
        f0 = first[at]
        # what a state saved after each of those frames holds: the memory
        # as saving one leaves it
        ram = [(f, lab.path('held%d_%d.ram' % (rate, f))) for f in range(f0, f0 + n_blanks)]
        _, out = lab.run(fight.state, rate, frames, press, ram, env={'HEADLESS_SETTLE': '1'})
        held_ok = True
        for f, p in ram:
            step = counts[f]
            a = fight.memory([step])[0]
            held_ok = tell(lab, 'a state saved at %d after frame %d (step %d)' % (rate, f, step),
                           differ(a, words(p), WITH_STATES)) and held_ok
            os.remove(p)
        ok = True
        for f in range(f0, f0 + n_blanks):
            state = lab.path('phase%d_%d.state' % (rate, f))
            lab.run(fight.state, rate, f + 1, press, dump=(f, state), watch=False)
            if not os.path.exists(state):
                lab.fail('%d: no state saved before frame %d' % (rate, f))
                ok = False
                continue
            for to in (0, rate):
                if to:
                    # at the rate: saved and loaded where it is, in the
                    # run itself (a core that has not run the game is
                    # the test 'fresh')
                    got, _, _, _ = fight.other(fight.state, rate, later, tag='phase%d_%d_%d' % (rate, f, to),
                                               env={'HEADLESS_SAVE': str(f + lab.at), 'HEADLESS_LOAD': str(f + lab.at)})
                else:
                    got, _, _, _ = fight.other(state, to, later, tag='phase%d_%d_%d' % (rate, f, to),
                                               done=counts[f - 1] if f else 0)
                for n, a, b in zip(later, fight.memory(later), got):
                    if b is None:
                        lab.fail('%d: a state saved before frame %d, at %d: step %d is not reached'
                                 % (rate, f, to, n))
                        ok = False
                    else:
                        ok = tell(lab, 'a state saved at %d before frame %d, loaded at %d, after %d steps'
                                  % (rate, f, to, n), differ(a, b, WITH_STATES)) and ok
            os.remove(state)
        print('phases: %d, %d vertical blanks from step %d: %s; %s'
              % (rate, n_blanks, at,
                 'each state holds the steps\' own memory' if held_ok else 'a state holds what is not a step\'s',
                 'loaded with the option off and on the fight goes on the same' if ok else 'not the same'))


def test_ahead(lab, fight, rates=(90, 120), steps=(30, 150, 300)):
    ref = fight.memory(steps)
    for rate in rates:
        # each frame twice from one state, with the pad it turns out to have
        got, out, press, _ = fight.other(fight.state, rate, steps, tag='ahead%d' % rate,
                                         env={'HEADLESS_AHEAD': '0', 'HEADLESS_AHEAD_PRESS': 'same'})
        same = 'ahead:' in out and 'not the frame' not in out and 'were not' not in out
        if not same:
            lab.fail('%d: a frame run from the state loaded is not the frame it was' % rate)
        ok = True
        for n, a, b in zip(steps, ref, got):
            ok = b is not None and tell(lab, 'running ahead at %d, after %d steps' % (rate, n),
                                        differ(a, b, WITH_STATES)) and ok
        # and with a pad guessed wrong: other buttons, at other times
        wrong = ','.join('%d:%d:%d' % (int(p.split(':')[0]) + 2, (int(p.split(':')[1]) + 5) % 12,
                                       int(p.split(':')[2]) + 1)
                         for p in press.split(',')) if press else '0:0:100000'
        got, out, _, _ = fight.other(fight.state, rate, steps, tag='guess%d' % rate,
                                     env={'HEADLESS_AHEAD': '0', 'HEADLESS_AHEAD_PRESS': wrong})
        if 'ahead:' not in out:
            lab.fail('%d: the run ahead did not run' % rate)
        for n, a, b in zip(steps, ref, got):
            ok = b is not None and tell(lab, 'running ahead at %d with the pad guessed wrong, after %d steps'
                                        % (rate, n), differ(a, b, WITH_STATES)) and ok
        print('ahead: %d: %s; %s' % (rate,
              'frames run from a state loaded are the frames they were' if same else 'frames differ',
              'the fight is the same, the pad guessed wrong or right' if ok else 'the fight is not the same'))


def shifted(press, by):
    """A pad's presses as a run that begins by frames later has them"""
    out = []
    for p in press.split(',') if press else []:
        frame, button, frames = [int(x) for x in p.split(':')]
        first, last = max(frame - by, 0), frame + frames - by
        if last > first:
            out.append('%d:%d:%d' % (first, button, last - first))
    return ','.join(out)


def test_fresh(lab, fight, rates=(90, 120), seconds=3, later=10):
    for rate in rates:
        a, n = seconds * rate, later * rate
        press, _ = padded(lab, fight.state, rate, a + n + 1, fight.presses)
        saved, went_on, loaded = [lab.path('fresh%d_%s.state' % (rate, x)) for x in 'abc']
        # the run that saves, pictures being drawn between two steps, and goes on
        lab.run(fight.state, rate, a + n + 1, press, dump=(a, saved),
                env={'HEADLESS_DUMP2': '%d:%s' % (a + n + lab.at, went_on)}, watch=False)
        # and a core that has not run the game, from the state it saved
        if os.path.exists(saved):
            lab.run(saved, rate, n + 1, shifted(press, a), dump=(n, loaded), watch=False)
        try:
            with open(went_on, 'rb') as f, open(loaded, 'rb') as g:
                x, y = f.read(), g.read()
        except IOError:
            lab.fail('%d: a state was not saved' % rate)
            continue
        differ = sum(1 for i in range(min(len(x), len(y))) if x[i] != y[i]) + abs(len(x) - len(y))
        if differ:
            lab.fail('%d: %d bytes of the state %d frames after a state was saved are not what a core'
                     ' that loaded it reaches' % (rate, differ, n))
        print('fresh: %d, %d frames after a state saved in the fight: %s'
              % (rate, n, 'the core that saved it and a core that loaded it are the same, to the byte'
                 if not differ else 'not the same'))
        for p in (saved, went_on, loaded):
            if os.path.exists(p):
                os.remove(p)


def drawn(out):
    return [int(l.split()[2]) for l in out.splitlines() if l.startswith('drawn ')]


def flickers(d):
    """frames unlike both neighbours, which agree"""
    return [i for i in range(1, len(d) - 1) if d[i - 1] == d[i + 1] and d[i] != d[i - 1]]


def test_pause(lab, fight, rates=(0, 90, 120), seconds=4):
    for rate in rates:
        hz_ = hz(rate)
        _, out = lab.run(fight.state, rate, seconds * hz_, '%d:3:%d' % (hz_ // 2, max(1, hz_ // 15)),
                         env={'HEADLESS_DRAWN': '1'}, watch=False)
        d = drawn(out)[hz_ * 3 // 2:]
        f = flickers(d)
        if not d:
            lab.fail('%d: nothing was told of what is drawn (HEADLESS_DRAWN)' % rate)
        elif f:
            lab.fail('%d: in the pause menu %d frames draw what neither frame beside them does, the first %d'
                     % (rate, len(f), f[0] + hz_ * 3 // 2))
        print('pause: %d, %d frames of the pause menu: %d drawn unlike both frames beside them'
              % (rate, len(d), len(f)))


SHOWN = 0x8C27CF00


def test_motion(lab, fight, rates=(90, 120), seconds=8, least=0.9):
    for rate in rates:
        hz_ = hz(rate)
        cad = hz_ // 30 if hz_ == 90 else hz_ // 60
        watch = ','.join('0x%x' % (SHOWN + 4 * k) for k in range(8))
        _, out = lab.run(fight.state, rate, seconds * hz_, '%d:7:%d' % (hz_, (seconds - 1) * hz_),
                         env={'HEADLESS_WATCH': watch}, watch=False)
        rows = [[int(x, 16) for x in l.split()[2:]] for l in out.splitlines() if l.startswith('w ')]
        val = [[struct.unpack('<f', struct.pack('<I', u))[0] for u in row[1:]] for row in rows]
        parts = []
        for name, lo, hi in (('fighter 1', 0, 2), ('fighter 2', 2, 4), ('view', 4, 7)):
            s = [0.0] * cad
            for k in range(2 * hz_, len(rows) - 1):
                if rows[k + 1][0] != rows[k][0] + 1:
                    continue
                s[k % cad] += sum((val[k + 1][i] - val[k][i]) ** 2 for i in range(lo, hi)) ** 0.5
            most = max(s)
            ratio = [x / most if most else 0.0 for x in s]
            parts.append('%s %s' % (name, ' : '.join('%.2f' % x for x in ratio)))
            if most == 0 or min(ratio) < least:
                lab.fail('%d: %s moves %s into the pictures of a step' % (rate, name, ' : '.join('%.2f' % x for x in ratio)))
        print('motion: %d, running: %s' % (rate, '; '.join(parts)))
    test_circling(lab, fight, rates)


def turned(row):
    """The view's turn about the upright, from its 3 by 3 (SHOWN + 0x20)"""
    return math.atan2(row[10], row[16])


def shown_length(row, f):
    """Fighter f's hips to head on the screen, through the view"""
    r = [row[8:11], row[11:14], row[14:17]]
    t = row[5:8]
    pts = []
    for p in (row[17 + f * 6:20 + f * 6], row[20 + f * 6:23 + f * 6]):
        v = [p[0] * r[0][j] + p[1] * r[1][j] + p[2] * r[2][j] + t[j] for j in range(3)]
        if v[2] < 0.3:
            return None
        pts.append((576.7 * v[0] / v[2], 576.7 * v[1] / v[2]))
    return math.hypot(pts[0][0] - pts[1][0], pts[0][1] - pts[1][1])


def test_circling(lab, fight, rates=(90, 120), seconds=9, least=0.9):
    """Circling the opponent: UP held (the eight-way run round it), DOWN
    held, then UP tapped and held. Each fighter's root, the view's place,
    its turn and the place on the floor between the fighters on the
    screen move as much into every picture of a step's; on a picture
    between two steps the view's turn is between the two steps' own, on
    the short way round; and a fighter's length on the screen (hips to
    head) is not further from the two steps' than they are apart. (At 90
    one step in two has no picture of its own: the steps' own nearest
    on either side, two steps apart, and the length to 5% past theirs.)"""
    for rate in rates:
        hz_ = hz(rate)
        cad = 3 if hz_ == 90 else 2
        press = '%d:4:%d,%d:5:%d,%d:4:%d,%d:4:%d' % (
            hz_, 3 * hz_, 4 * hz_ + hz_ // 6, 2 * hz_, 6 * hz_ + hz_ // 3, hz_ // 15,
            6 * hz_ + hz_ // 3 + hz_ // 7, 2 * hz_)
        watch = ','.join('0x%x' % (SHOWN + 4 * k) for k in range(29)) + ',0x%x,0x%x' % (STEPS, ACC)
        _, out = lab.run(fight.state, rate, seconds * hz_, press, env={'HEADLESS_WATCH': watch}, watch=False)
        rows = [[int(x, 16) for x in l.split()[2:]] for l in out.splitlines() if l.startswith('w ')]
        rows = [r for r in rows if len(r) == 31][hz_:]
        val = [[struct.unpack('<f', struct.pack('<I', u))[0] for u in r[:29]] for r in rows]
        steps = [r[29] for r in rows]
        # a step's own picture: drawn the whole way to it (the title's count at 60)
        own = {}
        for k in range(len(rows)):
            if rows[k][30] & 0xFF == 60:
                own[steps[k]] = val[k]
        names = ('fighter 1', 'fighter 2', 'view', 'turn', 'floor')
        sums = dict((n, [0.0] * cad) for n in names)
        for k in range(len(rows) - 1):
            if rows[k + 1][0] != rows[k][0] + 1:
                continue
            a, b = val[k], val[k + 1]
            d = [math.hypot(b[1] - a[1], b[2] - a[2]), math.hypot(b[3] - a[3], b[4] - a[4]),
                 math.sqrt(sum((b[i] - a[i]) ** 2 for i in range(5, 8)))]
            turn = abs(math.atan2(math.sin(turned(b) - turned(a)), math.cos(turned(b) - turned(a))))
            # (the floor between the fighters, as the first picture had it, through both views)
            mid = ((a[1] + a[3]) / 2, 0.0, (a[2] + a[4]) / 2)
            def screen(row):
                r = [row[8:11], row[11:14], row[14:17]]
                v = [mid[0] * r[0][j] + mid[1] * r[1][j] + mid[2] * r[2][j] + row[5 + j] for j in range(3)]
                return None if v[2] < 0.3 else (576.7 * v[0] / v[2], 576.7 * v[1] / v[2])
            sa, sb = screen(a), screen(b)
            floor = math.hypot(sb[0] - sa[0], sb[1] - sa[1]) if sa and sb else 0.0
            if d[2] > 1.0 or turn > 0.2 or floor > 100:
                continue    # a cut
            for n, x in zip(names, d + [turn, floor]):
                sums[n][k % cad] += x
        parts = []
        for n in names:
            most = max(sums[n])
            ratio = [x / most if most else 0.0 for x in sums[n]]
            parts.append('%s %s' % (n, ' : '.join('%.2f' % x for x in ratio)))
            if most == 0 or min(ratio) < least:
                lab.fail('%d: circling, %s moves %s into the pictures of a step' % (rate, n, ' : '.join('%.2f' % x for x in ratio)))
        off_arc = long_ = between = 0
        for k in range(len(rows)):
            s = steps[k]
            # (the nearest steps' own pictures on either side: at 90 one
            # step in two has none)
            before = s - 1 if s - 1 in own else s - 2
            after = s if s in own else s + 1
            if rows[k][30] & 0xFF == 60 or before not in own or after not in own:
                continue
            a, b = own[before], own[after]
            between += 1
            full = math.atan2(math.sin(turned(b) - turned(a)), math.cos(turned(b) - turned(a)))
            part = math.atan2(math.sin(turned(val[k]) - turned(a)), math.cos(turned(val[k]) - turned(a)))
            if abs(full) > 1e-5 and not -0.02 <= part / full <= 1.02:
                off_arc += 1
            for f in (0, 1):
                x, y, m = shown_length(a, f), shown_length(b, f), shown_length(val[k], f)
                if None in (x, y, m):
                    continue
                # (two steps apart, the step between unseen: to 5%)
                slack = 0.05 * max(x, y) if after - before > 1 else 0.01
                if max(0.0, min(x, y) - m, m - max(x, y)) > max(abs(x - y), 0.05) + slack:
                    long_ += 1
                    if os.environ.get('SC_WORDS_SHOW'):
                        print('    length %d: %d steps %d to %d: %.3f, %.3f, between %.3f' % (f, k, before, after, x, y, m))
        if not between:
            lab.fail('%d: circling: no picture between two steps' % rate)
        if off_arc:
            lab.fail('%d: circling: the view\'s turn on %d pictures between two steps is not between theirs' % (rate, off_arc))
        if long_:
            lab.fail('%d: circling: a fighter\'s length on the screen on %d pictures is off its steps\'' % (rate, long_))
        print('motion: %d, circling: %s; %d pictures between two steps: the view\'s turn between theirs on %d, '
              'the fighters\' lengths on %d' % (rate, '; '.join(parts), between, between - off_arc,
                                                between * 2 - long_))



def test_bones(lab, fight, rates=(90, 120), seconds=8):
    """The fighters' bones on the pictures between two steps, in a fight
    of attacks, throws and guards (the fight's own pad, at its steps): no
    bone's turn is shrunk (the shortest row of any of them not shorter
    than the two steps' own), and no limb (shoulder to elbow to wrist,
    knee to ankle) is longer or shorter than at both steps, as the title
    notes them for each picture, and for the step it is drawn from. Put
    between two steps word by word, a bone that turned far over a step
    shrank, to 0.4 of its length and less, and limbs with it."""
    for rate in rates:
        hz_ = hz(rate)
        frames = seconds * hz_
        press, _ = padded(lab, fight.state, rate, frames, fight.presses)
        watch = ','.join('0x%x' % (SHOWN + 0x74 + 4 * k) for k in range(28)) + ',0x%x,0x%x' % (STEPS, ACC)
        _, out = lab.run(fight.state, rate, frames, press, env={'HEADLESS_WATCH': watch}, watch=False)
        rows = [[int(x, 16) for x in l.split()[2:]] for l in out.splitlines() if l.startswith('w ')]
        rows = [r for r in rows if len(r) == 30][hz_ // 2:]
        val = [[struct.unpack('<f', struct.pack('<I', u))[0] for u in r[:28]] for r in rows]
        steps = [r[28] for r in rows]
        # (each fighter: the picture's shortest row and six limbs, then the step's)
        step = {}
        for k in range(len(rows)):
            step[steps[k]] = [val[k][f * 14 + 7:f * 14 + 14] for f in (0, 1)]
        between = shrunk = limbs = outside = 0
        least, most = 1.0, 0.0
        for k in range(len(rows)):
            s = steps[k]
            if rows[k][29] & 0xFF == 60 or s - 1 not in step:
                continue
            between += 1
            for f in (0, 1):
                a, b, m = step[s - 1][f], step[s][f], val[k][f * 14:f * 14 + 7]
                if 0 in (a[0], b[0], m[0]):
                    continue
                least = min(least, m[0])
                if m[0] < min(a[0], b[0]) - 0.002:
                    shrunk += 1
                for x, y, z in zip(a[1:], b[1:], m[1:]):
                    if min(x, y) < 0.02:
                        continue
                    limbs += 1
                    off = max(0.0, min(x, y) - z, z - max(x, y)) / max(x, y)
                    most = max(most, off)
                    if off > 0.01:
                        outside += 1
                        if os.environ.get('SC_WORDS_SHOW'):
                            print('    %d: step %d, fighter %d: a limb %.3f, %.3f, between %.3f' % (k, s, f + 1, x, y, z))
        if not between or not limbs:
            lab.fail('%d: bones: no picture between two steps' % rate)
        if shrunk:
            lab.fail('%d: bones: a fighter\'s bones are shrunk on %d pictures between two steps (shortest row %.3f)'
                     % (rate, shrunk, least))
        if outside:
            lab.fail('%d: bones: %d limbs of %d are off both steps\' lengths (by %.1f%% at most)'
                     % (rate, outside, limbs, 100 * most))
        print('bones: %d, %d pictures between two steps: the shortest row of a bone %.3f, shrunk on %d; '
              '%d limbs, %d off both steps\' lengths (%.1f%% at most)'
              % (rate, between, least, shrunk, limbs, outside, 100 * most))


WIDE_KEY = os.environ.get('SC_WIDE_KEY', 'parallel_dc_patch_sc_widescreen')


def test_wide(lab, fight, shapes=('16:9', '21:9', '32:9'), rates=(0, 120), steps=(1, 2, 3, 5, 50, 300)):
    """Widescreen changes what is drawn and nothing the game steps"""
    ref = fight.memory(steps)
    for shape in shapes:
        for rate in rates:
            lab.extra = ['%s=%s' % (WIDE_KEY, shape)]
            # (at 120 the fight is the option off's: test equal)
            got, _, _, _ = fight.other(fight.state, rate, steps, tag='wide%d' % rate)
            ok = True
            for n, a, b in zip(steps, ref, got):
                if b is None:
                    lab.fail('%s at %d: step %d is not reached' % (shape, rate, n))
                    ok = False
                else:
                    ok = tell(lab, 'Widescreen %s at %d after %d steps' % (shape, rate, n),
                              differ(a, b, WITH_STATES)) and ok
            lab.extra = []
            print('wide: %s, FPS Unlock %s, after %s steps: %s' % (
                shape, rate or 'off', ', '.join(str(n) for n in steps),
                'the fight is the option off\'s' if ok else 'not the same'))
    # a state saved with it on, loaded with it off
    lab.extra = ['%s=32:9' % WIDE_KEY]
    later = (60, 120)
    state = lab.path('wide_saved.state')
    press, counts = padded(lab, fight.state, 0, 52, fight.presses)
    lab.run(fight.state, 0, 41, press, dump=(40, state), watch=False)
    lab.extra = []
    ok = os.path.exists(state)
    if not ok:
        lab.fail('Widescreen: no state saved')
    else:
        got, _, _, _ = fight.other(state, 0, later, tag='wide_loaded', done=counts[39])
        for n, a, b in zip(later, fight.memory(later), got):
            ok = b is not None and tell(lab, 'a state saved with Widescreen at 32:9, loaded with it off, after %d steps'
                                        % n, differ(a, b, WITH_STATES)) and ok
        os.remove(state)
    print('wide: a state saved at 32:9 and loaded with it off: %s'
          % ('the fight goes on as with it off' if ok else 'not the same'))
    # running ahead
    lab.extra = ['%s=32:9' % WIDE_KEY]
    got, out, _, _ = fight.other(fight.state, 0, (30, 150), tag='wide_ahead',
                                 env={'HEADLESS_AHEAD': '0', 'HEADLESS_AHEAD_PRESS': 'same'})
    lab.extra = []
    same = 'ahead:' in out and 'not the frame' not in out and 'were not' not in out
    if not same:
        lab.fail('Widescreen: a frame run from the state loaded is not the frame it was')
    ok = True
    for n, a, b in zip((30, 150), fight.memory((30, 150)), got):
        ok = b is not None and tell(lab, 'running ahead with Widescreen at 32:9, after %d steps' % n,
                                    differ(a, b, WITH_STATES)) and ok
    print('wide: running ahead at 32:9: %s; %s' % (
        'frames run from a state loaded are the frames they were' if same else 'frames differ',
        'the fight is the option off\'s' if ok else 'the fight is not the same'))


def main(argv):
    if len(argv) < 7:
        sys.stderr.write(__doc__)
        return 2
    lab = Lab(argv[1], argv[2], argv[3], argv[4], argv[5], os.environ.get('SC_KEY'))
    tests = argv[7:] or ['equal', 'phases', 'ahead', 'fresh', 'pause', 'motion', 'bones', 'wide']
    fight = Fight(lab, argv[6])
    for t in tests:
        {'equal': test_equal, 'phases': test_phases, 'ahead': test_ahead, 'fresh': test_fresh,
         'pause': test_pause, 'motion': test_motion, 'bones': test_bones, 'wide': test_wide}[t](lab, fight)
    return 1 if lab.failed else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
