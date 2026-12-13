# Python analysis toolkit (NOC-QA-001, #61)

`tools/analysis/nocturne_analysis/` is a small NumPy/SciPy package for offline
analysis of WAV files and Nocturne renders (e.g. `nocturne_render`'s 32-bit
float stereo output). It sits next to the C++ analysis tools in
`tools/analysis/*.cpp` (aliasing, mixer THD, LPF comparison), which measure
the DSP models directly; this package works on audio files.
The ctest audio regression suite (NOC-QA-002) uses small C++ ports of some of
these definitions; its expectations and tolerances are in
[tests/regression/README.md](../../tests/regression/README.md).

**Evidence.** Everything it produces describes synthetic signals or renders of
the Nocturne model. Reports carry an `evidence` block with `source`
(`synthetic`, `nocturne-render` or `other-simulation`), `kind: "simulation"`
and the project tag **UNVERIFIED** (CLAUDE.md / MASTER_PLAN vocabulary): a
number computed from a simulation says nothing verified about Prophet-6
hardware, and it is not INFERRED from documentation either. The generator
refuses a `MEASURED` source; MEASURED is reserved for documented hardware
captures (M10), which this toolkit does not record.

## Setup (user-local, no sudo)

```bash
cd tools/analysis
python3 -m venv .venv          # .venv/ is git-ignored; delete it when done
.venv/bin/pip install -r requirements.txt   # hash-locked numpy, scipy, pytest (+ their deps), BSD/MIT
.venv/bin/python -m pytest     # 64 tests, ~25 s
# Direct pins live in requirements.in; regenerate the lock with
#   pip-compile --generate-hashes --no-strip-extras --output-file=requirements.txt requirements.in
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
sample counts, counted at the format's full-scale code, e.g. +32767 and -32768
for int16), spectrum (peak, centroid; taken after removing the DC offset,
so a large DC does not hide the peak), pitch (f0, note, cents),
harmonics (levels re fundamental, THD, THD+N), drift (pitch track stats),
envelope (peak, 10-90 % attack, -60 dB decay, exponential decay fit) and
stereo (L/R correlation, balance). Sections that do not apply (noise has no
pitch, a 4 ms clip is too short) are skipped with a reason. Steady-state
measures (f0, harmonics) use the longest run of 10 ms frames within 6 dB of
the loudest one, trimmed to its middle second, so a short note followed by
silence is measured on the note. The envelope window is the smallest whole
number of periods of f0 that is >= 5 ms. `response` reports a -3 dB corner
(`lowpass_3db_hz`) only when the response is low-pass-like (15 kHz more than
3 dB below 50 Hz); otherwise it is null.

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

Rules and limits:

- f0: YIN needs two periods of the lowest candidate; for short signals the
  lowest candidate is raised to 2*sr/length (30 ms still finds >= 67 Hz).
  The spectral refinement searches +-50 cents (wider at very short periods,
  +-1 sample of YIN); if that range has no local maximum within 60 dB of the
  strongest partial (missing fundamental), the YIN period is returned
  (about 1 cent instead of 0.01 cent). fmax defaults to 0.45*sr.
- Pitch tracks: frames are max(0.1 s, 8 periods) long; frames more than 40 dB
  below the loudest frame, or whose halves differ by more than 6 dB (onsets,
  note ends), are skipped (nan); frames with no peak within +-100 cents of
  the global f0 fall back to per-frame YIN in [f0/2, 2*f0].
- Drift depth: each frame averages the pitch over its length, so depth is
  only accurate for modulation slower than about 1 / (2 x frame length)
  (5 Hz with the default 0.1 s frames). Faster vibrato reads shallow:
  +-30 cents at 6 Hz reads +-25 to +-26.5 cents with the default frames
  and hop, depending on the start phase.
  For fast vibrato pass a shorter `frame_s` (still >= 8 periods of f0);
  0.025 s frames read the same vibrato within 0.5 cent.
- Harmonic fit: rejected (ValueError; `harmonics.skipped` in a report) when
  the fundamental is more than 60 dB below the strongest harmonic (f0 is a
  subharmonic) or the harmonics carry < 10 % of the AC power.

Caveats: THD+N is broadband (no weighting or band limit). The RMS envelope
window should span whole periods of the lowest partial (the report does
this from f0; pass window_ms yourself in the library). `impulse_response` is only valid where the
excitation has energy. `pitch_track` searches +-100 cents around the global
f0, so it tracks drift and vibrato, not melodies.

## Verified tolerances (synthetic signals, tests in `tools/analysis/tests/`)

| Quantity | Known signal | Tolerance |
|---|---|---|
| Spectrum level | off-bin sine, A = 0.5 | 0.05 dB |
| Peak frequency | 997.3 Hz sine, 0.25 s | 0.01 Hz |
| f0 | sines 27.5 Hz-4.186 kHz, sawtooth, weak (-20 dB, -6 dB) fundamental | 0.01 cent |
| f0, short | 220 Hz, 30 ms | 0.1 cent |
| f0, missing fundamental | harmonics 2-6 of 110 Hz (YIN fallback) | 1 cent |
| f0, high | 15 kHz sine (report) | 1 ppm, THD < 1e-6 |
| Pitch track, low note | B0 sine, default frames | 0.05 cent |
| Pitch track, glide | 0 -> +300 cents in 2 s, hint 440 Hz | 1 cent per frame |
| Drift with noise tail | 1.5 s tone + 1 s noise at -80 dBFS | peak-to-peak < 0.05 cent |
| Drift | +2.5 cents/s ramp; +-5 cent 0.5 Hz wobble | slope 0.01 c/s; extremes 0.02-0.05 c |
| Fast vibrato (limit) | +-30 cents at 6 Hz: default 0.1 s frames / 0.025 s frames | reads +-24.5..27 (3 start phases) / +-30 cents, 0.5 c |
| THD | H2 1 %, H3 0.5 %, off-bin f0; band-limited square | 0.1 % / 0.01 % relative |
| THD+N | same + white noise sigma = 1e-3 | 2 % relative |
| THD+N with DC | 0.2 DC + H2 1 % | 0.1 % relative |
| Harmonic level | H2 = -40 dB | 0.01 dB; tanh shaper: even harmonics < -100 dB |
| Attack 10-90 % | 50 ms linear ramp | 0.5 ms (RMS and Hilbert) |
| Decay tau | exp(-t/0.25 s) | 0.5 % |
| Frequency response | 2-pole Butterworth 1 kHz via 3 s sweep | 0.1 dB (50 Hz-10 kHz); fc 1 % |
| Resonance | `iirpeak` 2 kHz Q 10 via impulse | 0.1 Hz, 0.005 dB |
| Transfer function | same, white noise, Welch | complex error < 0.02 |
| Deconvolution, weak band | first-difference excitation (DC 80 dB down) | IR error < 0.1 % of peak |
| -3 dB interpolation | exact -6 dB/oct slope on an octave grid | 1e-9 relative |
| Clipping | int16, 24-bit, int32 and float, +-full scale | exact counts |
| Spectrum with DC | 0.25 DC + 0.1 sine at 440 Hz | peak 0.01 Hz, centroid 1 % |
| Stereo correlation | identical / inverted / independent / inverted with DC offsets | exact / exact / < 0.02 / exact |

Mutation check (re-verified after the PR #176 review): 52 one-line mutants,
each applied to the package, the suite run, and the file restored, all fail
the suite. They are the original 25 (scaling, interpolation, octave choice,
harmonic range and boundary, envelope scaling, decay fit, deconvolution,
evidence tag and MEASURED guard, WAV scaling), the 11 the review found
surviving (clip `>=`, DC offset sign, DC-bin scaling, log-frequency cutoff
interpolation, YIN threshold, drift reference, stereo mean removal, THD+N DC,
mono mix, frame level gate, deconvolution eps) and 16 for the review fixes
(edge/sidelobe peak rejection, YIN fallbacks, short-signal window, frame
length and stationarity gate, subharmonic and non-periodic rejection,
integer clip levels, level-based steady segment, f0-scaled envelope window,
too-short reason, low-pass check). Issue #182 added 6 more, all failing
the suite: spectrum and centroid taken with the DC offset kept, int32 clip
level 1.0 and 1 - 2^-24 (both miss positive full scale), and default pitch
track frame 0.025 s (fails the fast-vibrato under-read test) and hop
frame/8 (fails the low-note and noise-tail drift tests).
The mutant list is not part of the
repository; this is a record of a manual run.
