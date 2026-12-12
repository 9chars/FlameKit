# The Christmas station's second set (owner 2026-12-11 18:21 "can you add more Christmas music?"; 18:32 all four groups:
# hymns, fun songs, quiet ones, folk carols). All public domain melodies, written out here; arranged by arr.py.
from arr import Carol
q, h, w, e, s16, dq, dh, de = 1, 2, 4, 0.5, 0.25, 1.5, 3, 0.75

# Hark! The Herald Angels Sing (Felix Mendelssohn, 1840; words Charles Wesley). 4/4, G major. (owner 18:41 "Hark the
# Herald was bad": the melody checked against pianoandsynth.com's note names (G major): D G G F# | G B B A | D D D C |
# B A B | D G G F# | G B B A | D A A F# | F# E D | D D D G | C B B A (twice) | E E E D | C B C | A B C D | G G A B |
# E E E D | C B C | A B C D | G G A G; the chords written again bar by bar)
_hh_a = [('D4',q),('G4',q),('G4',dq),('F#4',e), ('G4',q),('B4',q),('B4',q),('A4',q)]
_hh_b = [('D5',q),('D5',q),('D5',q),('G4',q), ('C5',q),('B4',q),('B4',q),('A4',q)]
hark_the_herald = Carol('Hark! The Herald Angels Sing', 104, 4,
    _hh_a + [('D5',q),('D5',q),('D5',dq),('C5',e), ('B4',q),('A4',q),('B4',h)] +
    _hh_a + [('D5',q),('A4',q),('A4',dq),('F#4',e), ('F#4',q),('E4',q),('D4',h)] +
    _hh_b + _hh_b +
    [('E5',dq),('E5',e),('E5',q),('D5',q), ('C5',q),('B4',q),('C5',h),
     ('A4',dq),('B4',e),('C5',q),('D5',q), ('G4',dq),('G4',e),('A4',q),('B4',q),
     ('E5',dq),('E5',e),('E5',q),('D5',q), ('C5',q),('B4',q),('C5',h),
     ('A4',dq),('B4',e),('C5',q),('D5',q), ('G4',dq),('G4',e),('A4',q),('G4',q), ('G4',w)],
    ['G','G D','G','D G', 'G','G D','G D','D', 'G','C D','G','C D', 'C','C','Am D','G', 'C','C','Am D','G D','G'],
    'hymn', key=0, verses=3, lift=2)

# O Come, All Ye Faithful (Adeste Fideles, John Francis Wade, 18th century). 4/4, G major; the first bar is its pickup.
o_come_all_ye = Carol('O Come, All Ye Faithful', 100, 4, [
    ('r',dh),('G4',q),
    ('G4',h),('D4',q),('G4',q), ('A4',h),('D4',h), ('B4',q),('A4',q),('B4',q),('C5',q), ('B4',h),('A4',q),('G4',q),
    ('G4',h),('F#4',q),('E4',q), ('F#4',q),('G4',q),('A4',q),('B4',q), ('F#4',h),('E4',dq),('D4',e), ('D4',dh),('r',q),
    ('D5',h),('C5',q),('B4',q), ('C5',h),('B4',h), ('A4',q),('B4',q),('G4',q),('A4',q), ('F#4',dq),('E4',e),('D4',q),('G4',q),
    ('G4',q),('F#4',q),('G4',q),('A4',q), ('G4',h),('D4',q),('B4',q), ('B4',q),('A4',q),('B4',q),('C5',q), ('B4',h),('A4',q),('B4',q),
    ('C5',q),('B4',q),('A4',q),('G4',q), ('F#4',h),('G4',q),('C5',q), ('B4',h),('A4',dq),('G4',e), ('G4',w)],
    ['D', 'G','D','G C','G D', 'G Em','D G','D A','D', 'G','C G','D G','D G', 'G D','G','G C','G D', 'C G','D G','G D','G'],
    'hymn', key=0, verses=3, lift=2)

# Jolly Old Saint Nicholas (American, 19th century). 4/4, C major.
jolly_old_st_nicholas = Carol('Jolly Old Saint Nicholas', 120, 4, [
    ('E4',q),('E4',q),('E4',q),('E4',q), ('D4',q),('D4',q),('D4',h), ('C4',q),('C4',q),('C4',q),('C4',q), ('E4',w),
    ('A4',q),('A4',q),('A4',q),('A4',q), ('G4',q),('G4',q),('G4',h), ('D4',q),('D4',q),('E4',q),('D4',q), ('G4',w),
    ('E4',q),('E4',q),('E4',q),('E4',q), ('D4',q),('D4',q),('D4',h), ('C4',q),('C4',q),('C4',q),('C4',q), ('E4',w),
    ('A4',q),('A4',q),('A4',q),('A4',q), ('G4',q),('G4',q),('G4',h), ('D4',q),('D4',q),('E4',q),('D4',q), ('C4',w)],
    ['C','G','C','C', 'F','C','G7','G', 'C','G','C','C', 'F','C','G7','C'],
    'march', key=0, verses=3, lift=2)

# We Three Kings (John Henry Hopkins Jr., 1857). 6/8 written as 3/4, E minor, the refrain in G major. (owner 18:41
# "We three kings was bad": the first line was written twice and the refrain was wrong; checked against
# pianoandsynth.com's note names: B A G E | F# G F# E (twice) | G G A A | B B D C B | A B A G F# | E F# | G G G D |
# G E G | G G G D | G E G | G G A B | C B A B | G G G D | G E G)
we_three_kings = Carol('We Three Kings', 96, 3, [
    ('B4',q),('A4',e),('G4',q),('E4',e), ('F#4',e),('G4',e),('F#4',e),('E4',dq),
    ('B4',q),('A4',e),('G4',q),('E4',e), ('F#4',e),('G4',e),('F#4',e),('E4',dq),
    ('G4',q),('G4',e),('A4',q),('A4',e), ('B4',q),('B4',e),('D5',e),('C5',e),('B4',e),
    ('A4',e),('B4',e),('A4',e),('G4',q),('F#4',e), ('E4',h),('F#4',q),
    ('G4',q),('G4',e),('G4',q),('D4',e), ('G4',q),('E4',e),('G4',dq), ('G4',q),('G4',e),('G4',q),('D4',e), ('G4',q),('E4',e),('G4',dq),
    ('G4',q),('G4',e),('A4',q),('B4',e), ('C5',q),('B4',e),('A4',q),('B4',e), ('G4',q),('G4',e),('G4',q),('D4',e), ('G4',q),('E4',e),('G4',dq)],
    ['Em','B7 Em','Em','B7 Em', 'G','G','Am B7','Em B7', 'G','C G','G','C G', 'G','C D','G','C G'],
    'waltz', key=0, verses=3, lift=0)

# What Child Is This (Greensleeves, English, 16th century; words William Chatterton Dix, 1865). 3/4, A minor;
# the first bar is its pickup.
_wc_a = [('C5',h),('D5',q), ('E5',dq),('F5',e),('E5',q), ('D5',h),('B4',q), ('G4',dq),('A4',e),('B4',q),
         ('C5',h),('A4',q), ('A4',dq),('G#4',e),('A4',q), ('B4',h),('G#4',q), ('E4',h),('A4',q)]
what_child_is_this = Carol('What Child Is This', 92, 3, [('r',h),('A4',q)] + _wc_a +
    [('C5',h),('D5',q), ('E5',dq),('F5',e),('E5',q), ('D5',h),('B4',q), ('G4',dq),('A4',e),('B4',q),
     ('C5',dq),('B4',e),('A4',q), ('G#4',dq),('F#4',e),('G#4',q), ('A4',dh), ('A4',dh),
     ('G5',dh), ('G5',dq),('F#5',e),('E5',q), ('D5',h),('B4',q), ('G4',dq),('A4',e),('B4',q),
     ('C5',h),('A4',q), ('A4',dq),('G#4',e),('A4',q), ('B4',h),('G#4',q), ('E4',dh),
     ('G5',dh), ('G5',dq),('F#5',e),('E5',q), ('D5',h),('B4',q), ('G4',dq),('A4',e),('B4',q),
     ('C5',dq),('B4',e),('A4',q), ('G#4',dq),('F#4',e),('G#4',q), ('A4',dh), ('A4',dh)],
    ['E', 'Am','C','G','Em', 'Am','Dm','E','E', 'Am','C','G','Em', 'Am','E','Am','Am',
     'C','C','G','Em', 'Am','Dm','E','E', 'C','C','G','Em', 'Am','E','Am','Am'],
    'lullaby', key=0, verses=2, lift=0)

BATCH3 = [('hark_the_herald', hark_the_herald), ('o_come_all_ye', o_come_all_ye), ('jolly_old_st_nicholas', jolly_old_st_nicholas),
          ('we_three_kings', we_three_kings), ('what_child_is_this', what_child_is_this)]

# ---- batch 4 (melodies from written-out note names: pianoandsynth.com, noobnotes.net) ----
# Away in a Manger (the American tune "Mueller", attributed to James R. Murray, 1887). 3/4, F major; pickup bar.
away_in_a_manger = Carol('Away in a Manger', 84, 3, [('r',h),('C5',q),
    ('C5',q),('Bb4',q),('A4',q), ('A4',q),('G4',q),('F4',q), ('F4',q),('E4',q),('D4',q), ('C4',h),('C4',q),
    ('C4',q),('D4',q),('C4',q), ('C4',q),('G4',q),('E4',q), ('D4',q),('C4',q),('F4',q), ('A4',h),('C5',q),
    ('C5',q),('Bb4',q),('A4',q), ('A4',q),('G4',q),('F4',q), ('F4',q),('E4',q),('D4',q), ('C4',h),('C5',q),
    ('Bb4',q),('A4',q),('G4',q), ('A4',q),('G4',q),('F4',q), ('G4',q),('D4',q),('E4',q), ('F4',dh)],
    ['C7', 'F','F','Bb','F', 'C7','C7','C7 F','F', 'F','F','Bb','F', 'C7','F','C7','F'],
    'lullaby', key=0, verses=3, lift=0)

# In the Bleak Midwinter (Gustav Holst, "Cranham", 1906). 4/4, C major.
_bm_a = [('E4',dq),('F4',e),('G4',q),('E4',q), ('D4',h),('C4',h)]
in_the_bleak_midwinter = Carol('In the Bleak Midwinter', 66, 4,
    _bm_a + [('D4',q),('E4',q),('D4',q),('A3',q), ('D4',w)] +
    _bm_a + [('D4',q),('E4',q),('D4',q),('C4',q), ('C4',w),
     ('F4',dq),('E4',e),('F4',q),('G4',q), ('A4',q),('A4',q),('E4',h), ('G4',q),('E4',q),('D4',q),('C4',q), ('B3',w)] +
    _bm_a + [('D4',q),('E4',q),('D4',q),('C4',q), ('C4',w)],
    ['C','G C','G','G', 'C','G C','G','C', 'F','F Am','C','G', 'C','G C','G','C'],
    'lullaby', key=0, verses=3, lift=0)

# Angels We Have Heard on High ("Gloria", French, 18th century; arr. E. S. Barnes). 4/4, F major.
# Melody checked bar by bar against the my.hymnary.org MusicXML score (song 132).
_ah_v = [('A4',q),('A4',q),('A4',q),('C5',q), ('C5',dq),('Bb4',e),('A4',h), ('A4',q),('G4',q),('A4',q),('C5',q), ('A4',dq),('G4',e),('F4',h)]
_ah_g = [('C5',h),('D5',e),('C5',e),('Bb4',e),('A4',e), ('Bb4',h),('C5',e),('Bb4',e),('A4',e),('G4',e),
         ('A4',h),('Bb4',e),('A4',e),('G4',e),('F4',e), ('G4',dq),('C4',e),('C4',h)]
angels_we_have_heard = Carol('Angels We Have Heard on High', 108, 4, _ah_v + _ah_v + _ah_g +
    [('F4',q),('G4',q),('A4',q),('Bb4',q), ('A4',h),('G4',h)] + _ah_g +
    [('F4',q),('G4',q),('A4',q),('Bb4',q), ('A4',h),('G4',h), ('F4',w)],
    ['F','C F','F','C F', 'F','C F','F','C F',
     'F Dm','Gm C','F Dm','C', 'F','F C',
     'F Dm','Gm C','F Dm','C', 'F','F C','F'],
    'march', key=0, verses=3, lift=2)

BATCH4 = [('away_in_a_manger', away_in_a_manger), ('in_the_bleak_midwinter', in_the_bleak_midwinter),
          ('angels_we_have_heard', angels_we_have_heard)]
