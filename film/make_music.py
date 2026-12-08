"""The dry music for the demo film, synthesized from scratch (no samples): drums, bass, an electric-piano chord part and
a short lead line, 96 BPM in A minor. Writes film/music.f32 (raw interleaved stereo float, 48 kHz) and film/music.wav.

    python3 film/make_music.py [seconds]
"""
import os
import sys
import wave

import numpy as np

SR = 48000
BPM = 96
HERE = os.path.dirname(os.path.abspath(__file__))
SECONDS = float(sys.argv[1]) if len(sys.argv) > 1 else 180.0
N = int(SR * SECONDS)
beat = 60.0 / BPM
rng = np.random.default_rng(7)
L = np.zeros(N)
R = np.zeros(N)


def add(sig, t, pan=0.0, gain=1.0):
    i = int(t * SR)
    if i >= N:
        return
    sig = sig[: N - i] * gain
    L[i:i + len(sig)] += sig * np.sqrt(0.5 * (1 - pan))
    R[i:i + len(sig)] += sig * np.sqrt(0.5 * (1 + pan))


def env(n, a, d):
    t = np.arange(n) / SR
    return np.minimum(1.0, t / max(a, 1e-4)) * np.exp(-t / d)


def kick():
    n = int(0.45 * SR)
    t = np.arange(n) / SR
    f = 48 + 110 * np.exp(-t / 0.035)
    ph = 2 * np.pi * np.cumsum(f) / SR
    return np.sin(ph) * env(n, 0.001, 0.16) * 0.9


def snare():
    n = int(0.3 * SR)
    t = np.arange(n) / SR
    noise = rng.standard_normal(n)
    noise = np.convolve(noise, [0.5, -0.5], "same")       # brighter
    body = np.sin(2 * np.pi * 185 * t) * env(n, 0.001, 0.05)
    return (noise * env(n, 0.001, 0.07) * 0.35 + body * 0.5) * 0.8


def hat(open_=False):
    n = int((0.25 if open_ else 0.06) * SR)
    noise = rng.standard_normal(n)
    noise = noise - np.convolve(noise, np.ones(6) / 6, "same")   # high-pass
    return noise * env(n, 0.0005, 0.09 if open_ else 0.018) * 0.35


def onepole_lp(x, fc):
    from scipy.signal import lfilter
    a = 1 - np.exp(-2 * np.pi * fc / SR)
    return lfilter([a], [1, -(1 - a)], x)


def bass(freq, dur):
    n = int(dur * SR)
    t = np.arange(n) / SR
    saw = 2 * ((freq * t) % 1.0) - 1
    sub = np.sin(2 * np.pi * freq * t)
    pluck = np.exp(-t / 0.08)        # brighter at the start of the note
    x = (onepole_lp(saw, 420) * (1 - pluck) + onepole_lp(saw, 1600) * pluck) * 0.6 + sub * 0.5
    return x * env(n, 0.004, dur * 0.9) * 0.55


def epiano(freqs, dur):
    n = int(dur * SR)
    t = np.arange(n) / SR
    x = np.zeros(n)
    for f in freqs:
        mod = np.sin(2 * np.pi * f * 1.0 * t) * 1.6 * np.exp(-t / 0.25)
        x += np.sin(2 * np.pi * f * t + mod) * (1 + 0.003 * np.sin(2 * np.pi * 5 * t))
    return x / len(freqs) * env(n, 0.003, 0.9) * 0.9


def lead(freq, dur):
    n = int(dur * SR)
    t = np.arange(n) / SR
    vib = 1 + 0.004 * np.sin(2 * np.pi * 5.5 * t) * np.minimum(1, t / 0.3)
    ph = 2 * np.pi * np.cumsum(freq * vib) / SR
    x = np.sin(ph) + 0.3 * np.sin(2 * ph) + 0.12 * np.sin(3 * ph)
    return x * np.minimum(1, t / 0.02) * np.minimum(1, (dur - t) / 0.05) * 0.35


def hz(note):   # MIDI note
    return 440.0 * 2 ** ((note - 69) / 12)


# A minor: Am7 | Fmaj7 | C | G (two beats each... one bar each)
chords = [[57, 60, 64, 67], [53, 57, 60, 64], [55, 60, 64, 67], [55, 59, 62, 67]]
roots = [45, 41, 48, 43]
melody = [(0, 76, 1.5), (1.5, 74, 0.5), (2, 72, 1), (3, 69, 1), (4, 72, 1.5), (5.5, 74, 0.5), (6, 76, 2),
          (8, 79, 1), (9, 77, 1), (10, 76, 1.5), (11.5, 74, 0.5), (12, 72, 2), (14, 71, 2)]
KICK, SNARE = kick(), snare()
bar = 4 * beat
nbars = int(SECONDS / bar) + 1
for b in range(nbars):
    t0 = b * bar
    section = (b // 8) % 4          # 8-bar sections: 0 sparse, 1 full, 2 full + lead, 3 breakdown
    c = b % 4
    for k in range(4):
        tb = t0 + k * beat
        if section != 3 or k == 0:
            add(KICK, tb, 0, 1.0 if k in (0, 2) or section else 0.0)
        if k in (1, 3) and section != 3:
            add(SNARE, tb, 0.05)
        for h in range(2):
            add(hat(open_=(h == 1 and k == 3)), tb + h * beat / 2 + (0.012 if h else 0), 0.35, 0.8 if section else 0.5)
    # bass: root on 1, octave pickup
    if section != 3:
        add(bass(hz(roots[c]), beat * 1.5), t0, 0)
        add(bass(hz(roots[c]), beat * 0.5), t0 + beat * 1.5, 0, 0.8)
        add(bass(hz(roots[c] + 12), beat * 0.5), t0 + beat * 2.5, 0, 0.7)
        add(bass(hz(roots[c]), beat), t0 + beat * 3, 0, 0.8)
    # chords: off-beat stabs
    for k in (0.5, 1.5, 2.75):
        add(epiano([hz(n) for n in chords[c]], beat * 0.9), t0 + k * beat, -0.3)
    # lead over the third section
    if section == 2:
        if b % 4 == 0:
            for (start, note, dur) in melody:
                add(lead(hz(note), dur * beat), t0 + start * beat, 0.25)

x = np.stack([L, R], axis=1)
x *= 0.7 / max(1e-9, np.max(np.abs(x)))          # peak -3 dBFS
x[: int(0.01 * SR)] *= np.linspace(0, 1, int(0.01 * SR))[:, None]
x.astype(np.float32).tofile(os.path.join(HERE, "music.f32"))
with wave.open(os.path.join(HERE, "music.wav"), "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(SR)
    w.writeframes((x * 32767).astype(np.int16).tobytes())
print(f"wrote film/music.f32 and music.wav: {SECONDS:.0f} s, rms {np.sqrt(np.mean(x ** 2)):.3f}")
