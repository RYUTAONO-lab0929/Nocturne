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


@pytest.mark.parametrize("phase", [0.0, 0.7, 1.9])
def test_fast_vibrato_reads_shallow_with_long_frames(phase):
    # +-30 cents at 6 Hz is faster than 1 / (2 * 0.1 s) = 5 Hz: the default 0.1 s frames
    # average part of a cycle and read about +-25 to +-26.5 cents (where in the cycle the
    # 0.05 s hop lands depends on the start phase). 25 ms frames (limit 20 Hz) read within 0.5 cent.
    x = _swept(lambda t: 440.0 * 2 ** (30 * np.sin(2 * np.pi * 6.0 * t + phase) / 1200), 4.0)
    s = drift_stats(*pitch_track(x, SR), ref_hz=440.0)
    assert 24.5 < s["max_cents"] < 27.0
    assert -27.0 < s["min_cents"] < -24.5
    short = drift_stats(*pitch_track(x, SR, frame_s=0.025, hop_s=0.003125), ref_hz=440.0)
    assert short["max_cents"] == pytest.approx(30.0, abs=0.5)
    assert short["min_cents"] == pytest.approx(-30.0, abs=0.5)


def test_steady_tone_has_no_drift():
    t, track = pitch_track(tone(330.0, 2.0), SR)
    s = drift_stats(t, track, ref_hz=330.0)
    assert s["peak_to_peak_cents"] < 0.01 and abs(s["slope_cents_per_s"]) < 0.01


def test_estimate_f0_missing_fundamental_falls_back_to_yin_period():
    # Harmonics 2..6 of 110 Hz, no fundamental: the spectral search around 110 Hz has no
    # local maximum, so the YIN period is used (tolerance 1 cent instead of 0.01).
    f0 = 110.0
    x = tone(f0, 0.5, amps=[0.0, 1.0, 0.8, 0.6, 0.4, 0.2])
    assert abs(cents(estimate_f0(x, SR), f0)) < 1.0


def test_estimate_f0_strong_second_harmonic_no_octave_error():
    # Fundamental 6 dB below H2: the YIN threshold must not accept the half-period dip.
    assert abs(cents(estimate_f0(tone(110.0, 0.5, amps=[0.5, 1.0]), SR), 110.0)) < TOL_CENTS


def test_glide_beyond_search_range_is_tracked():
    # 0 -> +300 cents over 2 s with hint 440 (search +-100 cents): out-of-range frames
    # fall back to per-frame YIN instead of sticking to the range edge.
    T = 2.0
    x = _swept(lambda t: 440.0 * 2 ** (150 * t / 1200), T)
    t, track = pitch_track(x, SR, frame_s=0.1, hop_s=0.05, hint=440.0)
    err = cents(track, 440.0 * 2 ** (150 * t / 1200))
    assert np.all(np.isfinite(track))
    assert np.max(np.abs(err)) < 1.0
    assert cents(track[-1], 440.0) > 290.0


def test_short_signal_still_finds_f0():
    # 30 ms of 220 Hz (6.6 periods): shorter than 2 periods of fmin = 20 Hz.
    assert abs(cents(estimate_f0(tone(220.0, 0.03), SR), 220.0)) < 0.1


def test_low_note_track_uses_frames_of_at_least_8_periods():
    f0 = 30.8677  # B0
    t, track = pitch_track(tone(f0, 3.0), SR)
    assert t[1] - t[0] == pytest.approx(0.5 * 8 / f0, abs=1e-4)
    assert np.max(np.abs(cents(track, f0))) < 0.05
