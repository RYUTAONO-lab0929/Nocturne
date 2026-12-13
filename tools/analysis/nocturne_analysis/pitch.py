# SPDX-License-Identifier: AGPL-3.0-only
"""Fundamental frequency, pitch tracks and pitch drift.

estimate_f0: a YIN-style cumulative-mean-normalised difference function
gives a coarse period (robust against octave errors when harmonics are
strong); the estimate is then refined to the interpolated peak of a
Blackman-Harris spectrum zero-padded 8x, searched within +-search_cents of
the coarse value. If that range holds no local spectral maximum within
60 dB of the strongest partial (e.g. a missing fundamental), the parabolically interpolated YIN period is returned
instead (accurate to about 0.5 cent rather than 0.01 cent).

Length rule: YIN needs at least 2 periods of the lowest candidate; for short
signals the lowest candidate is raised to 2*sr/len (so a 30 ms signal can
still find >= 67 Hz). too_short_for() tells callers when a signal cannot
hold fmin. For the spectral refinement to reach 0.01 cent the analysed
segment should span >= 8 periods; pitch_track sizes its frames accordingly.
"""
from __future__ import annotations

import numpy as np
from scipy import signal

from .audio_io import as_mono
from .spectrum import magnitude_spectrum, next_pow2, peak_frequency

_NOTES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
MIN_PERIODS = 8


def cents(f, ref) -> np.ndarray:
    """1200*log2(f/ref)."""
    return 1200.0 * np.log2(np.asarray(f, dtype=np.float64) / ref)


def note_name(f_hz: float, a4: float = 440.0) -> tuple[str, float]:
    """Nearest equal-tempered note (A4 = a4) and the offset in cents."""
    midi = 69.0 + 12.0 * np.log2(f_hz / a4)
    n = int(np.round(midi))
    return f"{_NOTES[n % 12]}{n // 12 - 1}", float(100.0 * (midi - n))


def too_short_for(n_samples: int, sr: float, fmin: float) -> bool:
    """True if a signal of n_samples cannot hold two periods of fmin."""
    return n_samples < 2 * int(np.ceil(sr / fmin))


def _yin_period(x: np.ndarray, sr: float, fmin: float, fmax: float, threshold: float = 0.1) -> float | None:
    tau_min = max(2, int(np.floor(sr / fmax)))
    tau_max = min(int(np.ceil(sr / fmin)), len(x) // 2)
    if tau_max <= tau_min + 1:
        return None
    w = min(len(x) - tau_max, 4 * tau_max)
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


def estimate_f0(x, sr: float, fmin: float = 20.0, fmax: float | None = None, hint: float | None = None,
                search_cents: float = 50.0) -> float:
    """Fundamental frequency (Hz) of a steady, periodic signal (channels
    averaged); fmax defaults to 0.45*sr. With `hint`, the YIN stage is
    skipped and the spectral peak is searched within +-search_cents of the
    hint; nan if that range has no local maximum within 60 dB of the
    strongest partial. Returns nan if no
    periodicity is found."""
    x = as_mono(x)
    x = x - x.mean()
    if not np.any(x):
        return float("nan")
    fmax = 0.45 * sr if fmax is None else fmax
    yin_f0 = None
    if hint is None:
        period = _yin_period(x, sr, fmin, fmax)
        if period is None:
            return float("nan")
        hint = yin_f0 = sr / period
        # At short periods YIN is only good to about a sample: widen the search to +-1 sample.
        search_cents = max(search_cents, 1200.0 * np.log2((period + 1.0) / period))
    r = 2.0 ** (search_cents / 1200.0)
    f, m = magnitude_spectrum(x, sr, n_fft=min(next_pow2(8 * len(x)), 1 << 22))
    f0 = peak_frequency(f, m, hint / r, hint * r, min_rel_db=60.0)
    if not np.isfinite(f0) and yin_f0 is not None:
        return float(yin_f0)
    return f0


def pitch_track(x, sr: float, frame_s: float | None = None, hop_s: float | None = None, fmin: float = 20.0,
                fmax: float | None = None, hint: float | None = None, search_cents: float = 100.0,
                gate_db: float = -40.0, max_step_db: float = 6.0) -> tuple[np.ndarray, np.ndarray]:
    """f0 per frame. Without a hint, the whole-signal f0 is used as the hint
    for every frame (+-search_cents). Frames whose RMS is more than gate_db
    below the loudest frame, or whose two halves differ in RMS by more than
    max_step_db (onsets, note ends), are not analysed (nan). Frames where the hint
    range has no spectral peak fall back to a per-frame YIN estimate in
    [hint/2, 2*hint]. frame_s defaults to max(0.1 s, 8 periods of the
    hint); hop_s to frame_s/2. Returns (frame_centre_times_s, f0_hz).

    Each frame averages the pitch over its length, so drift depth is only
    accurate for modulation slower than about 1 / (2 * frame_s) (5 Hz for
    0.1 s frames). Faster vibrato reads shallow: +-30 cents at 6 Hz reads
    +-25 to +-26.5 cents with the default 0.1 s frames
    and hop (depending on the start phase); pass a shorter
    frame_s (still >= 8 periods) to follow it, e.g. 0.025 s reads within
    0.5 cent."""
    x = as_mono(x)
    if hint is None:
        hint = estimate_f0(x, sr, fmin, fmax)
    if frame_s is None:
        frame_s = max(0.1, MIN_PERIODS / hint) if np.isfinite(hint) else 0.1
    hop_s = frame_s / 2.0 if hop_s is None else hop_s
    frame, hop = int(round(frame_s * sr)), int(round(hop_s * sr))
    if len(x) < frame:
        raise ValueError("signal shorter than one frame")
    n = 1 + (len(x) - frame) // hop
    times = (np.arange(n) * hop + frame / 2.0) / sr
    f0 = np.full(n, np.nan)
    if not np.isfinite(hint):
        return times, f0
    segs = [x[i * hop:i * hop + frame] for i in range(n)]
    rms = np.array([np.sqrt(np.mean((s - s.mean()) ** 2)) for s in segs])
    half = frame // 2
    h1 = np.array([np.sqrt(np.mean(s[:half] ** 2)) for s in segs])
    h2 = np.array([np.sqrt(np.mean(s[half:] ** 2)) for s in segs])
    gate = rms.max() * 10.0 ** (gate_db / 20.0)
    steady = np.minimum(h1, h2) >= np.maximum(h1, h2) * 10.0 ** (-max_step_db / 20.0)
    for i, seg in enumerate(segs):
        if rms[i] <= gate or rms[i] == 0.0 or not steady[i]:
            continue
        f0[i] = estimate_f0(seg, sr, hint=hint, search_cents=search_cents)
        if not np.isfinite(f0[i]):
            f0[i] = estimate_f0(seg, sr, fmin=hint / 2.0, fmax=hint * 2.0)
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
