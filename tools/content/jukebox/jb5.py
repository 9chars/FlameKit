# (owner 2026-12-11 17:46 "Jingle Bells needs a rework... its too slow and the trumpet part was too loud at certain parts":
# 160 bpm; 17:48 "the trumpet is too harsh still": no trumpet: the oboe has the first chorus, the flute (an octave up) the last, the oboe the last note)
# Jingle Bells (James Lord Pierpont, 1857: public domain), arranged for a small holiday orchestra of real recorded
# instruments: sleigh bells, upright piano, contrabass, strings (bowed and pizzicato), flute, clarinet, oboe,
# horn, trombone, glockenspiel, triangle, snare and bass drum. Key of G, then A for the last chorus. 132 bpm, light swing.
import sys; sys.path.insert(0, '.')
from song import *
S = Song(160, swing=0.05)  # (owner 2026-12-11 17:46 "too slow": 132 -> 160)
q, h, w, e, dq = 1, 2, 4, 0.5, 1.5
verse = [('D4',q),('B4',q),('A4',q),('G4',q), ('D4',dq),('D4',e),('D4',e),('D4',e),('r',q),
         ('D4',q),('B4',q),('A4',q),('G4',q), ('E4',w),
         ('E4',q),('C5',q),('B4',q),('A4',q), ('F#4',w),
         ('D5',q),('D5',q),('C5',q),('A4',q), ('B4',w),
         ('D4',q),('B4',q),('A4',q),('G4',q), ('D4',dq),('D4',e),('D4',e),('D4',e),('r',q),
         ('D4',q),('B4',q),('A4',q),('G4',q), ('E4',dq),('E4',e),('E4',h),
         ('E4',q),('C5',q),('B4',q),('A4',q), ('D5',q),('D5',q),('D5',q),('D5',q),
         ('E5',q),('D5',q),('C5',q),('A4',q), ('G4',h),('D5',h)]
verse_ch = ['G','G','G','C', 'C','D7','D7','G', 'G','G','G','C', 'C','D','D7','G']
chorus = [('B4',q),('B4',q),('B4',h), ('B4',q),('B4',q),('B4',h), ('B4',q),('D5',q),('G4',dq),('A4',e), ('B4',w),
          ('C5',q),('C5',q),('C5',dq),('C5',e), ('C5',q),('B4',q),('B4',q),('B4',e),('B4',e),
          ('B4',q),('A4',q),('A4',q),('B4',q), ('A4',h),('D5',h),
          ('B4',q),('B4',q),('B4',h), ('B4',q),('B4',q),('B4',h), ('B4',q),('D5',q),('G4',dq),('A4',e), ('B4',w),
          ('C5',q),('C5',q),('C5',dq),('C5',e), ('C5',q),('B4',q),('B4',q),('B4',e),('B4',e),
          ('D5',q),('D5',q),('C5',q),('A4',q), ('G4',w)]
chorus_ch = ['G','G','C','G', 'C','G','A7','D7', 'G','G','C','G', 'C','G','D7','G']
# a counter-line for the horns in the choruses (half notes on chord tones)
def horn_line(chords, k):
    out = []
    for c in chords:
        r, iv, _ = chord(c); base = 55 + (r - 7) % 12  # around G3..F#4
        fold = lambda n: n - 12 if n > 64 else n   # the horns' clean range (their recordings stop at E4 for a while)
        out.append((fold(base + iv[1] - k), fold(base + iv[2] - k)))
    return out

def band(t0, chords, part, k=0):
    """part: 'intro', 'verse', 'chorus', 'big'. k: the key, in semitones up from G."""
    t = t0
    for c in chords:
        r, iv, bass = chord(c); r = (r + k) % 12; bass = (bass + k) % 12
        root = 36 + bass if bass >= 4 else 48 + bass       # the bass: E2..D#3
        tones = sorted(((60 + r + i - 60) % 12) + 60 for i in iv[:3])   # close voicing around middle C
        # contrabass: root and fifth (two-beat feel), walking in the big chorus
        S.note('bass', t, 0.9, root, 100); S.note('bass', t + 2, 0.9, root + 7 if root + 7 <= 52 else root - 5, 92)
        # piano: off-beat chords (the oom-pah's "pah"), left hand on 1 and 3
        for k2 in (1, 3): [S.note('piano', t + k2, 0.4, p, 58) for p in tones]
        if part in ('verse', 'intro'):
            for k2 in (1, 3): [S.note('vln_pizz', t + k2, 0.3, p + 12, 62) for p in tones[1:]]
        if part in ('chorus', 'big'):
            [S.note('violas', t, 3.8, p, 55) for p in tones[:2]]
            S.note('cellos', t, 3.8, root + 12, 60)
            S.note('kick', t, 0.2, 0, 70); S.note('kick', t + 2, 0.2, 0, 62)
            S.note('snare', t + 1, 0.2, 0, 52); S.note('snare', t + 3, 0.2, 0, 58)
        # sleigh bells (owner 13:31 "too loud and annoying"): soft, on beats 2 and 4 only, and only in the choruses
        if part in ('chorus', 'big'):
            for i in (1, 3): S.bell(t + i, 60)
        if part in ('chorus', 'big'): S.note('triangle', t, 0.2, 0, 70)
        t += 4
    return t

t = 0
for i in range(8): S.bell(t + i, 62 - i * 2)       # 2 bars of soft bells alone, on the beats
S.note('harp', 6, 2, midi('G3'), 70)
for i, n in enumerate(['G3','B3','D4','G4','B4','D5','G5','B5']): S.note('harp', 6 + i * 0.12, 2, midi(n), 72)
t = 8
intro = chorus[-14:]
band(t, chorus_ch[-4:], 'intro'); S.line('glock', t, intro, 80, 12); S.line('flute', t, intro, 60); t += 16
# verse 1: the flute; chorus: oboe + violins; verse 2: clarinet with glockenspiel; chorus: full; last chorus up to A
band(t, verse_ch, 'verse'); S.line('flute', t, verse, 92, legato=1.02); t += 64
band(t, chorus_ch, 'chorus'); S.line('oboe', t, chorus, 74); S.line('violins', t, chorus, 66, 12, legato=1.03)
for i, (a, b) in enumerate(horn_line(chorus_ch, 0)): S.note('horn', t + i * 4, 1.9, a, 62); S.note('horn', t + i * 4 + 2, 1.9, b, 62)
t += 64
band(t, verse_ch, 'verse'); S.line('clarinet', t, verse, 90, legato=1.02); S.line('glock', t, verse, 55, 12); t += 64
band(t, chorus_ch, 'chorus'); S.line('violins', t, chorus, 86, 12, legato=1.03); S.line('flute', t, chorus, 70, 12)
S.line('trombone', t, [(n, d) for n, d in chorus], 55, -12)
t += 64
# (owner 13:35 "whatever starts at 2:07 sounds awful": the horns doubled the melody where their recordings have a gap
# (pitched up to 8 semitones) and the bass walked through 4ths; now: horns and trombones hold the chords, the bass
# keeps root and fifth, the glockenspiel only on the second half)
band(t, chorus_ch, 'big', 2); S.line('flute', t, chorus, 78, 14); S.line('violins', t, chorus, 80, 14, legato=1.03)
S.line('glock', t + 32, chorus[len(chorus) // 2:], 55, 14)
for i, (a, b) in enumerate(horn_line(chorus_ch, -2)):
    S.note('horn', t + i * 4, 3.8, a, 60); S.note('horn', t + i * 4, 3.8, b, 58)
    S.note('trombone', t + i * 4, 3.8, a - 12, 55)
t += 64
# ending (in A): a held chord, harp run, bells fading, a last triangle
for p in ('A2', 'E3', 'A3', 'C#4', 'E4', 'A4'): S.note('cellos' if midi(p) < 52 else 'violas', t, 4, midi(p), 75)
for p in ('A4', 'C#5', 'E5', 'A5'): S.note('violins', t, 4, midi(p), 75)
S.note('oboe', t, 4, midi('A4'), 66); S.note('horn', t, 4, midi('E4'), 70); S.note('bass', t, 2, midi('A1'), 100)
for i, n in enumerate(['A3','C#4','E4','A4','C#5','E5','A5','C#6']): S.note('harp', t + i * 0.1, 3, midi(n), 70)
S.note('glock', t, 2, midi('A5'), 80); S.note('triangle', t + 2, 0.2, 0, 70)
for i in range(4): S.bell(t + i, max(20, 55 - i * 10))
S.render('jingle_bells_v5')
print('done')
