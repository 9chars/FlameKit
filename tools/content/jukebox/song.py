# Juke Box music: a song as notes per instrument (beats), rendered with real recorded instruments (sampler.py,
# VSCO 2 CE, CC0) and, for sleigh bells only, the GeneralUser GS SoundFont (free for music creation).
import numpy as np, mido, tinysoundfont, subprocess, random
from sampler import Mix, save, SR
from insts import load

NOTE = {'C': 0, 'C#': 1, 'Db': 1, 'D': 2, 'D#': 3, 'Eb': 3, 'E': 4, 'F': 5, 'F#': 6, 'Gb': 6, 'G': 7, 'G#': 8, 'Ab': 8,
        'A': 9, 'A#': 10, 'Bb': 10, 'B': 11}
CH = {'': [0, 4, 7], 'm': [0, 3, 7], '7': [0, 4, 7, 10], 'maj7': [0, 4, 7, 11], 'm7': [0, 3, 7, 10], 'dim': [0, 3, 6],
      'sus4': [0, 5, 7], '6': [0, 4, 7, 9], 'dim7': [0, 3, 6, 9], 'aug': [0, 4, 8]}
GU_SF2 = '/tmp/sf/gu/GeneralUser-GS.sf2'


def midi(n):
    return 12 * (int(n[-1]) + 1) + NOTE[n[:-1]]


def chord(sym):
    """'G', 'D7', 'Em', 'F#dim', 'C/G' (slash: the bass note) -> (root pitch class, intervals, bass pitch class)."""
    bass = None
    if '/' in sym: sym, b = sym.split('/'); bass = NOTE[b]
    root = sym[:2] if len(sym) > 1 and sym[1] in '#b' else sym[:1]
    r = NOTE[root]
    return r, CH[sym[len(root):]], (bass if bass is not None else r)


class Song:
    def __init__(self, bpm, swing=0.0):
        self.bpm, self.swing, self.ev, self.bells = bpm, swing, [], []
        self.bell_level = 0.12  # (owner 2026-12-11 13:31 "the sleigh bells are too loud and annoying": was 0.35)

    def sec(self, beat):
        if self.swing:  # swung eighths: the off-beat eighth a little late
            b, f = divmod(beat, 1.0)
            if abs(f - 0.5) < 1e-6: beat = b + 0.5 + self.swing
        return beat * 60.0 / self.bpm

    def note(self, inst, beat, dur, pitch, vel):
        self.ev.append((inst, beat, dur, pitch, vel))

    def line(self, inst, beat, notes, vel=90, shift=0, legato=1.0):
        """notes: [(name or [names] or 'r', beats)]; returns the beat after."""
        for n, d in notes:
            if n != 'r':
                for p in (n if isinstance(n, (list, tuple)) else [n]):
                    self.note(inst, beat, d * legato, midi(p) + shift, vel)
            beat += d
        return beat

    def bell(self, beat, vel):
        self.bells.append((beat, vel))

    def render(self, out_base, insts=None):
        insts = insts or load()
        end = max([self.sec(b + d) for _, b, d, _, _ in self.ev] + [0]) + 6
        mix = Mix(end)
        for inst, b, d, p, v in self.ev:
            mix.note(insts[inst], self.sec(b), d * 60.0 / self.bpm, p, v)
        out = mix.render()
        if self.bells: out = self._add_bells(out)
        out = out / max(1e-6, np.abs(out).max()) * 0.9
        save(out, out_base + '.wav')
        subprocess.run(['ffmpeg', '-y', '-loglevel', 'error', '-i', out_base + '.wav', '-af',
                        'acompressor=threshold=-18dB:ratio=2.5:attack=20:release=250,loudnorm=I=-16:TP=-1.5',
                        '-c:a', 'libmp3lame', '-q:a', '2', out_base + '.mp3'], check=True)

    def _add_bells(self, out):
        """Sleigh bells (GM drum 83) from the SoundFont, at the song's beats, a little humanized."""
        mf = mido.MidiFile(ticks_per_beat=480); tr = mido.MidiTrack(); mf.tracks.append(tr)
        tr.append(mido.MetaMessage('set_tempo', tempo=mido.bpm2tempo(60)))  # 1 beat = 1 s: times in seconds
        tr.append(mido.Message('control_change', channel=9, control=91, value=60))
        evs = []
        for b, v in self.bells:
            t = max(0.0, self.sec(b) + random.gauss(0, 0.004))
            evs += [(t, mido.Message('note_on', channel=9, note=83, velocity=v)),
                    (t + 0.2, mido.Message('note_off', channel=9, note=83, velocity=0))]
        evs.sort(key=lambda e: e[0]); last = 0
        for t, m in evs:
            tick = int(round(t * 480)); tr.append(m.copy(time=tick - last)); last = tick
        mf.save('/tmp/bells.mid')
        synth = tinysoundfont.Synth(samplerate=SR); synth.sfload(GU_SF2)
        seq = tinysoundfont.Sequencer(synth); seq.midi_load('/tmp/bells.mid')
        n = len(out); chunks = []
        for i in range(0, n, 4096):
            chunks.append(np.frombuffer(synth.generate(min(4096, n - i)), dtype=np.float32).copy())
        bells = np.concatenate(chunks).reshape(-1, 2)[:n]
        return out + bells * (self.bell_level * np.abs(out).max() / max(1e-6, np.abs(bells).max()))
