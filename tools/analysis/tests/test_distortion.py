# SPDX-License-Identifier: AGPL-3.0-only
import numpy as np
import pytest
from conftest import SR, tone

from nocturne_analysis import harmonic_fit, harmonic_levels_db, thd, thd_n


def test_thd_from_added_harmonics_off_bin():
    # H2 = 1 %, H3 = 0.5 % (arbitrary phases), f0 not bin-aligned, f0 not given.
    x = tone(441.7, 0.5, amps=(1.0, 0.01, 0.005), phases=[0.3, 1.1, -2.0])
    expected = np.hypot(0.01, 0.005)
    assert thd(x, SR) == pytest.approx(expected, rel=1e-3)
    lv = harmonic_levels_db(x, SR)
    assert lv[1] == pytest.approx(-40.0, abs=0.01) and lv[2] == pytest.approx(20 * np.log10(0.005), abs=0.01)
    assert np.all(lv[3:] < -100)


def test_thd_of_bandlimited_square_wave():
    # Odd harmonics 1/k up to k = 9: THD = sqrt(sum_{3,5,7,9} 1/k^2).
    amps = [1.0 / k if k % 2 else 0.0 for k in range(1, 10)]
    x = tone(200.0, 0.3, amps=amps)
    assert thd(x, SR) == pytest.approx(np.sqrt(sum(1 / k ** 2 for k in (3, 5, 7, 9))), rel=1e-4)


def test_thd_max_freq_limits_harmonics():
    # f0 = 5 kHz: H2 (10 kHz) counts, H5 (25 kHz) is above 20 kHz and ignored.
    x = tone(5000.0, 0.2, amps=(1.0, 0.02, 0.0, 0.0))
    t = np.arange(len(x)) / SR
    x = x + 0.05 * np.sin(2 * np.pi * 20000.0 * t)  # H4 = 20 kHz, included (<=)
    fit = harmonic_fit(x, SR, 5000.0, refine=False)  # exact f0, so 4*f0 is exactly 20 kHz
    assert thd(x, SR, fit=fit) == pytest.approx(np.hypot(0.02, 0.05), rel=1e-6)
    assert thd(x, SR, fit=fit, max_freq=15000.0) == pytest.approx(0.02, rel=1e-6)
    assert thd(x, SR, f0=5000.0) == pytest.approx(np.hypot(0.02, 0.05), rel=1e-3)


def test_odd_symmetric_shaper_has_no_even_harmonics():
    x = np.tanh(3.0 * tone(300.0, 0.4))
    lv = harmonic_levels_db(x, SR, f0=300.0)
    assert np.all(lv[1::2] < -100)
    assert lv[2] > -40  # but a strong 3rd


def test_thd_n_includes_noise(rng):
    sigma = 1e-3
    x = tone(997.0, 1.0, amps=(1.0, 0.01, 0.005)) + sigma * rng.standard_normal(SR)
    expected = np.sqrt(0.01 ** 2 / 2 + 0.005 ** 2 / 2 + sigma ** 2) / (1 / np.sqrt(2))
    assert thd_n(x, SR) == pytest.approx(expected, rel=0.02)
    assert thd(x, SR) == pytest.approx(np.hypot(0.01, 0.005), rel=0.01)


def test_harmonic_fit_recovers_f0_and_dc():
    x = 0.25 + tone(123.456, 0.5, amps=(0.7,))
    fit = harmonic_fit(x, SR, f0=123.4)  # rough start, refined
    assert fit["f0"] == pytest.approx(123.456, rel=1e-7)
    assert fit["dc"] == pytest.approx(0.25, abs=1e-6)
    assert fit["amplitudes"][0] == pytest.approx(0.7, rel=1e-6)


def test_thd_n_ignores_dc():
    x = 0.2 + tone(997.0, 0.5, amps=(1.0, 0.01))
    assert thd_n(x, SR) == pytest.approx(0.01, rel=1e-3)


def test_high_sine_is_not_measured_against_a_subharmonic():
    x = tone(15000.0, 0.5)
    assert thd(x, SR) < 1e-6
    with pytest.raises(ValueError, match="subharmonic"):
        harmonic_fit(x, SR, f0=5000.0, refine=False)


def test_noise_is_rejected_as_not_periodic(rng):
    with pytest.raises(ValueError, match="not periodic"):
        harmonic_fit(rng.standard_normal(SR // 4), SR, f0=440.0)
