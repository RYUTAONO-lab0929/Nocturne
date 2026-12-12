# LPF model comparison (NOC-DSP-LPF-002)

Status: **part 1 — candidates and comparison.** Part 2 will put the chosen model into the voice (replacing `LadderLowpass`) and decide on oversampling together with NOC-DSP-OSC-006.

No candidate is claimed to be the Prophet-6 filter. All three are the same generic textbook structure, chosen because FILTER_MODEL.md records the topology as a 4-pole cascade with global negative feedback, in the Prophet-5 lineage (INFERRED, not a circuit trace). Calibration against hardware is NOC-CAL-*.

## The structure

Four buffered OTA-style integrators in series, `dy_i/dt = wc · tanh(x_i − y_i)`. Stage 1 gets `x_1 = u − k·y_4`; each later stage gets the previous stage's output. Units: 1.0 is full scale, and the tanh knee sits at that level. Resonance 0..1 maps to `k = 4.2·res` (k = 4 is the oscillation threshold of four equal poles). The output is `y_4 · (1 + 0.5·k/4.2)`, the same pass-band make-up as the baseline, so only the core differs. Non-finite input counts as silence, and input beyond ±100 is limited.

## The candidates (`src/dsp/filters/LpfModels.h`)

| Model | Method | Iterations |
|---|---|---|
| `TptNl` | TPT (trapezoidal, zero-delay) cascade. Each tanh is replaced by its secant slope at the previous sample's operating point, so each sample is one linear ZDF solve. | none |
| `Newton` | The same trapezoidal equations (4 unknowns, nonlinear state-space) solved exactly with Newton's method, starting from the TptNl estimate. | at most 8; on non-convergence the sample falls back to the TptNl answer, and the fallback is counted |
| `Ode` | The continuous ODE, explicit RK4, 4 substeps per sample, no pre-warp. | none (fixed cost) |

## Measurements (MEASURED, 48 kHz, Apple Silicon, -O2)

These come from a scratch measurement program. The behaviours the selection rests on are pinned in `tests/unit/test_lpf_models.cpp`.

**Small-signal response** at fc = 1 kHz, input 1e-3, level in dB:

| | 100 Hz | 500 Hz | 1 kHz | 2 kHz | 4 kHz |
|---|---|---|---|---|---|
| res 0, baseline / TptNl / Newton | −0.2 | −3.9 | −12.0 | −28.1 | −49.9 |
| res 0, Ode | −0.2 | −3.9 | −12.0 | −28.0 | −49.3 |
| res 0.8, all | −9.8 | −7.4 | +6.8 | −24.9 | −47.1 / −46.5 (Ode) |

When the input is quiet, the TPT models equal the baseline's linear solve to within 1e-6 (test). The Ode differs only by its unwarped cutoff near the top. The bass loss at high resonance (−9.8 dB at 100 Hz, res 0.8) is inherent to the structure. Whether the Prophet-6 does the same is UNVERIFIED (FILTER_MODEL.md).

**THD, 110 Hz into fc = 150 Hz, res 0:**

| level | 0.1 | 0.5 | 1.0 | 2.0 |
|---|---|---|---|---|
| baseline | 0.00 % | 0.00 % | 0.42 % | 1.05 % |
| TptNl | 0.00 % | 0.12 % | 0.43 % | 1.14 % |
| Newton | 0.00 % | 0.12 % | 0.43 % | 1.15 % |
| Ode | 0.00 % | 0.12 % | 0.43 % | 1.15 % |

The candidates saturate gradually in every stage. The baseline has one hard-kneed clipper (linear below 0.5) on the summing node.

**Self-oscillation at res 1**, as f/fc and steady peak level:

| fc | 220 Hz | 1 kHz | 4 kHz | 10 kHz |
|---|---|---|---|---|
| baseline | 1.000 / 0.28 | 1.000 / 0.28 | 1.000 / 0.27 | 1.000 / 0.28 |
| TptNl | 0.870 / 0.64 | 0.918 / 0.50 | 0.979 / 0.31 | 0.987 / 0.43 |
| Newton | 0.851 / 0.69 | 0.851 / 0.69 | 0.852 / 0.71 | 0.800 / 0.92 |
| Ode | 0.851 / 0.69 | 0.851 / 0.69 | 0.851 / 0.69 | 0.851 / 0.69 |

Saturated stages run slower, so a tanh cascade oscillates below fc, here at 0.851. Newton and Ode agree on this to 0.1 %. Below about 4 kHz the oscillation is a fixed ratio of fc, so it tracks the keyboard. Newton's drop at 10 kHz is the trapezoidal rule's frequency warping near Nyquist; Ode has no such drop. TptNl's pitch and level wander with fc: about 2 semitones between 220 Hz and 4 kHz. That breaks the documented behaviour that Full key tracking plays the self-oscillation in semitones [OM p.23].

**Cost**, swept cutoff, res 0.7, one filter, per sample:

| baseline | TptNl | Newton | Ode |
|---|---|---|---|
| 33 ns | 64 ns | 163 ns | 257 ns |

Newton stays within 8 iterations (7 measured) with no fallback, under full-scale ×3 noise while cutoff and resonance sweep. After a converged sample the equation residual is below 1e-9 (test).

## Selection

**Newton is the recommended model** (INFERRED, judged on stability, character and cost):

- It is the exact solution of the trapezoidal model, and its cost is bounded: at most 8 iterations, then a counted, tested fallback. The tests check that it stays finite at extreme inputs, cutoffs and resonances, and that one NaN input sample does not stop a self-oscillating filter.
- Its self-oscillation tracks the cutoff at a fixed ratio up to about 4 kHz. That is what keyboard tracking of a self-oscillating filter needs; TptNl cannot do it.
- It costs about 0.6 times as much as Ode. Its high-frequency warping is a known, smooth effect that part 2 can correct.

Rejected, with reasons:

- **TptNl**: self-oscillation pitch drifts by about 2 semitones across the range.
- **Ode**: about 1.6 times Newton's cost. Explicit RK4 also has a stability limit that oversampling or very high cutoffs would bring closer.

Part 2 still has to decide:

- **Pitch compensation**: scale the cutoff by 1/0.851 so the self-oscillation lands on the knob value, or leave the knob as the small-signal cutoff. The Prophet-6 calibration is UNVERIFIED, so this is a voicing choice.
- **Oversampling**: 2× at minimum, per FILTER_MODEL.md, decided with NOC-DSP-OSC-006 (#24). At 2×, Newton's 10 kHz warping moves above the audio band.
- **The self-oscillation level** (0.69 against the baseline's 0.28) needs headroom in the VCA and mixer (NOC-DSP-MIX-001).
