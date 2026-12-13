# SPDX-License-Identifier: AGPL-3.0-only
"""Fundamental frequency, pitch tracks and pitch drift.

estimate_f0: a YIN-style cumulative-mean-normalised difference function
gives a coarse period (robust against octave errors when harmonics are
strong); the estimate is then refined to the interpolated peak of a
Blackman-Harris spectrum zero-padded 8x, searched within +-search_cents of
the coarse value. For steady tones this is accurate to well under 0.01 cent
(see tests/test_pitch.py for the tolerances that are enforced).
"""
from __future__ import annotations

import numpy as np
from scipy import signal

from .audio_io import as_mono
from .spectrum import magnitude_spectrum, next_pow2, peak_frequency

_NOTES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]


def cents(f, ref) -> np.ndarray:
    """1200*log2(f/ref)."""
    return 1200.0 * np.log2(np.asarray(f, dtype=np.float64) / ref)


def note_name(f_hz: float, a4: float = 440.0) -> tuple[str, float]:
    """Nearest equal-tempered note (A4 = a4) and the offset in cents."""
    midi = 69.0 + 12.0 * np.log2(f_hz / a4)
    n = int(np.round(midi))
    return f"{_NOTES[n % 12]}{n // 12 - 1}", float(100.0 * (midi - n))


def _yin_period(x: np.ndarray, sr: float, fmin: float, fmax: float, threshold: float = 0.1) -> float | None:
    tau_min = max(2, int(np.floor(sr / fmax)))
    tau_max = int(np.ceil(sr / fmin))
    w = min(len(x) - tau_max, 4 * tau_max)
    if w < tau_max:
        return None
    seg = x[:w + tau_max]
    cross = signal.correlate(seg, x[:w], mode="valid", method="fft")[:tau_max + 1]
    sq = np.concatenate(([0.0], np.cumsum(seg * seg)))
    e0 = sq[w]
    taus = np.arange(tau_max + 1)
    e_tau = sq[taus + w] - sq[taus]
    d = np.maximum(e0 + e_tau - 2.0 * cross, 0.0)
    cmndf = np.ones_like(d)
    csum = np.cumsum(d[1:])
    cmndf[1:] = d[1:] * np.arange(1, tau_max + 1) / np.where(csum > 0, csum, 1.0)
    rng = np.arange(tau_min, tau_max + 1)
    below = rng[cmndf[rng] < threshold]
    if below.size:
        t = int(below[0])
        while t + 1 <= tau_max and cmndf[t + 1] < cmndf[t]:
            t += 1
    else:
        t = int(rng[np.argmin(cmndf[rng])])
    if cmndf[t] > 0.5:
        return None  # no periodicity
    if 0 < t < tau_max:  # parabolic interpolation
        a, b, c = cmndf[t - 1:t + 2]
        den = a - 2 * b + c
        return t + (0.5 * (a - c) / den if den != 0 else 0.0)
    return float(t)


def estimate_f0(x, sr: float, fmin: float = 20.0, fmax: float = 5000.0, hint: float | None = None,
                search_cents: float = 50.0) -> float:
    """Fundamental frequency (Hz) of a steady, periodic signal (channels
    averaged). With `hint`, the YIN stage is skipped and the spectral peak is
    searched within +-search_cents of the hint. Returns nan if no
    periodicity is found."""
    x = as_mono(x)
    x = x - x.mean()
    if not np.any(x):
        return float("nan")
    if hint is None:
        period = _yin_period(x, sr, fmin, fmax)
        if period is None:
            return float("nan")
        hint = sr / period
    r = 2.0 ** (search_cents / 1200.0)
    f, m = magnitude_spectrum(x, sr, n_fft=min(next_pow2(8 * len(x)), 1 << 22))
    return peak_frequency(f, m, hint / r, hint * r)


def pitch_track(x, sr: float, frame_s: float = 0.1, hop_s: float = 0.05, fmin: float = 20.0,
                fmax: float = 5000.0, hint: float | None = None,
                search_cents: float = 100.0) -> tuple[np.ndarray, np.ndarray]:
    """f0 per frame. Without a hint, the whole-signal f0 is used as the hint
    for every frame (+-search_cents), which keeps tracks free of octave jumps.
    Returns (frame_centre_times_s, f0_hz); frames with no pitch are nan."""
    x = as_mono(x)
    frame, hop = int(round(frame_s * sr)), int(round(hop_s * sr))
    if len(x) < frame:
        raise ValueError("signal shorter than one frame")
    if hint is None:
        hint = estimate_f0(x, sr, fmin, fmax)
    n = 1 + (len(x) - frame) // hop
    times = (np.arange(n) * hop + frame / 2.0) / sr
    f0 = np.full(n, np.nan)
    if np.isfinite(hint):
        for i in range(n):
            seg = x[i * hop:i * hop + frame]
            if np.sqrt(np.mean((seg - seg.mean()) ** 2)) > 1e-6:
                f0[i] = estimate_f0(seg, sr, hint=hint, search_cents=search_cents)
    return times, f0


def drift_stats(times, f0, ref_hz: float | None = None) -> dict:
    """Pitch drift of a track in cents relative to ref_hz (default: the
    median f0): mean, std, min, max, peak-to-peak and linear slope (cents/s)."""
    times, f0 = np.asarray(times, dtype=np.float64), np.asarray(f0, dtype=np.float64)
    ok = np.isfinite(f0) & (f0 > 0)
    if ok.sum() < 2:
        raise ValueError("need at least two pitched frames")
    ref = float(np.median(f0[ok])) if ref_hz is None else float(ref_hz)
    c = cents(f0[ok], ref)
    slope = float(np.polyfit(times[ok], c, 1)[0])
    return {"ref_hz": ref, "frames": int(ok.sum()), "mean_cents": float(c.mean()), "std_cents": float(c.std()),
            "min_cents": float(c.min()), "max_cents": float(c.max()), "peak_to_peak_cents": float(np.ptp(c)),
            "slope_cents_per_s": slope}
