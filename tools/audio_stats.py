#!/usr/bin/env python3
"""Summarise a 16-bit stereo WAV from jimos-render: levels, clipping, DC,
stereo correlation and spectral brightness per window. Standard library only.

usage: audio_stats.py <file.wav> [window_ms]          table per window
       audio_stats.py --tone <file.wav> <f0_hz> [start_s]
           harmonic analysis of a steady tone: energy at harmonics of f0
           versus everything else up to 20 kHz (aliasing and noise)
"""
from __future__ import annotations

import cmath
import math
import struct
import sys
import wave


def read(path: str) -> tuple[int, list[int], list[int]]:
    with wave.open(path, "rb") as w:
        if w.getnchannels() != 2 or w.getsampwidth() != 2:
            raise SystemExit("expected 16-bit stereo")
        rate = w.getframerate()
        raw = w.readframes(w.getnframes())
    samples = struct.unpack(f"<{len(raw) // 2}h", raw)
    return rate, list(samples[0::2]), list(samples[1::2])


def fft(x: list[complex]) -> list[complex]:
    n = len(x)
    if n == 1:
        return x
    even, odd = fft(x[0::2]), fft(x[1::2])
    out = [0j] * n
    for k in range(n // 2):
        t = cmath.exp(-2j * math.pi * k / n) * odd[k]
        out[k], out[k + n // 2] = even[k] + t, even[k] - t
    return out


def power_spectrum(x: list[int], n: int) -> list[float]:
    """Blackman-Harris windowed power spectrum of the first n samples."""
    a = (0.35875, 0.48829, 0.14128, 0.01168)
    win = [a[0] - a[1] * math.cos(2 * math.pi * i / n) + a[2] * math.cos(4 * math.pi * i / n)
           - a[3] * math.cos(6 * math.pi * i / n) for i in range(n)]
    spec = fft([complex(x[i] * win[i]) for i in range(n)])
    return [abs(c) ** 2 for c in spec[: n // 2]]


def db(value: float) -> float:
    return 10 * math.log10(value) if value > 0 else -999.0


def windows(path: str, window_ms: float) -> None:
    rate, left, right = read(path)
    size = int(rate * window_ms / 1000)
    full = 32767.0
    print(f"{path}: {len(left) / rate:.2f} s at {rate} Hz")
    print(" time   peakL  peakR   rmsL   rmsR  corr  clips  dcL(dB)  centroid")
    total_clips = 0
    for start in range(0, len(left) - size + 1, size):
        l, r = left[start:start + size], right[start:start + size]
        peak_l = max(abs(v) for v in l) / full
        peak_r = max(abs(v) for v in r) / full
        rms_l = math.sqrt(sum(v * v for v in l) / size) / full
        rms_r = math.sqrt(sum(v * v for v in r) / size) / full
        clips = sum(1 for v in l + r if v >= 32767 or v <= -32768)
        total_clips += clips
        dc_l = abs(sum(l) / size) / full
        sl, sr = sum(l), sum(r)
        cov = sum(a * b for a, b in zip(l, r)) - sl * sr / size
        var = math.sqrt(max(1e-9, (sum(a * a for a in l) - sl * sl / size)
                            * (sum(b * b for b in r) - sr * sr / size)))
        n = 1 << (size.bit_length() - 1)
        spec = power_spectrum(l, n)
        total = sum(spec) or 1.0
        centroid = sum(i * p for i, p in enumerate(spec)) / total * rate / n
        print(f"{start / rate:5.2f}  {db(peak_l ** 2):6.1f} {db(peak_r ** 2):6.1f} "
              f"{db(rms_l ** 2):6.1f} {db(rms_r ** 2):6.1f}  {cov / var:5.2f}  {clips:5d}  "
              f"{db(dc_l ** 2):7.1f}  {centroid:7.0f} Hz")
    print(f"clipped samples: {total_clips}")


def tone(path: str, f0: float, start_s: float) -> None:
    """Energy within +-3 bins of each harmonic of f0 versus all other bins up to 20 kHz."""
    rate, left, _ = read(path)
    n = 8192
    first = int(start_s * rate)
    spec = power_spectrum(left[first:first + n], n)
    bin_hz = rate / n
    harmonic = [False] * len(spec)
    h = 1
    while h * f0 < rate / 2:
        centre = round(h * f0 / bin_hz)
        for k in range(centre - 3, centre + 4):
            if 0 <= k < len(spec):
                harmonic[k] = True
        h += 1
    fundamental = sum(spec[k] for k in range(round(f0 / bin_hz) - 3, round(f0 / bin_hz) + 4))
    print(f"{path}: f0 {f0:.1f} Hz, window {n} at {start_s:.2f} s")
    cells = []
    for limit in (5000, 10000, 20000):
        top = int(limit / bin_hz)
        inharmonic = sum(spec[k] for k in range(4, top) if not harmonic[k])
        cells.append(f"<{limit // 1000}k {db(inharmonic / fundamental):6.1f}")
    top = int(20000 / bin_hz)
    worst = max((spec[k], k) for k in range(4, top) if not harmonic[k])
    print("  non-harmonic energy, dB re fundamental: " + "   ".join(cells))
    print(f"  worst single non-harmonic bin: {db(worst[0] / fundamental):6.1f} dB at {worst[1] * bin_hz:.0f} Hz")
    # Sawtooth droop: an ideal saw's harmonic k has 1/k of the fundamental's amplitude,
    # so k^2 * power(k) / power(1) is 0 dB; band-limiting pulls the top harmonics below that.
    cells = []
    for target in (5000, 10000, 15000, 20000):
        k = max(1, round(target / f0))
        if k * f0 >= rate / 2:
            continue
        centre = round(k * f0 / bin_hz)
        power = sum(spec[j] for j in range(centre - 3, centre + 4))
        cells.append(f"{k * f0 / 1000:.1f}k {db(power * k * k / fundamental):+5.1f}")
    print("  saw harmonic level re 1/k, dB: " + "   ".join(cells))


def main(argv: list[str]) -> int:
    if len(argv) >= 4 and argv[1] == "--tone":
        tone(argv[2], float(argv[3]), float(argv[4]) if len(argv) > 4 else 0.5)
    elif len(argv) >= 2:
        windows(argv[1], float(argv[2]) if len(argv) > 2 else 250.0)
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
