# Carol of the Bells (Shchedryk, Mykola Leontovych, 1916: public domain; the instrumental tune only, no lyrics).
# Its own arrangement: the four-note bell figure throughout, over a bass falling G F Eb D; 3/4, G minor.
from song import Song, midi
def make():
    S = Song(150)
    q, e = 1, 0.5
    fig = [(0, 1), (1, 0.5), (1.5, 0.5), (2, 1)]                     # Bb A Bb G: beats and lengths in a bar
    def figure(inst, t, notes, vel, bars=4):
        for b in range(bars):
            for (o, d), n in zip(fig, notes): S.note(inst, t + b * 3 + o, d, midi(n), vel)
    bassline = ['G2', 'F2', 'D#2', 'D2']                                # (Eb = D#)
    chords = [['G3', 'A#3', 'D4'], ['F3', 'A3', 'C4'], ['D#3', 'G3', 'A#3'], ['D3', 'F#3', 'A3']]
    def bass(t, vel, cellos=True, harmony=False):
        for i in range(4):
            S.note('bass', t + i * 3, 2.5, midi(bassline[i]), vel)
            if cellos: S.note('cellos', t + i * 3, 2.95, midi(bassline[i]) + 12, vel - 20)
            if harmony: [S.note('violas', t + i * 3, 2.95, midi(p) + 12, vel - 34) for p in chords[i][1:]]
    low = ['A#4', 'A4', 'A#4', 'G4']; mid = ['D5', 'C5', 'D5', 'A#4']; high = ['G5', 'F5', 'G5', 'D5']
    t = 0
    for rep in range(2):
        v = 0 if rep == 0 else 10
        figure('harp', t, low, 62 + v); t += 12                                         # the bell figure alone
        figure('harp', t, low, 64 + v); figure('vln_pizz', t, low, 50 + v); bass(t, 70 + v); t += 12
        figure('vln_pizz', t, low, 58 + v); figure('violins', t, mid, 66 + v); bass(t, 74 + v, harmony=True); t += 12
        figure('vln_pizz', t, low, 58 + v); figure('violins', t, mid, 70 + v); figure('flute', t, high, 66 + v); bass(t, 78 + v, harmony=True); t += 12
        # "ding dong": a falling line in eighths, twice, over the falling bass
        run = ['G5', 'F5', 'D#5', 'D5', 'C5', 'A#4', 'A4', 'G4', 'F#4', 'G4', 'A4', 'A#4']
        for k in range(2):
            for i, n in enumerate(run): S.note('glock' if k == 0 else 'harp', t + k * 6 + i * e, 0.45, midi(n) + (12 if k == 0 else 0), 62 + v)
            for i, n in enumerate(run): S.note('clarinet', t + k * 6 + i * e, 0.45, midi(n) - 12, 56 + v)
        bass(t, 80 + v, harmony=True)
        figure('violins', t, mid, 60 + v); t += 12
        figure('horn', t, ['A#3', 'A3', 'A#3', 'G3'], 66 + v); figure('vln_pizz', t, low, 56 + v); figure('clarinet', t, mid, 62 + v) if rep == 1 else None  # (17:54: no trumpet)
        bass(t, 82 + v, harmony=True); t += 12
    # the end: the figure dies away in the harp, a last G
    figure('harp', t, low, 54, bars=2); S.note('cellos', t, 6, midi('G3'), 54); S.note('bass', t, 6, midi('G2'), 70); t += 6
    for p in ('G2', 'D3', 'G3', 'A#3', 'D4', 'G4'): S.note('harp', t, 4, midi(p), 66)
    S.note('violins', t, 4, midi('G5'), 50); S.note('glock', t, 2, midi('G6'), 55)
    return S
