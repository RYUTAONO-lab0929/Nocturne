# SPDX-License-Identifier: AGPL-3.0-only
import numpy as np
import pytest
from conftest import SR, tone

from nocturne_analysis import log_spectral_distance, magnitude_spectrum, peak_frequency, spectral_centroid, stft
from nocturne_analysis.spectrum import to_db


def test_magnitude_spectrum_is_amplitude_calibrated():
    # Off-bin sine of amplitude 0.5: peak reads 0.5 within 0.05 dB (4x zero padding).
    f, m = magnitude_spectrum(tone(1234.5, 0.37, amps=(0.5,)), SR)
    k = np.argmax(m)
    assert abs(f[k] - 1234.5) < f[1]
    assert abs(to_db(m[k]) - to_db(0.5)) < 0.05


def test_peak_frequency_interpolates_between_bins():
    f, m = magnitude_spectrum(tone(997.3, 0.25), SR)
    assert abs(peak_frequency(f, m) - 997.3) < 0.01  # bin = 1.46 Hz


def test_stft_follows_a_frequency_step():
    x = np.concatenate([tone(500.0, 0.5), tone(2000.0, 0.5)])
    t, f, S = stft(x, SR, frame=2048, hop=512)
    pk = f[np.argmax(S, axis=1)]
    bin_hz = f[1]
    first, last = t < 0.5 - 2048 / SR, t > 0.5 + 2048 / SR
    assert np.all(np.abs(pk[first] - 500.0) <= bin_hz)
    assert np.all(np.abs(pk[last] - 2000.0) <= bin_hz)
    assert np.max(S[first]) == pytest.approx(1.0, abs=0.08)  # Hann scalloping <= 1.42 dB


def test_spectral_centroid_of_two_equal_tones_is_their_mean():
    t = np.arange(SR) / SR
    x = np.sin(2 * np.pi * 1000 * t) + np.sin(2 * np.pi * 3000 * t)
    assert spectral_centroid(x, SR) == pytest.approx(2000.0, rel=1e-3)
    assert spectral_centroid(tone(440.0, 1.0), SR) == pytest.approx(440.0, rel=1e-3)
    # Power weighting: amplitudes 1 and 0.5 -> (1000*1 + 3000*0.25) / 1.25 = 1400 Hz.
    y = np.sin(2 * np.pi * 1000 * t) + 0.5 * np.sin(2 * np.pi * 3000 * t)
    assert spectral_centroid(y, SR) == pytest.approx(1400.0, rel=1e-3)


def test_log_spectral_distance(rng):
    a = 0.1 * rng.standard_normal(SR)
    assert log_spectral_distance(a, a, SR) == pytest.approx(0.0, abs=1e-9)
    assert log_spectral_distance(a, 0.5 * a, SR) == pytest.approx(20 * np.log10(2), abs=1e-6)
    assert log_spectral_distance(a, 0.1 * rng.standard_normal(SR), SR) > 3.0


def test_dc_bin_is_calibrated():
    f, m = magnitude_spectrum(np.full(4800, 0.3), SR)
    assert m[0] == pytest.approx(0.3, rel=1e-9)


def test_peak_frequency_returns_nan_without_a_local_maximum():
    f, m = magnitude_spectrum(tone(220.0, 0.5), SR)
    assert np.isnan(peak_frequency(f, m, 221.0, 226.0))  # main-lobe flank: maximum on the range edge
    assert np.isfinite(peak_frequency(f, m, 230.0, 260.0))  # a window sidelobe is a local maximum ...
    assert np.isnan(peak_frequency(f, m, 230.0, 260.0, min_rel_db=60.0))  # ... but > 60 dB down
    assert peak_frequency(f, m, 200.0, 240.0) == pytest.approx(220.0, abs=1e-3)
