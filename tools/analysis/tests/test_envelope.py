# SPDX-License-Identifier: AGPL-3.0-only
import numpy as np
import pytest
from conftest import SR

from nocturne_analysis import amplitude_envelope, attack_time, decay_time, envelope_summary, fit_exponential_decay

ATTACK, TAU = 0.050, 0.25  # linear 0 -> 1 in 50 ms, then exp(-t/TAU)


def _note(seconds=2.0):
    t = np.arange(int(seconds * SR)) / SR
    env = np.where(t < ATTACK, t / ATTACK, np.exp(-(t - ATTACK) / TAU))
    return env * np.sin(2 * np.pi * 1000.0 * t)  # 5 ms window = 5 whole periods


@pytest.mark.parametrize("method", ["rms", "hilbert"])
def test_attack_10_90_of_linear_ramp(method):
    env = amplitude_envelope(_note(), SR, method=method)
    # 10-90 % of a 50 ms linear ramp = 40 ms; the 5 ms window rounds the corner at the peak.
    assert attack_time(env, SR) == pytest.approx(0.8 * ATTACK, abs=0.5e-3)


@pytest.mark.parametrize("method", ["rms", "hilbert"])
def test_exponential_decay_time_constant(method):
    env = amplitude_envelope(_note(), SR, method=method)
    fit = fit_exponential_decay(env, SR)
    assert fit["tau_s"] == pytest.approx(TAU, rel=0.005)
    assert fit["t60_s"] == pytest.approx(TAU * np.log(1000), rel=0.005)
    assert fit["r2"] > 0.999


def test_decay_time_minus_40db():
    env = amplitude_envelope(_note(), SR)
    # Peak (~1 at the end of the ramp) to -40 dB: TAU * ln(100) = 1.151 s.
    assert decay_time(env, SR, 40.0) == pytest.approx(TAU * np.log(100), abs=3e-3)


def test_envelope_reads_peak_amplitude():
    t = np.arange(SR) / SR
    env = amplitude_envelope(0.3 * np.sin(2 * np.pi * 1000 * t), SR)
    assert np.allclose(env[SR // 10:-SR // 10], 0.3, rtol=1e-6)


def test_summary_and_non_decaying_signal():
    s = envelope_summary(_note(), SR)
    assert s["peak_time_s"] == pytest.approx(ATTACK, abs=3e-3)
    assert s["decay_fit"]["tau_s"] == pytest.approx(TAU, rel=0.005)
    t = np.arange(SR) / SR
    flat = envelope_summary(np.sin(2 * np.pi * 1000 * t) * np.minimum(t / 0.01, 1.0), SR)
    assert "error" in flat["decay_fit"]
