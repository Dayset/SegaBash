#!/usr/bin/env python3
"""Writes src/music.h: the tracks and the planning tune, as data for
SGDK's XGM driver.

theme        track 1, the title: one bar of intro, then a loop of four parts in
             which a tune split between left and right comes together
sewer_funk   track 2: swung funk, three takes with their own solos
night_shift  track 3: slow, five beats a bar, three takes as well
planning     the key and tempo of track 1 with bass, light drums, pads, bells

Everything here was written for SegaBash. The drums are calculated, no
recordings. The driver takes FM channel 6 for samples, so there are five FM
channels, three PSG channels with noise, and sample channels 0 (drums) and
3 (hits). Channels 1 and 2 belong to the impact sounds in main.c.

A step is a 16th, 7 frames unless a song says otherwise: 128.6 beats a minute
at 60 Hz. XGM adds frames on a 50 Hz console, so the tempo is the same there.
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
        # A stick that only brushes the snare, and a ride cymbal.
        sample(.09, lambda t, n: (sweep(t, 185, 60, 50) * .5 + lp(n)) * exp(-34 * t), 40),
        sample(.25, lambda t, n: (metal(t, n) + .5 * sin(2 * pi * 2930 * t)) * (exp(-60 * t) + .35 * exp(-9 * t)), 40),
    ]


KICK, SNARE, HIT, TOM1, TOM2, SOFT, RIM, HAT, OPEN, GHOST, RIDE = range(1, 12)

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
    # Jazz band. Bass strings that snap, a reed, a trumpet with a mute, a
    # vibraphone and an electric piano that plays whole chords: 8:10:12:15 is
    # a major seventh, 5:6:7:9 a half diminished and 4:5:6:7 a dominant one.
    'slap': (4, 5, 0, 1, [(0, 1, 13, 31, 14, 5, 5, 9), (0, 1, 10, 31, 8, 4, 2, 10),
                          (3, 3, 19, 31, 18, 9, 7, 9), (0, 1, 14, 31, 13, 6, 4, 10)]),
    'reed': (4, 5, 0, 1, [(0, 1, 28, 26, 8, 2, 1, 8), (1, 1, 10, 24, 6, 2, 1, 9),
                          (0, 2, 35, 27, 9, 2, 2, 8), (5, 1, 13, 23, 6, 2, 1, 9)]),
    'mute horn': (4, 3, 0, 1, [(0, 5, 31, 27, 10, 2, 2, 8), (0, 1, 12, 23, 6, 2, 1, 9),
                               (2, 1, 22, 26, 8, 2, 2, 8), (6, 3, 21, 22, 7, 2, 2, 9)]),
    'vibe': (4, 1, 0, 1, [(0, 4, 38, 31, 12, 6, 5, 6), (0, 1, 15, 31, 10, 7, 3, 6),
                          (0, 10, 47, 31, 14, 8, 7, 7), (1, 1, 19, 31, 9, 7, 3, 6)]),
    'maj': (7, 4, 0, 8, [(0, 8, 25, 31, 10, 5, 3, 7), (1, 10, 24, 31, 9, 5, 3, 7),
                         (5, 12, 25, 31, 9, 5, 3, 7), (0, 15, 27, 31, 10, 6, 3, 7)]),
    'half': (7, 4, 0, 5, [(0, 5, 25, 31, 10, 5, 3, 7), (1, 6, 24, 31, 9, 5, 3, 7),
                          (5, 7, 25, 31, 9, 5, 3, 7), (0, 9, 27, 31, 10, 6, 3, 7)]),
    'dom': (7, 4, 0, 4, [(0, 4, 25, 31, 10, 5, 3, 7), (1, 5, 24, 31, 9, 5, 3, 7),
                         (5, 6, 25, 31, 9, 5, 3, 7), (0, 7, 27, 31, 10, 6, 3, 7)]),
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


def name(n):
    return ('c', 'c#', 'd', 'eb', 'e', 'f', 'f#', 'g', 'ab', 'a', 'bb', 'b')[n % 12] + str(n // 12 - 1)


def hertz(n):
    return 440 * 2 ** ((n - 69) / 12)


# ------------------------------------------------------------------- song


class Song:
    """Register writes per frame. Only changed registers are kept."""

    def __init__(self, bars, loop_bar, soft=0, steps=16, pair=2 * STEP, late=STEP, every=1, takes=()):
        self.soft = soft            # quieter by this many steps of 2 dB
        # Two steps last pair frames, the second one starts after late: more
        # than half is swing. Moving sounds change every so many frames.
        self.steps, self.pair, self.late, self.every = steps, pair, late, every
        self.bar = steps // 2 * pair
        self.end, self.loop = bars * self.bar, loop_bar * self.bar
        # Bars at which the game can start the tune, besides the first.
        self.takes = [b * self.bar for b in takes]
        self.notes = {}             # channel -> [(frame, order, action)]
        self.pcm = []

    def at(self, bar, step):
        return bar * self.bar + step // 2 * self.pair + step % 2 * self.late

    def duck(self, depth, n):
        """A drum pushes held sounds down for n frames, so the beat stands
        clear of them."""
        beats = {f for f, c, d in self.pcm if d in (KICK, SNARE, HIT)}
        return lambda f: next((depth * (n - k) / n for k in range(n) if f - k in beats), 0)

    def fm(self, channel, bar, text, inst, vol=0, pan=3, tune=0, gate=1.0, up=0, move=None, sing=False):
        """text: one token per step. A note, '.' to go on, '-' to stop. '^'
        before a note is an accent, '~' plays it muted ('mute'), '/' slides
        there from the note before without a new attack, '>' bends up into
        the note, '<' falls off its end, '_' is a ghost note. move holds
        functions of the frame: 'level' and 'tone' in steps of 0.75 dB down,
        'pan'. sing: long notes start to shake after a while."""
        slides = []
        for at, length, note, mark in reversed(list(tokens(text, self.steps))):
            f, n = self.at(bar, at), midi(note) + up
            if mark == '/':
                slides.insert(0, (f, n))
                tail = length if len(slides) == 1 else tail + length
                continue
            length += tail if slides else 0
            name = 'mute' if mark == '~' else inst
            v = vol + {'^': -3, '_': 9}.get(mark, 0)
            off = f + max(2, int((self.at(bar, at + length) - f) * gate))
            how = dict(move or {})
            if sing or mark in '><':
                how['bend'] = bend(mark, sing)
            self.notes.setdefault(channel, []).append((f, off, n, name, v + 5 * self.soft // 2, pan, tune, slides, how))
            slides = []

    def psg(self, channel, bar, text, env, late=0, up=0):
        for at, length, note, mark in tokens(text, self.steps):
            f = self.at(bar, at) + late
            self.notes.setdefault('p%d' % channel, []).append(
                (f, self.at(bar, at + length) + late, midi(note) + up, env))

    def hats(self, bar, text):
        for i, c in enumerate(text.replace(' ', '')):
            if c in NOISE:
                f = self.at(bar, i)
                self.notes.setdefault('p3', []).append((f, f + 99999, 0, c))

    def drum(self, bar, text, channel=0):
        key = dict(K=KICK, S=SNARE, H=HIT, T=TOM1, t=TOM2, k=SOFT, r=RIM, h=HAT, o=OPEN, g=GHOST, R=RIDE)
        for i, c in enumerate(text.replace(' ', '')):
            if c in key:
                self.pcm.append((self.at(bar, i), channel, key[c]))

    # -- to XGM

    def frames(self):
        """Per frame: PSG volumes, PSG tones, then FM writes in order as
        (port, register, value) or ('key', value)."""
        out = [([], [], []) for _ in range(self.end)]
        events = []
        # A take starts with the samples of its first frames, 3 frames early.
        # Nothing else may sound there.
        cuts = [t - 3 for t in self.takes]
        for ch, notes in self.notes.items():
            notes.sort(key=lambda n: n[0])
            for i, n in enumerate(notes):
                stop = min(n[1], self.end, notes[i + 1][0] if i + 1 < len(notes) else self.end,
                           *(c for c in cuts if c > n[0]))
                events.append((n[0], ch, n, stop))
        # First frame of the tune, of a take and of the loop: all quiet, all registers
        # written again.
        mute = [('key', k) for k in (0, 1, 2, 4, 5)]
        fresh = sorted({0, self.loop, *self.takes})
        for start in fresh:
            out[start][0].extend((0x9F, 0xBF, 0xDF, 0xFF))
            out[start][1].append(0xE4)          # white noise, high
            out[start][2].extend(mute + [(0, 0x22, 0x09)])
        cache = {}
        for f, ch, n, stop in sorted((e for e in events), key=lambda e: (e[0], str(e[1]))):
            if f in fresh:
                cache = {}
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

    def fm_note(self, out, cache, ch, n, stop):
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
        w.extend(pitch(note + (move['bend'](0, stop - start) if 'bend' in move else 0)))
        w.append(('key', 0xF0 | key))
        out[start][2].extend(w)
        lean, was = move.get('bend'), None
        for f in range(start + self.every, stop, self.every):
            w = out[f][2]
            if move:
                moving(f)
            if lean:
                now = note
                for at, to in slides:
                    x = min(1, max(0, (f - at + 1) / GLIDE))
                    now += (to - now) * x * x * (3 - 2 * x)
                now = pitch(now + lean(f - start, stop - start))
                if now != was:
                    w.extend(now)
                was = now
                continue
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
        loop_at, frames, self.starts = 0, self.frames(), [0]
        # Frame f of the notes is output frame f + 3 with the samples of f + 3.
        body = bytearray()
        for i in range(3):
            body += frame([cmd(0x50 | c, [s]) for c, s in pcm.get(i, [])])
        for f, (vol, tone, fm) in enumerate(frames):
            if f == self.loop:
                loop_at = len(body)
            if f + 3 in self.takes:
                self.starts.append(len(body))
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


def bend(mark, sing):
    def lean(k, n):
        b = -2 * max(0, 1 - k / 7) ** 2 if mark == '>' else 0
        if mark == '<' and k > n - 12:
            b -= 5 * ((k - n + 12) / 12) ** 2
        if sing and k > 16:
            b += .25 * min(1, (k - 16) / 12) * sin(2 * pi * k * 5.6 / 60)
        return b
    return lean


def tokens(text, steps=16):
    t = text.replace('|', ' ').split()
    if len(t) % steps:
        raise SystemExit('%d steps: %s' % (len(t), text))
    i = 0
    while i < len(t):
        j = i + 1
        while j < len(t) and t[j] == '.':
            j += 1
        if t[i] not in '.-':
            yield i, j - i, t[i].lstrip('^~/><_'), t[i][0]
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


def wave(f, period, phase=0):
    return (1 - cos(2 * pi * (f / period + phase))) / 2             # 0 to 1


def theme():
    s = Song(33, 1, 1)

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
    low, back = s.duck(8, 4), s.duck(16, 7)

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
    soft = s.duck(8, 9)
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


# ----------------------------------------------------------- jazz tracks

# A chord: bass note, its third, fifth and seventh in semitones, then the
# electric piano's voice and lowest note, which leaves the bass note out.
JAZZ = {
    'Dm9': ('d', 3, 7, 10, 'maj', 'f'), 'Eb9': ('eb', 4, 7, 10, 'half', 'g'),
    'Fm9': ('f', 3, 7, 10, 'maj', 'ab'), 'BbM': ('bb', 4, 7, 11, 'maj', 'bb'),
    'DbM': ('c#', 4, 7, 11, 'maj', 'c#'), 'Em7b5': ('e', 3, 6, 10, 'half', 'e'),
    'A7': ('a', 4, 8, 10, 'dom', 'eb'), 'Gm9': ('g', 3, 7, 10, 'maj', 'bb'),
    'C9': ('c', 4, 7, 10, 'half', 'e'), 'FM': ('f', 4, 7, 11, 'maj', 'f'),
    'B7': ('b', 4, 8, 10, 'dom', 'f'), 'Bbm9': ('bb', 3, 7, 10, 'maj', 'c#'),
    'Cm9': ('c', 3, 7, 10, 'maj', 'eb'), 'BM': ('b', 4, 7, 11, 'maj', 'b'),
    'F#m9': ('f#', 3, 7, 10, 'maj', 'a'), 'D7': ('d', 4, 8, 10, 'dom', 'ab'),
    'Abm9': ('ab', 3, 7, 10, 'maj', 'b'), 'G7': ('g', 4, 8, 10, 'dom', 'c#'),
}


def low(note, base):
    """The lowest pitch from base up that has this name."""
    return base + (midi(note + '1') - base) % 12


def notes_of(chord):
    root, a, b, c, _, base = JAZZ[chord]
    kind = dict(maj=(0, 4, 7, 11), half=(0, 3, 6, 10), dom=(0, 4, 7, 10))[JAZZ[chord][4]]
    return {(low(root, 24) + x) % 12 for x in (0, a, b, c)} | {(low(base, 24) + x) % 12 for x in kind}


class Band(Song):
    """A song that is written as chords and patterns, one of each per bar."""

    def line(self, pattern, chord, after, base=28):
        """Bass pattern: R root, T third, F fifth, S seventh below the root,
        O octave, X one semitone from the next bar's root."""
        root, third, fifth, seventh = JAZZ[chord][:4]
        root, to = low(root, base), low(JAZZ[after][0], base)
        if abs(to - 12 - root) < abs(to - root) and to - 12 >= base - 2:
            to -= 12
        put = dict(R=root, T=root + third, F=root + fifth, S=root + seventh - 12, O=root + 12,
                   X=to + (1 if to < root else -1))
        return ' '.join(x[:-1] + name(put[x[-1]]) if x[-1] in put else x for x in pattern.split())

    def bass(self, bar, chords, patterns, inst, vol, channel=0, **how):
        for i, c in enumerate(chords):
            self.fm(channel, bar + i, self.line(patterns[i % len(patterns)], c, chords[(i + 1) % len(chords)]),
                    inst, vol, **how)

    def piano(self, bar, chords, rhythms, vol, places=(2, 3, 1, 3)):
        """Chords on the electric piano, each one from the next place."""
        n = 0
        for i, c in enumerate(chords):
            for at, length, _, mark in tokens(rhythms[i % len(rhythms)].replace('x', 'c1'), self.steps):
                voice, base = JAZZ[c][4:]
                text = ['.'] * self.steps
                text[0] = '-'
                text[at] = name(low(base, 53))
                if at + length < self.steps:
                    text[at + length] = '-'
                self.fm(CHORD, bar + i, ' '.join(text), voice, vol + 3 * (places[n % len(places)] == 3),
                        places[n % len(places)], move={'level': self.back})
                n += 1

    def vibes(self, bar, chords, vol, every=3, places=(2, 3, 1, 3)):
        """Chord notes that fly from side to side in their own metre."""
        for i, c in enumerate(chords):
            up = sorted(n for n in range(74, 91) if n % 12 in notes_of(c))
            for k in range(0, self.steps, every):
                n = (i * self.steps + k) // every
                text = ['.'] * self.steps
                text[0], text[k] = '-' if k else '.', name(up[(n * 3 + n // 4) % len(up)])
                self.fm(CHORD, bar + i, ' '.join(text), 'vibe', vol + 3 * (places[n % len(places)] == 3), places[n % len(places)])

    def late_line(self, text, steps):
        t = text.replace('|', ' ').split()
        return ' '.join(['-'] * steps + t[:-steps])

    def under(self, text, chords):
        """A second voice: the next chord note at least a third below."""
        out = []
        for i, x in enumerate(text.replace('|', ' ').split()):
            if x not in '.-':
                n = midi(x.lstrip('^~/><_')) - 3
                while n % 12 not in notes_of(chords[i // self.steps]):
                    n -= 1
                x = x[:len(x) - len(x.lstrip('^~/><_'))] + name(n)
            out.append(x)
        return ' '.join(out)


def sewer_funk():
    """Track 2: swung funk in D minor. Three takes of 17 bars: a break, eight
    bars in which the same calls on the left get other answers on the right,
    eight bars of solo. The game starts with another take each time."""
    s = Band(51, 0, 1, pair=16, late=10, every=2, takes=(17, 34))
    head = 'Dm9 Dm9 Dm9 Fm9 BbM DbM Em7b5 A7'.split()
    solo = 'Gm9 C9 FM B7 Bbm9 Eb9 Em7b5 A7'.split()
    calls = ['- . d5 . . c5 . a4 . ab4 g4 . f4 . . -', '- . d5 . . c5 . a4 . ab4 g4 . >b4 . . .',
             '- . e5 . . d5 . c5 . bb4 a4 . f4 . . -', '- . bb4 . . a4 . g4 . e5 . . <d5 . . .']
    answers = [
        ['- . . a4 c5 . d5 . >f5 . eb5 . db5 . bb4 .', '- . c5 eb5 . f5 . g5 . . ab5 g5 . eb5 . .',
         '- . ab4 . c5 . . f5 . eb5 . c5 ab4 . g4 .', '- a4 bb4 c#5 . eb5 . f5 . . g5 f5 eb5 c#5 bb4 .'],
        ['- . >a5 . . . g5 f5 . . db5 . f5 g5 . .', '- ab4 c5 eb5 g5 . . eb5 . c5 . ab4 . >bb4 . .',
         'c5 . . ab4 . f5 . . >g5 . . . f5 eb5 c5 .', '- . c5 bb4 a4 . g4 . bb4 . c#5 . >eb5 . f5 .'],
        ['d5 . f5 e5 . c5 . a4 . bb4 db5 . eb5 . g5 .', '>g5 . . . . f5 eb5 . c5 . . g4 ab4 . c5 .',
         '- . f5 . f5 . ab5 . . g5 . f5 . c5 . .', 'bb4 . c#5 . eb5 . . f5 . g5 . bb5 . <a5 . .']]
    solos = [
        '- . d4 g4 . bb4 . d5 . . f5 . >a5 . . . | - . g5 . e5 . . d5 bb4 . . c5 . . - . |'
        '- a4 c5 e5 . g5 . . e5 . c5 . b4 c5 a4 . | - . eb5 . . d5 c5 . a4 . f4 . >ab4 . a4 . |'
        '>c5 . . . . . ab4 . db5 . f5 . . eb5 . . | - db5 . bb4 . g4 . a4 bb4 . db5 . . f5 . . |'
        '- . e5 . d5 . bb4 . . g4 . bb4 d5 . . . | >eb5 . . . c#5 . c5 . bb4 . g4 . f4 . e4 .',
        '- g4 bb4 d5 . . f5 . d5 . a5 . . g5 . . | - . bb5 . . a5 g5 . e5 . . . c5 d5 . . |'
        'e5 . . c5 . . a4 . . g4 a4 c5 . e5 . . | f5 . eb5 . . . c5 . a4 . . . <eb5 . . . |'
        '- f4 ab4 c5 . eb5 . f5 . . . ab5 . f5 . . | - . g5 . f5 . db5 . . bb4 . a4 . g4 . . |'
        'bb4 . . d5 . . e5 . . g5 . . bb5 . . . | a5 . g5 f5 . eb5 . c#5 . . bb4 . a4 . g4 .',
        '>d5 . . . . bb4 . d5 . f5 . . a5 . . . | >g5 . . . . e5 . d5 . bb4 . . c5 . . . |'
        '>c5 . . . . a4 . c5 . e5 . . g5 . . . | >f5 . . . . eb5 . c5 . a4 . . b4 . . . |'
        '>db5 . . f5 . . ab5 . . f5 . . c6 . . . | >bb5 . . g5 . . f5 . . db5 . . a4 . . . |'
        '- . d5 e5 . g5 . bb5 . g5 . e5 . d5 bb4 . | c#5 . eb5 . f5 . g5 . <a5 . . . - . . .']
    pickups = ['- . . . . . . . d5 f5 . g5 ab5 g5 f5 .', '- . . . f5 . e5 eb5 d5 . a4 . ab4 g4 . .',
               '- . . . d4 . f4 . g4 . ab4 . a4 . c5 .']
    funk = ['K..g Sg.K .gK. S..g', 'K.Kg S..g .gK. S.gg', 'K..g Sg.K .gK. S.Kg', 'K.Kg S..K .gKg S.SS']
    walk = ['K... S.gg ..K. S..g', 'K..K S..g ..Kg S.g.']
    rock = ['K..K S.g. .KK. S..g', 'K.K. S..K .KK. S.gS']
    for take in range(3):
        b = 17 * take
        s.drum(b, ['K... .... ..g. S.gS', 'K... ..S. .... S.SS', 'K... .... K.K. S.SS'][take])
        s.drum(b, ['H... .... .... T.tt', 'H... .... T.t. ....', 'H... .... .... ttTT'][take], 3)
        s.hats(b, 'c')
        for i in range(16):
            kit = rock if take == 2 else walk if take and i > 7 else funk
            s.drum(b + 1 + i, kit[i % len(kit)] if i % 8 != 7 else 'K..g S..K S.gS S.SS')
            ride = take == 1 and i > 7 or take == 2 and i > 7
            s.drum(b + 1 + i, 'R... R..R R... R..R' if ride else 'h.ho h.hh h.ho h.hh' if i % 8 != 7 else 'h.ho T.t. T.Tt ....', 3)
            s.hats(b + 1 + i, ('c' if i % 8 == 0 else 't') + 'tht thtt tthh thth')
    grip, s.back = s.duck(6, 4), s.duck(10, 6)
    slap = ['R . . ^O . _R . S . R . . F . S X', 'R . _R . ^O . . S R . . ^O . F X .',
            'R . . ^O . _R R . . S . R . ^O . X', 'R . F . ^O . S . R . _R . ^S . X .']
    walking = ['R . T . F . S . O . F . T . X .', 'R . _R T . F . O . S . F . T X .']
    growl = ['R . . _R . . /S . R . . . /F . X .', 'R . . _R . R . . /T . . . R . X .']
    hold = {'level': grip}
    for take in range(3):
        b = 17 * take
        s.fm(BASS, b, ['d2 . . . . . . . . . d2 . ^d3 . c2 c#2', 'd2 . . . . . . ^c3 . a1 . ab1 . g1 . c#2',
                       'd2 . . . . . . . /d1 . . . . . /c#2 .'][take], 'slap' if take < 2 else 'deep', 0, move=hold)
        # The bite and the pulse of the first track in the third take.
        grow = {'level': grip, 'tone': lambda f: 2 + 18 * wave(f, 2 * s.pair, .5)}
        s.bass(b + 1, head, slap if take < 2 else growl, 'slap' if take < 2 else 'deep', 1, gate=.9, move=hold if take < 2 else grow)
        s.bass(b + 9, solo, (slap, walking, growl)[take], 'slap' if take < 2 else 'deep', 1, gate=.9, move=hold if take < 2 else grow)
        # Calls from the left, answers from the right.
        s.fm(LEFT if take == 1 else RIGHT, b, pickups[take], 'reed' if take == 1 else 'mute horn', 2, 3, sing=True)
        for i in range(4):
            s.fm(LEFT, b + 1 + 2 * i, calls[i], 'reed', 2, 2, gate=.92, sing=True)
            s.fm(RIGHT, b + 2 + 2 * i, answers[take][i], 'mute horn', 0, 1, gate=.92, sing=True)
        if take != 1:
            s.piano(b + 1, head, ['- . . x - . x . . - . x - . . .', '- . . x - . . . x - . x . - . .'], 0)
        else:
            s.vibes(b + 1, head, 4)
        bars = solos[take].split('|')
        if take == 0:
            # One voice wanders, its echo comes from the other side.
            for i, pan in enumerate((3, 2, 3, 1, 3, 2, 1, 3)):
                s.fm(LEFT, b + 9 + i, bars[i], 'reed', 3 if pan < 3 else 6, pan, gate=.92, sing=True)
            for i, bar in enumerate(s.late_line(solos[0], 3).split()[x:x + 16] for x in range(0, 128, 16)):
                pan = (3, 1, 3, 2, 3, 1, 2, 3)[i]
                s.fm(RIGHT, b + 9 + i, ' '.join(bar), 'reed', 13, pan, gate=.6)
            s.vibes(b + 9, solo, 6)
        elif take == 1:
            # Two voices trade bars, a small echo between them.
            for i, bar in enumerate(bars):
                s.fm((LEFT, RIGHT)[i % 2], b + 9 + i, bar, ('reed', 'mute horn')[i % 2], 1, 2 - i % 2, gate=.92, sing=True)
            s.psg(0, b + 9, s.late_line(solos[1], 3), 'echo')
            s.piano(b + 9, solo, ['x . . . . . x . . . . . . . x .', '- . . x . . . . . . x . . . . .'], 1)
        else:
            # Both together in the middle, over a low riff.
            s.fm(LEFT, b + 9, solos[2], 'reed', 6, 3, .04, gate=.92, sing=True)
            s.fm(RIGHT, b + 9, s.under(solos[2], solo), 'mute horn', 5, 3, -.04, gate=.92, sing=True)
            s.bass(b + 9, solo, ['^R . ~R ~R . . ^S . ^R . . . ~R ~R ^X .', '^R . ~R ~R . ^R . . ^S . ~S ~S . . ^X .'],
                   'drive', 5, RIFF, gate=.8, move={'level': s.duck(16, 7)})
        for i, c in enumerate(head if take != 1 else []):
            for ch, tone in ((0, 1), (1, 3)):
                s.psg(ch, b + 1 + i, name(low(JAZZ[c][0], 48) + JAZZ[c][tone]) + ' .' * 15, 'hold')
    return s


def night_shift():
    """Track 3: slow, five beats a bar, in C minor. Three takes of nine bars:
    a gong, four bars of question and answer, four bars of solo."""
    s = Band(27, 0, 1, steps=20, pair=22, late=13, every=2, takes=(9, 18))
    chords = 'Cm9 BM Cm9 F#m9 Fm9 D7 Abm9 G7'.split()
    left = [
        ['- . . g4 . bb4 . . >d5 . . . . . c5 . eb5 . . .', None,
         '- . . g4 . bb4 . . >d5 . . . f5 . eb5 . . b4 . c5', None,
         '>c5 . . . . . ab4 . . g4 . . eb5 . . . . c5 . .', None,
         '- . eb4 . f#4 . bb4 . . eb5 . . . . db5 . bb4 . . .', None],
        ['d5 . . . . . . . /eb5 . . . . . /g4 . . . . .', '- ' + '. ' * 19,
         'c5 . . . . . /d5 . . . . . . . /bb4 . . . . .', '- ' + '. ' * 19,
         'ab4 . . . . . . . /c5 . . . . . /g5 . . . . .', '- ' + '. ' * 19,
         'eb5 . . . . . /db5 . . . . . /bb4 . . . . . . .', None],
        ['>eb5 . . . d5 . . . bb4 . . g4 . . . a4 . bb4 . .', '>bb4 . . . . . eb5 . . . f5 . . . f#5 . . . . .',
         '>g5 . . . eb5 . . . d5 . . bb4 . . . c5 . a4 . .', '>ab4 . . . . . c#5 . . . e5 . . . ab5 . . . . .',
         '>g5 . . f5 . . eb5 . . c5 . . ab4 . . . . . . .', '- f4 . ab4 . c5 . eb5 . . f5 . . f#5 . . . . . .',
         '>eb5 . . db5 . . bb4 . . f#4 . . eb4 . . . . . . .', '- g4 . b4 . db5 . eb5 . f5 . ab5 . . <g5 . . . . .']]
    right = [
        [None, '- . >eb5 . . . . c#5 . bb4 . . f#4 . . f4 . . . .',
         None, '- e5 . . c#5 . . . a4 . . ab4 . . . b4 . a4 . .',
         None, '- . f5 . eb5 . . c5 . . ab4 . bb4 . . . f#4 . . .',
         None, '>f5 . . . eb5 . . db5 . . b4 . . ab4 . . <g4 . . .'],
        [None, '- . . . . . >bb5 . . . f#5 . f5 . . . eb5 . . .',
         None, '- . . . . . ab5 . e5 . . . c#5 . b4 . a4 . . .',
         None, '- . . f5 . f#5 . . . c5 . . . eb5 . . . bb4 . .',
         None, '- ab5 . f5 . db5 . b4 . . . bb4 . ab4 . <f4 . . . .']]
    for take in range(3):
        b = 9 * take
        s.drum(b, 'K... .... ...g ..T. tt..')
        s.drum(b, ['...', 'T..', 't..'][take] + '. .... .... t... .TtT', 3)
        s.hats(b, 'c')
        for i in range(8):
            s.drum(b + 1 + i, [['K... ..g. S..g K.K. S.g.', 'K... ..gg S... K..K S..g'],
                               ['K... ..g. ..Kg .... S.g.', 'K..K ..g. .... K... S.gg'],
                               ['K..K S.g. ..K. S..g K.S.', 'K.K. S..K ..Kg S... S.gS']][take][i % 2])
            s.drum(b + 1 + i, 'R... R..R R... R..R R...' if i % 4 != 3 else 'R... R..R R... T..t .t.T', 3)
            s.hats(b + 1 + i, 't.h. t.h. t.h. t.h. t.hh')
    grip, s.back = s.duck(6, 4), s.duck(8, 6)
    ground = ['R . . . . . F . /S . . . R . . _R . . X .', 'R . . _R . . /O . . . S . . . F . . . X .',
              'R . . . . . /T . . . F . . _F R . . . X .', 'R . . . /S . . . R . . . . _R /O . . . X .']
    for take in range(3):
        b = 9 * take
        # The first operator opens and shuts twice a beat: a slow growl.
        pulse = {'level': lambda f: grip(f) + 6 * wave(f, 2 * s.pair, .5),
                 'tone': lambda f, t=take: 6 + (12 + 5 * t) * wave(f, 2 * s.pair, .5)}
        s.fm(BASS, b, 'c2 . . . . . . . /c1 . . . . . . . /b1 . . .', 'deep', 0, move={'level': grip, 'tone': lambda f, b=b: 18 * (f / s.bar - b)})
        s.bass(b + 1, chords, ground, 'deep', 2, gate=.95, move=pulse)
        s.fm(RIFF, b, 'c2 . . . . . /c#2 . . . . . /c2 . . . . . . .', 'drive', 4, move={
            'level': s.back, 'tone': lambda f, b=b: 24 * (f / s.bar - b)})
        # Take two: a thin wavering voice that never lands, left of the horn.
        a, c = left[take], (right + [None])[take]
        for i in range(8):
            if a[i]:
                if take == 1:
                    drift = {'pan': lambda f: (2, 2, 3, 3, 1, 3)[f // (2 * s.pair) % 6]}
                    s.fm(LEFT, b + 1 + i, a[i], 'wind', -1, 2, gate=.97, sing=True, move=drift)
                else:
                    s.fm(LEFT, b + 1 + i, a[i], 'mute horn', -1 if take == 0 else 2, 2 if take == 0 else 3, .03, .94, sing=True)
            if take == 2:
                s.fm(RIGHT, b + 1 + i, s.under(a[i], [chords[i]]), 'reed', 7, 3, -.03, .94, sing=True)
            elif c[i]:
                s.fm(RIGHT, b + 1 + i, c[i], 'reed' if take == 0 else 'mute horn', 2 if take == 0 else -1, 1, 0, .94, sing=True)
        if take == 0:
            s.piano(b + 1, chords, ['- . . . . . x . . . . . . x . . . . . .', '- . . . x . . . . . . . x . . . . . . .'], -1, (2, 1))
        elif take == 1:
            s.vibes(b + 1, chords, 3, 3, (2, 3, 1, 3, 2))
        else:
            s.bass(b + 1, chords, ['^R . . ~R . . ^S . . . ^R . ~R . . . ^X . . .', '^R . . ~R . ~R ^R . . . /F . . . /R . . . ^X .'],
                   'drive', 5, RIFF, gate=.85, move={'level': s.duck(16, 7)})
        for i, c in enumerate(chords):
            for ch, tone in ((0, 1), (1, 3)):
                s.psg(ch, b + 1 + i, name(low(JAZZ[c][0], 48) + JAZZ[c][tone]) + ' .' * 19, 'hold')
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


# Track 1 plays on the title. One more track is one more function here.
TRACKS = theme, sewer_funk, night_shift


def build():
    songs = [song() for song in (*TRACKS, planning)]
    return drums(), [(s.xgc(), s.starts) for s in songs]


def array(name, data, align=''):
    rows = [','.join(map(str, data[i:i + 32])) for i in range(0, len(data), 32)]
    return 'static const u8 %s[%d]%s = {\n%s\n};\n' % (name, len(data), align, ',\n'.join(rows))


if __name__ == '__main__':
    samples, tunes = build()
    size = ', '.join(str(len(x) >> 8) for x in samples)
    names = ['track_%d' % (i + 1) for i in range(len(TRACKS))] + ['planning_tune']
    # Three places to start each track from.
    rows = ['    { %s, { %s } },' % (n, ', '.join(str((3 * at)[i]) for i in range(3)))
            for n, (_, at) in zip(names, tunes[:-1])]
    (Path(__file__).resolve().parents[1] / 'src/music.h').write_text(
        '/* Made by tools/gen_music.py at every build. Samples 1 up, one after\n'
        ' * the other, sizes in pages of 256 bytes. */\n' +
        'static const u8 drum_pages[] = { %s };\n' % size +
        array('drums', b''.join(samples), ' __attribute__((aligned(256)))') +
        ''.join(array(n, data) for n, (data, _) in zip(names, tunes)) +
        'static const struct { const u8 *data; u32 start[3]; } tracks[] = {\n%s\n};\n' % '\n'.join(rows))
    print('music: samples %d, %s bytes' % (sum(map(len, samples)), ', '.join(
        '%s %d' % (n, len(data)) for n, (data, _) in zip(names, tunes))))
