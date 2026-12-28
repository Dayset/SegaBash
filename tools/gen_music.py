#!/usr/bin/env python3
"""Writes src/music.h: the two tunes, as data for SGDK's XGM driver.

theme     title, replay and a cleared goal: one bar of intro, then a loop of
          four parts in which a tune split between left and right comes
          together in the middle
planning  the same key and tempo with bass, light drums, pads and bells

Everything here was written for SegaBash. The drums are calculated, no
recordings. The driver takes FM channel 6 for samples, so there are five FM
channels, three PSG channels with noise, and sample channels 0 (drums) and
3 (hits). Channels 1 and 2 belong to the impact sounds in main.c.

A step is a 16th of 7 frames, 128.6 beats a minute at 60 Hz. XGM adds
frames on a 50 Hz console, so the tempo is the same there.
"""
from math import cos, exp, pi, sin, tanh
from pathlib import Path
from random import Random
import re

STEP = 7
BAR = 16 * STEP
GLIDE = 12                          # frames a slide takes
RATE = 14000                        # XGM sample rate

# ---------------------------------------------------------------- samples


def sample(seconds, f, peak, seed=1):
    """f(t, noise) scaled to peak, signed 8 bit, in whole 256 byte pages."""
    n = (int(seconds * RATE) + 255) // 256 * 256
    rnd = Random(seed)
    v = [f(i / RATE, rnd.uniform(-1, 1)) * min(1, (n - i) / 200)
         for i in range(n)]
    top = max(map(abs, v))
    return bytes(round(x * peak / top) & 255 for x in v)


def sweep(t, low, high, rate):
    """Sine that falls from low + high to low hertz."""
    return sin(2 * pi * (low * t + high * (1 - exp(-rate * t)) / rate))


class Lowpass:
    def __init__(self, k):
        self.k, self.y = k, 0

    def __call__(self, x):
        self.y += self.k * (x - self.y)
        return self.y


def saw(t, f):
    return 2 * (t * f % 1) - 1


def drums():
    lp, body, low = Lowpass(.7), Lowpass(.35), Lowpass(.45)

    def metal(t, n):                # noise and clashing squares, bass removed
        x = n + .35 * sum(1 if t * f % 1 < .5 else -1 for f in (3170, 4210, 5390, 6130))
        return x - low(x)
    # Overdriven, so that its overtones carry the beat on a small speaker too.
    kick = lambda t, n: (tanh(5 * sweep(t, 44, 380, 38) * exp(-7 * t)) * exp(-3 * t) +
                         .9 * n * exp(-150 * t))
    # A drum, wire noise and three quick claps on top.
    clap = lambda t: sum(exp(-160 * (t - d)) for d in (0, .010, .021) if t >= d) + exp(-15 * t)
    snare = lambda t, n: (tanh(2 * sweep(t, 190, 180, 50) * exp(-16 * t)) * .6 + 1.5 * lp(n) * clap(t) +
                          .3 * kick(t, 0))
    # D minor without a third in the bass, falling into tune, plus a drum.
    notes = [(73.4, 1), (110, .8), (146.8, 1), (220, .7), (293.7, .8), (349.2, .7), (587.3, .5)]
    hit = lambda t, n: (body(sum(a * saw(t * (1 + .004 * i) + .012 * exp(-30 * t), f)
                                 for i, (f, a) in enumerate(notes)) + 2 * n * exp(-30 * t)) *
                        exp(-5 * t) + 1.1 * kick(t, 0))
    return [
        sample(.29, kick, 104),
        sample(.22, snare, 104),
        sample(.55, hit, 58),
        sample(.22, lambda t, n: sweep(t, 105, 90, 18) * exp(-12 * t) + .15 * n * exp(-90 * t), 62),
        sample(.26, lambda t, n: sweep(t, 72, 66, 16) * exp(-10 * t) + .15 * n * exp(-90 * t), 66),
        sample(.13, lambda t, n: sweep(t, 48, 90, 40) * exp(-22 * t), 44),
        sample(.05, lambda t, n: (sin(2 * pi * 820 * t) + .6 * sin(2 * pi * 1270 * t) + .5 * n) *
               exp(-90 * t), 28),
        sample(.035, lambda t, n: metal(t, n) * exp(-85 * t), 62),
        sample(.13, lambda t, n: metal(t, n) * exp(-19 * t), 58),
    ]


KICK, SNARE, HIT, TOM1, TOM2, SOFT, RIM, HAT, OPEN = range(1, 10)

# ------------------------------------------------------------ instruments
# FM: algorithm, feedback, vibrato depth, octaves and chord divisor, then per
# operator detune, multiple, level, attack, decay, sustain rate, sustain
# level, release. Carriers get the note's volume added to their level.
CARRIERS = {4: (1, 3), 5: (1, 2, 3), 7: (0, 1, 2, 3)}
FM = {
    'bass': (4, 5, 0, 1, [(0, 1, 20, 31, 13, 2, 3, 9), (0, 1, 9, 31, 7, 3, 2, 10),
                          (3, 2, 30, 31, 17, 6, 5, 9), (0, 0, 15, 31, 6, 2, 2, 10)]),
    # Holds its note. The theme moves the level of its first operator, which
    # opens and closes the sound like a filter.
    'deep': (4, 5, 0, 1, [(0, 1, 11, 31, 0, 0, 0, 7), (0, 1, 13, 31, 2, 0, 1, 8),
                          (3, 2, 34, 31, 5, 1, 2, 7), (0, 0, 17, 31, 2, 0, 1, 8)]),
    # Muted power chord: root, fifth and octave with one modulator on the
    # octave. More feedback than 5 turns the modulator into hiss.
    'mute': (5, 5, 0, 2, [(0, 4, 17, 31, 14, 9, 3, 9), (1, 2, 11, 31, 15, 14, 4, 11),
                          (5, 3, 13, 31, 15, 14, 4, 11), (2, 4, 16, 31, 16, 14, 4, 11)]),
    # The same chord let ring: the dark riff. The theme opens it with the
    # level of its first operator.
    'drive': (5, 5, 0, 2, [(0, 4, 14, 31, 4, 1, 1, 8), (1, 2, 11, 31, 6, 3, 1, 9),
                           (5, 3, 13, 31, 6, 3, 1, 9), (2, 4, 16, 31, 7, 3, 1, 9)]),
    # The two halves of the tune: hollow on the left, bright on the right.
    'left': (4, 4, 2, 1, [(0, 2, 27, 31, 9, 3, 3, 8), (2, 1, 13, 31, 9, 5, 2, 8),
                          (0, 2, 30, 31, 12, 4, 4, 8), (6, 1, 15, 31, 9, 5, 2, 8)]),
    'right': (4, 5, 2, 1, [(0, 1, 23, 31, 10, 3, 3, 8), (1, 1, 9, 31, 9, 5, 2, 8),
                           (0, 3, 31, 31, 12, 4, 4, 8), (5, 2, 13, 31, 11, 6, 3, 8)]),
    'glass': (4, 3, 0, 1, [(0, 3, 32, 31, 14, 8, 5, 8), (0, 1, 17, 31, 13, 9, 4, 9),
                           (0, 7, 38, 31, 15, 9, 6, 8), (3, 2, 21, 31, 14, 9, 4, 9)]),
    'wind': (4, 5, 5, 1, [(0, 1, 26, 14, 0, 0, 0, 5), (3, 1, 14, 13, 0, 0, 0, 5),
                          (0, 2, 32, 12, 0, 0, 0, 5), (7, 1, 14, 13, 0, 0, 0, 5)]),
    'bell': (4, 2, 2, 1, [(0, 4, 40, 31, 9, 4, 4, 5), (1, 1, 18, 31, 9, 6, 3, 5),
                          (0, 7, 48, 31, 12, 6, 6, 5), (5, 2, 26, 31, 11, 7, 3, 5)]),
    # Whole chords in one channel: minor is 10:12:15, major is 4:5:6.
    'pad-': (7, 4, 2, 10, [(0, 10, 27, 11, 2, 0, 1, 4), (1, 12, 24, 10, 2, 0, 1, 4),
                           (5, 15, 24, 10, 2, 0, 1, 4), (0, 5, 22, 12, 2, 0, 1, 4)]),
    'pad+': (7, 4, 2, 4, [(0, 4, 27, 11, 2, 0, 1, 4), (1, 5, 24, 10, 2, 0, 1, 4),
                          (5, 6, 24, 10, 2, 0, 1, 4), (0, 2, 22, 12, 2, 0, 1, 4)]),
}
# PSG: attenuation per frame, the last one stays until the note ends.
PSG = {
    'pluck': [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12],
    'echo': [5, 6, 7, 8, 9, 10, 10, 11, 12, 13, 14],
    'hold': [12, 11, 10, 9, 9, 8],
    'soft': [4, 4, 5, 6, 7, 7, 8, 9, 9, 10, 11, 12, 13],
}
NOISE = {'h': [6, 9, 12, 15], 'o': [4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15],
         't': [9, 12, 15], 'c': [0, 1, 1, 2] + [v for v in range(2, 15) for _ in range(5)] + [15]}

SEMITONE = dict(c=0, d=2, e=4, f=5, g=7, a=9, b=11)


def midi(name):
    m = re.fullmatch(r'([a-g])([#b]?)(\d)', name)
    return 12 * int(m[3]) + 12 + SEMITONE[m[1]] + {'#': 1, 'b': -1, '': 0}[m[2]]


def hertz(n):
    return 440 * 2 ** ((n - 69) / 12)


# ------------------------------------------------------------------- song


class Song:
    """Register writes per frame. Only changed registers are kept."""

    def __init__(self, bars, loop_bar, soft=0):
        self.soft = soft            # quieter by this many steps of 2 dB
        self.end, self.loop = bars * BAR, loop_bar * BAR
        self.notes = {}             # channel -> [(frame, order, action)]
        self.pcm = []

    def fm(self, channel, bar, text, inst, vol=0, pan=3, tune=0, gate=1.0, up=0, move=None):
        """text: one token per step. A note, '.' to go on, '-' to stop. '^'
        before a note is an accent, '~' plays it muted ('mute'), '/' slides
        there from the note before without a new attack. move holds functions
        of the frame: 'level' and 'tone' in steps of 0.75 dB down, 'pan'."""
        slides = []
        for at, length, note, mark in reversed(list(tokens(text))):
            f, n = bar * BAR + at * STEP, midi(note) + up
            if mark == '/':
                slides.insert(0, (f, n))
                tail = length if len(slides) == 1 else tail + length
                continue
            length += tail if slides else 0
            name = 'mute' if mark == '~' else inst
            v = vol - 3 if mark == '^' else vol
            off = f + max(2, int(length * STEP * gate))
            self.notes.setdefault(channel, []).append((f, off, n, name, v + 5 * self.soft // 2, pan, tune, slides, move or {}))
            slides = []

    def psg(self, channel, bar, text, env, late=0, up=0):
        for at, length, note, mark in tokens(text):
            f = bar * BAR + at * STEP + late
            self.notes.setdefault('p%d' % channel, []).append(
                (f, f + length * STEP, midi(note) + up, env))

    def hats(self, bar, text):
        for i, c in enumerate(text.replace(' ', '')):
            if c in NOISE:
                f = bar * BAR + i * STEP
                self.notes.setdefault('p3', []).append((f, f + 99999, 0, c))

    def drum(self, bar, text, channel=0):
        key = dict(K=KICK, S=SNARE, H=HIT, T=TOM1, t=TOM2, k=SOFT, r=RIM, h=HAT, o=OPEN)
        for i, c in enumerate(text.replace(' ', '')):
            if c in key:
                self.pcm.append((bar * BAR + i * STEP, channel, key[c]))

    # -- to XGM

    def frames(self):
        """Per frame: PSG volumes, PSG tones, then FM writes in order as
        (port, register, value) or ('key', value)."""
        out = [([], [], []) for _ in range(self.end)]
        events = []
        for ch, notes in self.notes.items():
            notes.sort(key=lambda n: n[0])
            for i, n in enumerate(notes):
                stop = min(n[1], self.end, notes[i + 1][0] if i + 1 < len(notes) else self.end)
                events.append((n[0], ch, n, stop))
        # First frame of the tune and of the loop: all quiet, all registers
        # written again.
        mute = [('key', k) for k in (0, 1, 2, 4, 5)]
        for start in {0, self.loop}:
            out[start][0].extend((0x9F, 0xBF, 0xDF, 0xFF))
            out[start][1].append(0xE4)          # white noise, high
            out[start][2].extend(mute + [(0, 0x22, 0x09)])
        cache = {}
        for f, ch, n, stop in sorted((e for e in events), key=lambda e: (e[0], str(e[1]))):
            if f == self.loop or (f > self.loop and 'looped' not in cache):
                cache = {'looped': 1}
            if isinstance(ch, str):
                self.psg_note(out, int(ch[1]), n, stop)
            else:
                self.fm_note(out, cache, ch, n, stop)
        return out

    def psg_note(self, out, c, n, stop):
        start, _, note, env = n
        env = (NOISE if c == 3 else PSG)[env]
        if c < 3:
            period = round(3579545 / (32 * hertz(note)))
            out[start][1].extend((0x80 | c << 5 | period & 15, period >> 4))
        last = None
        for i in range(stop - start):
            v = min(15, env[min(i, len(env) - 1)] + self.soft)
            if v != last:
                out[start + i][0].append(0x90 | c << 5 | v)
            last = v
            if i >= len(env) - 1:
                break
        if stop < len(out) and last != 15:
            out[stop][0].insert(0, 0x9F | c << 5)

    @staticmethod
    def fm_note(out, cache, ch, n, stop):
        start, _, note, name, vol, pan, tune, slides, move = n
        level, tone = move.get('level', lambda f: 0), move.get('tone', lambda f: 0)
        side = move.get('pan', lambda f: pan)
        port, c = ch // 3, ch % 3
        key = ch + (ch > 2)
        alg, fb, vib, div, ops = FM[name]
        w = [('key', key)]

        def put(reg, value):
            if cache.get((port, reg)) != value:
                cache[port, reg] = value
                w.append((port, reg, value))

        def loud(i, r, tl, f):
            more = vol + level(f) if i in CARRIERS[alg] else tone(f) if i == 0 else 0
            put(0x40 + r, min(127, max(0, tl + round(more))))

        def moving(f):
            for i, op in enumerate(ops):
                loud(i, (0, 8, 4, 12)[i] + c, op[2], f)
            put(0xB4 + c, side(f) << 6 | vib)
        for i, (dt, mul, tl, ar, d1, d2, sl, rr) in enumerate(ops):
            r = (0, 8, 4, 12)[i] + c
            put(0x30 + r, dt << 4 | mul)
            loud(i, r, tl, start)
            put(0x50 + r, 1 << 6 | ar)
            put(0x60 + r, d1)
            put(0x70 + r, d2)
            put(0x80 + r, sl << 4 | rr)
        put(0xB0 + c, fb << 3 | alg)

        def pitch(note):
            hz = hertz(note + tune) / div
            block = 0
            while block < 7 and hz * 144 * 2 ** (21 - block) / 7670453 >= 1366:
                block += 1
            fnum = round(hz * 144 * 2 ** (21 - block) / 7670453)
            # The high byte waits for the low one, so both are always written.
            return ((port, 0xA4 + c, block << 3 | fnum >> 8), (port, 0xA0 + c, fnum & 255))
        put(0xB4 + c, side(start) << 6 | vib)
        w.extend(pitch(note))
        w.append(('key', 0xF0 | key))
        out[start][2].extend(w)
        for f in range(start + 1, stop):
            w = out[f][2]
            if move:
                moving(f)
            for i, (at, to) in enumerate(slides):
                if at <= f < at + GLIDE:
                    came = slides[i - 1][1] if i else note
                    x = (f - at + 1) / GLIDE
                    w.extend(pitch(came + (to - came) * x * x * (3 - 2 * x)))
        if stop < len(out):
            out[stop][2].insert(0, ('key', key))

    def xgc(self):
        """Music data in the driver's compiled form (SGDK's xgmtool: XGC)."""
        pcm = {}
        for f, c, s in self.pcm:
            # The driver mixes three frames ahead.
            pcm.setdefault(f, []).append((c, s))
            if self.loop <= f < self.loop + 3:
                pcm.setdefault(f + self.end - self.loop, []).append((c, s))
        loop_at, frames = 0, self.frames()
        # Frame f of the notes is output frame f + 3 with the samples of f + 3.
        body = bytearray()
        for i in range(3):
            body += frame([cmd(0x50 | c, [s]) for c, s in pcm.get(i, [])])
        for f, (vol, tone, fm) in enumerate(frames):
            if f == self.loop:
                loop_at = len(body)
            c = []
            for i in range(0, len(vol), 4):
                c.append(cmd(0x18 | len(vol[i:i + 4]) - 1, vol[i:i + 4]))
            for i in range(0, len(tone), 8):
                c.append(cmd(0x10 | len(tone[i:i + 8]) - 1, tone[i:i + 8]))
            i = 0
            while i < len(fm):
                kind, j = fm[i][0], i
                while j < len(fm) and fm[j][0] == kind and j - i < (6 if kind == 'key' else 8):
                    j += 1
                run = fm[i:j]
                if kind == 'key':
                    c.append(cmd(0x40 | j - i - 1, [x[1] for x in run]))
                else:
                    c.append(cmd(0x20 + 16 * kind | j - i - 1, [b for x in run for b in x[1:]]))
                i = j
            c += [cmd(0x50 | ch, [s]) for ch, s in pcm.get(f + 3, [])]
            if f == self.end - 1:
                c.append(bytes([0x7E << 1, loop_at & 255, loop_at >> 8 & 255, loop_at >> 16]))
            body += frame(c)
        return bytes(body)


def cmd(code, data):
    return bytes([code << 1 & 255, *data])


def frame(cmds):
    """A frame starts with its size. Past 250 bytes it goes on in a second
    one that the driver reads at once (command 7D)."""
    out, part = b'', b''
    for c in cmds:
        if len(part) + len(c) > 248:
            out += bytes([len(part) + 2]) + part + bytes([0x7D << 1])
            part = b''
        part += c
    return out + bytes([len(part) + 1]) + part


def tokens(text):
    t = text.replace('|', ' ').split()
    if len(t) % 16:
        raise SystemExit('%d steps: %s' % (len(t), text))
    i = 0
    while i < len(t):
        j = i + 1
        while j < len(t) and t[j] == '.':
            j += 1
        if t[i] not in '.-':
            yield i, j - i, t[i].lstrip('^~/'), t[i][0]
        i = j


# ------------------------------------------------------------- the tunes

BASS, LEFT, RIGHT, LEAD, CHORD = range(5)
FLY, RIFF = LEAD, CHORD             # what the theme does with the last two


def arp(s, bar, chords, env='pluck', order=(0, 2, 1, 3, 2, 1, 3, 0)):
    """Chord tones in 16ths on PSG 0, repeated three steps later on 1."""
    line = []
    for k in chords:
        k = k.split()
        k.append(k[0][:-1] + str(int(k[0][-1]) + 1))
        line += [k[order[i % 8]] for i in range(16)]
    for i in range(0, len(line), 16):
        s.psg(0, bar + i // 16, ' '.join(line[i:i + 16]), env)
    late = ['-'] * 3 + line[:-3]
    for i in range(0, len(late), 16):
        s.psg(1, bar + i // 16, ' '.join(late[i:i + 16]), 'echo')


# The whole tune, one chord a bar. The first half of the theme deals it out
# between left and right, the last part plays it in one piece.
CHORDS = ['d', 'd', 'bb', 'c', 'd', 'g', 'bb', 'a']
TUNE = ('d4 . f4 . a4 . . g4 . . f4 . g4 . a4 . | c5 . . a4 . . g4 . f4 . g4 . d4 . . . |'
        'd4 . f4 . bb4 . . a4 . . f4 . a4 . bb4 . | g4 . . e4 . . c4 . e4 . g4 . a4 . . . |'
        'd5 . . c5 . . a4 . g4 . a4 . c5 . a4 . | bb4 . . g4 . . d4 . g4 . bb4 . d5 . . . |'
        'f5 . . d5 . . bb4 . a4 . bb4 . d5 . c5 . | a4 . . c5 . . e5 . d5 . . c5 a4 . . .')


def deal(steps):
    """TUNE as two scores that take turns every so many steps."""
    t = TUNE.replace('|', ' ').split()
    sides = [], []
    for i, x in enumerate(t):
        turn = i // steps % 2
        sides[turn].append(x)
        sides[1 - turn].append('-' if i % steps == 0 else '.')
    return ' '.join(sides[0]), ' '.join(sides[1])


def theme():
    s = Song(33, 1, 1)

    # A drum pushes the held sounds down for a moment, so the beat stands
    # clear of them.
    def duck(depth, n):
        beats = {f for f, c, d in s.pcm if d in (KICK, SNARE, HIT)}
        return lambda f: next((depth * (n - k) / n for k in range(n) if f - k in beats), 0)

    def wave(f, period, phase=0):
        return (1 - cos(2 * pi * (f / period + phase))) / 2         # 0 to 1

    # Drums first: the ducking follows them.
    beat = ['K... S..K ..K. S...', 'K... S..K .KK. S..S', 'K... S..K ..K. S...', 'K.K. S..K .KK. S.SS']
    drive = ['K... S... K.K. S...', 'K..K S... K.K. S..K', 'K... S... K.K. S...', 'K..K S..K K.K. S.SS']
    hat = ['h.o. h.o. h.o. h.oh', 'h.o. h.oh h.o. hho.']

    def drums(bar, n, kick):
        for i in range(n):
            s.drum(bar + i, kick[i % 4])
            s.drum(bar + i, hat[i % 2] if i % 8 != 7 else 'h.o. h.o. T.T. t.tt', 3)
            s.hats(bar + i, ('c' if i % 8 == 0 else 'h') + 'tht httt ttht hthh')
    s.drum(0, 'K... .... ..K. S.SS')
    s.drum(0, 'H... .... .... ttTT', 3)
    s.hats(0, 'c')
    drums(1, 16, beat)
    for i in range(4):
        s.drum(17 + i, ['K... .... .... ....', 'K... .... ..K. ....'][i % 2])
        s.drum(17 + i, '..h. ..h. ..o. ..h.', 3)
    for i in range(3):
        s.drum(21 + i, 'K... K... K... K...')
        s.drum(21 + i, 'h.o. h.o. h.o. h.o.', 3)
    s.drum(24, 'S.S. S.S. SSSS SSSS')
    s.drum(24, '.... .... T.T. t.tt', 3)
    s.hats(17, 'c')
    drums(25, 8, drive)

    # Bass and riff hit together. A bass note bites for a few frames, then
    # swells and growls in time with the beat while it slides to the next one.
    line = ('d2 . . . . . /f2 . /eb2 . . . d2 . . . | d2 . . . . . /c2 . /d2 . . . . . /ab1 . |'
            'bb1 . . . . . . . /c2 . . . bb1 . . . | c2 . . . . . /e2 . /c2 . . . /a1 . . . |'
            'd2 . . . . . /f2 . /eb2 . . . d2 . . . | g1 . . . . . /bb1 . /c2 . . . g1 . . . |'
            'bb1 . . . . . /d2 . /bb1 . . . /c2 . . . | a1 . . . . . /c2 . /a1 . . . /g1 . /c#2 .')
    riff = ('^d2 . ~d2 ~d2 . . ^f2 . ^eb2 . . . ^d2 . ~d2 . | ^d2 . ~d2 ~d2 . . ^c2 . ^d2 . . . ~d2 ~d2 ^ab1 . |'
            '^bb1 . ~bb1 ~bb1 . . ^bb1 . ^c2 . . . ^bb1 . ~bb1 . | ^c2 . ~c2 ~c2 . . ^e2 . ^c2 . . . ^a1 . . . |'
            '^d2 . ~d2 ~d2 . . ^f2 . ^eb2 . . . ^d2 . ~d2 . | ^g1 . ~g1 ~g1 . . ^bb1 . ^c2 . . . ^g1 . ~g1 . |'
            '^bb1 . ~bb1 ~bb1 . . ^d2 . ^bb1 . . . ^c2 . ~c2 . | ^a1 . ~a1 ~a1 . . ^c2 . ^a1 . . . ^g1 . ^a1 .')
    held = ' | '.join(x + ' .' * 15 for x in ('d2', 'bb1', 'c2', 'a1'))
    low, back = duck(8, 4), duck(16, 7)

    def bass(bar, text, period, deep=24):
        hits = {bar * BAR + at * STEP for at, _, _, mark in tokens(text) if mark != '/'}
        since = lambda f: next((k for k in range(5) if f - k in hits), 5)
        # Shut on the beat, open between two beats.
        swell = lambda f: wave(f - bar * BAR, period, .5)
        s.fm(BASS, bar, text, 'deep', 0, gate=.96, move={
            'level': lambda f: low(f) + (since(f) - 4 if since(f) < 5 else 11 * swell(f)),
            'tone': lambda f: 2 * since(f) - 6 if since(f) < 5 else 3 + deep * swell(f)})
    bass(0, 'd2 . . . . . . . /d1 . . . . . /d2 .', BAR)
    bass(1, line, 4 * STEP)
    bass(9, line, 3 * STEP)
    bass(17, held[:-32] + 'd2' + ' .' * 15, 8 * STEP)
    bass(21, held, 4 * STEP)
    bass(25, line, 2 * STEP, 18)

    # The riff lies dark under the tune, opens up in the build and stands in
    # front once left and right have met.
    bars = riff.split('|')
    for i in range(16):
        s.fm(RIFF, 1 + i, bars[i % 8], 'drive', 12 if i < 4 else 10 if i < 8 else 9, gate=.8,
             move={'level': back, 'tone': lambda f, t=8 if i < 4 else 4: t})
    s.fm(RIFF, 21, held, 'drive', 4, move={
        'level': back, 'tone': lambda f: 26 * (1 - (f / BAR - 21) / 4) + 8 * wave(f, 4 * STEP)})
    s.fm(RIFF, 25, riff, 'drive', 4, gate=.8, move={'level': back, 'tone': lambda f: 1})

    # A quiet chord holds the mood under all of it.
    s.fm(CHORD, 0, 'd3' + ' .' * 15, 'drive', 6, move={'level': back, 'tone': lambda f: 20 * f / BAR})
    soft = duck(8, 9)
    for i, k in enumerate(('d', 'bb', 'c', 'd')):
        s.fm(CHORD, 17 + i, dict(d='d4', bb='bb3', c='c4')[k] + ' .' * 15, 'pad-' if k == 'd' else 'pad+', 9,
             move={'level': soft})
    for i in range(32):
        if not 16 <= i < 20:
            k = CHORDS[i % 8] if i < 16 or i > 23 else ('d', 'bb', 'c', 'a')[i % 4]
            third, fifth = dict(d='f4 a4', bb='d4 f4', c='e4 g4', g='bb3 d4', a='c4 e4')[k].split()
            s.psg(0, 1 + i, third + ' .' * 15, 'hold')
            s.psg(1, 1 + i, fifth + ' .' * 15, 'hold')

    # Left asks, right answers: whole bars, half bars, then beats.
    def pair(bar, steps, first=0, bars=8):
        for ch, name, pan, text in zip((LEFT, RIGHT), ('left', 'right'), (2, 1), deal(steps)):
            t = text.split()[first * 16:(first + bars) * 16]
            s.fm(ch, bar + first, ' '.join(t), name, 3, pan, gate=.9)
    pair(1, 16, 0, 4)
    pair(1, 8, 4, 4)
    pair(9, 4)

    # Something small that flies: every 16th from the next place.
    def flight(bar, n, vol, places=(2, 3, 1, 3)):
        where = lambda f: places[f // STEP % len(places)]
        far = lambda f: 3 * (where(f) == 3)         # both sides are louder
        tones = dict(d='d5 a5 f5 d6', bb='bb4 f5 d5 bb5', c='c5 g5 e5 c6', g='g4 d5 bb4 g5', a='a4 e5 c5 a5')
        for i in range(n):
            t = tones[CHORDS[(bar + i - 1) % 8]].split()
            s.fm(FLY, bar + i, ' '.join(t[(k * 3) % 4] if k % 8 != 5 else '-' for k in range(16)),
                 'glass', vol, move={'pan': where, 'level': far})
    flight(5, 4, 6)
    flight(9, 8, 3)

    # The break: one long note at a time crosses over from side to side, one
    # channel fading out on the left while the other comes up on the right.
    for i, note in enumerate(['a4', 'd5', 'g4', 'f4 . . . . . . . /a4']):
        text = note + ' .' * (16 - len(note.split()))
        for ch, pan, phase in ((LEFT, 2, 0), (RIGHT, 1, .5)):
            s.fm(ch, 17 + i, text, 'wind', 0, pan, .05 * (3 - 2 * pan), .97, move={
                'level': lambda f, p=phase: 34 * wave(f - 17 * BAR, 2 * BAR, p) ** 1.5})
    flight(17, 4, 8, (2, 2, 3, 3, 1, 1, 3, 3))
    # Faster and faster turns, until both meet.
    for i, (steps, a, b) in enumerate(((4, 'd4', 'a4'), (2, 'f4', 'bb4'), (2, 'g4', 'c5'), (1, 'a4', 'd5'))):
        one = ' '.join(a if k // steps % 2 == 0 and k % steps == 0 else '-' if k % steps == 0 else '.' for k in range(16))
        two = ' '.join(b if k // steps % 2 and k % steps == 0 else '-' if k % steps == 0 else '.' for k in range(16))
        s.fm(LEFT, 21 + i, one, 'left', 4 - i, 2)
        s.fm(RIGHT, 21 + i, two, 'right', 4 - i, 1)
    flight(21, 4, 5)

    # Together: both channels in the middle with the whole tune, the bright
    # one an octave up for the second half.
    whole = TUNE.replace('|', ' ').split()
    s.fm(LEFT, 25, ' '.join(whole), 'left', 7, 3, .04, .9)
    s.fm(RIGHT, 25, ' '.join(whole[:64]), 'right', 7, 3, -.04, .9)
    s.fm(RIGHT, 29, ' '.join(whole[64:]), 'right', 9, 3, -.04, .9, up=12)
    flight(25, 8, 3)
    return s


def planning():
    s = Song(32, 0, 1)
    roots = ['d', 'd', 'bb', 'c', 'g', 'd', 'eb', 'a'] * 4
    low = dict(d='d2', bb='bb1', g='g1', a='a1', eb='eb2', c='c2')
    top = dict(d='d4', bb='bb3', g='g3', a='a3', eb='eb4', c='c4')
    full = dict(d='d4 f4 a4', bb='bb3 d4 f4', g='g3 bb3 d4', a='a3 c#4 e4',
                eb='eb4 g4 bb4', c='c4 e4 g4')
    bells = ['- . . . a4 . . . . . f4 . d4 . . .', None, '- . . . d5 . . . . . c5 . bb4 . . .', None,
             '- . . . bb4 . . . . . a4 . g4 . . .', 'a4 . . . . . . . . . . . . . . .',
             '- . . . g4 . . . . . bb4 . eb5 . . .', 'c#5 . . . . . . . e4 . . . . . . .']
    for i, r in enumerate(roots):
        part, x = i // 8, low[r]
        up = x[:-1] + str(int(x[-1]) + 1)
        if i % 8 != 1:
            s.fm(CHORD, i, top[r] + ' .' * 15 + (' |' + ' .' * 16 if i % 8 == 0 else ''),
                 'pad-' if r in 'dg' else 'pad+', 8)
        # The last part starts without bass, so the loop is a real return.
        if part != 3 or i % 8 > 3:
            s.fm(BASS, i, [f'{x} . . {x} - . {x} . - . {x} . - {x} . -',
                           f'{x} . . {x} - . {x} . - . {x} . {up} . {x} .'][i & 1], 'bass', 6, gate=.8)
        s.drum(i, ['k... ..k. k... ....', 'k... ..k. k..k ....'][i & 1])
        if part != 3:
            s.drum(i, '.... r... .... r.' + ('.r' if i % 4 == 3 else '..'), 3)
        s.hats(i, ['t.h. t.h. t.h. t.h.', 't.h. t.h. t.ht t.h.'][i & 1])
        if part in (1, 3) and bells[i % 8]:
            s.fm(LEAD, i, bells[i % 8], 'bell', 0)
        if part == 2:
            s.fm(LEFT, i, f'{x} ~{x} ~{x} - - - ~{x} ~{x} - - ~{x} - ~{x} - - -', 'mute', 12, 2)
            s.fm(RIGHT, i, f'- - - {x} ~{x} - - - {x} - - ~{x} - - ~{x} ~{x}', 'mute', 12, 1)
    arp(s, 16, [full[r] for r in roots[:8]], 'soft', (0, 2, 1, 2, 3, 2, 1, 2))
    return s


# ------------------------------------------------------------------ output


def build():
    return drums(), theme().xgc(), planning().xgc()


def array(name, data, align=''):
    rows = [','.join(map(str, data[i:i + 32])) for i in range(0, len(data), 32)]
    return 'static const u8 %s[%d]%s = {\n%s\n};\n' % (name, len(data), align, ',\n'.join(rows))


if __name__ == '__main__':
    samples, *tunes = build()
    size = ', '.join(str(len(x) >> 8) for x in samples)
    (Path(__file__).resolve().parents[1] / 'src/music.h').write_text(
        '/* Made by tools/gen_music.py at every build. Samples 1 up, one after\n'
        ' * the other, sizes in pages of 256 bytes. */\n' +
        'static const u8 drum_pages[] = { %s };\n' % size +
        array('drums', b''.join(samples), ' __attribute__((aligned(256)))') +
        array('theme', tunes[0]) + array('planning_tune', tunes[1]))
    print('music: samples %d, theme %d, planning %d bytes' %
          (sum(map(len, samples)), *map(len, tunes)))
