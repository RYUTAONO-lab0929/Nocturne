# SPDX-License-Identifier: AGPL-3.0-only
"""Synthetic test signals with known answers. All generated in memory or in
pytest's tmp_path; nothing is written to the repository."""
import numpy as np
import pytest

SR = 48000


def tone(f0, seconds, sr=SR, amps=(1.0,), phases=None, amp_env=None):
    """Sum of harmonics k*f0 with peak amplitudes amps[k-1]."""
    t = np.arange(int(round(seconds * sr))) / sr
    phases = phases or [0.0] * len(amps)
    x = sum(a * np.sin(2 * np.pi * (k + 1) * f0 * t + p) for k, (a, p) in enumerate(zip(amps, phases)))
    return x if amp_env is None else x * amp_env(t)


@pytest.fixture
def rng():
    return np.random.default_rng(61)
