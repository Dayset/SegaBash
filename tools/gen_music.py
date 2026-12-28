#!/usr/bin/env python3
"""Writes src/music.h: the two tunes, as data for SGDK's XGM driver.

theme     title, replay and a cleared goal: one bar of intro, then a loop
planning  the same key and tempo with bass, light drums, pads and bells

Everything here was written for SegaBash. The drums are calculated, no
recordings. The driver takes FM channel 6 for samples, so there are five FM
channels, three PSG channels with noise, and sample channels 0 (drums) and
3 (hits). Channels 1 and 2 belong to the impact sounds in main.c.

A step is a 16th of 7 frames, 128.6 beats a minute at 60 Hz. XGM adds
frames on a 50 Hz console, so the tempo is the same there.
"""
from math import exp, pi, sin
from pathlib import Path
from random import Random
import re

STEP = 7
BAR = 16 * STEP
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
    lp, body = Lowpass(.55), Lowpass(.35)
    kick = lambda t, n: sweep(t, 46, 190, 34) * exp(-13 * t) + .35 * n * exp(-260 * t)
    snare = lambda t, n: (.8 * sweep(t, 180, 150, 60) * exp(-20 * t) +
                          .9 * lp(n) * (exp(-11 * t) if t < .15 else .19 * exp(-40 * (t - .15))) +
                          .5 * kick(t, 0))
    # D minor without a third in the bass, falling into tune, plus a drum.
    notes = [(73.4, 1), (110, .8), (146.8, 1), (220, .7), (293.7, .8), (349.2, .7), (587.3, .5)]
    hit = lambda t, n: (body(sum(a * saw(t * (1 + .004 * i) + .012 * exp(-30 * t), f)
                                 for i, (f, a) in enumerate(notes)) + 2 * n * exp(-30 * t)) *
                        exp(-5 * t) + 1.5 * kick(t, 0))
    return [
        sample(.18, kick, 50),
        sample(.20, snare, 46),
        sample(.55, hit, 37),
        sample(.22, lambda t, n: sweep(t, 105, 90, 18) * exp(-12 * t) + .15 * n * exp(-90 * t), 42),
        sample(.26, lambda t, n: sweep(t, 72, 66, 16) * exp(-10 * t) + .15 * n * exp(-90 * t), 44),
        sample(.13, lambda t, n: sweep(t, 48, 90, 40) * exp(-22 * t), 44),
        sample(.05, lambda t, n: (sin(2 * pi * 820 * t) + .6 * sin(2 * pi * 1270 * t) + .5 * n) *
               exp(-90 * t), 28),
    ]


KICK, SNARE, HIT, TOM1, TOM2, SOFT, RIM = range(1, 8)

# ------------------------------------------------------------ instruments
# FM: algorithm, feedback, vibrato depth, octaves and chord divisor, then per
# operator detune, multiple, level, attack, decay, sustain rate, sustain
# level, release. Carriers get the note's volume added to their level.
CARRIERS = {4: (1, 3), 5: (1, 2, 3), 7: (0, 1, 2, 3)}
FM = {
    'bass': (4, 5, 0, 1, [(0, 1, 20, 31, 13, 2, 3, 9), (0, 1, 9, 31, 7, 3, 2, 10),
                          (3, 2, 30, 31, 17, 6, 5, 9), (0, 0, 15, 31, 6, 2, 2, 10)]),
    # Root, fifth and octave with one modulator on the octave.
    # More feedback than 5 turns the modulator into hiss.
    'drive': (5, 5, 0, 2, [(0, 4, 14, 31, 4, 1, 1, 8), (1, 2, 11, 31, 6, 3, 1, 9),
                           (5, 3, 13, 31, 6, 3, 1, 9), (2, 4, 16, 31, 7, 3, 1, 9)]),
    'mute': (5, 5, 0, 2, [(0, 4, 17, 31, 14, 9, 3, 9), (1, 2, 11, 31, 15, 14, 4, 11),
                          (5, 3, 13, 31, 15, 14, 4, 11), (2, 4, 16, 31, 16, 14, 4, 11)]),
    'lead': (4, 5, 4, 1, [(0, 1, 26, 31, 6, 1, 1, 7), (3, 1, 14, 28, 5, 1, 1, 7),
                          (0, 2, 30, 31, 8, 2, 2, 7), (7, 1, 14, 28, 5, 1, 1, 7)]),
    'bell': (4, 2, 2, 1, [(0, 4, 40, 31, 9, 4, 4, 5), (1, 1, 18, 31, 9, 6, 3, 5),
                          (0, 7, 48, 31, 12, 6, 6, 5), (5, 2, 26, 31, 11, 7, 3, 5)]),
    # Whole chords in one channel: minor is 10:12:15, major is 4:5:6.
    'stab-': (7, 5, 0, 10, [(0, 10, 19, 31, 10, 7, 3, 9), (0, 12, 20, 31, 10, 7, 3, 9),
                            (0, 15, 20, 31, 10, 7, 3, 9), (0, 5, 22, 31, 10, 7, 3, 9)]),
    'pad-': (7, 4, 2, 10, [(0, 10, 27, 11, 2, 0, 1, 4), (1, 12, 24, 10, 2, 0, 1, 4),
                           (5, 15, 24, 10, 2, 0, 1, 4), (0, 5, 22, 12, 2, 0, 1, 4)]),
    'pad+': (7, 4, 2, 4, [(0, 4, 27, 11, 2, 0, 1, 4), (1, 5, 24, 10, 2, 0, 1, 4),
                          (5, 6, 24, 10, 2, 0, 1, 4), (0, 2, 22, 12, 2, 0, 1, 4)]),
}
# PSG: attenuation per frame, the last one stays until the note ends.
PSG = {
    'pluck': [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12],
    'echo': [5, 6, 7, 8, 9, 10, 10, 11, 12, 13, 14],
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

    def fm(self, channel, bar, text, inst, vol=0, pan=3, tune=0, gate=1.0, up=0):
        """text: one token per step. A note, '.' to go on, '-' to stop. '^'
        before a note is an accent, '~' plays it muted ('mute')."""
        for at, length, note, mark in tokens(text):
            f, n = bar * BAR + at * STEP, midi(note) + up
            name = 'mute' if mark == '~' else inst
            v = vol - 3 if mark == '^' else vol
            off = f + max(2, int(length * STEP * gate))
            self.notes.setdefault(channel, []).append((f, off, n, name, v + 5 * self.soft // 2, pan, tune))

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
        key = dict(K=KICK, S=SNARE, H=HIT, T=TOM1, t=TOM2, k=SOFT, r=RIM)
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
        start, _, note, name, vol, pan, tune = n
        port, c = ch // 3, ch % 3
        key = ch + (ch > 2)
        alg, fb, vib, div, ops = FM[name]
        w = [('key', key)]

        def put(reg, value):
            if cache.get((port, reg)) != value:
                cache[port, reg] = value
                w.append((port, reg, value))
        for i, (dt, mul, tl, ar, d1, d2, sl, rr) in enumerate(ops):
            r = (0, 8, 4, 12)[i] + c
            put(0x30 + r, dt << 4 | mul)
            put(0x40 + r, min(127, max(0, tl + (vol if i in CARRIERS[alg] else 0))))
            put(0x50 + r, 1 << 6 | ar)
            put(0x60 + r, d1)
            put(0x70 + r, d2)
            put(0x80 + r, sl << 4 | rr)
        put(0xB0 + c, fb << 3 | alg)
        put(0xB4 + c, pan << 6 | vib)
        hz = hertz(note + tune) / div
        block = 0
        while block < 7 and hz * 144 * 2 ** (21 - block) / 7670453 >= 1366:
            block += 1
        fnum = round(hz * 144 * 2 ** (21 - block) / 7670453)
        # The high byte waits for the low one, so both are always written.
        w.extend(((port, 0xA4 + c, block << 3 | fnum >> 8), (port, 0xA0 + c, fnum & 255)))
        w.append(('key', 0xF0 | key))
        out[start][2].extend(w)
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
            yield i, j - i, t[i].lstrip('^~'), t[i][0]
        i = j


# ------------------------------------------------------------- the tunes

BASS, GTR_L, GTR_R, LEAD, CHORD = range(5)


def guitars(s, bar, text, vol=0):
    s.fm(GTR_L, bar, text, 'drive', vol, 2, .06, .92)
    s.fm(GTR_R, bar, text, 'drive', vol, 1, -.06, .92)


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


def theme():
    s = Song(33, 1, 3)          # the impact sounds have to stay on top
    # Bar 0: the hit that also marks a cleared goal, then a drum roll.
    s.drum(0, 'H... .... T.T. tttt', 3)
    s.drum(0, 'K... ..K. S... S.SS')
    s.hats(0, 'c')
    guitars(s, 0, '^d2 . . . . . . . ^eb2 . . . ^c2 . . .')
    s.fm(BASS, 0, 'd2 . . . . . . . eb2 . . . c2 . . .', 'bass')
    s.fm(CHORD, 0, 'd4 . . . . . . . - . . . . . . .', 'stab-', 0)

    riff = ['^d2 ~d2 ~d2 ~d2 ^f2 . ^eb2 . ~d2 ~d2 ^c2 . ^d2 . . ~d2',
            '^d2 ~d2 ~d2 ~d2 ^f2 . ^eb2 . ~d2 ~d2 ^g2 . ^ab2 . ^g2 .',
            '^d2 ~d2 ~d2 ~d2 ^f2 . ^eb2 . ~d2 ~d2 ^c2 . ^d2 . . ~d2',
            '^bb1 . ~bb1 ~bb1 ^c2 . ~c2 ~c2 ^c#2 . . . ^c#2 ~c#2 ~c#2 ~c#2']
    pump = ['d2 d2 - d3 d2 - d2 d2 - d2 d3 - d2 d2 c3 d3',
            'd2 d2 - d3 d2 - d2 d2 - d2 d3 - d2 d2 ab2 g2',
            'd2 d2 - d3 d2 - d2 d2 - d2 d3 - d2 d2 eb3 d3',
            'bb1 bb1 - bb2 c2 - c2 c3 - c#2 c#3 - c#2 c#2 c#3 c#2']
    beat, beat2 = 'K..K S.K. K..K S...', 'K..K S.K. K.K. S.SS'

    def drums(bar, n, fill=True):
        for i in range(n):
            last = i % 4 == 3
            s.drum(bar + i, beat2 if last else beat)
            s.hats(bar + i, 'h.oh h.oh h.oh h.oh' if i else 'c... h.oh h.oh h.oh')
        if fill:
            s.drum(bar + n - 1, '.... .... T.T. t.tt', 3)

    # A, bars 1 to 8: the riff, then arpeggios and chord stabs over it.
    for i in range(8):
        guitars(s, 1 + i, riff[i % 4])
        s.fm(BASS, 1 + i, pump[i % 4], 'bass', gate=.85)
    drums(1, 8)
    s.drum(1, 'H', 3)
    arp(s, 5, ['d4 f4 a4', 'd4 f4 ab4', 'd4 f4 a4', 'c4 eb4 g4'])
    for i in range(4):
        s.fm(CHORD, 5 + i, ['d4 - - d4 - - f4 . - - d4 - - - eb4 .',
                            'd4 - - d4 - - c4 . - - d4 - - - f4 .',
                            'd4 - - d4 - - f4 . - - d4 - - - eb4 .',
                            'c4 - - c4 - - c4 . . - c4 - - - - -'][i], 'stab-', 4)

    # B, bars 9 to 16: the tune over held chords.
    roots = ['d', 'bb', 'g', 'a', 'd', 'bb', 'eb', 'a']
    low = dict(d='d2', bb='bb1', g='g1', a='a1', eb='eb2', c='c2')
    full = dict(d='d4 f4 a4', bb='bb3 d4 f4', g='g3 bb3 d4', a='a3 c#4 e4',
                eb='eb4 g4 bb4', c='c4 e4 g4')
    tune = ['a4 . . . . . f4 . d4 . . . e4 . f4 .',
            'd5 . . . . . c5 . bb4 . . . . . . .',
            'bb4 . . . a4 . g4 . d5 . . . . . bb4 .',
            'c#5 . . . . . e5 . a4 . . . . . . .',
            'f5 . . . . . e5 . d5 . . . a4 . . .',
            'd5 . . c5 . . bb4 . f4 . . . . . . .',
            'eb5 . . . . . d5 . bb4 . . . g4 . . .',
            'a4 . . . c#5 . . . e5 . . . g5 . . .']
    for i, r in enumerate(roots):
        x, up = low[r], low[r][:-1] + str(int(low[r][-1]) + 1)
        guitars(s, 9 + i, f'^{x} . . ~{x} ~{x} . ^{x} . . . ~{x} ~{x} ^{x} . ~{x} ~{x}', 3)
        s.fm(BASS, 9 + i, f'{x} - {x} {x} - {x} {up} - {x} - {x} {x} - {x} {up} {x}', 'bass', gate=.85)
        s.fm(LEAD, 9 + i, tune[i], 'lead', 0)
        s.fm(CHORD, 9 + i, full[r].split()[0] + ' .' * 15, 'pad-' if r in 'dg' else 'pad+', 5)
    arp(s, 9, [full[r] for r in roots], 'soft')
    drums(9, 8)
    s.drum(9, 'H', 3)

    # C, bars 17 to 24: half time, minor stabs, the riff comes back low.
    stabs = ['d4 . - d4 - - d4 - - - f4 . - eb4 . -', 'd4 . - d4 - - d4 - - - c4 . - bb3 . -',
             'd4 . - d4 - - d4 - - - g4 . - d4 . -', 'eb4 . - eb4 - - eb4 - - - f4 . - eb4 . -']
    for i in range(8):
        s.fm(CHORD, 17 + i, stabs[i % 4], 'stab-', 0)
        r = 'd2' if i % 4 < 3 else 'eb2'
        s.fm(BASS, 17 + i, f'{r} . . . . . {r} . - - {r} . c2 . c#2 .', 'bass')
        s.drum(17 + i, ['K... .... S... ..K.', 'K..K .... S... ....'][i % 2])
        s.hats(17 + i, ('c' if i % 4 == 0 else 'h') + '.t. h.t. h.t. h.tt')
        if i >= 4:
            guitars(s, 17 + i, (riff[:3] + ['^eb2 ~eb2 ~eb2 ~eb2 ^bb2 . ^ab2 . ~eb2 ~eb2 ^f2 . ^eb2 . . .'])[i % 4], 2)
    s.drum(17, 'H', 3)
    s.drum(21, 'H', 3)
    s.fm(LEAD, 19, '- . . . . . . . a4 . . . bb4 . a4 . | f4 . . . . . . . . . . . - . . .', 'lead', 5)
    s.drum(24, 'K.K. K.K. SSSS SSSS')
    s.drum(24, '.... T.T. t.t. tttt', 3)

    # D, bars 25 to 32: everything.
    roots = ['d', 'eb', 'c', 'd', 'bb', 'c', 'eb', 'a']
    tune = ['f5 . . . e5 f5 e5 . d5 . . . . . c5 d5',
            'eb5 . . . d5 eb5 g5 . . . f5 . eb5 . d5 .',
            'e5 . . . g5 . . . c5 . . . e5 d5 c5 .',
            'd5 . . . . . a4 . f5 . . . e5 . c#5 .',
            'bb5 . . . a5 bb5 a5 . f5 . . . . . d5 f5',
            'g5 . . . f5 g5 e5 . . . c5 . g5 . bb5 .',
            'bb5 . g5 . eb5 . bb5 . a5 . g5 . f5 . eb5 .',
            'e5 . . . . . c#5 . a5 . . . . . g5 a5']
    for i, r in enumerate(roots):
        x, up = low[r], low[r][:-1] + str(int(low[r][-1]) + 1)
        guitars(s, 25 + i, f'^{x} ~{x} ~{x} ^{x} ~{x} ~{x} ^{x} . ~{x} ~{x} ~{x} ^{x} ~{x} ~{x} ^{x} .', 1)
        s.fm(BASS, 25 + i, f'{x} {x} - {x} {up} - {x} {x} - {x} {x} {up} - {x} {up} {x}', 'bass', gate=.85)
        s.fm(LEAD, 25 + i, tune[i], 'lead', 0)
        s.fm(CHORD, 25 + i, full[r].split()[0] + ' .' * 15, 'pad-' if r == 'd' else 'pad+', 5)
    arp(s, 25, [full[r] for r in roots])
    drums(25, 8)
    s.drum(25, 'H', 3)
    s.drum(29, 'H', 3)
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
            s.fm(GTR_L, i, f'{x} ~{x} ~{x} - - - ~{x} ~{x} - - ~{x} - ~{x} - - -', 'mute', 12, 2)
            s.fm(GTR_R, i, f'- - - {x} ~{x} - - - {x} - - ~{x} - - ~{x} ~{x}', 'mute', 12, 1)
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
