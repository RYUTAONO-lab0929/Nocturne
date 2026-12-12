# Distortion (NOC-DSP-DIST-001, #26)

The Prophet-6 has one stereo analog distortion with a single amount knob, on the
summed voices [DOCUMENTED, OM p.48]. Nothing else about it is documented: the
transfer curve, the drive range, any tone shaping and how the two channels
interact are unknown (U-DIST-1 in `docs/research/UNKNOWN_PARAMETERS.md`). This
page describes the Nocturne baseline. Every design value here is INFERRED. None
is a hardware measurement.

Code: `src/dsp/effects/Distortion.h`. Tests: `tests/unit/test_distortion.cpp`
(`[dist]`) and the plug-in tests tagged `[dist]`.

## 1. Where it sits

In Nocturne today: voices → sum × **Master Volume** → **distortion** → effects → output stage.

- **Effects order.** Distortion → effects is a hypothesis (U-OUT-3, `SIGNAL_FLOW.md`).
- **Program Volume** [D OM p.47] is not implemented yet (FEATURE_PARITY: NOT_STARTED). Where it sits relative to the distortion is unknown [U] (`SIGNAL_FLOW.md`).
- **Master Volume does not belong here.** The engine applies the global Master Volume knob while summing the voices, so today it sits before the distortion and also sets how hard it is driven. `SIGNAL_FLOW.md` places Master Volume at the L/R outputs [D OM p.15], after everything, where it should change only the level. This is a known deviation, tracked in #150; moving Master Volume to the output is outside this change.

## 2. The curve

`f(x) = tanh (g·x) / tanh (g)`, with drive `g = 5 · amount` and amount = knob / 127.

- **Odd curve.** It makes odd harmonics only, the same on both half-waves.
- **Full scale is fixed.** f(±1) = ±1, so a full-scale input comes out at about full scale at any amount. The static curve approaches ±1/tanh(g), so it is bounded. The filters and the EQ below can add a little overshoot: a full-scale sine at full amount peaks below 1.1 (tested).
- **Small-signal gain is g / tanh (g).** That is 1 at amount 0 and 5.0 (+14 dB) at full amount. Quiet passages get louder as the amount goes up, and loud ones are squeezed toward full scale.
- **Continuous at 0.** As the amount goes to 0 the curve becomes the identity.
- **Channels are independent.** Each channel has its own state and the same curve, with no crosstalk.
- **No tone filter.** The amount only sets the drive.

Alternatives considered:

- **A unity-gain curve, tanh(g x)/g.** Its full-scale output drops to 1/g, a 14 dB level loss at full drive.
- **An asymmetric curve.** It would add even harmonics. We have no evidence either way, so the simpler odd curve stays until U-DIST-1 is measured.
- **A tone control.** There is no knob for one.

Numbers, from the tests:

- **Third harmonic.** At small level it follows the tanh series to within 1 %, which pins g = 5 · amount.
- **No even harmonics.** Below −140 dB relative to the fundamental.
- **THD rises with the amount.** For a 500 Hz sine at half scale it rises at every step from amount 0.05 to 1, and passes 15 % at full amount.

## 3. Aliasing

The curve runs at 4x the base rate.

- **Oversampling.** Two cascaded 2x stages of polyphase IIR half-band filters: two allpass paths, 8 first-order sections per stage, elliptic design, transition band 0.04 of the high rate.
- **Image rejection.** About 100 dB (99.4–103.7 measured, tested ≥ 95 dB) for every input up to 0.45 of the base rate.
- **Passband.** Flat to within 0.01 dB (measured ~2e-6 dB) from 20 Hz to 20 kHz at 44.1 and 48 kHz.
- **Latency.** None to report. The filters are minimum-phase-like, with a group delay of a few samples that varies with frequency. The plug-in's reported latency (the LPF's) is unchanged.

Each 4x sample also uses first-order antiderivative antialiasing (ADAA), followed by a fixed EQ.

- **What ADAA returns.** The average of f over each high-rate step (x linearly interpolated), half a sample late. That average is computed as the exact average of the linear part `c·(x + x_prev)/2`, with `c = g / tanh (g)`, plus the averaged residual `r = f − c·x` through its antiderivative `R(x) = ln cosh (g x) / (g tanh g) − c x²/2`. Working on the residual keeps the division well conditioned.
- **Why not split.** The first version passed `c·x` straight through and averaged only r. That misaligns the two parts by half a high-rate sample. At full drive the fundamental of a full-scale sine came out +1.5 dB at 10 kHz and +2.8 dB at 15 kHz (48 kHz), because r carries a large negative share of the fundamental. A Lagrange half-sample delay on `c·x` alone still left +0.9 dB at 15 kHz, since the box average also low-passes r's share.
- **The droop and its EQ.** Averaging over a step is, for the signal's linear content, the two-point average: gain cos (ω/2), −0.56 dB at 20 kHz in a 44.1 kHz base rate. A fixed symmetric 5-tap EQ (1.390625, −0.21875, 0.0234375) matches 1 / cos (ω/2) through the ω⁴ term. Its error is under 0.01 dB up to the base Nyquist (ω = π/4 at 4x). Total delay at 4x: 2.5 samples.
- **Against the static curve.** H1 and H3 match the static curve's Fourier series, by direct integration, within 0.3 dB (tested). Measured worst: H1 +0.22 dB at 15 kHz full scale (44.1 kHz), H3 +0.26 dB at 6 kHz full drive (48 kHz).
- **Small drive.** `ln cosh u` is computed as `log1p (2 sinh² (u/2))` for |u| < 1, so ln cosh itself is accurate. R is still a difference of two nearly equal terms at small drive. After division by the step, the error is about 1e-11 at g = 1e-3 and steps over 1e-5.
- **Steps too small to divide by** (under 1e-5). The residual at the midpoint is used instead.
- **Moving drive.** When g changes, the stored R(x_prev) is recomputed with the new g.

Measured with the OSC_ALIASING method: alias power over harmonic power inside 20 Hz–20 kHz, a sine whose harmonics land on exact FFT bins, and a Blackman-Harris window. "Naive" is the same curve at the base rate, with no oversampling and no ADAA.

| Rate | Amount | Level | 3 kHz | 6 kHz | 10 kHz | Naive at 10 kHz |
|---|---|---|---|---|---|---|
| 44.1 kHz | 1 | 1.0 | −113 dB | −101 dB | −64.5 dB | −9.5 dB |
| 44.1 kHz | 0.5 | 0.5 | −151 dB | −135 dB | −122 dB | −20.5 dB |
| 48 kHz | 1 | 1.0 | −116 dB | −106 dB | −73 dB | −9.7 dB |
| 48 kHz | 0.5 | 0.5 | −152 dB | −140 dB | −126 dB | −20.5 dB |
| 96 kHz | 1 | 1.0 | −152 dB | −121 dB | −120 dB | −27 dB |

- **The floor.** Around −150 dB is the float output's rounding.
- **The worst case.** A full-scale 10 kHz sine at full drive at 44.1 kHz, at −64.5 dB (test threshold −62 dB). Its 3rd harmonic is already at 30 kHz.
- **The test's thresholds.** The table's values with a few dB of margin, plus at least 50 dB better than naive in every tested case.

Alternatives measured at the design stage:

Prototype measurements at drive 4, full-scale 10 kHz sine, 48 kHz rate:

| Method | Alias | Problem |
|---|---|---|
| 2x IIR | −32 dB | not enough |
| 2x IIR + ADAA | −56 dB | not enough |
| 4x IIR, no ADAA | −58 dB | not enough |
| FIR half-band (`HalfBand.h`), not measured further | — | linear phase, but 47 base-rate samples of latency per 2x stage to report to the host |

## 4. Amount 0 and changes

- **Amount 0 is the input, bit for bit.** This includes NaN, Inf and denormal samples: in bypass the input sample is returned as is.
- **No work in bypass.** Nothing runs at amount 0. Leaving 0 restarts the filters and the ADAA state from rest. Their start-up transient (a few samples) enters at the fade's first weights (1/480, 2/480, …), so it is negligible. That transient is not tested separately.
- **Turning up from 0, or back to 0.** The input and the processed signal crossfade over exactly 480 samples at 48 kHz (10 ms, counted in samples). The processed signal has the filters' small phase shift, so a hard switch would click. During the fade the two signals partly cancel at high frequencies, briefly.
- **Amount changes.** They glide with a one-pole of 20 ms.
- **Non-finite input while processing.** It is treated as 0 for that sample, so the filter state stays finite.

## 5. Cost

Measured on the development Mac at 48 kHz stereo, with 256-sample blocks:

- **Amount 0:** 0.1 % of real time (the per-sample loop only).
- **Full amount:** 1.6 %.

No allocation; no JUCE.

## 6. Tests and mutants

Each of these mutants makes at least one `[dist]` test fail:

- **Drive range.** Range end 4 instead of 5.
- **Curve.** An unnormalised curve, or an added even term.
- **Aliasing.** No ADAA, 2x instead of 4x, or 4 sections instead of 8.
- **Alignment and droop.** The split form (`c·x` undelayed), or no EQ.
- **Drive changes.** No recompute of R when the drive moves.
- **Filter design.** Transition band 0.06 or 0.1.
- **Amount 0.** No bypass branch.
- **Fade.** No fade, or a 20 ms fade.
- **Channels.** The two channels sharing one state, or a mono bus processed twice.
- **Prepare.** Starting with a fade-in instead of at the current amount.
- **Non-finite input.** No NaN guard.

The plug-in tests check three things:

- the `distortion` parameter maps 0–127 to amount 0–1;
- at 127 the output equals the engine's voices processed by a standalone `fx::Distortion` and then the output stage, bit for bit;
- at the default 0 the output stays bit-exact to the voices, an existing test.

Not tested: the position relative to the effects. With the effects off both orders give the same output.

## 7. What a measurement would change

See U-DIST-1 for the procedure. It would change four things:

- the curve shape: symmetry, knee, and whether there is hard clipping at the top;
- the drive range and taper;
- any tone filtering;
- the level change across the knob.

The structure stays the same: oversampling, ADAA, bypass and fade.
