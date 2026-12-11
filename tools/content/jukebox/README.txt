The Juke Box's Christmas station (flamekit/music/christmas): original arrangements of public domain carols, rendered
here from real instrument recordings. Made 2026-12-11 (HANDOFF: the Juke Box).

Instruments: VSCO 2 Community Edition (CC0, github.com/sgossner/VSCO-2-CE; a sparse checkout of the instrument folders
into /tmp/sf/vsco, insts.py names them) and the sleigh bells from the GeneralUser GS sound font (free license;
/tmp/sf/gu/GeneralUser-GS.sf2, played with tinysoundfont). Python: tinysoundfont (pip --no-deps), mido, scipy, numpy;
ffmpeg with libvorbis.

  sampler.py   the sample player (pick a recording by pitch and velocity, humanize, the hall reverb)
  insts.py     the instruments (load())
  song.py      Song: notes, lines, bells; render() -> .wav and a mastered .mp3
  arr.py       Carol: the shared arranger (styles march/waltz/lullaby/hymn; no trumpet since 2026-12-11 17:54)
  carols.py    the carols (melody, chords, style)
  carol_of_the_bells.py, jb5.py (Jingle Bells, 160 bpm, no trumpet)
  render_batch.py [names...]   renders the carols

Into the game: each .wav -> ffmpeg -af "acompressor=threshold=-18dB:ratio=2.5:attack=20:release=250,loudnorm=I=-16:TP=-1.5"
-ar 44100 -ac 2 -c:a libvorbis -q:a 4 NN_name.ogg; playlist.txt "file<TAB>seconds<TAB>title" in play order.
