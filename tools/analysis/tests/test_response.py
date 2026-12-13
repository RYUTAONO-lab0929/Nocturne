# SPDX-License-Identifier: AGPL-3.0-only
import numpy as np
import pytest
from conftest import SR
from scipy import signal

from nocturne_analysis import (cutoff_frequency, exp_sweep, frequency_response, impulse_response, resonance_peak,
                               transfer_function)
from nocturne_analysis.spectrum import to_db

B_LP, A_LP = signal.butter(2, 1000.0, fs=SR)          # known 2-pole low-pass, fc = 1 kHz (-3 dB)
B_PK, A_PK = signal.iirpeak(2000.0, 10.0, fs=SR)      # known resonance at 2 kHz, 0 dB peak
IR_LEN = 8192


def _true_db(b, a, f):
    return to_db(signal.freqz(b, a, worN=f, fs=SR)[1])


def _band(f, lo=50.0, hi=10000.0):
    return (f >= lo) & (f <= hi)


def test_sweep_deconvolution_matches_known_filter():
    x = exp_sweep(SR, 3.0, 20.0, 20000.0)
    y = signal.lfilter(B_LP, A_LP, x)
    ir = impulse_response(x, y, IR_LEN)
    f, H = frequency_response(ir, SR)
    band = _band(f)
    assert np.max(np.abs(to_db(H[band]) - _true_db(B_LP, A_LP, f[band]))) < 0.1
    assert cutoff_frequency(f, H, fmin=50.0) == pytest.approx(1000.0, rel=0.01)
    true_ir = signal.lfilter(B_LP, A_LP, np.r_[1.0, np.zeros(IR_LEN - 1)])
    assert np.argmax(ir) == np.argmax(true_ir)
    assert np.max(np.abs(ir - true_ir)) < 0.01 * np.max(true_ir)


def test_impulse_excitation_gives_the_impulse_response_exactly():
    imp = np.r_[1.0, np.zeros(IR_LEN - 1)]
    y = signal.lfilter(B_PK, A_PK, imp)
    ir = impulse_response(imp, y, IR_LEN)
    assert np.allclose(ir, y, atol=1e-8)
    f, H = frequency_response(ir, SR, n_fft=1 << 14)  # 2.93 Hz bins: needs the interpolation
    fpk, lpk = resonance_peak(f, H)
    assert fpk == pytest.approx(2000.0, abs=0.1)
    assert lpk == pytest.approx(0.0, abs=0.005)


def test_noise_transfer_function(rng):
    x = rng.standard_normal(SR * 4)
    y = signal.lfilter(B_PK, A_PK, x)
    f, H, coh = transfer_function(x, y, SR)
    band = _band(f, 200.0, 15000.0)
    true = signal.freqz(B_PK, A_PK, worN=f[band], fs=SR)[1]
    assert np.max(np.abs(H[band] - true)) < 0.02  # peak gain 1; Welch leakage at the Q=10 peak ~1 %
    assert np.min(coh[band]) > 0.99


def test_cutoff_frequency_of_known_first_order_response():
    f = np.geomspace(10, 20000, 4000)
    H = 1.0 / (1.0 + 1j * f / 3000.0)
    # |H| is exactly -10*log10(2) dB below the (10 Hz ~ 0 dB) reference at fc.
    ref_db = 10 * np.log10(1 + (10 / 3000) ** 2)
    assert cutoff_frequency(f, H, drop_db=10 * np.log10(2) - ref_db) == pytest.approx(3000.0, rel=1e-4)


def test_cutoff_interpolates_on_log_frequency():
    # A slope that is exactly -6.0206 dB/octave above 250 Hz on a 1-octave grid:
    # -3 dB is at 250*sqrt(2) Hz; linear-frequency interpolation would give 375 Hz.
    f = np.array([62.5, 125.0, 250.0, 500.0, 1000.0])
    mag_db = np.minimum(0.0, -20 * np.log10(f / 250.0))
    drop = 20 * np.log10(np.sqrt(2.0))
    assert cutoff_frequency(f, mag_db, drop_db=drop) == pytest.approx(250 * np.sqrt(2), rel=1e-9)


def test_deconvolution_keeps_weak_excitation_bands():
    # Excitation is a first difference (|X| ~ 1e-4 of max at DC): small regularisation
    # still recovers the low-pass impulse response, DC gain included.
    x = np.zeros(IR_LEN)
    x[0], x[1] = 1.0, -0.9999
    y = signal.lfilter(B_LP, A_LP, x)
    ir = impulse_response(x, y, IR_LEN)
    true_ir = signal.lfilter(B_LP, A_LP, np.r_[1.0, np.zeros(IR_LEN - 1)])
    assert np.max(np.abs(ir - true_ir)) < 1e-3 * np.max(true_ir)
