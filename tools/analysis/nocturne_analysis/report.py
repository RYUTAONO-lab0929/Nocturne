# SPDX-License-Identifier: AGPL-3.0-only
"""One-call analysis of a signal or WAV file, rendered as JSON, Markdown or CSV.

Every report carries an `evidence` block. Sources are "synthetic" (generated
test signals) or "nocturne-render" (output of the Nocturne model/plug-in);
both are simulations. This toolkit never labels anything MEASURED: that tag
is reserved for documented hardware captures (milestone M10), which need a
capture protocol this report does not record.
"""
from __future__ import annotations

import csv
import io
import json
from pathlib import Path

import numpy as np

from .audio_io import as_mono, load_wav
from .distortion import harmonic_fit, thd, thd_n
from .envelope import envelope_summary
from .pitch import drift_stats, estimate_f0, note_name, pitch_track
from .spectrum import magnitude_spectrum, peak_frequency, spectral_centroid, to_db
from .stereo import stereo_correlation

SOURCES = ("synthetic", "nocturne-render", "other-simulation")
EVIDENCE_NOTE = ("SIMULATION: synthetic signal or Nocturne render analysed offline. "
                 "Not a hardware capture; never MEASURED.")


def _evidence(source: str) -> dict:
    if "MEASURED" in source.upper():
        raise ValueError("this toolkit never labels results MEASURED (reserved for hardware captures)")
    if source not in SOURCES:
        raise ValueError(f"source must be one of {SOURCES}")
    return {"source": source, "tag": "SIMULATION", "note": EVIDENCE_NOTE}


def _steady_segment(x: np.ndarray, sr: float, max_s: float = 1.0) -> np.ndarray:
    """Middle part of the signal (at most max_s) for steady-state measures."""
    n = min(len(x), int(max_s * sr))
    start = (len(x) - n) // 2
    return x[start:start + n]


def analyze(x, sr: float, *, f0: float | None = None, source: str = "nocturne-render", label: str = "",
            n_harmonics: int = 10, fmin: float = 20.0, fmax: float = 5000.0) -> dict:
    """Level, spectrum, pitch, drift, harmonics/THD, envelope and stereo
    metrics. Sections that do not apply (e.g. no pitch in noise) hold
    {"skipped": reason}."""
    x = np.asarray(x, dtype=np.float64)
    mono = as_mono(x)
    ch = 1 if x.ndim == 1 else x.shape[1]
    peak = float(np.max(np.abs(x))) if x.size else 0.0
    rms = float(np.sqrt(np.mean(mono ** 2))) if mono.size else 0.0
    r: dict = {
        "label": label, "evidence": _evidence(source),
        "signal": {"sample_rate": int(sr), "channels": ch, "samples": int(len(mono)),
                   "duration_s": len(mono) / sr, "peak_dbfs": float(to_db(peak)), "rms_dbfs": float(to_db(rms)),
                   "dc_offset": float(mono.mean()) if mono.size else 0.0,
                   "non_finite_samples": int(np.count_nonzero(~np.isfinite(x))),
                   "clipped_samples": int(np.count_nonzero(np.abs(x) >= 1.0))},
    }
    if r["signal"]["non_finite_samples"] or rms == 0.0:
        r["skipped"] = "silent or non-finite signal"
        return r
    f, m = magnitude_spectrum(mono, sr)
    r["spectrum"] = {"peak_hz": peak_frequency(f, m, 1.0), "centroid_hz": spectral_centroid(mono, sr)}
    steady = _steady_segment(mono, sr)
    if f0 is None:
        f0 = estimate_f0(steady, sr, fmin, fmax)
    if not np.isfinite(f0):
        r["pitch"] = {"skipped": "no periodicity found"}
    else:
        name, off = note_name(f0)
        r["pitch"] = {"f0_hz": float(f0), "note": name, "cents_from_note": off}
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
        if len(mono) >= int(0.4 * sr):
            t, track = pitch_track(mono, sr, hint=f0)
            try:
                r["drift"] = drift_stats(t, track, f0)
            except ValueError as e:
                r["drift"] = {"skipped": str(e)}
        else:
            r["drift"] = {"skipped": "shorter than 0.4 s"}
    r["envelope"] = envelope_summary(mono, sr)
    if ch == 2:
        r["stereo"] = stereo_correlation(x)
    return r


def analyze_file(path, **kw) -> dict:
    x, sr = load_wav(path)
    kw.setdefault("label", Path(path).name)
    return analyze(x, sr, **kw)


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
