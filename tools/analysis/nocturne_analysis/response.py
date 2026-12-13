# SPDX-License-Identifier: AGPL-3.0-only
"""Impulse and frequency response from a sweep, noise or impulse.

impulse_response deconvolves a recorded response by its excitation with a
regularised spectral division H = Y X* / (|X|^2 + eps). This works for any
broadband excitation (exponential sine sweep, white noise, a unit impulse);
the response is only meaningful where the excitation has energy (e.g.
f1..f2 of a sweep). transfer_function is the Welch H1 estimate Pxy/Pxx with
coherence, for long noise excitations.
"""
from __future__ import annotations

import numpy as np
from scipy import signal

from .audio_io import as_mono
from .spectrum import next_pow2, to_db


def exp_sweep(sr: float, duration_s: float, f1: float = 20.0, f2: float = 20000.0,
              amplitude: float = 0.5, fade_s: float = 0.01) -> np.ndarray:
    """Exponential (log) sine sweep f1 -> f2 (Farina), with short raised-cosine fades."""
    n = int(round(duration_s * sr))
    t = np.arange(n) / sr
    L = duration_s / np.log(f2 / f1)
    x = amplitude * np.sin(2.0 * np.pi * f1 * L * (np.exp(t / L) - 1.0))
    nf = int(round(fade_s * sr))
    if nf > 0:
        ramp = 0.5 - 0.5 * np.cos(np.pi * np.arange(nf) / nf)
        x[:nf] *= ramp
        x[-nf:] *= ramp[::-1]
    return x


def impulse_response(excitation, response, ir_length: int | None = None, eps: float = 1e-10) -> np.ndarray:
    """Impulse response h with response ~= excitation * h (linear convolution).
    eps is relative to max |X|^2. Returns the first ir_length samples
    (default: len(response))."""
    x, y = as_mono(excitation), as_mono(response)
    n_fft = next_pow2(len(x) + len(y))
    X, Y = np.fft.rfft(x, n_fft), np.fft.rfft(y, n_fft)
    p = np.abs(X) ** 2
    H = Y * np.conj(X) / (p + eps * p.max())
    return np.fft.irfft(H, n_fft)[:ir_length or len(y)]


def frequency_response(ir, sr: float, n_fft: int | None = None) -> tuple[np.ndarray, np.ndarray]:
    """Complex frequency response of an impulse response. Returns (freqs_hz, H)."""
    ir = as_mono(ir)
    n_fft = n_fft or next_pow2(max(len(ir), 8192))
    return np.fft.rfftfreq(n_fft, 1.0 / sr), np.fft.rfft(ir, n_fft)


def transfer_function(x_in, y_out, sr: float, nperseg: int = 8192) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Welch H1 estimate. Returns (freqs_hz, H complex, coherence)."""
    x, y = as_mono(x_in), as_mono(y_out)
    n = min(len(x), len(y))
    f, pxx = signal.welch(x[:n], sr, nperseg=nperseg)
    _, pxy = signal.csd(x[:n], y[:n], sr, nperseg=nperseg)
    _, coh = signal.coherence(x[:n], y[:n], sr, nperseg=nperseg)
    return f, pxy / np.where(pxx > 0, pxx, np.inf), coh


def cutoff_frequency(freqs, H, drop_db: float = 3.0, ref_hz: float | None = None,
                     fmin: float = 0.0, fmax: float | None = None) -> float:
    """First frequency above the reference where |H| falls drop_db below the
    level at ref_hz (default: the lowest frequency >= fmin), interpolated
    on a log-frequency axis. For low-pass responses; nan if never reached."""
    freqs = np.asarray(freqs, dtype=np.float64)
    mag = to_db(H) if np.iscomplexobj(H) else np.asarray(H, dtype=np.float64)
    fmax = freqs[-1] if fmax is None else fmax
    sel = np.flatnonzero((freqs >= max(fmin, 1e-9)) & (freqs <= fmax))
    k0 = sel[0] if ref_hz is None else sel[np.argmin(np.abs(freqs[sel] - ref_hz))]
    target = mag[k0] - drop_db
    after = sel[sel >= k0]
    hit = after[mag[after] <= target]
    if hit.size == 0:
        return float("nan")
    i = int(hit[0])
    a, b = mag[i - 1], mag[i]
    u = (a - target) / (a - b) if a != b else 0.0
    return float(np.exp(np.log(freqs[i - 1]) + u * (np.log(freqs[i]) - np.log(freqs[i - 1]))))


def resonance_peak(freqs, H, fmin: float = 20.0, fmax: float = 20000.0) -> tuple[float, float]:
    """(frequency_hz, level_db) of the largest |H| in [fmin, fmax], quadratic-interpolated."""
    freqs = np.asarray(freqs, dtype=np.float64)
    mag = to_db(H) if np.iscomplexobj(H) else np.asarray(H, dtype=np.float64)
    sel = np.flatnonzero((freqs >= fmin) & (freqs <= fmax))
    k = int(sel[np.argmax(mag[sel])])
    if 0 < k < len(mag) - 1:
        a, b, c = mag[k - 1:k + 2]
        den = a - 2.0 * b + c
        d = 0.5 * (a - c) / den if den != 0 else 0.0
        return float(freqs[k] + d * (freqs[1] - freqs[0])), float(b - 0.25 * (a - c) * d)
    return float(freqs[k]), float(mag[k])
