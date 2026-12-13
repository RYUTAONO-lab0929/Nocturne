# SPDX-License-Identifier: AGPL-3.0-only
"""One-call analysis of a signal or WAV file, rendered as JSON, Markdown or CSV.

Every report carries an `evidence` block. `source` says what was analysed:
"synthetic" (generated test signals), "nocturne-render" (output of the
Nocturne model/plug-in) or "other-simulation"; all are simulations
(`kind: "simulation"`). The evidence tag uses the project vocabulary
(DOCUMENTED / MEASURED / INFERRED / UNVERIFIED / UNSUPPORTED): reports are
UNVERIFIED, because a number computed from a simulation says nothing
verified about Prophet-6 hardware (it is not INFERRED from documentation
either). MEASURED is reserved for documented hardware captures (milestone
M10) and is always refused here.
"""
from __future__ import annotations

import csv
import io
import json
from pathlib import Path

import numpy as np

from .audio_io import as_mono, load_wav_info
from .distortion import harmonic_fit, thd, thd_n
from .envelope import envelope_summary
from .pitch import drift_stats, estimate_f0, note_name, pitch_track, too_short_for
from .spectrum import magnitude_spectrum, peak_frequency, spectral_centroid, to_db
from .stereo import stereo_correlation

SOURCES = ("synthetic", "nocturne-render", "other-simulation")
EVIDENCE_TAG = "UNVERIFIED"
EVIDENCE_NOTE = ("Simulation (synthetic signal or Nocturne render) analysed offline: describes the model, "
                 "not Prophet-6 hardware. Not a hardware capture; never MEASURED.")


def evidence(source: str) -> dict:
    """Evidence block for a report; refuses MEASURED and unknown sources."""
    if "MEASURED" in source.upper():
        raise ValueError("this toolkit never labels results MEASURED (reserved for hardware captures)")
    if source not in SOURCES:
        raise ValueError(f"source must be one of {SOURCES}")
    return {"source": source, "kind": "simulation", "tag": EVIDENCE_TAG, "note": EVIDENCE_NOTE}


def steady_segment(x: np.ndarray, sr: float, max_s: float = 1.0, within_db: float = -6.0) -> np.ndarray:
    """Segment for steady-state measures: the longest run of 10 ms frames
    whose RMS is within `within_db` of the loudest frame, trimmed to its
    middle max_s. Falls back to the whole signal if it is shorter than 4 frames."""
    hop = max(1, int(0.01 * sr))
    n = len(x) // hop
    if n < 4:
        return x
    rms = np.sqrt(np.mean(x[:n * hop].reshape(n, hop) ** 2, axis=1))
    loud = rms >= rms.max() * 10.0 ** (within_db / 20.0)
    best, start, run_start = (0, 0), None, None
    for i, v in enumerate(np.append(loud, False)):
        if v and run_start is None:
            run_start = i
        elif not v and run_start is not None:
            if i - run_start > best[1] - best[0]:
                best = (run_start, i)
            run_start = None
    a, b = best[0] * hop, best[1] * hop
    m = min(b - a, int(max_s * sr))
    start = a + (b - a - m) // 2
    return x[start:start + m]


def analyze(x, sr: float, *, f0: float | None = None, source: str = "nocturne-render", label: str = "",
            n_harmonics: int = 10, fmin: float = 20.0, fmax: float | None = None,
            clip_level: float = 1.0) -> dict:
    """Level, spectrum, pitch, drift, harmonics/THD, envelope and stereo
    metrics. Sections that do not apply (e.g. no pitch in noise) hold
    {"skipped": reason}. Samples with |x| >= clip_level count as clipped
    (analyze_file sets it from the WAV sample type)."""
    x = np.asarray(x, dtype=np.float64)
    mono = as_mono(x)
    ch = 1 if x.ndim == 1 else x.shape[1]
    peak = float(np.max(np.abs(x))) if x.size else 0.0
    rms = float(np.sqrt(np.mean(mono ** 2))) if mono.size else 0.0
    r: dict = {
        "label": label, "evidence": evidence(source),
        "signal": {"sample_rate": int(sr), "channels": ch, "samples": int(len(mono)),
                   "duration_s": len(mono) / sr, "peak_dbfs": float(to_db(peak)), "rms_dbfs": float(to_db(rms)),
                   "dc_offset": float(mono.mean()) if mono.size else 0.0,
                   "non_finite_samples": int(np.count_nonzero(~np.isfinite(x))),
                   "clipped_samples": int(np.count_nonzero(np.abs(x) >= clip_level))},
    }
    if r["signal"]["non_finite_samples"] or rms == 0.0:
        r["skipped"] = "silent or non-finite signal"
        return r
    ac = mono - mono.mean()  # a DC offset would otherwise dominate the peak search and pull the centroid down
    f, m = magnitude_spectrum(ac, sr)
    r["spectrum"] = {"peak_hz": peak_frequency(f, m, 1.0), "centroid_hz": spectral_centroid(ac, sr)}
    steady = steady_segment(mono, sr)
    r["signal"]["steady_segment_s"] = len(steady) / sr
    if f0 is None:
        f0 = estimate_f0(steady, sr, fmin, fmax)
    env_window_ms = 5.0
    if not np.isfinite(f0):
        reason = "no periodicity found"
        if too_short_for(len(steady), sr, fmin):
            reason += f" (steady segment {len(steady) / sr:.3g} s is too short to hold 2 periods of fmin = {fmin} Hz)"
        r["pitch"] = {"skipped": reason}
    else:
        name, off = note_name(f0)
        r["pitch"] = {"f0_hz": float(f0), "note": name, "cents_from_note": off}
        env_window_ms = 1000.0 * np.ceil(5e-3 * f0) / f0  # whole periods, >= 5 ms
        try:
            fit = harmonic_fit(steady, sr, f0, n_harmonics)
            amps = fit["amplitudes"]
            r["harmonics"] = {"f0_fit_hz": fit["f0"],
                              "levels_db": [float(v) for v in 20.0 * np.log10(np.maximum(amps / amps[0], 1e-15))],
                              "thd": thd(steady, sr, fit=fit), "thd_n": thd_n(steady, sr, fit=fit)}
            r["harmonics"]["thd_db"] = float(to_db(r["harmonics"]["thd"]))
            r["harmonics"]["thd_n_db"] = float(to_db(r["harmonics"]["thd_n"]))
        except ValueError as e:
            r["harmonics"] = {"skipped": str(e)}
        try:
            t, track = pitch_track(mono, sr, hint=f0)
            r["drift"] = drift_stats(t, track, f0)
        except ValueError as e:
            r["drift"] = {"skipped": str(e)}
    r["envelope"] = envelope_summary(mono, sr, window_ms=env_window_ms)
    r["envelope"]["window_ms"] = env_window_ms
    if ch == 2:
        r["stereo"] = stereo_correlation(x)
    return r


def analyze_file(path, **kw) -> dict:
    x, sr, info = load_wav_info(path)
    kw.setdefault("label", Path(path).name)
    kw.setdefault("clip_level", info["clip_level"])
    r = analyze(x, sr, **kw)
    r["signal"]["sample_type"] = info["sample_type"]
    return r


def _clean(o):
    if isinstance(o, dict):
        return {k: _clean(v) for k, v in o.items()}
    if isinstance(o, (list, tuple, np.ndarray)):
        return [_clean(v) for v in o]
    if isinstance(o, (np.floating, float)):
        return None if not np.isfinite(o) else float(o)
    if isinstance(o, np.integer):
        return int(o)
    return o


def to_json(report: dict) -> str:
    """JSON (non-finite numbers become null)."""
    return json.dumps(_clean(report), indent=2)


def _flatten(d: dict, prefix: str = "") -> list[tuple[str, object]]:
    rows = []
    for k, v in d.items():
        key = f"{prefix}{k}"
        if isinstance(v, dict):
            rows += _flatten(v, key + ".")
        elif isinstance(v, list):
            rows += [(f"{key}[{i}]", e) for i, e in enumerate(v)]
        else:
            rows.append((key, v))
    return rows


def to_csv(report: dict) -> str:
    """Two-column key,value CSV of the flattened report."""
    buf = io.StringIO()
    w = csv.writer(buf, lineterminator="\n")
    w.writerow(["key", "value"])
    w.writerows(_flatten(_clean(report)))
    return buf.getvalue()


def _fmt(v) -> str:
    if v is None:
        return "n/a"
    if isinstance(v, float):
        return f"{v:.6g}"
    return str(v)


def to_markdown(report: dict) -> str:
    """Human-readable Markdown: evidence line first, then one table per section."""
    rep = _clean(report)
    ev = rep["evidence"]
    lines = [f"# Analysis report{': ' + rep['label'] if rep.get('label') else ''}", "",
             f"**Evidence: {ev['tag']}** (source: {ev['source']}). {ev['note']}", ""]
    for section, body in rep.items():
        if section in ("label", "evidence"):
            continue
        lines += [f"## {section}", ""]
        if not isinstance(body, dict):
            lines += [_fmt(body), ""]
            continue
        lines += ["| metric | value |", "|---|---|"]
        for k, v in _flatten(body):
            lines.append(f"| {k} | {_fmt(v)} |")
        lines.append("")
    return "\n".join(lines)
