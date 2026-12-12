# LPF model comparison (NOC-DSP-LPF-002)

Status:

- **Part 1 (merged, #119):** the three candidates and the comparison.
- **Part 2a:** `NewtonLowpass`, the selected model at 2× oversampling (see "Part 2a" at the end of this doc).
- **Part 2b:** puts it into the voice, replacing `LadderLowpass` (see "Part 2b" at the end). `LadderLowpass.h` now only provides the HPF and the baseline kept for comparison.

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

`NewtonLowpass` (in `src/dsp/filters/LpfModels.h`) runs the Newton model at twice the host rate. The resampler is `Oversampler2x` in `src/dsp/filters/HalfBand.h`. All numbers below come from simulation, not MEASURED. `lpf_compare` prints every one of them, and `tests/unit/test_newton_lowpass.cpp` asserts bounds around them.

**The resampler.**

- It is a linear-phase FIR half-band with 95 taps: a Kaiser-windowed sinc with β = 8. The coefficients are computed when the object is constructed, so there is no allocation.
- It uses the polyphase form, so it never multiplies by the stuffed zeros and never computes the output it discards. That costs about 98 multiply-adds per base-rate sample. Its output is the same, to rounding, as running the half-band filter in full.

At a 96 kHz high rate:

| Frequency | Level |
|---|---|
| up to 21 kHz | 0.00 dB |
| 22 kHz | −0.08 dB |
| 24 kHz (the base Nyquist) | −6.02 dB |
| 26 kHz | −40.7 dB |
| 28 kHz | −84.8 dB |
| 30 kHz | −92.8 dB |
| 40 kHz | −106.7 dB |

The latency is exactly 47 base-rate samples: 1.07 ms at 44.1 kHz, 0.98 ms at 48 kHz and 0.49 ms at 96 kHz.

**Why 2×.**

- **Self-oscillation pitch:** at 1× and 48 kHz, the self-oscillation mode-locks to the sample period above about 6 kHz. At 2× the ratio f/fc holds:

  | Host rate | Cutoff | f/fc |
  |---|---|---|
  | 48 kHz | 6 kHz and 10 kHz | 0.852 |
  | 48 kHz | 15 kHz | 0.843 |
  | 44.1 kHz | 10 kHz | 0.851 |
  | 96 kHz | 20 kHz | 0.852 |

- **Aliasing: a real gain, but only partly solved.** 2× removes aliasing from harmonics that stay below the high-rate Nyquist. For a 3 × 7 kHz sine into an open filter (dB relative to the fundamental):

  | Harmonic | Where it folds | 1× | 2× |
  |---|---|---|---|
  | 35 kHz | 13 kHz | −67.0 dB | −136.1 dB |
  | 49 kHz | 1 kHz | −83.4 dB | −120.6 dB |

  The 21 kHz component (−50.5 dB at 1×, −29.6 dB at 2×) is the real third harmonic, which the 1× model largely loses to frequency warping.

  Strong input above about 10 kHz still aliases at 2×. With 3 × 15 kHz into fc = 20 kHz:
  - at 3 kHz: −13.7 dB at 1×, −27.8 dB at 2×;
  - at 21 kHz: −47.6 dB at 1×, −28.3 dB at 2×. Here 2× is worse: the fifth harmonic (75 kHz) folds to 21 kHz inside the high rate, and the nonlinear feedback also intermodulates.

- **The choice:** 2× for this filter is INFERRED. It fixes the self-oscillation pitch and the aliasing of mid-band material at modest cost. It is not a complete answer to aliasing. The engine-wide 1×/2×/4×/8× study, with per-quality modes, is still NOC-DSP-OSC-006 (#24), and `HalfBand` and `Oversampler2x` are written so that study can reuse them.

**Cost.** About 310 ns per sample per voice: Newton runs twice, with one `tan` per base sample, plus about 98 multiply-adds for the resampling. The current baseline costs 32 ns. With 6 voices at 48 kHz that is roughly 9 % of one core. Part 2b measures this inside the engine with `nocturne_bench` (NOC-PERF-001).

**Pitch compensation: not applied** (INFERRED; a voicing choice).

- The cutoff value stays the small-signal cutoff. The filter's −12 dB point (four poles) and its resonance peak below self-oscillation sit at that frequency.
- The HPF and the parameter mapping use the same meaning (`docs/specs/PARAMETER_MAPPING.md`).
- Keyboard tracking still works, because the self-oscillation is a fixed ratio of the cutoff: 0.851, about 2.8 semitones below it.
- Calibration against hardware (NOC-CAL-*) may revisit this.

**Latency: what part 2b must handle.**

- The filter's audio lags its input by 47 samples. Everything applied around it does not lag: the cutoff modulation (filter envelope, key tracking, LFO, Poly Mod) and the amp envelope, which comes after the filter. So the modulation acts about 1 ms early relative to the audio it shapes. A note's attack also meets filter output that is 1 ms late.
- Mixing the filtered signal with any path that is not delayed would comb-filter. That includes a dry, bypass or parallel path. The HPF is in series, so it is not affected.
- Part 2b should check the effect on fast attacks and envelope sweeps, and decide whether the plug-in reports the latency to the host.
- The alternatives with lower latency are a minimum-phase FIR half-band or an IIR polyphase all-pass half-band. Both have a nonlinear phase response.

## Part 2b: in the voice

`Voice` now uses `NewtonLowpass`. What changed, from simulation and the engine benchmark (none of it MEASURED):

**Latency is reported to the host.** All voice audio passes through the LPF, so the whole instrument output is late by exactly 47 samples at any host rate. `prepareToPlay` reports it with `setLatencySamples`, so hosts with delay compensation line the notes up. A plug-in test checks the value at 44.1, 48 and 96 kHz, and checks that a note's first audible sample arrives at sample 48.

**Modulation timing.** Inside `NewtonLowpass` the core sees its input after the up-sampler's half of the latency: 23.5 base samples (`(47 − 1) / 2 + 0.5`). Its output reaches the voice after all 47 samples. Left alone, the controls would act early on the audio they were computed for:
- LPF cutoff and resonance (filter envelope, LFO, Poly Mod, key tracking) by 23.5 samples;
- HPF cutoff, and the VCA gain (amp envelope, velocity, LFO amp, Vintage gain), by 47 samples.

For audio-rate Osc 2 → LPF Poly Mod this would be a phase offset between modulator and carrier that grows with pitch (about 78° at 440 Hz), so the FM timbre would change from note to note (simulated: up to 7.5 dB on the first five harmonics at 440 Hz). And with the fastest attack, the amp envelope would finish before the audio arrived, turning the attack into a step.

`Voice` therefore delays the controls to match, with fixed per-voice arrays (no allocation): the LPF controls by 23 samples plus a half-sample average of two neighbours, the VCA gain by 47, and the HPF controls by 23.5 with the default filter order H1 (HPF before the LPF) or by 47 with LPF → HPF (`FILTER_ORDER.md`). The gain delay line starts at 0, so nothing plays before the note's audio arrives, and a voice stays active for 47 samples after its amp envelope ends so the end of the release (still in the delay line) is played rather than cut off. Tests check that an LFO step on the LPF or HPF cutoff, or on the amp gain, changes the output exactly 47 samples later (the HPF in the default order H1: 48 at the test's 1e-3 threshold, 47 at 1e-5; `FILTER_ORDER.md`), and that the core's own delay is 23.5 samples.

**Idle voices.** The amp envelope comes after the filter, so when a voice falls silent the half-band still holds 47 samples of the filter's input. A voice that starts from idle resets the LPF (and re-primes the control delays) so a reused voice does not replay the end of its previous note (it did: 0.45 peak before this fix). A steal from an active voice keeps the state, because that audio is continuous.

**Pre-ringing.** The half-band is linear-phase, so a note onset rings slightly before it arrives: below 1e-3 of the step, 7.2e-4 absolute for a full-level saw onset (−63 dB), with its energy near the Nyquist (tested). A low-latency half-band can be revisited if listening tests find this audible. Existing voice tests adjusted for these effects:
- "LFO reaches each destination with the right effect" (LFO amp, bipolar): the peak is measured over ±5 ms instead of ±20 ms, with the margin tightened from 0.02 to 0.01. Over ±20 ms the triangle's slope averaged the gain to about 0.98, so the old window passed by 0.0004.
- "Low Freq Osc 2 as a Poly Mod source" (slow vibrato): the first window starts 64 samples in, after the pre-ringing, which the zero-crossing counter read as pitch.

**Level.** Below full resonance the voice output is unchanged from the baseline: a saw at fc 1 kHz has the same level as with `LadderLowpass` at res 0 and at res 0.9. At res 1 the self-oscillation is about twice as loud as the baseline's, because the baseline's soft clip on the summing node limited it to about 0.28. Engine output, peak / rms:

| Patch | Before | After |
|---|---|---|
| saw, fc 1 kHz, res 1 | 0.45 / 0.19 | 0.84 / 0.45 |
| all sources, fc 500 Hz, res 1 | 0.46 / 0.17 | 1.06 / 0.44 |
| Osc 2 → LPF at audio rate, res 1 | 0.74 / 0.27 | 1.61 / 0.70 |

Audio-rate cutoff FM at full resonance pumps the filter harder still. A grid of extreme settings peaks at about 6.3–6.7, against 3.6–3.8 for the baseline. The extreme-Poly-Mod stress test's own patch goes from 1.54 to 4.90, so its bound was raised from 4 to 6: it is a blow-up check, not a level spec. A separate test pins the ordinary single-voice level (saw, fc 1 kHz: peak 0.35 at res 0, 0.75 at res 1) so later level changes are deliberate. Nothing after the voices limits the output yet (`sanitize` only removes non-finite values), so six voices of extreme Poly Mod can exceed +13 dBFS; this must be resolved before the first tagged release (project/blockers.md). Output level and headroom are owned by NOC-DSP-MIX-001 (#19) and NOC-DSP-VCA-001 (#20).

**CPU.** At 48 kHz / 128 / 6 voices, worst-case p99 goes from 3.6 % to about 14 % of the buffer (`docs/validation/PERFORMANCE_REPORT.md`). That is still well inside the 50 % target. The cost grows linearly with the sample rate, and at 192 kHz it reaches about 55 % at p99. That has no MASTER_PLAN target, but a per-rate or per-quality factor belongs to NOC-DSP-OSC-006 (#24). This is now done from 176.4 kHz up; 1× from 88.2 kHz was rejected. See "Per-rate factor" below.

## Per-rate factor (NOC-DSP-OSC-006 part 1, #24)

`NewtonLowpass` runs at **2x below 176.4 kHz** and at **1x from 176.4 kHz up** (`kOneXRate`).

- **Why that threshold.** At 1x on a 176.4–192 kHz host the core runs at 176.4–192 kHz. That is the core rate an 88.2–96 kHz host gets at 2x. So a 192 kHz host now behaves like a 96 kHz one: the same self-oscillation (0.851 up to a 20 kHz cutoff, tested at both rates) and the same aliasing of tanh harmonics (tested: within 0.0001 dB). It saves the half-band pair and halves the cost.
- **What it costs.** Against 2x at the same 192 kHz rate this is a regression: with the core at 192 kHz instead of 384 kHz, the tanh harmonics of hot input (about ±10; at ±4 the extra aliasing is still near −130 dB) alias up to about 25–30 dB more in 0–20 kHz (simulated in the PR #132 review, INFERRED). At today's voice levels (±2 at most) the aliases stay far below audibility.
- **1x at 96 kHz was tried and rejected.** At a 20 kHz cutoff the self-oscillation mode-locks (ratio 0.80). The existing test "NewtonLowpass: 96 kHz host keeps the self-oscillation ratio" fails if the threshold is lowered.
- **Latency and controls.** At 1x there is no resampler, so the LPF has no latency. The voice's control delays (LPF core delay 23.5, HPF delay 23.5 in H1 or 47 in H2, VCA delay 47) shrink to 0 at that rate, and so does the release tail. The plug-in reports 47 samples below 176.4 kHz and 0 from it up (`NewtonLowpass::latencySamplesAt`). Before `prepareToPlay` it reports 47.
- **Tests** (`[osc006]` in `tests/unit/test_newton_lowpass.cpp`, plus `tests/integration/test_plugin_latency.cpp`):
  - the mode and latency at 44.1, 48, 88.2, 96, 176.4 and 192 kHz;
  - an impulse peaks within 10 samples at 192 kHz;
  - the self-oscillation ratio at 1, 10 and 20 kHz at 192 kHz (0.8514–0.8520);
  - a gain step and an LPF cutoff step act at once in a 192 kHz voice;
  - the 192 kHz release ends without a 47-sample tail;
  - the plug-in reports 0 at 192 kHz and its first output comes at sample 5;
  - a hot 7.3 kHz sine aliases at 192 kHz exactly as at 96 kHz (5.1 and 9.5 kHz aliases at −44.2 and −51.2 dB);
  - preparing a voice again at another rate (192 → 48 kHz and 48 → 192 kHz) gives output identical to a fresh voice, including the release tail length;
  - one plug-in instance prepared at 48, 192 and 48 kHz reports 47, 0 and 47, and its first output moves with it.
- **Mutants.** Each of these fails: fixed 47-sample delays at 1x, delay lengths set only on the first prepare, an 88.2 kHz threshold, always 2x, and reporting 47 at every rate. The remaining mutant (a 23-sample LPF control delay at 1x) is equivalent, because that path is skipped at 1x.
- **Cost:** `docs/validation/PERFORMANCE_REPORT.md`. 192k/128 worst-case p99 goes from 55.6 % to about 33–35 % (run to run). pluginval strictness 10 (GUI skipped) passes at 44.1/48/96/192 kHz with blocks 32 and 256 and reports latency 0 at 192 kHz (local, not CI).
- **Still open in #24:** the oscillator aliasing measurement (1x/2x/4x/8x for sync, PWM and audio-rate FM) and quality modes.
