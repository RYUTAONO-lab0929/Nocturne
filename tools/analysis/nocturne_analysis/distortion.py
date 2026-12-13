# SPDX-License-Identifier: AGPL-3.0-only
"""Harmonic levels, THD and THD+N of a steady periodic tone.

Method: least-squares fit of DC + sum_k (a_k cos + b_k sin)(2 pi k f0 t)
for k = 1..H (harmonics below Nyquist), with f0 refined (bounded scalar
minimisation of the fit residual, +-1 FFT bin of the input estimate). A
least-squares fit needs no window and no bin alignment, so harmonic
amplitudes are exact for exactly periodic signals; noise and aliases end up
in the residual. The fit is rejected (ValueError) when the fundamental is
absent (> 60 dB below the strongest harmonic: f0 is a subharmonic) or the
harmonics carry < 10 % of the AC power (not periodic at f0). THD uses harmonics 2..H up to max_freq; THD+N is the RMS of
everything except DC and the fundamental, relative to the fundamental's RMS
(broadband, no weighting).
"""
from __future__ import annotations

import numpy as np
from scipy import optimize

from .audio_io import as_mono
from .pitch import estimate_f0


def _design(n: int, sr: float, f0: float, n_harm: int) -> np.ndarray:
    t = np.arange(n) / sr
    cols = [np.ones(n)]
    for k in range(1, n_harm + 1):
        ph = 2.0 * np.pi * k * f0 * t
        cols += [np.cos(ph), np.sin(ph)]
    return np.stack(cols, axis=1)


def _fit(x: np.ndarray, sr: float, f0: float, n_harm: int):
    A = _design(len(x), sr, f0, n_harm)
    coef, *_ = np.linalg.lstsq(A, x, rcond=None)
    return coef, x - A @ coef


def harmonic_fit(x, sr: float, f0: float | None = None, n_harmonics: int = 10, refine: bool = True) -> dict:
    """Fit DC + harmonics 1..n_harmonics (those below Nyquist). Returns
    {f0, dc, amplitudes (peak, index 0 = fundamental), phases, residual}."""
    x = as_mono(x)
    if f0 is None:
        f0 = estimate_f0(x, sr)
    if not np.isfinite(f0) or f0 <= 0:
        raise ValueError("no fundamental found")
    n_harm = max(1, min(n_harmonics, int((sr / 2.0) / f0 - 1e-9)))
    if refine:
        bin_hz = sr / len(x)
        res = optimize.minimize_scalar(lambda f: float(np.dot(*(2 * [_fit(x, sr, f, n_harm)[1]]))),
                                       bounds=(f0 - bin_hz, f0 + bin_hz), method="bounded",
                                       options={"xatol": 1e-7 * f0})
        f0 = float(res.x)
    coef, resid = _fit(x, sr, f0, n_harm)
    a, b = coef[1::2], coef[2::2]
    amps = np.hypot(a, b)
    if amps[0] < 1e-3 * amps.max():
        raise ValueError(f"no fundamental at {f0:.6g} Hz (>60 dB below a harmonic): f0 is probably a subharmonic")
    ac = x - coef[0]
    if 0.5 * np.sum(amps ** 2) < 0.1 * np.mean(ac ** 2):
        raise ValueError(f"harmonics of {f0:.6g} Hz carry < 10 % of the signal power: not periodic at f0")
    return {"f0": float(f0), "dc": float(coef[0]), "amplitudes": amps,
            "phases": np.arctan2(-b, a), "residual": resid}


def harmonic_levels_db(x, sr: float, f0: float | None = None, n_harmonics: int = 10) -> np.ndarray:
    """Level of harmonics 1..H in dB relative to the fundamental (index 0 = 0 dB)."""
    amps = harmonic_fit(x, sr, f0, n_harmonics)["amplitudes"]
    return 20.0 * np.log10(np.maximum(amps / amps[0], 1e-15))


def thd(x, sr: float, f0: float | None = None, n_harmonics: int = 10, max_freq: float = 20000.0,
        fit: dict | None = None) -> float:
    """THD (ratio, not %) = sqrt(sum_{k>=2, k f0 <= max_freq} A_k^2) / A_1."""
    fit = fit or harmonic_fit(x, sr, f0, n_harmonics)
    amps = fit["amplitudes"]
    k = np.arange(1, len(amps) + 1)
    sel = (k >= 2) & (k * fit["f0"] <= max_freq)
    return float(np.sqrt(np.sum(amps[sel] ** 2)) / amps[0])


def thd_n(x, sr: float, f0: float | None = None, n_harmonics: int = 10, fit: dict | None = None) -> float:
    """THD+N (ratio) = RMS(signal - DC - fundamental) / RMS(fundamental)."""
    x = as_mono(x)
    fit = fit or harmonic_fit(x, sr, f0, n_harmonics)
    amps, ph = fit["amplitudes"], fit["phases"]
    t = np.arange(len(x)) / sr
    fund = amps[0] * np.cos(2.0 * np.pi * fit["f0"] * t + ph[0])
    rest = x - fit["dc"] - fund
    return float(np.sqrt(np.mean(rest ** 2)) / (amps[0] / np.sqrt(2.0)))
