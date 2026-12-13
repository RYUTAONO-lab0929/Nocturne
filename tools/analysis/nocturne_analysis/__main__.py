# SPDX-License-Identifier: AGPL-3.0-only
"""Command line: python -m nocturne_analysis {report,response,sweep} ...

  report   FILE.wav [--f0 HZ] [--source nocturne-render|synthetic|other-simulation]
           [--json OUT] [--md OUT] [--csv OUT]          (Markdown to stdout if no output given)
  response --excitation IN.wav --response OUT.wav [--json OUT] [--ir-ms 200]
  sweep    OUT.wav [--sr 48000] [--seconds 5] [--f1 20] [--f2 20000]
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

from .audio_io import load_wav, write_wav
from .report import _clean, analyze_file, evidence, to_csv, to_json, to_markdown
from .response import cutoff_frequency, exp_sweep, frequency_response, impulse_response, resonance_peak
from .spectrum import to_db


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="nocturne_analysis", description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("report", help="analyse a WAV file")
    r.add_argument("wav")
    r.add_argument("--f0", type=float)
    r.add_argument("--source", default="nocturne-render")
    r.add_argument("--json")
    r.add_argument("--md")
    r.add_argument("--csv")
    s = sub.add_parser("response", help="impulse/frequency response from excitation + response WAVs")
    s.add_argument("--excitation", required=True)
    s.add_argument("--response", required=True)
    s.add_argument("--ir-ms", type=float, default=200.0)
    s.add_argument("--source", default="nocturne-render")
    s.add_argument("--json")
    g = sub.add_parser("sweep", help="write an exponential sine sweep (float32 WAV)")
    g.add_argument("out")
    g.add_argument("--sr", type=int, default=48000)
    g.add_argument("--seconds", type=float, default=5.0)
    g.add_argument("--f1", type=float, default=20.0)
    g.add_argument("--f2", type=float, default=20000.0)
    a = p.parse_args(argv)

    if a.cmd == "report":
        rep = analyze_file(a.wav, f0=a.f0, source=a.source)
        outs = {a.json: to_json, a.md: to_markdown, a.csv: to_csv}
        wrote = False
        for path, fn in outs.items():
            if path:
                Path(path).write_text(fn(rep))
                wrote = True
        if not wrote:
            sys.stdout.write(to_markdown(rep))
        return 0
    if a.cmd == "response":
        x, sr = load_wav(a.excitation)
        y, sr2 = load_wav(a.response)
        if sr != sr2:
            p.error("sample rates differ")
        ir = impulse_response(x, y, int(a.ir_ms * 1e-3 * sr))
        f, H = frequency_response(ir, sr)
        lo, hi = (float(to_db(H[np.argmin(np.abs(f - fr))])) for fr in (50.0, 15000.0))
        lowpass = hi < lo - 3.0  # only then is a -3 dB low-pass corner meaningful
        fc = cutoff_frequency(f, H, fmin=50.0, fmax=20000.0) if lowpass else None
        fpk, lpk = resonance_peak(f, H)
        out = {"evidence": evidence(a.source), "sample_rate": sr, "ir_samples": len(ir),
               "ir_peak_index": int(np.argmax(np.abs(ir))), "lowpass_like": lowpass,
               "lowpass_3db_hz": fc,
               "peak_hz": fpk, "peak_db": lpk,
               "response_db_at": {str(fr): float(to_db(H[np.argmin(np.abs(f - fr))]))
                                  for fr in (50, 100, 200, 500, 1000, 2000, 5000, 10000, 15000)}}
        text = json.dumps(_clean(out), indent=2)
        if a.json:
            Path(a.json).write_text(text)
        else:
            print(text)
        return 0
    write_wav(a.out, exp_sweep(a.sr, a.seconds, a.f1, a.f2), a.sr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
