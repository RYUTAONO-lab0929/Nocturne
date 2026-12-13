# SPDX-License-Identifier: AGPL-3.0-only
import numpy as np
import pytest
from conftest import SR, tone

from nocturne_analysis import cents, drift_stats, estimate_f0, note_name, pitch_track

# Tolerance: 0.01 cent for steady noiseless tones of >= 0.25 s.
TOL_CENTS = 0.01


@pytest.mark.parametrize("f0", [27.5, 55.0, 261.6256, 440.0, 1234.5, 4186.0])
def test_estimate_f0_sine(f0):
    assert abs(cents(estimate_f0(tone(f0, 0.5), SR), f0)) < TOL_CENTS


def test_estimate_f0_sawtooth_without_octave_error():
    f0 = 110.0
    amps = [1.0 / k for k in range(1, 40)]
    assert abs(cents(estimate_f0(tone(f0, 0.5, amps=amps), SR), f0)) < TOL_CENTS


def test_estimate_f0_with_weak_fundamental():
    # Fundamental 20 dB below the 2nd and 3rd harmonics: still 220 Hz, not 440/660.
    f0 = 220.0
    assert abs(cents(estimate_f0(tone(f0, 0.5, amps=[0.1, 1.0, 1.0, 0.5]), SR), f0)) < TOL_CENTS


def test_estimate_f0_noise_returns_nan(rng):
    assert np.isnan(estimate_f0(rng.standard_normal(SR // 2), SR))


def test_note_name():
    assert note_name(440.0) == ("A4", pytest.approx(0.0, abs=1e-9))
    name, off = note_name(261.6256 * 2 ** (10 / 1200))
    assert name == "C4" and off == pytest.approx(10.0, abs=1e-3)


def _swept(f_of_t, seconds):
    t = np.arange(int(seconds * SR)) / SR
    return np.sin(2 * np.pi * np.cumsum(f_of_t(t)) / SR)


def test_linear_drift_is_measured():
    # Pitch rises linearly by 10 cents over 4 s from 440 Hz: slope 2.5 cents/s.
    T, f0 = 4.0, 440.0
    x = _swept(lambda t: f0 * 2 ** (2.5 * t / 1200), T)
    t, track = pitch_track(x, SR, frame_s=0.1, hop_s=0.05)
    s = drift_stats(t, track, ref_hz=f0)
    assert s["slope_cents_per_s"] == pytest.approx(2.5, abs=0.01)
    assert s["min_cents"] == pytest.approx(2.5 * t[0], abs=0.02)
    assert s["max_cents"] == pytest.approx(2.5 * t[-1], abs=0.02)
    assert s["peak_to_peak_cents"] == pytest.approx(2.5 * (t[-1] - t[0]), abs=0.03)


def test_sinusoidal_drift_depth():
    # +-5 cents at 0.5 Hz: std = 5/sqrt(2) (frame averaging of 0.1 s costs < 0.5 %).
    x = _swept(lambda t: 440.0 * 2 ** (5 * np.sin(2 * np.pi * 0.5 * t) / 1200), 4.0)
    t, track = pitch_track(x, SR, frame_s=0.1, hop_s=0.025)
    s = drift_stats(t, track, ref_hz=440.0)
    assert s["max_cents"] == pytest.approx(5.0, abs=0.05)
    assert s["min_cents"] == pytest.approx(-5.0, abs=0.05)
    assert s["std_cents"] == pytest.approx(5 / np.sqrt(2), abs=0.1)
    assert abs(s["mean_cents"]) < 0.05


def test_steady_tone_has_no_drift():
    t, track = pitch_track(tone(330.0, 2.0), SR)
    s = drift_stats(t, track, ref_hz=330.0)
    assert s["peak_to_peak_cents"] < 0.01 and abs(s["slope_cents_per_s"]) < 0.01
