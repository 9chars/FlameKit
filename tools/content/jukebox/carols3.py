# (2026-12-12, owner 11:12 "finish those carols") Christmas station batch 5, every melody from a real score (after
# Hark, We Three Kings and Angels went wrong from note-name lists):
#   It Came Upon the Midnight Clear (CAROL, Richard S. Willis 1850): my.hymnary.org song 164 MusicXML (melody and the
#     four voices' harmony), 6/8 written as 3 quarter-beats, Ab major.
#   O Little Town of Bethlehem (ST. LOUIS, Lewis H. Redner 1868): my.hymnary.org song 39 MusicXML, 4/4, F major.
#   The Holly and the Ivy (English traditional): Mutopia 644 (LilyPond, public domain), rendered by LilyPond to MIDI;
#     melody only, so its chords are plain F major (I, IV, V) by hand.
#   Here We Come A-wassailing (Yorkshire traditional): the Wikipedia article's public-domain SATB score (LilyPond),
#     rendered to MIDI; 6/8 verse and 4/4 refrain (per-bar lengths, arr.bar_lengths); the verse's chords from its
#     four voices (the D major of "among the leaves so green" is the tune's own), the refrain's by hand in E major
#     (the score starts the refrain with two voices only, too thin to read chords from).
#   Coventry Carol and Up on the Housetop: below.
# Made by score2carol.py; the scores are in scores/.
from arr import Carol

it_came_upon = Carol('It Came Upon the Midnight Clear', 96, 3, [('r', 2.5), ('Eb4', 0.5), ('C5', 1), ('Bb4', 0.5), ('Bb4', 0.5), ('Ab4', 0.5), ('F4', 0.5), ('Eb4', 1), ('F4', 0.5), ('Eb4', 1), ('Eb4', 0.5), ('F4', 0.5), ('G4', 0.5), ('Ab4', 0.5), ('Ab4', 0.5), ('Bb4', 0.5), ('C5', 0.5), ('Bb4', 2.5), ('C5', 0.5), ('C5', 1), ('G4', 0.5), ('Bb4', 0.5), ('Ab4', 0.5), ('F4', 0.5), ('Eb4', 1), ('F4', 0.5), ('Eb4', 1), ('Eb4', 0.5), ('F4', 1), ('F4', 0.5), ('G4', 0.5), ('F4', 0.5), ('Eb4', 0.5), ('Ab4', 2.5), ('C5', 0.5), ('C5', 1), ('C4', 0.5), ('C4', 0.5), ('D4', 0.5), ('E4', 0.5), ('F4', 1), ('G4', 0.5), ('Ab4', 1), ('C5', 0.5), ('Bb4', 0.5), ('Ab4', 0.5), ('G4', 0.5), ('F4', 0.5), ('G4', 0.5), ('F4', 0.5), ('Eb4', 2.5), ('Eb4', 0.5), ('C5', 1), ('G4', 0.5), ('Bb4', 0.5), ('Ab4', 0.5), ('F4', 0.5), ('Eb4', 1), ('F4', 0.5), ('Eb4', 1), ('Eb4', 0.5), ('F4', 1), ('F4', 0.5), ('G4', 0.5), ('F4', 0.5), ('Eb4', 0.5), ('Ab4', 2.5), ('r', 0.5)],
    ['Ab', 'Ab Bbm7 Db', 'Ab Fm7 Ab', 'Db Fm Bb7', 'Eb Eb Cm7', 'Ab Bbm7 Db', 'Ab Fm7 Ab', 'Db Bbm Eb7', 'Ab', 'C C C7', 'Fm', 'Cm7 Bb7 Bb7', 'Eb', 'Ab Bbm7 Db', 'Ab Fm7 Ab', 'Db Bbm Eb7', 'Ab'],
    'lullaby', key=0, verses=3)

o_little_town = Carol('O Little Town of Bethlehem', 80, 4, [('r', 3), ('A4', 1), ('A4', 1), ('A4', 1), ('G#4', 1), ('A4', 1), ('C5', 1), ('Bb4', 1), ('D4', 1), ('G4', 1), ('F4', 1), ('E4', 0.5), ('F4', 0.5), ('G4', 1), ('C4', 1), ('A4', 3), ('A4', 1), ('A4', 1), ('A4', 1), ('D5', 1), ('C5', 1), ('C5', 1), ('Bb4', 1), ('D4', 1), ('G4', 1), ('F4', 1), ('E4', 0.5), ('F4', 0.5), ('A4', 1), ('G4', 1), ('F4', 3), ('A4', 1), ('A4', 1), ('A4', 1), ('G4', 1), ('F4', 1), ('E4', 2), ('E4', 1), ('E4', 1), ('D4', 1), ('E4', 1), ('F4', 1), ('G4', 1), ('A4', 3), ('A4', 1), ('A4', 1), ('A4', 1), ('G#4', 1), ('A4', 1), ('C5', 1), ('Bb4', 1), ('D4', 1), ('D5', 1), ('C5', 1), ('F4', 1), ('A4', 1.5), ('G4', 0.5), ('F4', 3), ('r', 1)],
    ['F', 'F', 'Cm7 Gm', 'F C7', 'F', 'F7 D7', 'Gm', 'F C7', 'F', 'F G7', 'A', 'E7 Gm7', 'A F', 'F', 'Bb', 'Dm7 F', 'F'],
    'hymn', key=0, verses=3)

the_holly_and_ivy = Carol('The Holly and the Ivy', 126, 3, [('r', 2), ('F4', 1)] + (_hv := [('F4', .5), ('F4', .5), ('F4', 1), ('D5', 1), ('C5', 1), ('A4', 1.5), ('F4', .5), ('F4', .5), ('F4', .5), ('F4', 1), ('D5', 1), ('C5', 2), ('C5', .5), ('Bb4', .5)]) + [('A4', .5), ('G4', .5), ('F4', 1), ('A4', .5), ('A4', .5)] + (_hw := [('D4', .5), ('D4', .5), ('C4', 1), ('F4', .5), ('G4', .5), ('A4', .5), ('Bb4', .5), ('A4', 1), ('G4', 1)]) + [('F4', 2), ('F4', 1)] + _hv + [('A4', .5), ('G4', .5), ('F4', 1), ('A4', 1)] + _hw + [('F4', 2), ('r', 1)],
    ['F', 'F F Bb', 'F', 'F F Bb', 'C', 'F', 'Bb C F', 'F F C7', 'F', 'F F Bb', 'F', 'F F Bb', 'C', 'F', 'Bb C F', 'F F C7', 'F'],
    'waltz', key=0, verses=3, lift=2)

here_we_come_wassailing = Carol('Here We Come A-wassailing', 168, [0.5] + [3] * 7 + [1.5] + [2] + [4] * 11, [('E4', 0.5), ('E4', 1), ('F#4', 0.5), ('G#4', 1), ('F#4', 0.5), ('E4', 1), ('F#4', 0.5), ('G#4', 1), ('F#4', 0.5), ('E4', 1), ('B4', 0.5), ('B4', 1), ('B4', 0.5), ('B4', 2.5), ('B4', 0.5), ('C#5', 1), ('C#5', 0.5), ('B4', 1), ('G#4', 0.5), ('B4', 1), ('B4', 0.5), ('A4', 1), ('G#4', 0.5), ('F#4', 1), ('E4', 0.5), ('F#4', 1), ('G#4', 0.5), ('A4', 1.5), ('G#4', 1), ('A4', 1), ('B4', 2), ('E5', 1), ('C#5', 1), ('B4', 2), ('G#4', 1), ('A4', 1), ('B4', 1), ('B4', 1), ('E5', 1), ('C#5', 1), ('B4', 2), ('G#4', 1), ('A4', 1), ('B4', 2), ('C#5', 1), ('G#4', 1), ('A4', 1), ('F#4', 1), ('E4', 1), ('Eb4', 1), ('E4', 1.5), ('F#4', 0.5), ('G#4', 1), ('E4', 1), ('A4', 2), ('G#4', 1), ('A4', 1), ('B4', 2), ('C#5', 1), ('G#4', 1), ('A4', 1), ('F#4', 1), ('E4', 1), ('Eb4', 1), ('E4', 3), ('E4', 1)],
    ['E', 'E B7', 'E B7', 'E', 'E', 'A E', 'G#m F#m7', 'D', 'A', 'E', 'E A', 'E', 'E A', 'E', 'E C#m', 'F#m B7', 'E', 'A E', 'E7 A', 'F#m B7', 'E'],
    'march', key=0, verses=3)


# Coventry Carol (English, 16th century; the Cyber Hymnal #1077's MusicXML, read in the owner's browser: hymnary.org's
# bot check refuses the shell). 3/4, G minor, the refrain's and the verse's last chord G major (the score's B natural).
# Refrain (7 bars) then the verse (14 bars). The score's bars 6, 13 and 20 have the soprano and alto voices mixed up:
# their melody is C5 then A4 (the D chord under it, and the Wikipedia article's score of the refrain, agree).
_cv_a = [('G4', 1), ('G4', 1), ('F#4', 1), ('G4', 2), ('Bb4', 1)]
coventry_carol = Carol('Coventry Carol', 72, 3,
    _cv_a + [('A4', .5), ('A4', .5), ('A4', 1), ('G4', 1), ('F#4', 3), ('G4', 1), ('A4', 1), ('Bb4', 1), ('C5', 1), ('A4', 2), ('B4', 3)] +
    _cv_a + [('A4', 2), ('G4', 1), ('F#4', 3), ('G4', 1), ('A4', 1), ('Bb4', 1), ('C5', 1), ('A4', 2),
             ('G4', 2), ('D5', 1), ('C5', 2), ('Bb4', 1), ('A4', 2), ('Bb4', 1), ('A4', 2), ('G4', 1), ('F#4', 3),
             ('G4', 1), ('F#4', 1), ('G4', 1), ('C5', 1), ('A4', 2), ('B4', 3)],
    ['Gm Gm D', 'Gm Gm Eb', 'F F Gm', 'D', 'Gm F Bb', 'Cm D D', 'G',
     'Gm Gm D', 'Gm Gm Eb', 'F F Gm', 'D', 'Gm F Bb', 'D7 D D', 'Gm Gm Bb', 'F F Gm', 'Dm Dm Gm', 'F F C', 'D', 'Gm D Gm',
     'Cm D D', 'G'],
    'lullaby', key=0, verses=3)

# Up on the Housetop (Benjamin R. Hanby, 1864): IMSLP #79413, Robert A. Hudson's piano-vocal score (CC BY 3.0), read off
# its pages (the soprano's notes and the chord names printed over them). 4/4, Eb major. Verse (8 bars) and chorus
# (8 bars, its "1, 2." ending; the "3." ending's longer notes are left to the arranger's own ending).
_ht_a = [('Bb4', 1), ('Bb4', .5), ('C5', .5), ('Bb4', 1), ('G4', .5), ('F4', .5), ('Eb4', 1), ('G4', 1), ('Bb4', 2)]
up_on_the_housetop = Carol('Up on the Housetop', 132, 4,
    _ht_a + [('C5', 1), ('C5', 1), ('Bb4', 1), ('G4', 1), ('F4', 1), ('Bb4', 1), ('Bb4', 2)] +
    _ht_a + [('C5', 1), ('C5', .5), ('C5', .5), ('Bb4', .5), ('Bb4', .5), ('G4', 1), ('F4', 1), ('Bb4', 1), ('Eb4', 2)] +
    [('Ab4', 1), ('Ab4', 1), ('C5', 2), ('Bb4', 1), ('Bb4', .5), ('Bb4', .5), ('G4', 2),
     ('F4', 1), ('Ab4', 1), ('Ab4', 2), ('G4', 1), ('Bb4', .5), ('Bb4', .5), ('F4', 1), ('G4', 1),
     ('Bb4', 1), ('Bb4', .5), ('C5', .5), ('Bb4', 1), ('G4', 1), ('Ab4', 1), ('Bb4', 1), ('C5', 2),
     ('Bb4', 1), ('Bb4', .5), ('C5', .5), ('Bb4', 1), ('G4', .5), ('G4', .5), ('F4', 1), ('Bb4', 1), ('Eb4', 2)],
    ['Eb', 'Eb', 'Ab Eb', 'Bb Bb7', 'Eb', 'Eb', 'Ab Eb', 'Bb Bb7 Eb Eb',
     'Ab', 'Eb', 'Bb Bb7 Bb7 Bb7', 'Eb', 'Eb Eb Eb Eb7', 'Ab Eb F#dim7 F#dim7', 'Eb', 'Bb Bb7 Eb Eb'],
    'march', key=0, verses=3)

BATCH5 = [('it_came_upon', it_came_upon), ('o_little_town', o_little_town), ('the_holly_and_ivy', the_holly_and_ivy),
          ('here_we_come_wassailing', here_we_come_wassailing), ('coventry_carol', coventry_carol),
          ('up_on_the_housetop', up_on_the_housetop)]
