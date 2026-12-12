# (2026-12-12, owner 11:12 "finish those carols") A carol from a real score (MusicXML, e.g. my.hymnary.org's), so the
# melody is the score's note for note (after Hark, We Three Kings and Angels went wrong from note-name lists):
#   melody: the top voice of the top staff (the highest note of each chord there), ties joined, repeats expanded,
#           a pickup padded with a rest in front so every bar is whole;
#   chords: per bar (or per half / beat where the harmony moves), the chord that best fits ALL the score's voices
#           sounding then (weighted by length, the bass note as its root counted extra).
# Prints the melody and chords as Python for carols3.py, and the bar count.
import sys
from music21 import converter, chord as m21chord, note as m21note

QUAL = {'': [0, 4, 7], 'm': [0, 3, 7], '7': [0, 4, 7, 10], 'dim': [0, 3, 6], 'm7': [0, 3, 7, 10]}
NAMES = ['C', 'Db', 'D', 'Eb', 'E', 'F', 'F#', 'G', 'Ab', 'A', 'Bb', 'B']


def pname(p):  # music21 pitch -> 'Bb4' style
    n = p.name.replace('-', 'b')
    return n + str(p.octave)


def best_chord(weights, bass_pc):
    tot = sum(weights.values()) or 1
    best = None
    for r in range(12):
        for q, iv in QUAL.items():
            pcs = {(r + i) % 12 for i in iv}
            inside = sum(w for pc, w in weights.items() if pc in pcs)
            score = inside / tot - 0.08 * (len(iv) - 3) + (0.12 if bass_pc == r else 0) \
                - 0.15 * (1 - min(1, weights.get(r, 0) / (tot * 0.15)))  # the root must sound
            if best is None or score > best[0]: best = (score, NAMES[r] + q, inside / tot)
    return best


def main(path, beats_override=None):
    s = converter.parse(path).expandRepeats()
    parts = s.parts
    ts = s.recurse().getElementsByClass('TimeSignature')[0]
    bar_q = ts.barDuration.quarterLength
    beats = beats_override or bar_q  # in quarter beats (6/8 -> 3)
    # the melody: voice 1 of the top staff (the soprano; the alto is voice 2), by its place in the piece; a measure
    # without voices: its highest notes
    p0 = parts[0]
    evs = []
    for m in p0.getElementsByClass('Measure'):
        src = m.voices[0] if m.voices else m
        for el in src.notesAndRests:
            if el.quarterLength == 0: continue
            n = 'r' if el.isRest else pname(max(el.pitches if el.isChord else [el.pitch], key=lambda p: p.ps))
            evs.append((float(m.offset + el.offset), float(el.quarterLength), n, None if el.isRest else el.tie))
    evs.sort()
    mel = []
    for o, d, n, tie in evs:
        if mel and tie is not None and tie.type in ('stop', 'continue') and mel[-1][0] == n: mel[-1][1] += d
        else: mel.append([n, d])
    total = sum(d for _, d in mel)
    first = parts[0].getElementsByClass('Measure')[0]
    pick = bar_q - float(first.duration.quarterLength) if first.duration.quarterLength < bar_q else 0
    if pick: mel.insert(0, ['r', pick])
    total += pick
    # trailing: a last bar shortened by the pickup gets the rest at the end
    rem = (-total) % bar_q
    if rem > 1e-6: mel.append(['r', rem]); total += rem
    nbars = int(round(total / bar_q))
    # the chords: all voices
    chd = s.chordify().flatten()
    events = []  # (start, end, [pcs], bass pc)
    for c in chd.notes:
        st = float(c.offset) + pick; en = st + float(c.quarterLength)
        ps = c.pitches
        events.append((st, en, [p.pitchClass for p in ps], min(ps, key=lambda p: p.ps).pitchClass))

    def fit(a, b):
        w = {}; bw = {}
        for st, en, pcs, bpc in events:
            ov = min(en, b) - max(st, a)
            if ov <= 0: continue
            for pc in pcs: w[pc] = w.get(pc, 0) + ov
            bw[bpc] = bw.get(bpc, 0) + ov
        if not w: return None
        bass = max(bw, key=bw.get)
        return best_chord(w, bass)

    chords = []
    for i in range(nbars):
        a = i * bar_q
        whole = fit(a, a + bar_q)
        if whole is None: chords.append(chords[-1].split()[-1] if chords else 'C'); continue
        if whole[2] >= 0.9: chords.append(whole[1]); continue
        n = 2 if beats in (2, 4) or bar_q == 4 else 3
        parts_ = [fit(a + k * bar_q / n, a + (k + 1) * bar_q / n) for k in range(n)]
        syms = [p[1] if p else whole[1] for p in parts_]
        if n == 3 and syms[1] == syms[2]: syms = [syms[0]] * 3 if syms[0] == syms[1] else syms
        chords.append(' '.join(syms) if len(set(syms)) > 1 else syms[0])
    scale = beats / bar_q
    return mel, chords, beats, nbars, pick, scale, ts.ratioString


if __name__ == '__main__':
    mel, chords, beats, nbars, pick, scale, tsr = main(sys.argv[1])
    print(f'# time {tsr}, {nbars} bars, pickup {pick}')
    print('MEL = [' + ', '.join(f"('{n}', {d * scale:g})" for n, d in mel) + ']')
    print('CHORDS = ' + repr(chords))
    # bar by bar, for checking against the score
    t = 0; bar = []; b = 1
    for n, d in mel:
        bar.append(f'{n}:{d:g}'); t += d
        if abs(t - round(t / (beats / scale)) * (beats / scale)) < 1e-6 and t > 0 and abs(t % (beats / scale)) < 1e-6:
            print(f'{b:3d} | {chords[b - 1]:12s} | ' + ' '.join(bar)); bar = []; b += 1
