# SPDX-License-Identifier: AGPL-3.0-only
import json

import numpy as np
import pytest
from conftest import SR, tone

from nocturne_analysis import analyze, analyze_file, as_mono, load_wav, stereo_correlation, to_csv, to_json, \
    to_markdown, write_wav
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
    # DC offsets on the channels do not change the correlation of the AC parts.
    assert stereo_correlation(np.stack([a + 3.0, -a + 3.0], 1))["correlation"] == pytest.approx(-1.0)


def test_report_known_values(tmp_path):
    x = np.stack([_note(), _note()], axis=1)
    p = tmp_path / "note.wav"
    write_wav(p, x, SR)
    r = analyze_file(p, source="synthetic")
    assert r["evidence"] == {"source": "synthetic", "kind": "simulation", "tag": "UNVERIFIED",
                             "note": r["evidence"]["note"]} and r["label"] == "note.wav"
    assert r["pitch"]["note"] == "A3" and abs(r["pitch"]["cents_from_note"]) < 0.01
    assert r["harmonics"]["thd"] == pytest.approx(0.01, rel=1e-3)
    assert r["harmonics"]["levels_db"][1] == pytest.approx(-40.0, abs=0.05)
    assert r["drift"]["peak_to_peak_cents"] < 0.05
    assert r["drift"]["ref_hz"] == r["pitch"]["f0_hz"]  # drift is relative to the reported f0
    assert r["envelope"]["decay_fit"]["tau_s"] == pytest.approx(0.3, rel=0.01)
    assert r["stereo"]["correlation"] == pytest.approx(1.0)
    assert r["signal"]["channels"] == 2 and r["signal"]["clipped_samples"] == 0
    md = to_markdown(r)
    assert "**Evidence: UNVERIFIED**" in md and "MEASURED." in md  # only the "never MEASURED" note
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
    assert fr["lowpass_like"] and fr["lowpass_3db_hz"] == pytest.approx(1000.0, rel=0.01)
    assert fr["evidence"]["tag"] == "UNVERIFIED"
    b, a = signal.butter(2, 1000.0, btype="highpass", fs=sr)  # not a low-pass: no corner reported
    write_wav(tmp_path / "hp.wav", signal.lfilter(b, a, x), sr)
    assert main(["response", "--excitation", str(sw), "--response", str(tmp_path / "hp.wav"),
                 "--json", str(tmp_path / "hp.json")]) == 0
    hp = json.loads((tmp_path / "hp.json").read_text())
    assert hp["lowpass_like"] is False and hp["lowpass_3db_hz"] is None


def test_int16_clipping_counted_on_both_sides(tmp_path):
    x = 0.5 * np.sin(2 * np.pi * 220.0 * np.arange(SR) / SR)
    x[100], x[200], x[300] = 1.5, -1.5, 0.999  # +full scale, -full scale, below +full scale
    write_wav(tmp_path / "c.wav", x, SR, "int16")
    r = analyze_file(tmp_path / "c.wav", source="synthetic")
    assert r["signal"]["sample_type"] == "int16" and r["signal"]["clipped_samples"] == 2
    write_wav(tmp_path / "f.wav", x, SR)
    assert analyze_file(tmp_path / "f.wav", source="synthetic")["signal"]["clipped_samples"] == 2


def test_float_clipping_at_exactly_full_scale():
    x = 0.5 * np.sin(2 * np.pi * 220.0 * np.arange(SR) / SR)
    x[10], x[20] = 1.0, -1.0
    assert analyze(x, SR)["signal"]["clipped_samples"] == 2


def _write_pcm24(path, codes, sr=SR):
    """Mono 24-bit PCM WAV (write_wav and scipy cannot write 24-bit)."""
    import struct
    data = b"".join(int(c).to_bytes(3, "little", signed=True) for c in codes)
    pad = b"\0" * (len(data) % 2)  # RIFF chunks are word-aligned: odd-sized data gets a pad byte
    fmt = struct.pack("<HHIIHH", 1, 1, sr, 3 * sr, 3, 24)
    path.write_bytes(b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(data) + len(pad)) + b"WAVE"
                     + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data + pad)


def test_24bit_and_int32_positive_full_scale_is_clipped(tmp_path):
    from scipy.io import wavfile
    sine = 0.5 * np.sin(2 * np.pi * 220.0 * np.arange(SR) / SR)
    # 24-bit: +full scale (2^23 - 1), one code below it, -full scale.
    codes = np.round(sine * 2 ** 23).astype(np.int64)
    codes[100], codes[200], codes[300] = 2 ** 23 - 1, 2 ** 23 - 2, -2 ** 23
    _write_pcm24(tmp_path / "p24.wav", codes)
    r = analyze_file(tmp_path / "p24.wav", source="synthetic")
    assert r["signal"]["sample_type"] == "int32" and r["signal"]["clipped_samples"] == 2
    # int32: +full scale (2^31 - 1) and the 24-bit full-scale code (2^31 - 256) both count; 2^31 - 512 does not.
    i32 = np.round(sine * 2 ** 31).astype(np.int32)
    i32[100], i32[200], i32[300], i32[400] = 2 ** 31 - 1, 2 ** 31 - 256, 2 ** 31 - 512, -2 ** 31
    wavfile.write(tmp_path / "p32.wav", SR, i32)
    assert analyze_file(tmp_path / "p32.wav", source="synthetic")["signal"]["clipped_samples"] == 3


def test_dc_offset_does_not_hide_the_spectrum_peak():
    x = 0.25 + tone(440.0, 1.0, amps=(0.1,))
    r = analyze(x, SR)
    assert r["spectrum"]["peak_hz"] == pytest.approx(440.0, abs=0.01)
    assert r["spectrum"]["centroid_hz"] == pytest.approx(440.0, rel=0.01)
    assert r["signal"]["dc_offset"] == pytest.approx(0.25, abs=1e-4)


def test_dc_offset_value():
    x = tone(220.0, 1.0, amps=(0.5,)) - 0.125
    assert analyze(x, SR)["signal"]["dc_offset"] == pytest.approx(-0.125, abs=1e-4)


def test_as_mono_mixes_channels():
    assert np.allclose(as_mono(np.array([[1.0, 3.0], [-1.0, 0.0]])), [2.0, -0.5])


def test_noise_tail_does_not_create_drift(rng):
    # 1.5 s of 220 Hz then 1 s of noise at -80 dBFS: true drift is 0.
    x = np.concatenate([tone(220.0, 1.5, amps=(0.5,)), 1e-4 * rng.standard_normal(SR)])
    r = analyze(x, SR)
    assert r["drift"]["peak_to_peak_cents"] < 0.05
    assert r["drift"]["frames"] < 1.5 / 0.05  # tail frames are gated out


def test_short_note_then_silence_uses_the_note():
    # 0.4 s note (H2 = 1 %) then 2.6 s silence: steady segment comes from the note, not the middle.
    x = np.concatenate([tone(330.0, 0.4, amps=(0.5, 0.005)), np.zeros(int(2.6 * SR))])
    r = analyze(x, SR)
    assert r["pitch"]["note"] == "E4"
    assert r["harmonics"]["thd"] == pytest.approx(0.01, rel=1e-3)
    assert r["signal"]["steady_segment_s"] == pytest.approx(0.4, abs=0.011)


def test_bass_note_envelope_window_scales_with_f0():
    # 55 Hz: a fixed 5 ms window ripples; the report uses whole periods (one 18.2 ms period).
    t = np.arange(3 * SR) / SR
    x = tone(55.0, 3.0, amps=(0.5,)) * np.exp(-t / 0.4)
    r = analyze(x, SR)
    assert r["envelope"]["window_ms"] == pytest.approx(1000 / 55, rel=1e-6)
    assert r["envelope"]["decay_fit"]["tau_s"] == pytest.approx(0.4, rel=0.01)


def test_too_short_is_reported():
    r = analyze(tone(220.0, 0.004), SR)  # < 2 periods of 220 Hz, far below 2 periods of 20 Hz
    assert "too short" in r["pitch"]["skipped"]


def test_high_tone_report_has_no_subharmonic_thd():
    r = analyze(tone(15000.0, 0.5, amps=(0.5,)), SR)
    assert r["pitch"]["f0_hz"] == pytest.approx(15000.0, rel=1e-6)
    assert r["harmonics"]["thd"] < 1e-6
