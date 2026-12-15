#!/usr/bin/env python3
"""T1401N's Fast I/O Enhancements on the disc (tools/patch/sc_disc.sh).

   sc_fast.py HEADLESS CORE DISC SYSTEM WORK [test ...]

HEADLESS is tools/threads/headless.c built, WORK a directory to write
in. Every run is from the same memory cards, with the clock the machine
is set from pinned (sc_disc.sh's), and from a state on with the timer
the game takes its randomness from held still (sc_words.py's FREEZE):
the game is then the same every time, and what a load leaves can be
compared word for word with the option off and on.

What is compared is what sc_words.py compares for the fight, the
game's variables and its heap (RANGES), less the pictures', the
libraries' and the music's own words (NOT_THE_FIGHT) and less TURNS:
the counts of the game's turns, which a load that takes fewer turns
leaves smaller, and the sound chip's clock. The tests, all of them
without one named:

   load     the character chosen, to the first fight's first step: with
            the option the step comes in less than half the frames, and
            memory at it is the option off's
   boot     power on to the memory card's screen, past the logos, with no
            pad: sooner with the option, and what the game has read by
            then (its heap) is the option off's
   next     a fight won, to the next stage's first step: sooner, and
            memory at it the option off's
   state    a state saved in the middle of the screen before the fight
            with the option on and loaded into a core that has not run
            the game goes on as the run that saved it, to the byte
   cross    a state saved in the middle of that load with the option
            off (a read on its way) and loaded with it on, and one saved
            there with it on and loaded with it off: each reaches the
            fight, and memory at its first step is what the run that
            saved it has there
   ahead    a frontend's run-ahead through the load with the option on:
            each frame run from a state loaded leaves the state it left
            before, byte for byte
   rate     the load at FPS Unlock 120 with the option on: sooner than
            with it off at 120, memory at the first step the same
"""
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sc_words

STEPS = sc_words.STEPS
SCENE = 0x8C24A584      # the game's scene: 31 the memory card's screen, 15 the character select, 16 and 17 the screen before a fight, 1 the fight
# The counts of turns (the game's, a copy of it, its lowest bits kept as
# flags of their own, two the libraries keep) and the sound chip's clock
# of seconds
TURNS = (
    (0x8C24A580, 0x8C24A584), (0x8C24A598, 0x8C24A5B0), (0x8C24A5E8, 0x8C24A5EC),
    (0x8C336E50, 0x8C336E54), (0x8C33A9CC, 0x8C33A9D0), (0x8C33C854, 0x8C33C858))
NOT_COMPARED = sc_words.NOT_THE_FIGHT + TURNS
# to the character select: START at the film, at the title, at the menu
TO_SELECT = '1100:3:5,1300:3:5,1500:3:5'
SELECT_AT = 1690


class Lab:
    def __init__(self, headless, core, disc, system, work, prefix):
        self.headless, self.core, self.disc = headless, core, disc
        self.system, self.work, self.prefix = system, work, prefix
        self.failed = 0

    def fail(self, text):
        print('FAIL: fast: ' + text)
        self.failed += 1

    def run(self, frames, on, state=None, press='', env=None, fps=0, freeze=True):
        """the runner's output"""
        d = os.path.join(self.work, 'fastdir')
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        shutil.copytree(os.path.join(self.system, 'dc'), os.path.join(d, 'dc'))
        e = dict(os.environ)
        e['HEADLESS_DIR'] = d
        if os.path.exists(os.path.join(self.work, 'fixtime.so')):
            e['LD_PRELOAD'] = os.path.join(self.work, 'fixtime.so')
        if state:
            e['HEADLESS_UNDUMP'] = '0:' + state
            if freeze:
                e['HEADLESS_POKE'] = sc_words.FREEZE
        if press:
            e['HEADLESS_PRESS'] = press
        e.update(env or {})
        opts = ['%s_patch_sc_fast_io=%s' % (self.prefix, 'enabled' if on else 'disabled')]
        if fps:
            opts.append('%s_patch_sc_fps_unlock=%d' % (self.prefix, fps))
        p = subprocess.run([self.headless, self.core, self.disc, str(frames)] + opts, env=e,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        return p.stdout.decode('latin1') + p.stderr.decode('latin1')

    def until(self, frames, on, address, value, **kw):
        """the frame that leaves the word at that value, None for none"""
        env = dict(kw.pop('env', None) or {})
        env['HEADLESS_UNTIL'] = '0x%x:%d' % (address, value)
        for line in self.run(frames, on, env=env, **kw).splitlines():
            if line.startswith('until frame '):
                return int(line.split()[-1])
        return None

    def ram(self, frame, on, name, **kw):
        """main memory after that frame"""
        path = os.path.join(self.work, name)
        env = dict(kw.pop('env', None) or {})
        env['HEADLESS_RAM'] = '%d:%s' % (frame, path)
        self.run(frame + 1, on, env=env, **kw)
        try:
            with open(path, 'rb') as f:
                return f.read()
        finally:
            if os.path.exists(path):
                os.remove(path)

    def to_step(self, on, name, limit=1500, **kw):
        """(frames to the fight's first step, memory at it)"""
        n = self.until(limit, on, STEPS, 1, **kw)
        if n is None:
            return None, None
        return n, self.ram(n, on, name, **kw)


def differ(a, b, ranges=sc_words.RANGES, skip=NOT_COMPARED):
    """the words that differ, of what is compared"""
    out = []
    for lo, hi in ranges:
        for at in range(lo, hi, 4):
            o = at - 0x8C000000
            if a[o:o + 4] != b[o:o + 4] and not any(l <= at < h for l, h in skip):
                out.append(at)
    return out


def same(lab, what, a, b, **kw):
    if a is None or b is None or len(a) != len(b):
        lab.fail('%s: no memory to compare' % what)
        return
    d = differ(a, b, **kw)
    if d:
        lab.fail('%s: %d words are not the same, the first at 0x%08X' % (what, len(d), d[0]))
    else:
        print('fast: %s: memory the same, word for word' % what)


def select_state(lab):
    """a state at the character select, saved with the option off"""
    path = os.path.join(lab.work, 'fast_select.state')
    if not os.path.exists(path):
        lab.run(SELECT_AT + 1, False, press=TO_SELECT, env={'HEADLESS_DUMP': '%d:%s' % (SELECT_AT, path)})
    if not os.path.exists(path) or not os.path.getsize(path):
        lab.fail('no state of the character select was saved')
        return None
    return path


def test_load(lab, fps=0):
    state = select_state(lab)
    if not state:
        return
    hz = fps or 60
    press = '%d:0:%d' % (10 * hz // 60, 5 * hz // 60)
    off, a = lab.to_step(False, 'fast_a.ram', state=state, press=press, fps=fps, limit=1500 * hz // 60)
    on, b = lab.to_step(True, 'fast_b.ram', state=state, press=press, fps=fps, limit=1500 * hz // 60)
    what = 'the first fight\'s load' + (' at %d' % fps if fps else '')
    if off is None or on is None:
        lab.fail('%s: the fight was not reached (off %s, on %s)' % (what, off, on))
        return
    print('fast: %s: %d frames with the option off, %d with it on' % (what, off, on))
    if on * 2 > off:
        lab.fail('%s is not twice as soon with the option' % what)
    same(lab, what, a, b)


def test_boot(lab):
    off = lab.until(1500, False, SCENE, 31)
    on = lab.until(1500, True, SCENE, 31)
    if off is None or on is None:
        lab.fail('boot: the memory card\'s screen was not reached (off %s, on %s)' % (off, on))
        return
    print('fast: boot: the memory card\'s screen %d frames from power on with the option off, %d with it on' % (off, on))
    if on >= off:
        lab.fail('boot: not sooner with the option')
    # (no state here and so no timer held still: the heap, where the
    # game has what it read, and not its variables)
    same(lab, 'boot', lab.ram(off, False, 'fast_a.ram'), lab.ram(on, True, 'fast_b.ram'),
         ranges=(sc_words.RANGES[1],))


def test_next(lab):
    state = select_state(lab)
    if not state:
        return
    # the character chosen, then an attack every 7 frames until the
    # screen before the next fight (scene 16) is there
    press = ['10:0:5'] + ['%d:%d:3' % (400 + 7 * k, (0, 8, 9)[k % 3]) for k in range(1000)]
    won = os.path.join(lab.work, 'fast_won.state')
    if os.path.exists(won):
        os.remove(won)
    lab.run(7400, False, state=state, press=','.join(press),
            env={'HEADLESS_DUMP_WHEN': '450:0x%x:16:0xffffffff:%s' % (SCENE, won)})
    if not os.path.exists(won) or not os.path.getsize(won):
        lab.fail('next: the first fight was not won')
        return
    off, a = lab.to_step(False, 'fast_a.ram', state=won, env={'HEADLESS_POKE': sc_words.FREEZE + ',0:0x%x:0' % STEPS})
    on, b = lab.to_step(True, 'fast_b.ram', state=won, env={'HEADLESS_POKE': sc_words.FREEZE + ',0:0x%x:0' % STEPS})
    if off is None or on is None:
        lab.fail('next: the next fight was not reached (off %s, on %s)' % (off, on))
        return
    print('fast: the next stage\'s load: %d frames with the option off, %d with it on' % (off, on))
    if on * 2 > off:
        lab.fail('the next stage\'s load is not twice as soon with the option')
    same(lab, 'the next stage\'s load', a, b)


def middle(lab, on, state, name, after):
    """a state saved that many frames into the screen before the fight"""
    n = lab.until(600, on, SCENE, 17, state=state, press='10:0:5')
    if n is None:
        return None, None
    path = os.path.join(lab.work, name)
    if os.path.exists(path):
        os.remove(path)
    at = n + after
    lab.run(at + 1, on, state=state, press='10:0:5', env={'HEADLESS_DUMP': '%d:%s' % (at, path)})
    return (path, at) if os.path.exists(path) and os.path.getsize(path) else (None, None)


def test_state(lab):
    state = select_state(lab)
    if not state:
        return
    saved, at = middle(lab, True, state, 'fast_mid_on.state', 12)
    if not saved:
        lab.fail('state: no state saved on the screen before the fight')
        return
    end = lab.until(600, True, STEPS, 1, state=state, press='10:0:5')
    if end is None or end <= at:
        lab.fail('state: the fight was not reached, or before the state was saved (%s, %s)' % (end, at))
        return
    end += 30
    a = lab.ram(end, True, 'fast_a.ram', state=state, press='10:0:5')
    # (the state has the timer's literals as they were poked: nothing to poke again)
    b = lab.ram(end - at, True, 'fast_b.ram', state=saved, freeze=False)
    if a is None or b is None or a != b:
        n = sum(1 for o in range(0, len(a or b''), 4) if (a or b'')[o:o + 4] != (b or b'')[o:o + 4])
        lab.fail('state: a state saved 12 frames into the screen before the fight and loaded into a new core: '
                 '%d words of memory are not the run\'s that saved it, %d frames on' % (n, end - at))
    else:
        print('fast: state: saved 12 frames into the screen before the fight, loaded into a new core: '
              'memory the same %d frames on, to the byte' % (end - at))


def test_cross(lab):
    state = select_state(lab)
    if not state:
        return
    for on, after in ((False, 80), (True, 12), (False, 20)):
        saved, at = middle(lab, on, state, 'fast_mid.state', after)
        if not saved:
            lab.fail('cross: no state saved on the screen before the fight')
            continue
        own, a = lab.to_step(on, 'fast_a.ram', state=saved, freeze=False)
        other, b = lab.to_step(not on, 'fast_b.ram', state=saved, freeze=False)
        what = 'a state saved %d frames into the screen before the fight with the option %s, loaded with it %s' % (
            after, 'on' if on else 'off', 'off' if on else 'on')
        if own is None or other is None:
            lab.fail('cross: %s: the fight was not reached (%s, %s)' % (what, own, other))
            continue
        print('fast: cross: %s: the first step %d frames on (%d at its own setting)' % (what, other, own))
        same(lab, 'cross: ' + what, a, b)


def test_ahead(lab):
    state = select_state(lab)
    if not state:
        return
    end = lab.until(600, True, STEPS, 1, state=state, press='10:0:5')
    if end is None:
        lab.fail('ahead: the fight was not reached')
        return
    out = lab.run(end + 20, True, state=state, press='10:0:5',
                  env={'HEADLESS_AHEAD': '0', 'HEADLESS_AHEAD_PRESS': 'same', 'HEADLESS_UNTIL': '0x%x:1' % STEPS})
    bad = [l for l in out.splitlines() if 'is not the frame it was' in l]
    got = [l for l in out.splitlines() if l.startswith('until frame ')]
    if bad:
        lab.fail('ahead: ' + bad[0])
    elif not got:
        lab.fail('ahead: the fight was not reached running ahead')
    else:
        print('fast: ahead: %s frames through the load, each run from a state loaded the frame it was'
              % got[0].split()[-1])


TESTS = (('load', test_load), ('boot', test_boot), ('next', test_next), ('state', test_state),
         ('cross', test_cross), ('ahead', test_ahead), ('rate', lambda lab: test_load(lab, 120)))


def main():
    if len(sys.argv) < 6:
        sys.exit(__doc__)
    prefix = os.environ.get('SC_PREFIX', 'parallel_dc')
    lab = Lab(sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], prefix)
    names = sys.argv[6:]
    for name, test in TESTS:
        if not names or name in names:
            test(lab)
    sys.exit(1 if lab.failed else 0)


if __name__ == '__main__':
    main()
