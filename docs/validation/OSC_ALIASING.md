# Oscillator aliasing vs oversampling (NOC-DSP-OSC-006, #24)

**Evidence: simulation of the oscillator models on the dev machine (INFERRED as to audibility).** This is a measurement of Nocturne's own code, not of any hardware. In MASTER_PLAN terms it is not MEASURED: no hardware recording is involved. Reproduce with:

```bash
cmake --build --preset dsp-only --target osc_alias
./build/dsp-only/osc_alias 48000
./build/dsp-only/osc_alias 44100
```

Code: `tools/analysis/OscAlias.h` (method), `tools/analysis/osc_alias.cpp` (tables), `tests/unit/test_osc_alias.cpp` (checks).

## Method

- **Exactly periodic test signals.** Each signal repeats exactly at its fundamental f0, which is a whole odd number m of FFT bins (bin = base rate / 65536). Every harmonic then falls on a bin k·m.
  - Hard sync: osc 1 saw at 2.71·f0, reset by osc 2 at f0, using the same sync path as the voice.
  - Audio-rate PWM: osc 1 pulse at 3·f0, with Poly Mod → PW 1 driven by an osc 2 triangle at 2·f0 (±0.225 duty cycle).
  - Audio-rate FM: osc 1 saw, with Poly Mod → Freq 1 at ±1 octave from an osc 2 triangle at f0 (exponential, like the voice). Its mean frequency is set to exactly 2·f0 so that it repeats.
- **Oversampling.** The oscillators run at N × the base rate (N = 1, 2, 4, 8). A cascade of log2 N decimators brings the signal back to the base rate. Each decimator is the project's 95-tap half-band, the same one the LPF uses.
- **Measurement.** 65536 samples, Blackman-Harris window (4-term). In 20 Hz–20 kHz, power within ±5 bins of a harmonic counts as signal and everything else counts as alias.
  - The table shows **alias power ÷ harmonic power, in dB**.
  - The tool also prints the strongest single alias against the strongest harmonic.
- **Choice of test pitch.** An alias folded j times lands (j·65536) mod m bins away from the harmonic grid. A careless m (151 at 48 kHz, where 65536 mod 151 = 2) puts every alias next to a harmonic, where it would count as signal. The first version of these tables made that mistake: the 110 Hz rows read about 30 dB too clean.
  - Each pitch is now chosen within 3 % of 110, 440, 1760 and 3520 Hz, so that its first four folds land at least 26 bins clear (tested).
- **Floors.** The method reads a pure tone at about −250 dB and a band-limited (additive) saw through the decimators at about −240 dB. A saw with no BLEP reads −20.6 dB at 440 Hz (tested), so the method does see aliasing.

## Results, 48 kHz (dB, lower is better)

| case | f0 (Hz) | 1x | 2x | 4x | 8x |
|---|---|---|---|---|---|
| saw | 107.7 | -47.0 | -68.0 | -87.2 | -105.6 |
|  | 438.7 | -40.5 | -62.0 | -81.2 | -99.4 |
|  | 1790.8 | -34.0 | -55.7 | -75.4 | -93.5 |
|  | 3582.3 | -29.4 | -53.4 | -72.7 | -90.0 |
| pulse 10% | 107.7 | -44.2 | -65.3 | -84.7 | -102.9 |
|  | 438.7 | -37.0 | -58.6 | -78.1 | -97.0 |
|  | 1790.8 | -29.7 | -51.0 | -72.7 | -88.6 |
|  | 3582.3 | -28.2 | -50.9 | -74.4 | -87.7 |
| hard sync x2.71 | 107.7 | -42.7 | -63.6 | -82.8 | -101.2 |
|  | 438.7 | -36.0 | -57.6 | -76.4 | -95.3 |
|  | 1790.8 | -27.4 | -50.2 | -70.9 | -89.0 |
|  | 3582.3 | -20.1 | -46.1 | -66.0 | -85.6 |
| audio-rate PWM | 107.7 | -43.6 | -64.7 | -84.0 | -102.1 |
|  | 438.7 | -38.1 | -58.5 | -77.4 | -96.6 |
|  | 1790.8 | -30.7 | -52.5 | -73.0 | -88.5 |
|  | 3582.3 | -22.3 | -53.2 | -70.5 | -86.9 |
| audio-rate FM | 107.7 | -44.4 | -65.4 | -84.8 | -103.2 |
|  | 438.7 | -37.6 | -59.2 | -78.7 | -97.1 |
|  | 1790.8 | -30.1 | -52.6 | -70.1 | -84.4 |
|  | 3582.3 | -25.1 | -45.7 | -61.9 | -74.9 |

## Results, 44.1 kHz (dB)

| case | f0 (Hz) | 1x | 2x | 4x | 8x |
|---|---|---|---|---|---|
| saw | 111.0 | -44.1 | -65.4 | -84.6 | -99.5 |
|  | 434.0 | -38.0 | -59.6 | -78.9 | -95.6 |
|  | 1750.2 | -31.0 | -52.3 | -72.7 | -91.8 |
|  | 3615.6 | -27.2 | -48.4 | -69.9 | -88.1 |
| pulse 10% | 111.0 | -41.7 | -62.7 | -82.2 | -99.0 |
|  | 434.0 | -35.3 | -57.7 | -76.2 | -92.1 |
|  | 1750.2 | -25.4 | -54.2 | -73.2 | -90.5 |
|  | 3615.6 | -22.7 | -52.4 | -64.3 | -84.1 |
| hard sync x2.71 | 111.0 | -39.8 | -61.0 | -80.2 | -96.4 |
|  | 434.0 | -33.5 | -55.6 | -74.6 | -92.5 |
|  | 1750.2 | -25.3 | -49.5 | -68.4 | -87.7 |
|  | 3615.6 | -22.3 | -39.9 | -64.8 | -82.3 |
| audio-rate PWM | 111.0 | -40.7 | -62.1 | -81.4 | -98.3 |
|  | 434.0 | -35.0 | -56.1 | -75.6 | -92.4 |
|  | 1750.2 | -29.9 | -48.9 | -68.8 | -87.1 |
|  | 3615.6 | -20.4 | -46.8 | -66.9 | -83.0 |
| audio-rate FM | 111.0 | -41.5 | -62.9 | -82.3 | -97.8 |
|  | 434.0 | -35.2 | -56.8 | -76.4 | -92.2 |
|  | 1750.2 | -27.6 | -49.4 | -68.2 | -82.9 |
|  | 3615.6 | -20.7 | -43.9 | -60.4 | -72.9 |

## Audio-rate PWM: the moving-edge fix

The measurement found a bug in the PWM path. When the pulse width changes from sample to sample, the falling edge (phase = pw) moves relative to the phase at dt − Δpw per sample, not at dt. The PolyBLEP was built for speed dt.

- **Effect.** When the edge creeps (pw rising almost as fast as the phase), its correction spread over many samples with the wrong shape. That error does not shrink with oversampling: before the fix, 8x still read −55.6 dB at 440 Hz.
- **Fix.** `VcoOscillator` now gives the falling edge its own speed. With a constant width nothing changes: the test is bit-exact against the plain two-sided PolyBLEP from the first sample.
- **Not handled.** An edge that moves backwards (pw rising faster than the phase) gets no correction. This needs about 1.7 × more PWM depth or rate than the test case (there, the width moves at most 0.6 × as fast as the phase).

| 48 kHz, audio-rate PWM | 1x | 2x | 4x | 8x |
|---|---|---|---|---|
| 107.7 Hz before | -37.4 | -47.9 | -55.4 | -61.8 |
| 107.7 Hz after | -43.6 | -64.7 | -84.0 | -102.1 |
| 438.7 Hz before | -31.3 | -41.7 | -49.3 | -55.6 |
| 438.7 Hz after | -38.1 | -58.5 | -77.4 | -96.6 |
| 1790.8 Hz before | -24.0 | -34.8 | -43.1 | -49.1 |
| 1790.8 Hz after | -30.7 | -52.5 | -73.0 | -88.5 |

LFO PWM (slow) was affected far less, because its edge moves slowly compared with the phase.

## CPU

These figures are ns per base-rate output sample at 48 kHz and f0 = 440 Hz, best of 5 runs. They cover the oscillators the case uses plus the decimators. Machine: dev M2 with other work running. Repeated runs vary by up to about 20 % at 4x.

| case | 1x | 2x | 4x | 8x |
|---|---|---|---|---|
| saw | 19.6 | 57.4 | 180.3 | 307.0 |
| pulse 10% | 19.5 | 57.3 | 194.5 | 302.7 |
| hard sync x2.71 | 25.6 | 80.2 | 216.2 | 380.6 |
| audio-rate PWM | 26.2 | 80.8 | 210.0 | 381.4 |
| audio-rate FM | 47.5 | 122.7 | 292.4 | 561.0 |

For scale, a whole voice costs about 515 ns per sample at 48 kHz in the worst-case engine benchmark (48k/128 p99, `docs/validation/bench/2026-12-12-apple-m2-osc006/`). Oversampling the two oscillators of a sync patch would add about:
- +55 ns (+11 %) at 2x;
- +190 ns (+37 %) at 4x;
- +355 ns (+69 %) at 8x.

## Reading the tables

- **At 1x** (today's engine), the worst cases are high notes with hard sync, PWM or FM:
  - sync at 3.6 kHz: −20 dB;
  - FM: −25 dB;
  - PWM: −22 dB.
  
  These are audible on bright patches. A plain saw at 440 Hz is −40 dB.
- **Each doubling gains about 18–26 dB**. 2x brings every case at or below 1.8 kHz to about −50 dB or better.
- **Audio-rate FM gains least at high notes** (8x: −75 dB at 3.6 kHz). The exponential sweep pushes the instantaneous frequency well above f0.
- **88.2–96 kHz.** A host at 88.2–96 kHz with the oscillators at 1x behaves like 2x at 44.1–48 kHz (same oscillator rate, same decimation path). Likewise, 176.4–192 kHz at 1x behaves like 4x.

## Recommendation for the quality modes (not implemented here)

The modes go in a later part of #24. They need an appended parameter and a voice change. Proposed rule: keep the **oscillator rate** at about 96 kHz in Normal and about 192 kHz in High.

| Mode | 44.1–48 kHz | 88.2–96 kHz | 176.4–192 kHz | Extra cost per voice at 48 kHz |
|---|---|---|---|---|
| Eco | 1x | 1x | 1x | 0 |
| Normal (default) | 2x | 1x | 1x | about +11 % |
| High | 4x | 2x | 1x | about +37 % |

8x is not proposed. It costs about +69 % per voice for about 18 dB more, below the level where Normal leaves the high-note worst cases.

**Design note for that part.** The voice already upsamples its mix to 2x for the LPF (NOC-DSP-LPF-002). With the oscillators at 2x, the mix can go straight into the 2x LPF. That removes the upsampling half-band, so part of the cost above is paid back. The decimator then sits after the LPF, where it already is. Aliasing from the mixer and LPF nonlinearities, at the oscillator rate, is a separate question (see `docs/architecture/LPF_MODELS.md`).
