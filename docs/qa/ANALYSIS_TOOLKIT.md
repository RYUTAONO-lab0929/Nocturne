# Python analysis toolkit (NOC-QA-001, #61)

`tools/analysis/nocturne_analysis/` is a small NumPy/SciPy package for offline
analysis of WAV files and Nocturne renders (e.g. `nocturne_render`'s 32-bit
float stereo output). It sits next to the C++ analysis tools in
`tools/analysis/*.cpp` (aliasing, mixer THD, LPF comparison), which measure
the DSP models directly; this package works on audio files.

**Evidence.** Everything it produces describes synthetic signals or renders of
the Nocturne model. Reports carry `evidence.tag = "SIMULATION"`; the
generator refuses a `MEASURED` source. MEASURED is reserved for documented
hardware captures (M10), which this toolkit does not record.

## Setup (user-local, no sudo)

```bash
cd tools/analysis
python3 -m venv .venv          # .venv/ is git-ignored; delete it when done
.venv/bin/pip install -r requirements.txt   # numpy, scipy, pytest - pinned, BSD/MIT
.venv/bin/python -m pytest     # 43 tests, a few seconds
```

## Command line

```bash
# Report (Markdown to stdout, or any of --json/--md/--csv files)
.venv/bin/python -m nocturne_analysis report render.wav --json r.json --md r.md --csv r.csv
#   --f0 HZ to skip f0 detection; --source nocturne-render|synthetic|other-simulation

# Impulse / frequency response from an excitation and the system's response
.venv/bin/python -m nocturne_analysis sweep sweep.wav --sr 48000 --seconds 5
.venv/bin/python -m nocturne_analysis response --excitation sweep.wav --response out.wav --json fr.json
```

The report contains: signal (peak/RMS dBFS, DC, clipped and non-finite
sample counts), spectrum (peak, centroid), pitch (f0, note, cents),
harmonics (levels re fundamental, THD, THD+N), drift (pitch track stats),
envelope (peak, 10-90 % attack, -60 dB decay, exponential decay fit) and
stereo (L/R correlation, balance). Sections that do not apply (noise has no
pitch) are skipped with a reason. Steady-state measures (f0, harmonics) use
the middle second of the file.

## Library

```python
from nocturne_analysis import *
x, sr = load_wav("render.wav")
f, mag = magnitude_spectrum(x, sr)            # amplitude-calibrated: a sine of amplitude A reads A
t, f, S = stft(x, sr, frame=2048, hop=512)
f0 = estimate_f0(x, sr)                       # YIN coarse + interpolated 8x-padded spectral peak
t, track = pitch_track(x, sr); drift_stats(t, track, ref_hz=f0)   # cents: mean/std/p2p/slope
fit = harmonic_fit(x, sr, f0); thd(x, sr, fit=fit); thd_n(x, sr, fit=fit)
env = amplitude_envelope(x, sr, "rms", window_ms=5); attack_time(env, sr); fit_exponential_decay(env, sr)
ir = impulse_response(sweep, response, 8192); f, H = frequency_response(ir, sr); cutoff_frequency(f, H)
report = analyze(x, sr, source="nocturne-render"); print(to_markdown(report))
```

| Module | Functions | Method |
|---|---|---|
| `spectrum` | `magnitude_spectrum`, `stft`, `peak_frequency`, `spectral_centroid`, `log_spectral_distance` | Blackman-Harris / Hann, 2/sum(w) scaling, quadratic peak interpolation |
| `pitch` | `estimate_f0`, `pitch_track`, `drift_stats`, `note_name`, `cents` | YIN CMNDF (octave-safe) then spectral peak within +-50 cents |
| `distortion` | `harmonic_fit`, `harmonic_levels_db`, `thd`, `thd_n` | least-squares fit of DC + harmonics with f0 refined by residual minimisation; no window, no bin alignment needed |
| `envelope` | `amplitude_envelope`, `attack_time`, `decay_time`, `fit_exponential_decay`, `envelope_summary` | centred RMS or Hilbert; log-linear fit between -3 and -40 dB |
| `response` | `exp_sweep`, `impulse_response`, `frequency_response`, `transfer_function`, `cutoff_frequency`, `resonance_peak` | regularised spectral division; Welch H1 + coherence |
| `stereo` | `stereo_correlation` | zero-lag correlation, energy balance |
| `report` | `analyze`, `analyze_file`, `to_json`, `to_markdown`, `to_csv` | |

Caveats: THD+N is broadband (no weighting or band limit). The RMS envelope
window should span whole periods of the lowest partial (5 ms suits 1 kHz;
use longer windows for bass). `impulse_response` is only valid where the
excitation has energy. `pitch_track` searches +-100 cents around the global
f0, so it tracks drift and vibrato, not melodies.

## Verified tolerances (synthetic signals, tests in `tools/analysis/tests/`)

| Quantity | Known signal | Tolerance |
|---|---|---|
| Spectrum level | off-bin sine, A = 0.5 | 0.05 dB |
| Peak frequency | 997.3 Hz sine, 0.25 s | 0.01 Hz |
| f0 | sines 27.5 Hz-4.186 kHz, sawtooth, weak-fundamental tone | 0.01 cent |
| Drift | +2.5 cents/s ramp; +-5 cent 0.5 Hz wobble | slope 0.01 c/s; extremes 0.02-0.05 c |
| THD | H2 1 %, H3 0.5 %, off-bin f0; band-limited square | 0.1 % / 0.01 % relative |
| THD+N | same + white noise sigma = 1e-3 | 2 % relative |
| Harmonic level | H2 = -40 dB | 0.01 dB; tanh shaper: even harmonics < -100 dB |
| Attack 10-90 % | 50 ms linear ramp | 0.5 ms (RMS and Hilbert) |
| Decay tau | exp(-t/0.25 s) | 0.5 % |
| Frequency response | 2-pole Butterworth 1 kHz via 3 s sweep | 0.1 dB (50 Hz-10 kHz); fc 1 % |
| Resonance | `iirpeak` 2 kHz Q 10 via impulse | 0.1 Hz, 0.005 dB |
| Transfer function | same, white noise, Welch | complex error < 0.02 |
| Stereo correlation | identical / inverted / independent | exact / exact / < 0.02 |

Mutation check: 25 deliberate one-line bugs across all modules (scaling,
interpolation, octave choice, harmonic range, envelope scaling, decay fit,
deconvolution, evidence tag, WAV scaling) were each confirmed to fail the
suite before being reverted.
