# SPDX-License-Identifier: AGPL-3.0-only
"""Amplitude envelopes, attack (rise) time and decay time constants.

amplitude_envelope returns a peak-amplitude envelope (a sine of amplitude A
reads A): "rms" = sqrt(2 * centred moving mean of x^2) over window_ms (set
the window to a whole number of periods of the lowest partial to avoid
ripple), "hilbert" = |analytic signal|, optionally smoothed by the same
centred moving mean.
"""
from __future__ import annotations

import numpy as np
from scipy import signal
from scipy.ndimage import uniform_filter1d

from .audio_io import as_mono


def amplitude_envelope(x, sr: float, method: str = "rms", window_ms: float = 5.0) -> np.ndarray:
    x = as_mono(x)
    n = max(1, int(round(window_ms * 1e-3 * sr)))
    if method == "rms":
        return np.sqrt(2.0 * np.maximum(uniform_filter1d(x * x, n, mode="constant"), 0.0))
    if method == "hilbert":
        env = np.abs(signal.hilbert(x))
        return uniform_filter1d(env, n, mode="nearest") if n > 1 else env
    raise ValueError("method must be 'rms' or 'hilbert'")


def _crossing(env: np.ndarray, level: float, start: int, rising: bool) -> float:
    """Fractional index of the first crossing of `level` at or after `start`."""
    seg = env[start:]
    hit = np.flatnonzero(seg >= level if rising else seg <= level)
    if hit.size == 0:
        return float("nan")
    i = start + int(hit[0])
    if i == 0 or i == start:
        return float(i)
    a, b = env[i - 1], env[i]
    return (i - 1) + ((level - a) / (b - a) if b != a else 1.0)


def attack_time(env, sr: float, lo: float = 0.1, hi: float = 0.9) -> float:
    """Rise time (s) from lo*peak to hi*peak (first crossings before the peak)."""
    env = np.asarray(env, dtype=np.float64)
    peak = float(env.max())
    t_lo = _crossing(env, lo * peak, 0, True)
    t_hi = _crossing(env, hi * peak, 0, True)
    return float((t_hi - t_lo) / sr)


def decay_time(env, sr: float, drop_db: float = 60.0) -> float:
    """Time (s) from the peak until the envelope first falls drop_db below it
    (nan if it never does)."""
    env = np.asarray(env, dtype=np.float64)
    k = int(np.argmax(env))
    t = _crossing(env, env[k] * 10.0 ** (-drop_db / 20.0), k, False)
    return float((t - k) / sr)


def fit_exponential_decay(env, sr: float, start_db: float = -3.0, stop_db: float = -40.0) -> dict:
    """Fit env = A*exp(-t/tau) to the part of the decay after the peak that
    lies between start_db and stop_db below the peak (log-linear least
    squares). Returns {tau_s, t60_s (= tau*ln(1000)), r2, fit_start_s, fit_stop_s}."""
    env = np.asarray(env, dtype=np.float64)
    k = int(np.argmax(env))
    peak = env[k]
    i0 = _crossing(env, peak * 10.0 ** (start_db / 20.0), k, False)
    i1 = _crossing(env, peak * 10.0 ** (stop_db / 20.0), k, False)
    if not np.isfinite(i0):
        raise ValueError("envelope does not decay")
    i0 = int(np.ceil(i0))
    i1 = len(env) if not np.isfinite(i1) else int(np.floor(i1)) + 1
    if i1 - i0 < 8:
        raise ValueError("decay segment too short to fit")
    t = np.arange(i0, i1) / sr
    y = np.log(np.maximum(env[i0:i1], 1e-300))
    slope, icpt = np.polyfit(t, y, 1)
    if slope >= 0:
        raise ValueError("envelope does not decay")
    pred = slope * t + icpt
    ss_res, ss_tot = np.sum((y - pred) ** 2), np.sum((y - y.mean()) ** 2)
    tau = -1.0 / slope
    return {"tau_s": float(tau), "t60_s": float(tau * np.log(1000.0)),
            "r2": float(1.0 - ss_res / ss_tot) if ss_tot > 0 else 1.0,
            "fit_start_s": float(i0 / sr), "fit_stop_s": float(i1 / sr)}


def envelope_summary(x, sr: float, method: str = "rms", window_ms: float = 5.0) -> dict:
    """Peak level/time, 10-90 % attack, exponential decay fit and -60 dB decay time."""
    env = amplitude_envelope(x, sr, method, window_ms)
    k = int(np.argmax(env))
    out = {"peak": float(env[k]), "peak_time_s": float(k / sr), "attack_10_90_s": attack_time(env, sr),
           "decay_60db_s": decay_time(env, sr, 60.0)}
    try:
        out["decay_fit"] = fit_exponential_decay(env, sr)
    except ValueError as e:
        out["decay_fit"] = {"error": str(e)}
    return out
