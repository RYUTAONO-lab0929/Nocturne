# SPDX-License-Identifier: AGPL-3.0-only
import json

import numpy as np
import pytest
from conftest import SR, tone

from nocturne_analysis import analyze, analyze_file, load_wav, stereo_correlation, to_csv, to_json, to_markdown, \
    write_wav
from nocturne_analysis.__main__ import main


def _note():
    # 10 ms attack, sustain to 2.1 s (the report's steady segment is the middle 1 s), release tau = 0.3 s.
    t = np.arange(3 * SR) / SR
    env = np.minimum(t / 0.01, 1.0) * np.exp(-np.maximum(t - 2.1, 0) / 0.3)
    return tone(220.0, 3.0, amps=(0.5, 0.005)) * env


@pytest.mark.parametrize("dtype,tol", [("float32", 1e-7), ("int16", 1.0 / 32768)])
def test_wav_round_trip(tmp_path, dtype, tol):
    x = np.stack([_note(), -_note()], axis=1)
    p = tmp_path / "n.wav"
    write_wav(p, x, SR, dtype)
    y, sr = load_wav(p)
    assert sr == SR and y.shape == x.shape
    assert np.max(np.abs(y - x)) <= tol


def test_wav_uint8_and_int24_scaling(tmp_path):
    from scipy.io import wavfile
    wavfile.write(tmp_path / "u8.wav", SR, np.array([0, 64, 128, 192, 255], dtype=np.uint8))
    y, _ = load_wav(tmp_path / "u8.wav")
    assert np.allclose(y, [-1.0, -0.5, 0.0, 0.5, 127 / 128])
    wavfile.write(tmp_path / "i32.wav", SR, np.array([-2 ** 31, 0, 2 ** 30], dtype=np.int32))
    y, _ = load_wav(tmp_path / "i32.wav")
    assert np.allclose(y, [-1.0, 0.0, 0.5])


def test_stereo_correlation(rng):
    a = rng.standard_normal(SR)
    assert stereo_correlation(np.stack([a, a], 1))["correlation"] == pytest.approx(1.0)
    assert stereo_correlation(np.stack([a, -0.5 * a], 1))["correlation"] == pytest.approx(-1.0)
    assert stereo_correlation(np.stack([a, 0.5 * a], 1))["balance_db"] == pytest.approx(20 * np.log10(2))
    assert abs(stereo_correlation(np.stack([a, rng.standard_normal(SR)], 1))["correlation"]) < 0.02


def test_report_known_values(tmp_path):
    x = np.stack([_note(), _note()], axis=1)
    p = tmp_path / "note.wav"
    write_wav(p, x, SR)
    r = analyze_file(p, source="synthetic")
    assert r["evidence"]["tag"] == "SIMULATION" and r["label"] == "note.wav"
    assert r["pitch"]["note"] == "A3" and abs(r["pitch"]["cents_from_note"]) < 0.01
    assert r["harmonics"]["thd"] == pytest.approx(0.01, rel=1e-3)
    assert r["harmonics"]["levels_db"][1] == pytest.approx(-40.0, abs=0.05)
    assert r["drift"]["peak_to_peak_cents"] < 0.05
    assert r["envelope"]["decay_fit"]["tau_s"] == pytest.approx(0.3, rel=0.01)
    assert r["stereo"]["correlation"] == pytest.approx(1.0)
    assert r["signal"]["channels"] == 2 and r["signal"]["clipped_samples"] == 0
    md = to_markdown(r)
    assert "**Evidence: SIMULATION**" in md and "MEASURED." in md  # only the "never MEASURED" note
    assert "MEASURED" not in to_json(r).replace("never MEASURED", "")
    assert json.loads(to_json(r))["pitch"]["note"] == "A3"
    assert "harmonics.thd," in to_csv(r)


def test_report_refuses_measured_and_unknown_sources():
    with pytest.raises(ValueError, match="never labels results MEASURED"):
        analyze(_note(), SR, source="MEASURED")
    with pytest.raises(ValueError):
        analyze(_note(), SR, source="hardware")


def test_report_handles_noise_and_silence(rng):
    r = analyze(0.1 * rng.standard_normal(SR), SR)
    assert "skipped" in r["pitch"] and "harmonics" not in r
    s = analyze(np.zeros(SR), SR)
    assert s["skipped"] == "silent or non-finite signal"
    bad = np.zeros(SR)
    bad[10] = np.nan
    assert analyze(bad, SR)["signal"]["non_finite_samples"] == 1


def test_cli(tmp_path, capsys):
    p = tmp_path / "note.wav"
    write_wav(p, _note(), SR)
    assert main(["report", str(p), "--source", "synthetic", "--json", str(tmp_path / "r.json"),
                 "--md", str(tmp_path / "r.md"), "--csv", str(tmp_path / "r.csv")]) == 0
    assert json.loads((tmp_path / "r.json").read_text())["pitch"]["note"] == "A3"
    sw = tmp_path / "sweep.wav"
    assert main(["sweep", str(sw), "--seconds", "2"]) == 0
    x, sr = load_wav(sw)
    from scipy import signal
    b, a = signal.butter(2, 1000.0, fs=sr)
    write_wav(tmp_path / "out.wav", signal.lfilter(b, a, x), sr)
    assert main(["response", "--excitation", str(sw), "--response", str(tmp_path / "out.wav"),
                 "--json", str(tmp_path / "fr.json")]) == 0
    fr = json.loads((tmp_path / "fr.json").read_text())
    assert fr["cutoff_3db_hz"] == pytest.approx(1000.0, rel=0.01)
    assert fr["evidence"]["tag"] == "SIMULATION"
