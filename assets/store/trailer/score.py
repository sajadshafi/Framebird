"""Synthesises the trailer's soundtrack (no samples, nothing to license).

    python score.py                 -> build/trailer/score-dry.wav (48 kHz stereo)

A slow chord progression on a detuned sine pad, soft noise whooshes at each scene
change, glassy chimes on the key moments and a low hit under the logo. Timings
match the scenes in trailer.html. The reverb is added by ffmpeg when mixing.
Pure standard library, so it runs anywhere.
"""

import math
import random
import struct
import wave
from pathlib import Path

RATE = 48_000
DURATION = 46.0
OUT = Path(__file__).resolve().parents[3] / "build" / "trailer" / "score-dry.wav"

# (start, end, frequencies in Hz): A -> D -> F#m -> E -> A
CHORDS = [
    (0.0, 11.5, [110.00, 164.81, 220.00, 277.18, 329.63]),
    (11.5, 22.4, [146.83, 220.00, 293.66, 369.99, 440.00]),
    (22.4, 34.0, [92.50, 185.00, 220.00, 277.18, 369.99]),
    (34.0, 40.0, [82.41, 164.81, 246.94, 329.63, 415.30]),
    (40.0, 46.0, [110.00, 164.81, 220.00, 277.18, 329.63, 440.00]),
]
CROSSFADE = 1.6
WHOOSHES = [5.5, 11.5, 17.5, 26.3, 34.0]
CHIMES = [(7.7, 1318.5), (22.4, 1760.0), (41.6, 1318.5)]
HIT = 40.0


def smoothstep(x):
    x = min(1.0, max(0.0, x))
    return x * x * (3 - 2 * x)


def chord_weight(t, start, end):
    """1 inside the chord's span, crossfading over CROSSFADE at each edge."""
    rise = 1.0 if start == 0 else smoothstep((t - start + CROSSFADE / 2) / CROSSFADE)
    fall = 1.0 if end >= DURATION else 1 - smoothstep((t - end + CROSSFADE / 2) / CROSSFADE)
    return rise * fall


def pad(t):
    total = 0.0
    for start, end, freqs in CHORDS:
        w = chord_weight(t, start, end)
        if w <= 0:
            continue
        for i, f in enumerate(freqs):
            level = 1.0 / (1 + i * 0.45)
            # Two slightly detuned voices per note give the slow, chorus-like shimmer.
            total += w * level * (math.sin(2 * math.pi * f * t) + math.sin(2 * math.pi * (f + 0.7) * t + i))
    swell = 0.82 + 0.18 * math.sin(2 * math.pi * t / 9.0)
    envelope = smoothstep(t / 5.0) * (1 - smoothstep((t - 43.5) / 2.5))
    build = 0.55 + 0.45 * smoothstep((t - 8) / 30)  # grows towards the logo
    return 0.055 * total * swell * envelope * build


def chime(t, start, freq):
    dt = t - start
    if dt < 0 or dt > 4:
        return 0.0
    tone = sum(math.sin(2 * math.pi * freq * m * dt) / (m * m) for m in (1, 2.01, 3.02))
    return 0.16 * tone * math.exp(-dt * 1.6) * min(1.0, dt * 200)


def hit(t):
    dt = t - HIT
    if dt < 0 or dt > 5:
        return 0.0
    freq = 38 + 30 * math.exp(-dt * 6)  # a falling sub, like a cinema "boom"
    return 0.55 * math.sin(2 * math.pi * freq * dt) * math.exp(-dt * 1.1) * min(1.0, dt * 100)


def main():
    rng = random.Random(11)
    samples = int(RATE * DURATION)
    low = [0.0, 0.0]  # one-pole filter state for the whooshes, per channel
    frames = bytearray()

    for n in range(samples):
        t = n / RATE
        base = pad(t) + hit(t) + sum(chime(t, s, f) for s, f in CHIMES)

        out = []
        for ch in range(2):
            # Whoosh: noise through a filter whose cutoff sweeps up and back down.
            w = 0.0
            for start in WHOOSHES:
                dt = t - (start - 0.7)
                if 0 <= dt <= 1.4:
                    env = math.sin(math.pi * dt / 1.4) ** 2
                    w = max(w, env)
            noise = rng.uniform(-1, 1)
            cutoff = 0.01 + 0.12 * w
            low[ch] += cutoff * (noise - low[ch])
            value = base + 0.9 * w * low[ch]
            # A hair of stereo: the right channel's pad is a few samples later.
            if ch == 1:
                value = base * 0.98 + 0.9 * w * low[ch]
            out.append(math.tanh(value * 1.2) * 0.85)
        frames += struct.pack("<hh", *(int(v * 32767) for v in out))

    OUT.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(OUT), "wb") as wav:
        wav.setnchannels(2)
        wav.setsampwidth(2)
        wav.setframerate(RATE)
        wav.writeframes(bytes(frames))
    print(f"wrote {OUT}")


if __name__ == "__main__":
    main()
