# Oscillator aliasing vs oversampling (NOC-DSP-OSC-006, #24)

**Evidence: simulation of Nocturne's own oscillator code on the dev machine (INFERRED as to audibility).** No hardware recording is involved, so in MASTER_PLAN terms this is not MEASURED. Reproduce with:

```bash
cmake --build --preset dsp-only --target osc_alias
./build/dsp-only/osc_alias 48000
./build/dsp-only/osc_alias 44100
```

- Method: `tools/analysis/OscAlias.h`.
- Tables: `tools/analysis/osc_alias.cpp`.
- Checks: `tests/unit/test_osc_alias.cpp`.

## Method

- **Exactly periodic test signals.** Each signal repeats exactly at its fundamental f0, which is a whole odd number m of FFT bins (bin = base rate / 65536). Every harmonic then falls on a bin k·m.
- **The cases**, as in the voice:
  - **Saw** and **10 % pulse.**
  - **Hard sync:** osc 1 at 2.71·f0, reset by osc 2 at f0. Osc 1 is a saw or a 30 % pulse.
  - **Audio-rate PWM:** osc 1 pulse at 3·f0, with Poly Mod → PW 1 at ±0.225 from an osc 2 triangle at 2·f0.
  - **Deep PWM:** osc 1 pulse at f0, with full Poly Mod depth (±0.45, `kPolyModPwUnits`) from an osc 2 triangle at 5·f0. The width rises faster than the phase, so the edge also crosses backwards.
  - **PWM from a square:** osc 1 pulse at 3·f0, ±0.45 from an osc 2 square at 2·f0. The width jumps across the phase.
  - **Audio-rate FM:** osc 1 saw, with Poly Mod → Freq 1 at ±1 octave (exponential) from an osc 2 triangle at f0. Its mean frequency is set to exactly 2·f0, from the modulator's own samples, so that it repeats.
- **Oversampling.** The oscillators run at N × the base rate (N = 1, 2, 4, 8). A cascade of log2 N decimators brings the signal back to the base rate. Each decimator is the project's 95-tap half-band, the one the LPF uses (Kaiser β = 8, about −80 dB stopband). The decimators are part of what is measured.
- **Measurement.** 65536 samples, Blackman-Harris window (4-term). In 20 Hz–20 kHz, power within ±5 bins of a harmonic counts as signal and everything else counts as alias.
  - The tables show **alias power ÷ harmonic power, in dB** (lower is better).
  - The tool also prints the strongest single alias.
- **Choice of test pitch.** An alias folded j times around N × the base rate lands (j·N·65536) mod m bins from the harmonic grid. A careless m (151 at 48 kHz, where 65536 mod 151 = 2) puts every alias next to a harmonic, where it would count as signal. The first draft of these tables made that mistake: its 110 Hz rows read about 30 dB too clean.
  - Each pitch is now chosen within 5 % of 110, 440, 1760 and 3520 Hz.
  - For j ≤ 4 and N = 1, 2, 4, 8 (the oscillator rate and every decimator stage), every fold lands more than 10 bins clear. This is tested.
- **Floors.** A pure tone reads about −250 dB (tested). A saw with no BLEP reads −20.8 dB at 425 Hz (tested), so the method does see aliasing.

## Results, 48 kHz (dB)

| case | f0 (Hz) | 1x | 2x | 4x | 8x |
|---|---|---|---|---|---|
| saw | 115.0 | -46.6 | -67.7 | -86.9 | -105.3 |
|  | 425.5 | -40.7 | -61.9 | -81.3 | -99.6 |
|  | 1818.6 | -34.5 | -54.9 | -74.6 | -93.3 |
|  | 3636.5 | -29.9 | -50.7 | -72.0 | -90.1 |
| pulse 10% | 115.0 | -43.7 | -64.9 | -84.3 | -102.7 |
|  | 425.5 | -38.0 | -60.0 | -78.2 | -96.9 |
|  | 1818.6 | -30.2 | -51.3 | -69.8 | -92.2 |
|  | 3636.5 | -28.5 | -51.2 | -70.3 | -92.3 |
| hard sync x2.71 | 115.0 | -42.1 | -63.2 | -82.4 | -101.0 |
|  | 425.5 | -36.7 | -57.0 | -77.1 | -95.0 |
|  | 1818.6 | -27.8 | -50.8 | -68.4 | -87.6 |
|  | 3636.5 | -20.5 | -46.0 | -67.6 | -84.1 |
| sync, 30% pulse | 115.0 | -43.1 | -64.0 | -83.2 | -101.8 |
|  | 425.5 | -36.9 | -58.6 | -78.6 | -96.4 |
|  | 1818.6 | -30.1 | -52.2 | -67.3 | -86.7 |
|  | 3636.5 | -27.3 | -45.0 | -66.8 | -84.8 |
| audio-rate PWM | 115.0 | -43.4 | -64.4 | -83.5 | -101.9 |
|  | 425.5 | -37.1 | -59.4 | -78.0 | -96.7 |
|  | 1818.6 | -31.2 | -50.1 | -71.5 | -88.8 |
|  | 3636.5 | -24.4 | -47.1 | -68.6 | -85.5 |
| audio-rate FM | 115.0 | -44.0 | -65.1 | -84.5 | -103.1 |
|  | 425.5 | -37.7 | -59.1 | -78.9 | -97.5 |
|  | 1818.6 | -29.7 | -51.8 | -69.6 | -84.8 |
|  | 3636.5 | -24.1 | -44.8 | -62.4 | -75.5 |
| deep PWM, osc 2 x5 | 115.0 | -39.6 | -60.6 | -80.6 | -98.6 |
|  | 425.5 | -27.9 | -53.3 | -74.2 | -92.5 |
|  | 1818.6 | -21.5 | -43.1 | -34.5 | -60.1 |
|  | 3636.5 | -19.9 | -26.3 | -49.3 | -36.5 |
| PWM from a square | 115.0 | -29.3 | -36.9 | -42.6 | -48.6 |
|  | 425.5 | -23.7 | -31.1 | -36.7 | -42.5 |
|  | 1818.6 | -18.7 | -23.3 | -27.3 | -32.0 |
|  | 3636.5 | -18.7 | -19.8 | -23.0 | -26.7 |

## Results, 44.1 kHz (dB)

| case | f0 (Hz) | 1x | 2x | 4x | 8x |
|---|---|---|---|---|---|
| saw | 105.6 | -44.3 | -65.6 | -85.0 | -101.1 |
|  | 434.0 | -38.0 | -59.6 | -78.9 | -95.6 |
|  | 1750.2 | -31.0 | -52.3 | -72.7 | -91.8 |
|  | 3499.8 | -26.3 | -50.1 | -68.5 | -88.8 |
| pulse 10% | 105.6 | -41.8 | -63.0 | -82.3 | -100.0 |
|  | 434.0 | -35.3 | -57.7 | -76.2 | -92.1 |
|  | 1750.2 | -25.4 | -54.2 | -73.2 | -90.5 |
|  | 3499.8 | -22.0 | -55.4 | -62.6 | -83.3 |
| hard sync x2.71 | 105.6 | -40.0 | -61.4 | -80.6 | -97.6 |
|  | 434.0 | -33.5 | -55.6 | -74.6 | -92.5 |
|  | 1750.2 | -25.3 | -49.5 | -68.4 | -87.7 |
|  | 3499.8 | -21.4 | -48.8 | -64.8 | -84.1 |
| sync, 30% pulse | 105.6 | -40.6 | -62.3 | -81.5 | -97.2 |
|  | 434.0 | -33.6 | -56.6 | -75.8 | -93.9 |
|  | 1750.2 | -24.6 | -48.3 | -71.2 | -87.7 |
|  | 3499.8 | -26.4 | -48.3 | -73.9 | -84.8 |
| audio-rate PWM | 105.6 | -41.2 | -62.4 | -81.7 | -99.1 |
|  | 434.0 | -35.0 | -56.1 | -75.6 | -92.4 |
|  | 1750.2 | -29.9 | -48.9 | -68.8 | -87.1 |
|  | 3499.8 | -24.5 | -45.6 | -63.7 | -84.0 |
| audio-rate FM | 105.6 | -41.8 | -63.2 | -82.5 | -99.5 |
|  | 434.0 | -34.9 | -57.2 | -76.4 | -92.4 |
|  | 1750.2 | -26.7 | -48.4 | -68.9 | -83.7 |
|  | 3499.8 | -20.6 | -43.9 | -60.0 | -74.0 |
| deep PWM, osc 2 x5 | 105.6 | -37.6 | -58.9 | -78.2 | -95.8 |
|  | 434.0 | -28.3 | -49.0 | -72.0 | -86.7 |
|  | 1750.2 | -20.2 | -40.8 | -35.4 | -60.1 |
|  | 3499.8 | -16.5 | -25.0 | -47.9 | -37.2 |
| PWM from a square | 105.6 | -28.3 | -36.6 | -42.3 | -48.2 |
|  | 434.0 | -22.7 | -30.4 | -35.9 | -41.8 |
|  | 1750.2 | -18.6 | -22.9 | -27.1 | -32.6 |
|  | 3499.8 | -18.4 | -20.4 | -22.5 | -26.6 |

## The pulse's falling edge: the fix

The measurement found that the pulse's falling edge (where the phase meets the width) was badly corrected whenever the width moved. It used a PolyBLEP built for the phase speed dt, but the edge moves at dt − (change in width). It also never corrected an edge crossed backwards, or crossed by a jump.

`VcoOscillator` now finds each crossing explicitly:
- Between two samples, g = phase − width is taken as linear. Each time g passes a whole number the edge is crossed: forwards (high → low) or backwards (low → high), at most twice per sample.
- Each crossing gets the same two-sided PolyBLEP as a sync reset, at its exact position, on the samples either side.
- With a constant width this is the plain PolyBLEP. The output is bit-exact with the old rule from the first sample (tested).
- A hard-synced pulse with a constant width is also unchanged (checked against main: identical figures).
- A sync reset skips the edge check for that one sample (tested).

48 kHz, before (main) → after:

| case | f0 (Hz) | 1x | 2x | 4x | 8x |
|---|---|---|---|---|---|
| audio-rate PWM | 115.0 | -37.1 → -43.4 | -47.6 → -64.4 | -55.1 → -83.5 | -61.5 → -101.9 |
| audio-rate PWM | 425.5 | -31.1 → -37.1 | -41.8 → -59.4 | -49.4 → -78.0 | -55.8 → -96.7 |
| audio-rate PWM | 1818.6 | -24.2 → -31.2 | -35.1 → -50.1 | -42.7 → -71.5 | -49.2 → -88.8 |
| audio-rate PWM | 3636.5 | -19.0 → -24.4 | -31.9 → -47.1 | -39.0 → -68.6 | -45.4 → -85.5 |
| deep PWM, osc 2 x5 | 115.0 | -21.4 → -39.6 | -28.1 → -60.6 | -34.3 → -80.6 | -40.3 → -98.6 |
| deep PWM, osc 2 x5 | 425.5 | -15.6 → -27.9 | -22.4 → -53.3 | -28.4 → -74.2 | -34.5 → -92.5 |
| deep PWM, osc 2 x5 | 1818.6 | -10.1 → -21.5 | -16.7 → -43.1 | -21.6 → -34.5 | -27.2 → -60.1 |
| deep PWM, osc 2 x5 | 3636.5 | -11.5 → -19.9 | -14.2 → -26.3 | -19.3 → -49.3 | -23.9 → -36.5 |
| PWM from a square | 115.0 | -17.7 → -29.3 | -24.0 → -36.9 | -30.0 → -42.6 | -36.1 → -48.6 |
| PWM from a square | 425.5 | -12.2 → -23.7 | -18.2 → -31.1 | -24.1 → -36.7 | -30.0 → -42.5 |
| PWM from a square | 1818.6 | -7.3 → -18.7 | -10.7 → -23.3 | -14.5 → -27.3 | -19.6 → -32.0 |
| PWM from a square | 3636.5 | -6.2 → -18.7 | -7.5 → -19.8 | -10.5 → -23.0 | -14.3 → -26.7 |

- **Every cell is better.** At 1x the gain is 5–18 dB.
- **PWM from a square still gains only about 6 dB per octave of oversampling.** The width jumps between two samples, and its crossing is placed by linear interpolation of the sampled width, so its time is only known to within a sample. Only a modulator that reports where its own step falls inside the sample could do better.
- **Deep PWM at high notes is not monotonic in N.** At 1.8 kHz it reads −43 dB at 2x and −35 dB at 4x; at 3.6 kHz, −49 dB at 4x and −37 dB at 8x. The same holds at neighbouring pitches, so it is not an artefact of the pitch choice. There are two causes:
  - **The modulator.** Osc 2 is then a band-limited triangle at 9–18 kHz, whose band-limiting differs with N. So the width signal itself is not the same from one factor to the next. With an ideal (analytic) triangle as the modulator, the figures become nearly monotonic (PR #134 review).
  - **The linear model of the width.** Between samples the width is taken as a straight line, which is coarse near the triangle's corners. Even with the ideal triangle, each doubling gains only 6–24 dB there.
  
  Even so, the result is 8–33 dB better than before.
- **LFO PWM (slow)** is the case this fix changes least, because its edge moves slowly compared with the phase. Stepped LFO shapes (square, saw, sample-and-hold) behave like "PWM from a square".

## CPU

These figures are ns per base-rate output sample at 48 kHz and f0 = 440 Hz, best of 5 runs. They cover the oscillators the case uses plus the decimators. Machine: dev M2 with other work running. Repeated runs vary by up to about 2x at 1x and about 20 % at 4x, so read the differences between columns, not the exact values.

| case | 1x | 2x | 4x | 8x |
|---|---|---|---|---|
| saw | 10.4 | 57.3 | 179.7 | 258.6 |
| pulse 10% | 12.2 | 57.3 | 173.6 | 266.9 |
| hard sync x2.71 | 18.6 | 57.9 | 192.6 | 321.3 |
| sync, 30% pulse | 20.4 | 65.4 | 213.7 | 330.7 |
| audio-rate PWM | 20.6 | 65.5 | 182.2 | 331.5 |
| audio-rate FM | 29.1 | 88.3 | 236.0 | 410.4 |
| deep PWM, osc 2 x5 | 21.4 | 66.6 | 211.9 | 335.3 |
| PWM from a square | 21.9 | 68.2 | 217.3 | 343.2 |

**Per-voice estimate.** A voice costs about 435 ns per sample at 48 kHz (p50) or 515 ns (p99) in the worst-case engine benchmark. Both include the effects. Source: `docs/validation/bench/2026-12-12-apple-m2-osc006/worst_48000_128.json`.

Oversampling only the two oscillators of a sync patch would add roughly:
- 2x: +40–55 ns, about +8–13 %;
- 4x: +175–190 ns, about +34–44 %;
- 8x: +300–355 ns, about +59–82 %.

These are **lower bounds**. Running the oscillator section at N× also runs its per-sample work at N× (the sub oscillator, noise, the FM exp2, the smoothers), and that is not counted here.

## Reading the tables

- **At 1x** (today's engine), the worst common cases are high notes with hard sync, PWM or FM:
  - sync at 3.6 kHz: −20 dB;
  - FM: −24 dB;
  - PWM: −24 dB.
  
  These are audible on bright patches. A plain saw at 425 Hz reads −41 dB.
- **2x** brings every case except deep and stepped PWM to about −45 dB or better up to 3.6 kHz, and to about −50 dB or better up to 1.8 kHz.
- **Gain per doubling** is usually about 18–24 dB, but it varies by case:
  - PWM at 3.6 kHz gains 23 dB from 1x to 2x;
  - FM at 3.6 kHz gains 13 dB from 4x to 8x;
  - PWM from a square gains about 6 dB (see above).
- **Audio-rate FM gains least at high notes.** The exponential sweep pushes the instantaneous frequency well above f0.
- **Other host rates.** A host at 88.2–96 kHz with the oscillators at 1x runs them at the same rate as 2x at 44.1–48 kHz. Its aliasing in 0–20 kHz is then comparable, but not identical: there is no oscillator decimator, and the 20–48 kHz band is not filtered by one.

## Quality modes (NOC-DSP-OSC-006 part 3, implemented)

Parameter `osc_quality` (appended; a Nocturne setting, not a hardware control): **Eco**, **Normal** (plug-in default) and **High**. States saved before it existed load as Normal: slightly less aliasing than before and about 6 % more CPU (pre-release, so no shipped state is affected). In the DSP library, `SynthParams::oscQuality` defaults to Eco, so the engine stays as before for code that does not set it.

The rule keeps the **oscillator rate** at about 96 kHz in Normal and about 192 kHz in High (`Voice::oscFactorFor`, tested):

| Mode | 44.1–48 kHz | 88.2–96 kHz | 176.4–192 kHz |
|---|---|---|---|
| Eco | 1x | 1x | 1x |
| Normal (default) | 2x | 1x | 1x |
| High | 4x | 2x | 1x |

From 176.4 kHz every mode is the Eco engine, bit for bit (tested).

**How it runs** (`Voice`, `NewtonLowpass::processAtCoreRate`, `BandLimit4to2`):
- **The oscillator section** (both oscillators, sync, Poly Mod, the sub) runs N steps per sample. The controls, envelopes, LFO and drift stay at the host rate.
  - Noise is drawn once per sample and held over the steps. This keeps the same values and level in every mode. The hold costs 2–3 dB at 20 kHz (Normal at 48 kHz −2.0, High at 44.1 kHz −3.0), and shifts the noise by a fraction of a sample (about 5 µs) against Eco (tested).
  - Poly Mod to the filters uses the mean of the steps.
- **At 2x**, the steps go straight to the LPF core, which already runs at 2x. They are first band-limited to the host Nyquist by the same half-band the upsampler uses.
  - So the core sees the same band and the same latency as in Eco.
  - Without that band limit, the core's own nonlinearity folds the oscillators' ultrasonic harmonics back. Simulated at 48 kHz: High −70.6 dB instead of −89.2 for one full-level saw; Normal −63.1 instead of −66.8 for two. A test keeps it.
- **At 4x**, a 189-tap filter at 4x does the same band limit and decimates to 2x, with the same latency.
- **Same latency in every mode.**
  - The oscillators' one-step output delay is padded to a whole host sample.
  - The plug-in's reported latency does not change with the mode.
  - The modes are aligned to the sample: below 6 kHz they differ by about −50 dB (tested).
- **A change reaches a voice only while it is idle.** A held note keeps its mode, so switching causes no click.

**In the engine** (one voice through the LPF, open at 20 kHz, 48 kHz; non-harmonic power vs harmonics, dB; tested at the 15 dB steps):

| Case | Eco | Normal | High |
|---|---|---|---|
| saw 425 Hz, full level | −49.4 | −70.2 | −89.2 |
| two saws (osc 2 +12 st), both full: mixer stage driven | −46.0 | −66.8 | −80.6 |
| hard sync 1.8 kHz (osc 1 at 2.71×) | −35.8 | −57.4 | −75.8 |

**CPU** (`nocturne_bench --worst --quality N`, 6 voices, block 128, thread CPU p50; dev M2, other work running, about ±3 %):

| Host rate | Eco | Normal | High |
|---|---|---|---|
| 48 kHz | 341 µs (12.8 %) | 363 µs (13.6 %), +6 % | 551 µs (20.7 %), +61 % |
| 96 kHz | 336 µs (25.2 %) | same as Eco (1x) | 360 µs (27.0 %), +7 % |

- **Normal costs less than the earlier lower bound** (+8–13 %). Feeding the 2x core directly replaces the upsampler.
- **High costs more than the earlier estimate** (+34–44 %), for two reasons:
  - the whole oscillator section, including Poly Mod's exp2 and the sub, runs 4 times;
  - the 4x band limit adds its own cost.

8x is not offered. It would double the cost again for about 18 dB more.

**Not covered here.** Aliasing from the LPF core itself at 2x with a hot or resonant input (see `docs/architecture/LPF_MODELS.md`). The modes do not change the core's rate.
