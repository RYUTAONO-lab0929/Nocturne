# SPDX-License-Identifier: AGPL-3.0-only
"""Stereo image metrics."""
from __future__ import annotations

import numpy as np


def stereo_correlation(x) -> dict:
    """Zero-lag correlation of L and R (+1 mono, 0 uncorrelated, -1 inverted)
    and the L/R level balance in dB (positive = left louder)."""
    x = np.asarray(x, dtype=np.float64)
    if x.ndim != 2 or x.shape[1] != 2:
        raise ValueError("expected (n, 2) stereo samples")
    l, r = x[:, 0] - x[:, 0].mean(), x[:, 1] - x[:, 1].mean()
    el, er = float(np.dot(l, l)), float(np.dot(r, r))
    corr = float(np.dot(l, r) / np.sqrt(el * er)) if el > 0 and er > 0 else float("nan")
    bal = 10.0 * np.log10(el / er) if el > 0 and er > 0 else float("nan")
    return {"correlation": corr, "balance_db": float(bal)}
