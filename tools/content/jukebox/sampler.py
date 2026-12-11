# Juke Box music: a sampler over real recorded instruments (VSCO 2 Community Edition, CC0: Versilian Studios) for the
# Juke Box's songs. Each note picks the nearest recorded pitch, the velocity layer and a round robin, is pitched by
# resampling, shaped (attack, release), placed in the stereo field and sent to a hall reverb.
import os, re, wave, glob, random
import numpy as np
from scipy.signal import fftconvolve, butter, sosfilt

SR = 44100
ROOT = '/tmp/sf/vsco'
NOTE = {'C': 0, 'C#': 1, 'D': 2, 'D#': 3, 'E': 4, 'F': 5, 'F#': 6, 'G': 7, 'G#': 8, 'A': 9, 'A#': 10, 'B': 11}


def read_wav(path):
    with wave.open(path) as w:
        n, ch, sw, sr = w.getnframes(), w.getnchannels(), w.getsampwidth(), w.getframerate()
        raw = w.readframes(n)
    if sw == 2: a = np.frombuffer(raw, np.int16).astype(np.float32) / 32768
    elif sw == 3:
        b = np.frombuffer(raw, np.uint8).reshape(-1, 3)
        a = (b[:, 0].astype(np.int32) | (b[:, 1].astype(np.int32) << 8) | (b[:, 2].astype(np.int32) << 16))
        a = np.where(a >= 1 << 23, a - (1 << 24), a).astype(np.float32) / (1 << 23)
    elif sw == 4: a = np.frombuffer(raw, np.int32).astype(np.float32) / (1 << 31)
    else: raise ValueError(path)
    a = a.reshape(-1, ch)
    if ch == 1: a = np.repeat(a, 2, axis=1)
    a = a[:, :2]
    if sr != SR:
        t = np.arange(int(len(a) * SR / sr)) * sr / SR
        a = np.stack([np.interp(t, np.arange(len(a)), a[:, c]) for c in range(2)], 1).astype(np.float32)
    return a


def detect_midi(a):
    """The sample's pitch (YIN-like, on 0.1-0.4 s), as a MIDI number."""
    x = a[int(0.1 * SR):int(0.45 * SR)].mean(1)
    if len(x) < 4000: x = a[:, 0][:16000]
    x = x - x.mean()
    n = len(x); maxlag = SR // 30
    d = np.array([np.sum((x[:n - maxlag] - x[l:n - maxlag + l]) ** 2) for l in range(1, maxlag)])
    cm = d * np.arange(1, maxlag) / np.maximum(np.cumsum(d), 1e-12)
    cand = np.where(cm < 0.15)[0]
    lag = (cand[0] if len(cand) else np.argmin(cm[20:]) + 20) + 1
    f = SR / lag
    return 69 + 12 * np.log2(f / 440)


class Instrument:
    """Samples of one instrument: pitched (nearest recorded note) or a list of hits (unpitched)."""

    def __init__(self, name, pattern, pitched=True, vel_re=r'_v(\d+)', release=0.25, attack=0.0, gain=1.0, pan=0.0,
                 reverb=0.25, sustain=True, name_octave_shift=0, detect=False, max_shift=4, midi_of=None, tune=False):
        self.name, self.pitched, self.release, self.attack, self.gain, self.pan, self.reverb = name, pitched, release, attack, gain, pan, reverb
        self.sustain, self.max_shift = sustain, max_shift
        self.samples = []  # (midi, vel_layer, path)
        self.fine = {}     # path -> the recording's tuning off its note (semitones)
        files = sorted(glob.glob(os.path.join(ROOT, pattern)))
        if not files: raise RuntimeError('no samples for ' + name + ': ' + pattern)
        for p in files:
            b = os.path.basename(p)
            vm = re.search(vel_re, b) if vel_re else None
            v = int(vm.group(1)) if vm else 1
            m = None
            if pitched and midi_of:
                m = midi_of(b)
            elif pitched:
                nm = re.search(r'(?<![A-Za-z])([A-G]#?)(-?\d)(?=[_.])', b)
                if nm and not detect: m = 12 * (int(nm.group(2)) + 1 + name_octave_shift) + NOTE[nm.group(1)]
                else: m = int(round(detect_midi(read_wav(p))))
            if pitched and tune and m is not None and m >= 48:  # in tune: the recording's own few cents off
                d = detect_midi(read_wav(p))
                fine = d - m
                self.fine[p] = fine if abs(fine) < 0.45 else 0.0
            self.samples.append((m, v, p))
        self.layers = sorted({v for _, v, _ in self.samples})
        self.cache = {}

    def pick(self, midi, vel):
        want = min(len(self.layers) - 1, int(vel / 128 * len(self.layers)))
        rank = {v: i for i, v in enumerate(self.layers)}
        if self.pitched:
            # the nearest recorded pitch first; the velocity layer asked for when it has one near (each layer step
            # away costs as much as 2.5 semitones of pitching)
            cost = lambda s: abs(s[0] - midi) + 2.5 * abs(rank[s[1]] - want)
            best = min(cost(s) for s in self.samples)
            s = random.choice([s for s in self.samples if cost(s) == best])
            if abs(s[0] - midi) > self.max_shift: return None, 0
            return s[2], round(midi - s[0] - self.fine.get(s[2], 0.0), 2)
        layer = self.layers[want]
        return random.choice([s for s in self.samples if s[1] == layer] or self.samples)[2], 0

    def audio(self, path, shift):
        key = (path, shift)
        if key not in self.cache:
            a = read_wav(path)
            # trim leading silence
            env = np.abs(a).max(1)
            start = int(np.argmax(env > 0.004 * env.max())); a = a[max(0, start - 64):]
            if shift:
                r = 2 ** (shift / 12)
                t = np.arange(0, len(a) - 1, r)
                a = np.stack([np.interp(t, np.arange(len(a)), a[:, c]) for c in range(2)], 1).astype(np.float32)
            self.cache[key] = a
        return self.cache[key]


class Mix:
    def __init__(self, seconds):
        self.dry = np.zeros((int(seconds * SR) + SR * 6, 2), np.float32)
        self.wet = np.zeros_like(self.dry)

    def note(self, inst, t, dur, midi, vel, human=True):
        if human:
            t += random.gauss(0, 0.006); vel = max(1, min(127, vel + random.randint(-6, 6)))
        path, shift = inst.pick(midi, vel)
        if path is None: return
        a = inst.audio(path, shift)
        if inst.sustain:
            n = min(len(a), int((dur + inst.release) * SR))
            seg = a[:n].copy()
            rel0 = max(0, min(n, int(dur * SR)))
            if n > rel0: seg[rel0:] *= np.linspace(1, 0, n - rel0)[:, None] ** 2
        else:
            seg = a.copy()
            if inst.release and dur is not None and len(seg) > int((dur + inst.release) * SR):  # damped (piano)
                end = int((dur + inst.release) * SR); rel0 = int(dur * SR)
                seg = seg[:end]; seg[rel0:] *= np.linspace(1, 0, end - rel0)[:, None] ** 2
        if inst.attack:
            k = min(len(seg), int(inst.attack * SR)); seg[:k] *= np.linspace(0, 1, k)[:, None]
        g = inst.gain * (vel / 127) ** 1.6
        pan = inst.pan
        lg, rg = np.cos((pan + 1) * np.pi / 4) * 1.414, np.sin((pan + 1) * np.pi / 4) * 1.414
        i0 = max(0, int(t * SR)); i1 = min(len(self.dry), i0 + len(seg)); seg = seg[:i1 - i0]
        out = seg * g; out[:, 0] *= lg; out[:, 1] *= rg
        self.dry[i0:i1] += out
        self.wet[i0:i1] += out * inst.reverb

    def render(self, hall=2.4):
        # a hall: decorrelated decaying noise per channel, darker as it decays, a 25 ms gap before it
        n = int(hall * SR); t = np.arange(n) / SR
        ir = np.zeros((n, 2), np.float32)
        sos = butter(2, 5000, 'low', fs=SR, output='sos')
        for c in range(2):
            noise = np.random.default_rng(7 + c).standard_normal(n).astype(np.float32)
            noise = sosfilt(sos, noise)
            ir[:, c] = noise * np.exp(-t * 6.9 / hall)
        ir[:int(0.025 * SR)] = 0
        ir /= np.sqrt((ir ** 2).sum(0, keepdims=True))
        wet = np.stack([fftconvolve(self.wet[:, c], ir[:, c])[:len(self.wet)] for c in range(2)], 1)
        out = self.dry + 0.55 * wet
        nz = np.where(np.abs(out).max(1) > 1e-4)[0]
        out = out[:nz[-1] + SR] if len(nz) else out
        return out / max(1e-6, np.abs(out).max()) * 0.9


def save(out, path):
    with wave.open(path, 'wb') as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes((np.clip(out, -1, 1) * 32767).astype(np.int16).tobytes())
