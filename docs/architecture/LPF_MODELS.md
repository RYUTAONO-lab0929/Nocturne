# LPF model comparison (NOC-DSP-LPF-002)

Status:

- **Part 1 (merged, #119):** the three candidates and the comparison.
- **Part 2a:** `NewtonLowpass`, the selected model at 2× oversampling (see "Part 2a" at the end of this doc).
- **Part 2b:** puts it into the voice, replacing `LadderLowpass`.

None of the candidates is claimed to be the Prophet-6 filter. All three are the same generic textbook structure. It was chosen because [docs/research/FILTER_MODEL.md](../research/FILTER_MODEL.md) records the topology as a 4-pole cascade with global negative feedback, in the Prophet-5 lineage (INFERRED, not a circuit trace). Calibration against hardware is NOC-CAL-*.

## The structure

The filter is four buffered OTA-style integrators in series: `dy_i/dt = wc · tanh(x_i − y_i)`.

- Inputs: stage 1 gets `x_1 = u − k·y_4`, and each later stage gets the previous stage's output.
- Units: 1.0 is full scale, and the tanh knee sits at that level.
- Resonance: 0..1 maps to `k = 4.2·res`. At k = 4, four equal poles reach the edge of oscillation.
- Output: `y_4 · (1 + 0.5·k/4.2)`. This is the same pass-band make-up as the baseline, so the models differ only in their core.
- Bad input: non-finite input counts as silence, and input beyond ±100 is limited to ±100.

## The candidates (`src/dsp/filters/LpfModels.h`)

| Model | Method | Iterations |
|---|---|---|
| `TptNl` | TPT (trapezoidal, zero-delay) cascade. Each tanh is replaced by its secant slope at the previous sample's operating point, so every sample is one linear ZDF solve. | none |
| `Newton` | The same trapezoidal equations (4 unknowns, nonlinear state-space) solved exactly. It starts from the TptNl estimate and uses Newton steps with backtracking: a step is halved, at most 6 times, until the largest residual shrinks. | at most 12. If it does not converge, the sample falls back to the TptNl answer, and the fallback is counted. |
| `Ode` | The continuous ODE, solved with explicit RK4, 4 substeps per sample, no pre-warp. | none (fixed cost) |

After a fallback, Newton's state is TptNl's trapezoidal history rather than the exact model's. The next exact solve starts from that state. The difference is small and bounded.

## Results of simulating the models

These numbers come from simulation only. No hardware data exists, so none of them is MEASURED in the project's sense. They are reproduced by `tools/analysis/lpf_compare.cpp` (target `lpf_compare`) at 48 kHz on Apple Silicon. The behaviours the selection rests on are pinned in `tests/unit/test_lpf_models.cpp`.

### Small-signal response

Cutoff fc = 1 kHz, input level 1e-3, gain in dB:

| | 100 Hz | 500 Hz | 1 kHz | 2 kHz | 4 kHz |
|---|---|---|---|---|---|
| res 0: baseline, TptNl, Newton | −0.2 | −3.9 | −12.0 | −28.1 | −49.9 |
| res 0: Ode | −0.2 | −3.9 | −12.0 | −28.0 | −49.3 |
| res 0.8: all four (Ode at 4 kHz: −46.5) | −9.8 | −7.4 | +6.8 | −24.9 | −47.1 |

- At low levels the two TPT models match the baseline's linear solve to within 1e-6 (tested).
- The Ode differs only near the top, because its cutoff is not pre-warped.
- At high resonance the bass drops (−9.8 dB at 100 Hz with res 0.8). This comes from the structure itself. Whether the Prophet-6 does the same is UNVERIFIED (FILTER_MODEL.md).

### Distortion (THD)

A 110 Hz tone into fc = 150 Hz, res 0:

| Input level | 0.1 | 0.5 | 1.0 | 2.0 |
|---|---|---|---|---|
| baseline | 0.00 % | 0.00 % | 0.42 % | 1.05 % |
| TptNl, Newton, Ode | 0.00 % | 0.12 % | 0.43 % | 1.14–1.15 % |

The candidates saturate gradually in every stage. The baseline instead has one hard-kneed clipper on the summing node, linear below 0.5.

### Self-oscillation

Resonance 1. Each cell is f/fc, then the steady peak level:

| Model and sample rate | 220 Hz | 1 kHz | 4 kHz | 6 kHz | 8 kHz | 10 kHz |
|---|---|---|---|---|---|---|
| baseline, 48 and 96 kHz | 1.000 / 0.28 | 1.000 / 0.28 | 1.000 / 0.27 | 1.000 / 0.26 | 1.000 / 0.25 | 1.000 / 0.28 |
| TptNl, 48 kHz | 0.870 / 0.64 | 0.918 / 0.50 | 0.979 / 0.31 | 0.989 / 0.29 | 0.993 / 0.32 | 0.987 / 0.43 |
| TptNl, 96 kHz | 0.861 / 0.67 | 0.890 / 0.58 | 0.952 / 0.40 | 0.969 / 0.34 | 0.979 / 0.31 | 0.985 / 0.30 |
| Newton, 48 kHz | 0.851 / 0.69 | 0.851 / 0.69 | 0.852 / 0.71 | 0.850 / 0.74 | 0.839 / 0.81 | 0.800 / 0.92 |
| Newton, 96 kHz | 0.851 / 0.69 | 0.851 / 0.69 | 0.852 / 0.70 | 0.852 / 0.70 | 0.852 / 0.71 | 0.852 / 0.72 |
| Ode, 48 and 96 kHz | 0.851 / 0.69 | 0.851 / 0.69 | 0.851 / 0.69 | 0.851 / 0.69 | 0.851 / 0.69 | 0.851 / 0.69 |

- **Why below fc:** saturated tanh stages run slower, so the cascade oscillates below fc, here at 0.851. Newton and Ode agree on this to 0.1 %.
- **Newton at 48 kHz:** above about 6 kHz the oscillation mode-locks to sample periods that are whole numbers or simple fractions. At fc = 10 kHz it is exactly 8 kHz, which is 48 kHz ÷ 6. At 12 kHz it is 48 kHz ÷ 5, and from 13.5 to 15 kHz it stays at 48 kHz ÷ 4. So the pitch moves in steps and is not monotonic. It is not a smooth curve that could be corrected afterwards. At 96 kHz the ratio holds to 10 kHz (tested).
- **TptNl:** its pitch and level wander with fc at both sample rates, by about 2 semitones between 220 Hz and 4 kHz at 48 kHz. That breaks the documented behaviour that Full key tracking plays the self-oscillation in semitones [OM p.23].

### Cost

Swept cutoff, res 0.7, one filter, time per sample:

| baseline | TptNl | Newton | Ode |
|---|---|---|---|
| 32–40 ns | 60–65 ns | 200 ns | 250 ns |

Timings vary between runs, but the order has been the same every time. An independent run of an earlier version measured 53 / 66 / 247 / 370 ns.

Newton's worst case is about 85 residual evaluations (about 340 tanh) in one sample: 12 iterations of 1 + 6 halvings, plus the start. A typical sample takes 4–5 iterations, and a step already at the tolerance skips the line search.

### Newton iterations

**Noise test:** noise with cutoff and resonance swept, 96,000 samples. "Mean" is iterations per sample.

| Noise level | Mean | Most | Fallbacks |
|---|---|---|---|
| ±3 | 4.07 | 7 | 0 |
| ±30 | 4.34 | 8 | 0 |
| ±100 | 4.31 | 8 | 0 |

**Loud test:** a 110 Hz saw (amplitude 1 / 2 / 5), or a ±100 square, into a filter opened to 0.44·fs and self-oscillating at res 1, at 48 and 96 kHz. Every case had 0 fallbacks. The most iterations were 7 for the saws and 10 for the square.

Without backtracking, plain Newton gets stuck in a 2-cycle on the saw case: 74–236 fallbacks per second.

## Selection

**Newton is the recommended model.** This is INFERRED, judged on stability, character and cost:

- It is the exact solution of the trapezoidal model, and its cost is bounded. It stops after at most 12 iterations, then falls back; the fallback is counted and tested. In the cases above it never needed the fallback. A review sweep of 405 cases found one exception, at the ±100 input limit: 96 kHz, a 220 Hz saw, fc 0.44·fs, res 1. It fell back 7 times in 24k samples.
- The tests check that it stays finite at extreme inputs, cutoffs and resonances. One NaN input sample does not stop a self-oscillating filter, and a decay reaches exact zero.
- Its self-oscillation tracks the cutoff at a fixed ratio: up to about 6 kHz at 48 kHz, and to at least 10 kHz at 96 kHz. Keyboard tracking of a self-oscillating filter needs exactly that.
- It costs a little less than Ode.

The other two were rejected:

- **TptNl**: the pitch of its self-oscillation drifts by about 2 semitones across the range.
- **Ode**: it matches Newton's character but costs more. Explicit RK4 also has a stability limit, which very high cutoffs come closer to.

Part 2 still has to decide:

- **Oversampling**: at least 2×, per FILTER_MODEL.md, decided with NOC-DSP-OSC-006 (#24). At 48 kHz, Newton's mode-locking above about 6 kHz is audible as stepped pitch, and 2× removes it in the tested range.
- **Pitch compensation**: scale the cutoff by 1/0.851 so the self-oscillation lands on the knob value, or leave the knob as the small-signal cutoff. This is a voicing choice, because the Prophet-6 calibration is UNVERIFIED.
- **Headroom**: the self-oscillation level is 0.69, against the baseline's 0.28, so the VCA and mixer need headroom (NOC-DSP-MIX-001).

## Part 2a: `NewtonLowpass`, 2× oversampling, and the pitch decision

`NewtonLowpass` (in `src/dsp/filters/LpfModels.h`) runs the Newton model at twice the host rate. The resampler is `Oversampler2x` in `src/dsp/filters/HalfBand.h`.

**The resampler.** It is a linear-phase FIR half-band: 95 taps, a Kaiser-windowed sinc with β = 8, computed when the object is constructed, so there is no allocation. At a 96 kHz high rate (simulation, as in the tables above; reproduced by `lpf_compare`):

| | Result |
|---|---|
| Pass band | 0.00 dB to 21 kHz, −0.08 dB at 22 kHz |
| Base Nyquist (24 kHz) | −6.02 dB |
| Stop band | −84.8 dB at 28 kHz, below −90 dB from 30 kHz |
| Latency | exactly 47 base-rate samples (0.98 ms at 48 kHz) |

**Why 2×.** At 1× the model has two problems. Above about 6 kHz at 48 kHz its self-oscillation mode-locks to the sample period. And the odd harmonics from its tanh stages fold back into the audio band.

| Effect | At 1× | At 2× (`NewtonLowpass`) |
|---|---|---|
| Self-oscillation, f/fc at 48 kHz | locks above about 6 kHz | 0.852 at 6 and 10 kHz, 0.843 at 15 kHz; 44.1 kHz behaves the same |
| Alias of a 3 × 7 kHz input, open filter, 35 kHz harmonic folding to 13 kHz | −67 dB | −135 dB |
| Same input, 49 kHz harmonic folding to 1 kHz | −83 dB | −121 dB |

The alias levels are relative to the fundamental, and all of these are tested. The choice of 2× for this filter is INFERRED: it is the smallest factor that removes both problems. The whole-engine study of 1×, 2×, 4× and 8× is still NOC-DSP-OSC-006 (#24), and `HalfBand` is written so that study can reuse it.

**Cost.** About 350 ns per sample per voice (Newton runs twice, plus about 96 multiply-adds for the resampling), against 33 ns for the current baseline. With 6 voices at 48 kHz that is roughly 10 % of one core. Part 2b measures this inside the engine with `nocturne_bench` (NOC-PERF-001).

**Pitch compensation: not applied** (INFERRED; a voicing choice). The cutoff value stays the small-signal cutoff. The filter's −12 dB point (four poles) and its resonance peak below self-oscillation sit at that frequency. The HPF and the parameter mapping use the same meaning (`docs/specs/PARAMETER_MAPPING.md`). Keyboard tracking still works, because the self-oscillation is a fixed ratio of the cutoff: 0.851, about 2.8 semitones below it. Calibration against hardware (NOC-CAL-*) may revisit this.

**Latency.** Each voice's filter output lags its input by 47 samples (about 1 ms). The amp envelope is applied after the filter, so a note's attack meets audio that is 1 ms late. Part 2b checks the effect on fast attacks, and decides whether the plug-in reports the latency to the host.
