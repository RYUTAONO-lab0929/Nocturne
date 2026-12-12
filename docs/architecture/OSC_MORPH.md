# Oscillator Shape morph (NOC-DSP-OSC-005, #18)

**Evidence: INFERRED.** The Prophet-6 manual documents only that each oscillator moves continuously from triangle to sawtooth to a variable-width pulse (OM p.17-18; summarised in `docs/research/OSCILLATOR_MODEL.md`). How the hardware gets from one to the next is unknown (U-OSC-1 in `docs/research/UNKNOWN_PARAMETERS.md`), and stays open until a recording exists. Everything below is a model choice, backed by simulation of Nocturne's own code. Nothing here is MEASURED.

Code:
- the oscillator: `src/dsp/oscillators/VcoOscillator.h`;
- the study: `tools/analysis/OscMorph.h`, `tools/analysis/osc_morph.cpp`;
- the tests: `tests/unit/test_osc_morph.cpp`.

Reproduce:

```bash
cmake --build --preset dsp-only --target osc_morph
./build/dsp-only/osc_morph docs/architecture   # tables, and writes the two plots
```

## The adopted morph

- **Shape 0 → 0.5: a triangle whose peak slides to the end of the cycle.** The peak sits at phase a = 0.5 + Shape. At 0 this is the triangle; at 0.5 the falling side has shrunk to nothing, and the wave is the rising sawtooth.
- **Shape 0.5 → 1: that sawtooth fades into a pulse in phase with it.** The pulse is high for the last Pulse Width of the cycle, so its rising edge falls where the saw resets.
- **Pulse Width keeps its meaning.** It is the fraction of the cycle the pulse is high, as before. Only where that time sits in the cycle changed: it now ends the cycle instead of starting it. INFERRED: the polarity of the hardware pulse is not documented.

![one cycle at nine shapes](osc_morph_waves.svg)

### Why not the old crossfade

The old model faded linearly triangle → saw → pulse. The triangle and the saw were out of phase, and so were the saw and the old (high-first) pulse. Halfway between two of them they partly cancel:

| method | min fundamental | min RMS | RMS range |
|---|---|---|---|
| linear crossfade (old) | 0.013 | 0.189 | −14.5 .. 0 dB |
| equal-power crossfade | 0.011 | 0.257 | −11.8 .. 0 dB |
| linear, pulse in phase | 0.501 | 0.408 | −7.8 .. 0 dB |
| **skewed triangle + in-phase pulse (adopted)** | **0.637** | **0.577** | **−4.8 .. 0 dB** |

Naive waveforms, Pulse Width 0.5, Shape 0..1 in 101 steps. For reference: triangle h1 0.811, saw 0.637, square 1.273. RMS 0.577 for triangle and saw, 1.0 for the square.

- **The old crossfade nearly lost the fundamental** around Shape 0.25, and the level dipped by 14.5 dB. Equal-power gains don't help, because the problem is phase cancellation, not the gain law.
- **The skewed triangle has the same RMS (1/√3) wherever its peak is.** So Shape 0..0.5 holds the level exactly. Its harmonics change smoothly, from the triangle's odd series to the saw's full series.
- **Over 0.5..1** the in-phase pulse never cancels the saw. At Pulse Width 0.1 and 0.9 the fundamental never falls below 0.375 (old: 0.282).

![fundamental and level vs Shape](osc_morph_level.svg)

The adopted wave's harmonics, Pulse Width 0.5:

| Shape | h1 | h2 | h3 | h4 | RMS |
|---|---|---|---|---|---|
| 0.0 | 0.811 | 0.000 | 0.090 | 0.000 | 0.577 |
| 0.1 | 0.803 | 0.124 | 0.055 | 0.050 | 0.577 |
| 0.2 | 0.781 | 0.229 | 0.033 | 0.035 | 0.577 |
| 0.3 | 0.744 | 0.301 | 0.134 | 0.047 | 0.577 |
| 0.4 | 0.696 | 0.331 | 0.202 | 0.134 | 0.577 |
| 0.5 | 0.637 | 0.318 | 0.212 | 0.159 | 0.577 |
| 0.6 | 0.764 | 0.255 | 0.255 | 0.127 | 0.643 |
| 0.7 | 0.891 | 0.191 | 0.297 | 0.095 | 0.721 |
| 0.8 | 1.019 | 0.127 | 0.340 | 0.064 | 0.808 |
| 0.9 | 1.146 | 0.064 | 0.382 | 0.032 | 0.902 |
| 1.0 | 1.273 | 0.000 | 0.424 | 0.000 | 1.000 |

## Band-limiting

The skewed triangle is straight lines between two corners: the peak and the wrap. Each corner gets a two-sided PolyBLAMP for its change of slope, at its exact place between two samples. The pulse's edges get PolyBLEPs, as before (`docs/validation/OSC_ALIASING.md`).

- **The peak moves when Shape is modulated.** Between two samples it is placed where the phase really meets it, as the pulse's moving edge is.
- **The falling side keeps its peak until the wrap.** A Shape change reaches the rising side at once, and the falling side from the next cycle (tested). Moving the peak live would squeeze the falling side with the phase already inside it: a near-step at no corner. That was the main source of aliasing under Shape modulation in the first draft.
- **Slopes follow the phase step that really happened** between the two samples, not this sample's pitch.
- **A pitch change during the falling side** bends its slope (per sample) at the sample. That bend is corrected too. A short falling side (Shape near 0.5) makes it large, and without it a sharp pitch drop there spiked the output (found by the fuzz test, which now covers it).
- **0 Hz and a reset at the very end of the range.** A phase that stood still has a step of 0 (fuzz test). A sync reset is taken up to 0.999999 of the step, as `getWrapFraction()` reports, so some of the step is always left before it; a reset of 1.0 gives the same output as one just before it (tested).
- **Sync.** Corners and edges the wave passes before a reset are corrected at their own place, and only those after it are cut off. The reset point, its jump and its times all follow the real phase step. The jump starts from the wave really drawn, a latched falling side included (tested). At the reset, the slope goes from the side the wave is on to the new rising side.
- **Shape weights can change every sample.** Each side of a correction is weighted like the sample it lands on.

At constant pitch, Shape 0 is the old PolyBLAMP triangle to rounding (about 1e-16), and Shape 0.5 is the PolyBLEP saw to within about 5e-7 (both tested, after the first sample).

### Aliasing, 48 kHz, oscillator at 1x

Static, by Shape, at 440 Hz (dB, lower is better):

| method | 0.1 | 0.2 | 0.3 | 0.4 | 0.45 | 0.5 | 0.6 | 0.75 | 0.9 |
|---|---|---|---|---|---|---|---|---|---|
| linear (old) | −53.1 | −45.9 | −42.3 | −41.0 | −40.7 | −40.7 | −38.9 | −40.7 | −42.7 |
| equal-power | −51.0 | −45.4 | −42.6 | −41.1 | −40.8 | −40.7 | −38.2 | −40.7 | −42.7 |
| linear, pulse in phase | −53.1 | −45.9 | −42.3 | −41.0 | −40.7 | −40.7 | −41.6 | −42.4 | −42.8 |
| **adopted** | **−78.2** | **−77.7** | **−74.7** | **−70.1** | **−62.8** | −40.7 | −41.6 | −42.4 | −42.8 |

At 1760 Hz the adopted model gains 12–20 dB over 0.1..0.4 (for example 0.3: −36.2 → −56.1).
- A skewed triangle has only corners, no steps, so it aliases like a triangle until its falling side gets short.
- From 0.5 up, every method aliases like the saw and the pulse it is made of. There the in-phase pulse gains up to 3 dB.

Shape swept by a sine, phase-locked, f0 = 1245 Hz (dB):

| sweep | linear (old) | equal-power | linear, pulse in phase | adopted |
|---|---|---|---|---|
| 0..0.5 at f0 | −37.9 | −36.9 | −37.9 | **−61.5** |
| 0..0.5 at 4·f0 | −34.1 | −34.1 | −34.1 | **−53.6** |
| 0.3..0.5 at f0 | −35.1 | −35.0 | −35.1 | **−58.3** |
| 0.5..1 at f0 | −37.6 | −35.8 | −37.6 | −37.5 |
| 0..1 at f0 | −32.9 | −32.8 | −36.6 | **−49.9** |
| 0..1 at 2·f0 | −29.4 | −29.3 | −36.6 | **−42.0** |
| 0.02..1 at f0 | −35.0 | −34.3 | −37.0 | **−48.1** |
| 0..0.9 at f0 | −27.0 | −28.4 | −33.4 | **−57.7** |

With the oscillators at 2x (the quality modes), the adopted model is best or level in every sweep except 0..1 at 2·f0. There it reads −55.9 dB, against −56.4 for the linear crossfade with the pulse in phase.

In `docs/validation/OSC_ALIASING.md`, the saw, the 10 % pulse, hard sync and FM rows are unchanged or slightly better. The PWM and sync-pulse rows measure a mirrored signal now; that document explains the changes.

## CPU

ns per oscillator sample, 48 kHz, 330 Hz with the pitch changing every sample. Dev M2, best of 2 runs, with other work running:

| Shape | main | adopted | Shape swept: main | adopted |
|---|---|---|---|---|
| 0 | 9.5 | 19.3 | 8.1 | 18.3 |
| 0.25 | 7.8 | 16.0 | 8.4 | 15.2 |
| 0.5 | 7.9 | 12.1 | 9.2 | 14.2 |
| 0.75 | 9.5 | 14.6 | 9.9 | 15.8 |
| 1.0 | 9.5 | 12.1 | 9.9 | 15.3 |

That is up to about +10 ns per oscillator, or +20 ns for the two oscillators of a voice. A voice costs about 435 ns per sample in the worst-case engine benchmark, so the change adds about 5 %. Run-to-run spread on this machine is large; read the differences, not the exact values.

## Limitations

- **U-OSC-1 stays open.** The hardware's in-between shapes, the pulse's polarity and where Shape's breakpoints sit are not known. The model only has to be continuous, keep its level and band-limit well.
- **The pulse's rising edge now coincides with the saw's reset.** Patches tuned against the old high-first pulse hear the same width, shifted in time. Against osc 2 or the sub, that is a different phase relation. Nocturne has had no release, so no saved patches change.
- **At Shape 0.5..1** aliasing is that of the saw and the pulse. Only oversampling lowers it.
- **The skew-side weighting** (each side of a corner weighted like its own sample) is worth only about 0.4 dB in the fast sweep. No test fails without it. The pulse-side weighting is worth about 9 dB there, and is tested.
- **The rising slope after a wrap** uses the step the phase really took. This sample's pitch would do almost as well: the two differ only when the pitch changes at that sample, and the FM rows move by at most 0.1 dB. No test tells them apart.
