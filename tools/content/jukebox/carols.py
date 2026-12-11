# The Christmas station's carols (all public domain: melodies written out here; arranged by arr.py).
from arr import Carol
q, h, w, e, s16, dq, dh, de = 1, 2, 4, 0.5, 0.25, 1.5, 3, 0.75

# Silent Night (Franz Xaver Gruber, 1818). 6/8, written as 3 quarter-beats a bar. C major.
silent_night = Carol('Silent Night', 72, 3, [
    ('G4',dq),('A4',e),('G4',q), ('E4',dh), ('G4',dq),('A4',e),('G4',q), ('E4',dh),
    ('D5',h),('D5',q), ('B4',dh), ('C5',h),('C5',q), ('G4',dh),
    ('A4',h),('A4',q), ('C5',dq),('B4',e),('A4',q), ('G4',dq),('A4',e),('G4',q), ('E4',dh),
    ('A4',h),('A4',q), ('C5',dq),('B4',e),('A4',q), ('G4',dq),('A4',e),('G4',q), ('E4',dh),
    ('D5',h),('D5',q), ('F5',dq),('D5',e),('B4',q), ('C5',dh), ('E5',dh),
    ('C5',dq),('G4',e),('E4',q), ('G4',dq),('F4',e),('D4',q), ('C4',dh), ('C4',dh)],
    ['C','C','C','C', 'G','G','C','C', 'F','F','C','C', 'F','F','C','C', 'G','G7','C','C', 'C','G7','C','C'],
    'lullaby', key=0, verses=3, lift=0)

# Deck the Halls (Welsh, 16th century). 4/4, F major.
_dh_a = [('C5',dq),('Bb4',e),('A4',q),('G4',q), ('F4',q),('G4',q),('A4',q),('F4',q),
         ('G4',e),('A4',e),('Bb4',e),('G4',e),('A4',dq),('G4',e), ('F4',q),('E4',q),('F4',h)]
deck_the_halls = Carol('Deck the Halls', 120, 4,
    _dh_a + _dh_a +
    [('G4',dq),('A4',e),('Bb4',q),('G4',q), ('A4',dq),('Bb4',e),('C5',q),('G4',q),
     ('A4',e),('B4',e),('C5',q),('D5',e),('E5',e),('F5',q), ('E5',q),('D5',q),('C5',h),
     ('C5',dq),('Bb4',e),('A4',q),('G4',q), ('F4',q),('G4',q),('A4',q),('F4',q),
     ('D5',e),('D5',e),('D5',e),('D5',e),('C5',dq),('Bb4',e), ('A4',q),('G4',q),('F4',h)],
    ['F','F','Bb F','C7 F', 'F','F','Bb F','C7 F', 'C7','F C','F G7','C', 'F','F','Bb F','C7 F'],
    'march', key=0, verses=3, lift=2)

# We Wish You a Merry Christmas (English, 16th century). 3/4, G major; the first bar is its pickup.
we_wish_you = Carol('We Wish You a Merry Christmas', 150, 3, [
    ('r',h),('D4',q),
    ('G4',q),('G4',e),('A4',e),('G4',e),('F#4',e), ('E4',q),('E4',q),('E4',q),
    ('A4',q),('A4',e),('B4',e),('A4',e),('G4',e), ('F#4',q),('D4',q),('D4',q),
    ('B4',q),('B4',e),('C5',e),('B4',e),('A4',e), ('G4',q),('E4',q),('D4',e),('D4',e),
    ('E4',q),('A4',q),('F#4',q), ('G4',h),('D4',q),
    ('G4',q),('G4',q),('G4',q), ('F#4',h),('F#4',q), ('G4',q),('F#4',q),('E4',q), ('D4',h),('A4',q),
    ('B4',q),('A4',q),('G4',q), ('D5',q),('D4',q),('D4',e),('D4',e), ('E4',q),('A4',q),('F#4',q), ('G4',dh)],
    ['D7', 'G','C','A7','D', 'Em','C','Am D7','G', 'G','D','A7','D', 'G','D7','C D7','G'],
    'waltz', key=0, verses=3, lift=1)

# O Christmas Tree (O Tannenbaum, German folk tune). 3/4, F major; the first bar is its pickup.
_ot_a = [('F4',de),('F4',s16),('F4',dq),('G4',e), ('A4',de),('A4',s16),('A4',dq),('A4',e),
         ('G4',e),('A4',e),('Bb4',q),('E4',q)]
o_christmas_tree = Carol('O Christmas Tree', 100, 3, [('r',h),('C4',q)] + _ot_a +
    [('G4',q),('F4',q),('C5',e),('C5',e),
     ('C5',e),('A4',e),('D5',dq),('C5',e), ('C5',e),('Bb4',e),('Bb4',dq),('Bb4',e),
     ('Bb4',e),('G4',e),('C5',dq),('Bb4',e), ('Bb4',e),('A4',e),('A4',q),('C4',q)] + _ot_a + [('G4',q),('F4',h)],
    ['C7', 'F','F','C7','F', 'F','C7','C7','F', 'F','F','C7','F'],
    'waltz', key=0, verses=3, lift=0)

BATCH1 = [('silent_night', silent_night), ('deck_the_halls', deck_the_halls), ('we_wish_you', we_wish_you),
          ('o_christmas_tree', o_christmas_tree)]

# ---- batch 2 ----
# Joy to the World (tune: Antioch, Lowell Mason 1839 after Handel). 2/4, D major.
joy_to_the_world = Carol('Joy to the World', 100, 2, [
    ('D5',q),('C#5',de),('B4',s16), ('A4',dq),('G4',e), ('F#4',q),('E4',q), ('D4',dq),('A4',e),
    ('B4',dq),('B4',e), ('C#5',dq),('C#5',e), ('D5',dq),('D5',e), ('D5',e),('C#5',e),('B4',e),('A4',e),
    ('A4',de),('G4',s16),('F#4',e),('D5',e), ('D5',e),('C#5',e),('B4',e),('A4',e), ('A4',de),('G4',s16),('F#4',e),('F#4',e),
    ('F#4',e),('F#4',e),('F#4',e),('F#4',s16),('G4',s16), ('A4',dq),('G4',s16),('F#4',s16),
    ('E4',e),('E4',e),('E4',e),('E4',s16),('F#4',s16), ('G4',dq),('F#4',s16),('E4',s16),
    ('D4',e),('D5',q),('B4',e), ('A4',de),('G4',s16),('F#4',e),('G4',e), ('F#4',q),('E4',q), ('D4',h)],
    ['D','D','D A7','D', 'G','A','D','D', 'D','D','D','D', 'D','A7','A7','D G', 'D A7','D A7','D'],
    'march', key=0, verses=3, lift=1)

# The First Noel (English, 18th century or older). 3/4, D major; the first bar is its pickup.
_fn_v = [('D4',dq),('E4',e),('F#4',e),('G4',e), ('A4',h),('B4',e),('C#5',e), ('D5',q),('C#5',q),('B4',q),
         ('A4',h),('B4',e),('C#5',e), ('D5',q),('C#5',q),('B4',q), ('A4',q),('B4',q),('C#5',q), ('D5',q),('A4',q),('G4',q),
         ('F#4',h),('F#4',e),('E4',e)]
first_noel = Carol('The First Noel', 104, 3, [('r',q),('F#4',q),('E4',q)] + _fn_v + _fn_v +
    [('D4',dq),('E4',e),('F#4',e),('G4',e), ('A4',h),('D5',e),('C#5',e), ('B4',h),('B4',q), ('A4',dh),
     ('D5',q),('C#5',q),('B4',q), ('A4',q),('B4',q),('C#5',q), ('D5',q),('A4',q),('G4',q), ('F#4',dh)],
    ['D'] + ['D','D','Bm','D','Bm','A','G A7','D'] * 2 + ['D','D','G','D','Bm','A','G A7','D'],
    'waltz', key=0, verses=2, lift=0)

# Good King Wenceslas (tune: Tempus adest floridum, 1582). 4/4, G major.
_gk_a = [('G4',q),('G4',q),('G4',q),('A4',q), ('G4',q),('G4',q),('D4',h), ('E4',q),('D4',q),('E4',q),('F#4',q), ('G4',h),('G4',h)]
good_king = Carol('Good King Wenceslas', 112, 4, _gk_a + _gk_a +
    [('D5',q),('C5',q),('B4',q),('A4',q), ('B4',q),('A4',q),('G4',h), ('E4',q),('D4',q),('E4',q),('F#4',q), ('G4',h),('G4',h),
     ('D4',q),('D4',q),('E4',q),('F#4',q), ('G4',q),('G4',q),('A4',h), ('D5',q),('C5',q),('B4',q),('A4',q), ('G4',h),('C5',h), ('G4',w)],
    ['G','G','Em D','G', 'G','G','Em D','G', 'G D','G','C D','G', 'G D','G D','G D','G C','G'],
    'march', key=0, verses=3, lift=2)

# God Rest Ye Merry Gentlemen (English, 18th century). 4/4, E minor; the first bar is its pickup.
_gr_a = [('E4',q),('B4',q),('B4',q),('A4',q), ('G4',q),('F#4',q),('E4',q),('D4',q), ('E4',q),('F#4',q),('G4',q),('A4',q)]
god_rest_ye = Carol('God Rest Ye Merry Gentlemen', 116, 4, [('r',dh),('E4',q)] + _gr_a + [('B4',dh),('E4',q)] + _gr_a +
    [('B4',dh),('B4',q),
     ('C5',q),('A4',q),('B4',q),('C5',q), ('D5',q),('E5',q),('B4',q),('A4',q), ('G4',q),('E4',q),('F#4',q),('G4',q),
     ('A4',h),('G4',q),('A4',q), ('B4',h),('C5',q),('B4',q), ('B4',q),('A4',q),('G4',q),('F#4',q), ('E4',h),('G4',q),('F#4',q),
     ('E4',h),('A4',h), ('G4',h),('A4',q),('B4',q), ('C5',q),('B4',q),('A4',q),('G4',q), ('F#4',h),('E4',h)],
    ['B7', 'Em','Em D','C D','Em', 'Em','Em D','C D','Em', 'C','G D','Em','D', 'G','Em B7','Em D','Em D', 'Em','C','B7 Em'],
    'march', key=0, verses=3, lift=0)

BATCH2 = [('joy_to_the_world', joy_to_the_world), ('first_noel', first_noel), ('good_king', good_king),
          ('god_rest_ye', god_rest_ye)]
