# SPDX-License-Identifier: AGPL-3.0-only
"""Magnitude spectrum, STFT, peak frequency, spectral centroid and
log-spectral distance.

Amplitude calibration: magnitudes are scaled by 2 / sum(window), so a steady
sine of peak amplitude A reads A at its bin (0 dBFS = a full-scale sine);
use n_fft >= 4 x the signal length (the default) to keep the scalloping
error of an off-bin sine small (Blackman-Harris: < 0.05 dB at 4x padding).
"""
from __future__ import annotations

import numpy as np
from scipy import signal

from .audio_io import as_mono


def next_pow2(n: int) -> int:
    return 1 << max(0, int(np.ceil(np.log2(max(1, n)))))


def to_db(a, floor: float = 1e-12) -> np.ndarray:
    """20*log10(|a|), floored to avoid -inf."""
    return 20.0 * np.log10(np.maximum(np.abs(np.asarray(a)).astype(np.float64), floor))


def _calibrated(X: np.ndarray, wsum: float, n_fft: int) -> np.ndarray:
    mag = 2.0 * np.abs(X) / wsum
    mag[..., 0] *= 0.5
    if n_fft % 2 == 0:
        mag[..., -1] *= 0.5
    return mag


def magnitude_spectrum(x, sr: float, window: str = "blackmanharris", n_fft: int | None = None,
                       pad: int = 4) -> tuple[np.ndarray, np.ndarray]:
    """One-sided amplitude spectrum of the whole signal (channels averaged).
    Returns (freqs_hz, magnitude) with magnitude in linear amplitude units."""
    x = as_mono(x)
    w = signal.get_window(window, len(x), fftbins=True)
    n_fft = n_fft or next_pow2(pad * len(x))
    X = np.fft.rfft(x * w, n_fft)
    return np.fft.rfftfreq(n_fft, 1.0 / sr), _calibrated(X, float(w.sum()), n_fft)


def stft(x, sr: float, frame: int = 2048, hop: int = 512, window: str = "hann",
         n_fft: int | None = None) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Short-time amplitude spectra. Frames start at sample 0 (no padding);
    times are frame centres. Returns (times_s, freqs_hz, mag[frames, bins])."""
    x = as_mono(x)
    if len(x) < frame:
        raise ValueError("signal shorter than one frame")
    n_fft = n_fft or frame
    w = signal.get_window(window, frame, fftbins=True)
    n_frames = 1 + (len(x) - frame) // hop
    idx = np.arange(frame)[None, :] + hop * np.arange(n_frames)[:, None]
    X = np.fft.rfft(x[idx] * w, n_fft, axis=1)
    times = (hop * np.arange(n_frames) + frame / 2.0) / sr
    return times, np.fft.rfftfreq(n_fft, 1.0 / sr), _calibrated(X, float(w.sum()), n_fft)


def peak_frequency(freqs: np.ndarray, mag: np.ndarray, fmin: float = 0.0, fmax: float | None = None,
                   min_rel_db: float | None = None) -> float:
    """Frequency of the largest bin in [fmin, fmax], refined by quadratic
    interpolation of the dB magnitude around the peak. Returns nan when the
    largest bin sits on an edge of the search range (inside the spectrum):
    then there is no local maximum in the range, only the flank of
    something outside it. With min_rel_db, also nan when the peak is more
    than |min_rel_db| below the largest bin of the whole spectrum (window
    sidelobes of a strong partial nearby are not a peak)."""
    fmax = freqs[-1] if fmax is None else fmax
    sel = np.flatnonzero((freqs >= fmin) & (freqs <= fmax))
    if sel.size == 0:
        raise ValueError("empty frequency range")
    k = int(sel[np.argmax(mag[sel])])
    if (k == sel[0] and k > 0) or (k == sel[-1] and k < len(mag) - 1):
        return float("nan")
    if min_rel_db is not None and mag[k] < mag.max() * 10.0 ** (-abs(min_rel_db) / 20.0):
        return float("nan")
    if 0 < k < len(mag) - 1:
        a, b, c = to_db(mag[k - 1:k + 2])
        den = a - 2.0 * b + c
        delta = 0.5 * (a - c) / den if den != 0 else 0.0
        return float(freqs[k] + delta * (freqs[1] - freqs[0]))
    return float(freqs[k])


def spectral_centroid(x, sr: float, fmin: float = 0.0, fmax: float | None = None) -> float:
    """Power-weighted mean frequency (Hz) of the whole-signal spectrum."""
    f, m = magnitude_spectrum(x, sr, window="hann", pad=1)
    fmax = f[-1] if fmax is None else fmax
    sel = (f >= fmin) & (f <= fmax)
    p = m[sel] ** 2
    if p.sum() <= 0:
        return float("nan")
    return float((f[sel] * p).sum() / p.sum())


def log_spectral_distance(a, b, sr: float, frame: int = 2048, hop: int = 512, fmin: float = 20.0,
                          fmax: float = 20000.0, floor_db: float = -120.0) -> float:
    """RMS difference (dB) between the STFT log spectra of two signals,
    averaged over frames; bins below floor_db in both are ignored. Signals
    are trimmed to the shorter length. Identical signals give 0; b = g*a gives
    |20*log10(g)|."""
    a, b = as_mono(a), as_mono(b)
    n = min(len(a), len(b))
    _, f, A = stft(a[:n], sr, frame, hop)
    _, _, B = stft(b[:n], sr, frame, hop)
    sel = (f >= fmin) & (f <= fmax)
    la, lb = np.maximum(to_db(A[:, sel]), floor_db), np.maximum(to_db(B[:, sel]), floor_db)
    valid = (la > floor_db) | (lb > floor_db)
    d2 = np.where(valid, (la - lb) ** 2, 0.0)
    counts = valid.sum(axis=1)
    keep = counts > 0
    if not keep.any():
        return 0.0
    return float(np.mean(np.sqrt(d2[keep].sum(axis=1) / counts[keep])))
