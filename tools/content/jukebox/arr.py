# Juke Box music: the arranger every carol uses (one place, no copies per song). A carol is its melody, its chords
# (per bar; two in a bar split it in halves), its bar length, a style and a key; the arranger plays it several times,
# a different lead and accompaniment each time, the last time fullest, with an intro and an ending.
#   styles: 'march' (2 or 4 beats: bass root/fifth, piano off-beats, plucked strings),
#           'waltz' (3 beats: bass on 1, chords on 2 and 3),
#           'lullaby' (6/8 written as 3 quarter-beats: harp arpeggios, held strings),
#           'hymn' (slow 4: held string chords, piano broken chords, bass held)
import random
from song import Song, chord, midi, NOTE

# where each instrument plays cleanly (MIDI); a line outside is moved by octaves into it
RANGE = {'flute': (62, 93), 'clarinet': (52, 86), 'oboe': (60, 86), 'violins': (57, 93), 'trumpet': (55, 82),
         'horn': (41, 64), 'trombone': (40, 65), 'cellos': (36, 67), 'violas': (48, 79), 'glock': (79, 105),
         'harp': (36, 96), 'piano': (28, 88), 'bass': (28, 55), 'vln_pizz': (55, 86), 'tuba': (29, 50)}


def fit(inst, notes):
    """Moves a whole line by octaves into the instrument's range (as a player would)."""
    ps = [midi(n) for n, _ in notes if n != 'r' and not isinstance(n, (list, tuple))]
    if not ps: return 0
    lo, hi = RANGE[inst]
    k = 0
    while min(ps) + k < lo: k += 12
    while max(ps) + k > hi and min(ps) + k - 12 >= lo - 2: k -= 12
    return k


def bar_lengths(beats, nbars):
    """Each bar's length in beats: `beats` is one number for every bar, or (2026-12-12, a song that changes metre, as
    Here We Come A-wassailing's 6/8 verse and 4/4 refrain) a list with each bar's own."""
    if isinstance(beats, (list, tuple)):
        assert len(beats) == nbars, f'{len(beats)} bar lengths for {nbars} bars'
        return list(beats)
    return [beats] * nbars


def bar_chords(chords, beats):
    """Each bar's chords as (start beat in the bar, length, symbol)."""
    out = []
    for c, blen in zip(chords, bar_lengths(beats, len(chords))):
        parts = c.split()
        n = len(parts); d = blen / n
        out.append([(i * d, d, p) for i, p in enumerate(parts)])
    return out


def voicing(r, iv, near=62, n=3):
    """A close chord voicing (n notes) whose middle is near `near`."""
    best = None
    for base in range(near - 14, near + 2):
        tones = sorted({base + ((r + i - base) % 12) for i in iv})
        tones = [t for t in tones][:n]
        score = abs(sum(tones) / len(tones) - near)
        if best is None or score < best[0]: best = (score, tones)
    return best[1]


def harmony_below(p, r, iv):
    """The chord tone nearest below the melody note (at least a minor third under it): a second voice."""
    cands = [q for q in range(p - 9, p - 2) if (q - r) % 12 in [i % 12 for i in iv]]
    return max(cands) if cands else p - 5


class Carol:
    def __init__(self, title, bpm, beats, melody, chords, style, key=0, verses=3, swing=0.0, lift=0, pickup=0.0):
        self.title, self.bpm, self.beats, self.melody, self.chords, self.style = title, bpm, beats, melody, chords, style
        self.key, self.verses, self.swing, self.lift, self.pickup = key, verses, swing, lift, pickup

    def arrange(self, seed=1):
        random.seed(seed)
        S = Song(self.bpm, swing=self.swing)
        bars = bar_chords(self.chords, self.beats)
        nbars = len(bars)
        self.lens = bar_lengths(self.beats, nbars)
        total = sum(self.lens)
        length = sum(d for _, d in self.melody)
        assert abs(length - total) < 1e-6, f'{self.title}: melody {length} beats, chords {nbars} bars, {total} beats'
        t = 0.0
        # intro: the last 4 bars' chords, the accompaniment alone with a soft lead fragment
        intro_bars = bars[-4:]
        self.accompany(S, t, intro_bars, 'intro', self.key, self.lens[-4:])
        t += sum(self.lens[-4:])
        plan = self.plan()
        for v, (lead, color) in enumerate(plan):
            k = self.key + (self.lift if v == len(plan) - 1 else 0)
            self.accompany(S, t, bars, color, k, self.lens)
            self.lead(S, t, lead, color, k, bars)
            t += total
        self.ending(S, t, bars[-1][-1][2], self.key + self.lift)
        return S

    def plan(self):
        """(lead instrument(s), colour) for each time through: softer first, fullest last."""
        base = {'lullaby': [('flute', 'soft'), ('violins', 'warm'), ('clarinet', 'soft'), ('violins+horn', 'full')],
                'hymn': [('clarinet', 'soft'), ('violins', 'warm'), ('oboe', 'soft'), ('violins+flute', 'full')],
                'waltz': [('flute', 'soft'), ('violins', 'warm'), ('clarinet', 'soft'), ('violins+flute', 'full')],
                'march': [('flute', 'soft'), ('oboe', 'warm'), ('clarinet', 'soft'), ('violins+flute', 'full')]}[self.style]
        # (owner 2026-12-11 17:54 "yeah I would remove trumpet, its just too harsh": no trumpet in any carol; the oboe
        # leads where it did, the full last time is the violins with the flute)
        if self.verses <= len(base) - 1: base = base[:self.verses - 1] + [base[-1]]
        return base[:self.verses]

    def lead(self, S, t, lead, color, k, bars):
        names = lead.split('+')
        for i, inst in enumerate(names):
            sh = fit(inst, self.melody) + k
            vel = 92 if i == 0 else 72
            S.line(inst, t, self.melody, vel, sh, legato=1.03 if inst in ('violins', 'flute', 'clarinet', 'oboe', 'horn') else 1.0)
        # a second voice under the lead in the warm and full times (the chord tone below each melody note)
        if color in ('warm', 'full'):
            second = {'warm': 'clarinet' if names[0] != 'clarinet' else 'flute', 'full': 'horn'}[color]
            beat = t
            for n, d in self.melody:
                if n != 'r' and d >= 0.75:
                    p = midi(n) + k
                    r, iv, _ = chord(self.chord_at(bars, beat - t))
                    q = harmony_below(p, (r + k) % 12, iv)
                    lo, hi = RANGE[second]
                    while q > hi: q -= 12
                    while q < lo: q += 12
                    S.note(second, beat, d * 1.02, q, 58 if color == 'warm' else 64)
                beat += d
        # glockenspiel sparkle on the melody's long notes, the full time
        if color == 'full':
            beat = t
            for n, d in self.melody:
                if n != 'r' and d >= 1.5: S.note('glock', beat, d, midi(n) + k + 24 if midi(n) + k + 24 <= 105 else midi(n) + k + 12, 52)
                beat += d

    def chord_at(self, bars, beat):
        bi, start = 0, 0.0
        while bi < len(bars) - 1 and beat >= start + self.lens[bi] - 1e-6:
            start += self.lens[bi]; bi += 1
        off = beat - start
        for s, d, c in bars[bi]:
            if s <= off + 1e-6 < s + d: return c
        return bars[bi][-1][2]

    def accompany(self, S, t, bars, color, k, lens):
        for b, blen in zip(bars, lens):
            for s, d, c in b:
                r, iv, bass = chord(c); r = (r + k) % 12; bass = (bass + k) % 12
                lo = 36 + bass if bass >= 4 else 48 + bass   # E2..D#3
                v = voicing(r, iv)
                at = t + s
                full = color == 'full'
                if self.style == 'march':
                    S.note('bass', at, 0.9, lo, 96)
                    if d >= 2: S.note('bass', at + d / 2, 0.9, lo + 7 if lo + 7 <= 52 else lo - 5, 88)
                    for off in ([1, 3] if d >= 4 else [d / 2] if d >= 2 else []):
                        if off < d: [S.note('piano', at + off, 0.4, p, 56) for p in v]
                    if color in ('soft', 'intro'): [S.note('vln_pizz', at + off, 0.3, p + 12, 58) for off in ([1, 3] if d >= 4 else [d / 2]) if off < d for p in v[1:]]
                    if color in ('warm', 'full'): [S.note('violas', at, d * 0.98, p, 50) for p in v[:2]]
                    if full:
                        S.note('kick', at, 0.2, 0, 64); S.note('snare', at + d / 2, 0.2, 0, 50) if d >= 2 else None
                elif self.style == 'waltz':
                    S.note('bass', at, 0.9, lo, 94)
                    for off in (1, 2):
                        if off < d: [S.note('piano', at + off, 0.5, p, 54) for p in v]
                    if color in ('soft', 'intro'): [S.note('harp', at + off, 1, p + 12, 50) for off in (1, 2) if off < d for p in v[1:]]
                    if color in ('warm', 'full'): [S.note('violas', at, d * 0.98, p, 48) for p in v[:2]]; S.note('cellos', at, d * 0.98, lo + 12, 54)
                    if full and s == 0: S.note('triangle', at, 0.2, 0, 48)
                elif self.style == 'lullaby':
                    S.note('bass', at, 1.4, lo, 80)
                    arp = [lo + 12, lo + 19, v[0] + 12 if v[0] + 12 < 79 else v[0], v[1] + 12 if v[1] + 12 < 79 else v[1], v[2], lo + 19]
                    steps = int(round(d / 0.5))
                    for i in range(steps): S.note('harp', at + i * 0.5, 1.2, arp[i % 6], 58 - (i % 3) * 4)
                    S.note('cellos', at, d * 0.98, lo + 12, 46 if color == 'soft' else 56)
                    if color in ('warm', 'full', 'intro'): [S.note('violas', at, d * 0.98, p, 44 if color == 'intro' else 50) for p in v[:2]]
                    if full: [S.note('violins', at, d * 0.98, p + 12, 46) for p in v[1:]]
                elif self.style == 'hymn':
                    S.note('bass', at, d * 0.95, lo, 70); S.note('cellos', at, d * 0.98, lo + 12, 56)
                    [S.note('violas', at, d * 0.98, p, 50) for p in v[:2]]
                    for i in range(int(d)): S.note('piano', at + i, 0.9, ([lo + 12] + v)[i % 4], 50)
                    if full: [S.note('trombone', at, d * 0.98, p - 12, 52) for p in v[:2]]
            t += blen

    def ending(self, S, t, last, k):
        r, iv, bass = chord(last); r = (r + k) % 12; bass = (bass + k) % 12
        lo = 36 + bass if bass >= 4 else 48 + bass
        v = voicing(r, iv)
        S.note('bass', t, 3, lo - 12 if lo - 12 >= 28 else lo, 90)
        S.note('cellos', t, 4, lo + 12, 66)
        [S.note('violas', t, 4, p, 62) for p in v[:2]]
        [S.note('violins', t, 4, p + 12, 64) for p in v]
        S.note('horn', t, 4, v[0] if v[0] <= 64 else v[0] - 12, 60)
        for i, p in enumerate(sorted(set([lo + 12] + v + [p + 12 for p in v]))):
            S.note('harp', t + i * 0.1, 3, p, 62)
        S.note('glock', t, 2, v[-1] + 24 if v[-1] + 24 <= 105 else v[-1] + 12, 60)


def make(carol, out):
    S = carol.arrange()
    S.render(out)
    return S
