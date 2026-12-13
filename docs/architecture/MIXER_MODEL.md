# Mixer model (NOC-DSP-MIX-001 part 2, #19)

**Evidence: INFERRED.** This is a model choice, not a measurement of hardware. U-FLT-3 in `docs/research/UNKNOWN_PARAMETERS.md` (the LPF's input saturation vs mixer level) stays open until a recording exists.

Code:
- the curve: `src/dsp/mixer/MixerStage.h`;
- where it runs: `Voice` → `NewtonLowpass::process (…, pre)`.

Reproduce the tables:

```bash
cmake --build --preset dsp-only --target mixer_thd
./build/dsp-only/mixer_thd 48000
```

- Measurement: `tools/analysis/MixerThd.h`.
- Tests: `tests/unit/test_mixer_stage.cpp`; the voice-level levels are in `tests/unit/test_headroom.cpp`.

## What the mixer does

The four sources (Osc 1, Osc 2, sub, noise) are scaled by their levels and summed. The sum is multiplied by 0.5 and goes through the **summing stage** into the LPF.

- **Documented:** the mixer can overdrive the stage after it [D p.21] (see `docs/specs/SIGNAL_FLOW.md`).
- **Undocumented [U]:** the shape of that overdrive, where it starts and how asymmetric it is.

Before this change the mixer was the fixed 0.5 gain only. It never distorted, so a hot mix sounded exactly like a quiet one turned up.

## The model

A summing amplifier is linear until its output nears a supply rail. It then bends towards the rail. The model:

- **Exactly linear below a knee.** 0.60 on the positive side, 0.55 on the negative side. With the 0.5 gain, one saw, triangle or square at full level peaks at 0.50 (table below). So the ordinary case, one source up, passes untouched.
- **A smooth bend above the knee.** With knee k and room d = ceiling − k:

  y = k + d · u / √(1 + u²), where u = (|x| − k) / d.

  - The slope at the knee is 1 and the curvature 0 (C2), so there is no kink and no sudden onset of high harmonics.
  - The output approaches the ceiling and never reaches it.
  - The ceilings are 1.20 (positive) and 1.10 (negative).
- **Unequal rails.** The negative side bends earlier and stops lower. A driven mix gains even harmonics, about 10 dB below the odd ones at moderate drive, as well as a small DC shift. The DC is removed later by the HPF and the output path.
- **Why not a tanh?** The issue asks for no blanket `tanh`. A tanh bends from zero, so it would colour every level, including one quiet oscillator. It also has no knee to place and is symmetric. The LPF already has its own tanh stages; they drive the resonance character, not the mixer.
- **Where it runs.** Inside the LPF's oversampled path: at 2x below 176.4 kHz, at 1x from there up, like the LPF core. Its harmonics above the base Nyquist are then removed by the LPF's decimator instead of folding back (see Aliasing). No extra latency and no extra resampler.

The knee and ceiling values are INFERRED. They are chosen so that one source is clean, two in phase are clearly driven (about 3 %), and all four at full level are heavily driven. Nothing about the hardware's actual values is known.

## THD vs level

A sine into the stage and the open LPF (20 kHz, resonance 0), 48 kHz (44.1 kHz gives the same figures within 0.1 dB above the knee):

![THD vs level](mixer_thd.svg)

| Stage input (peak) | Gain (dB) | THD (dB) | THD (%) | Even (dB) | Odd (dB) |
|---|---|---|---|---|---|
| 0.25 | -0.00 | -158.3 | 0.000 | -265.3 | -158.3 |
| 0.50 | -0.00 | -146.3 | 0.000 | -265.3 | -146.3 |
| 0.55 | -0.00 | -144.6 | 0.000 | -265.3 | -144.6 |
| 0.60 | -0.00 | -81.0 | 0.009 | -83.6 | -84.5 |
| 0.70 | -0.02 | -53.0 | 0.224 | -57.5 | -54.9 |
| 0.80 | -0.08 | -41.1 | 0.878 | -48.1 | -42.1 |
| 1.00 | -0.41 | -29.4 | 3.393 | -40.1 | -29.8 |
| 1.25 | -1.13 | -22.5 | 7.517 | -36.4 | -22.7 |
| 1.50 | -2.00 | -18.8 | 11.544 | -35.0 | -18.9 |
| 2.00 | -3.75 | -14.9 | 18.061 | -34.4 | -14.9 |
| 3.00 | -6.72 | -11.6 | 26.204 | -34.8 | -11.7 |

- Below the knees the figures are the LPF's numerical floor (about −145 dB or lower). "Even −265" means none.
- The x axis is the stage's input after the 0.5 gain. Two sources at full level in phase reach 1.0; all four can reach 2.0.
- Real oscillators are rarely in phase. The reference chord (all four sources, saw, six voices) lost 1.2 dB of peak (1.06 → 0.92 at Master 1), still within the ±1 dB nominal.

**Peak stage input of one oscillator at full level** (110 Hz):

| Shape | Peak |
|---|---|
| Saw | 0.498 |
| Triangle | 0.498 |
| Square | 0.500 |
| Pulse 25 % | 0.750 |
| Pulse 10 % | 0.900 |

- **Narrow pulses are driven on their own.** With the duty-cycle DC removed, a 10 % pulse swings 0.9 above its mean, so it enters the knee by itself. This is a consequence of the model, not a separate choice. A hardware recording (U-FLT-3) would settle whether that is right.

## Aliasing

A 4.5 kHz sine, with the stage inside the LPF's 2x path (as in the Voice) vs the same curve at 48 kHz before the LPF. Non-harmonic power vs the fundamental, dB:

| Stage input (peak) | Inside (Voice) | Before, base rate |
|---|---|---|
| 0.80 | -94.8 | -65.2 |
| 1.00 | -86.2 | -58.6 |
| 1.50 | -72.4 | -46.0 |
| 2.00 | -64.4 | -40.8 |

Running it inside the 2x path is 24–30 dB cleaner. This is tested: inside < before − 15 dB at 1.5, and below −60 dB.

## Effect on levels

Changed (`tests/unit/test_headroom.cpp`, Master 1, six voices):
- reference chord: 1.06 → 0.92;
- pulse low voicing: 1.71 (+4.6 dBFS) → 1.15 (+1.2); since the in-phase pulse (#140) 1.27 (+2.1, HEADROOM.md, #145);
- HPF-resonance cluster: 5.12 (+14.2) → 4.28 (+12.6).

The resonant cases are mostly made by the filters after the mixer, so the mixer cannot bound them. They stay open in `HEADROOM.md`.

## Not done here

- **Per-voice gain spread of the mixer.** The Vintage knob already spreads the amp gain and the cutoff per voice (`VintageSpread`). A mixer spread would mainly move each voice's knee, and that is left until there is data.
- **Hardware calibration** of the knees, the ceilings and the asymmetry (U-FLT-3, NOC-CAL-*).
