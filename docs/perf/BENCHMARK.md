# CPU benchmark and profiling guide (NOC-PERF-001)

How to measure what Nocturne's DSP costs, how to profile it, and how to read the
numbers. All of this times **Nocturne's own software**. It is not hardware data:
the MASTER_PLAN tag MEASURED is kept for Prophet-6 measurements, and none exist.

- Tool: `tools/benchmarking/nocturne_bench` (JUCE-free, built by every preset, never run by ctest).
- Shared scenario code: `tools/benchmarking/BenchRig.h`.
- Guard test: `tests/performance/test_cpu_guard.cpp` (ctest `perf.cpu_guard_48k_128_6voices`).
- Long-run stress soak (correctness over time, not speed): [`SOAK.md`](SOAK.md).
- Earlier engine-only results and history: [`docs/validation/PERFORMANCE_REPORT.md`](../validation/PERFORMANCE_REPORT.md).

## Scenarios

All scenarios hold a 6-note chord (6 voices, sustain level 1), render 200 untimed
warm-up blocks, then time every block. The tool fails if fewer than 6 voices are
active at the end or the output is silent or non-finite.

| name | what runs |
|---|---|
| `typical` | 2 oscillators + sub + resonant LPF. Engine only. Unchanged from the 2026-12-12 report. |
| `worst` | + hard sync, all 5 Poly Mod destinations, noise, env -> LPF, HPF. Engine only. Unchanged from the 2026-12-12 report (the tool's default). |
| `full` | `worst` + LFO and aftertouch to every destination, glide, Slop 1 + Vintage, Pan Spread, filter key tracking and HPF env/resonance, then the plug-in's whole output chain in `processBlock` order: distortion (0.6) -> effects A + B (default chorus + hall, mix 0.5) -> Master Volume -> output stage. |
| `unison` | `full` with Unison on: one note stacked on all 6 voices. |

What the rig does *not* time: `processBlock`'s per-block bookkeeping (`setParams` from the
parameter snapshot, `setTransport`, `applyEffects`, the MIDI loop). The rig sets parameters and
effects once before the timed blocks. That work is a few hundred bytes of copying and a handful
of smoother targets per block, small next to 6 voices x 128 samples of filter work; an in-DAW
measurement (follow-up 7) would include it. The rig does set flush-to-zero for the whole run,
as `processBlock` does with `juce::ScopedNoDenormals`.

Every scenario runs at any oscillator quality (`--quality 0|1|2` = Eco / Normal / High).
The plug-in's default is Normal (1); the tool's default stays Eco (0) so old commands give comparable numbers.

## Run

```bash
cmake --preset dsp-only && cmake --build --preset dsp-only --target nocturne_bench
# one row: rate, block, seconds of audio
./build/dsp-only/nocturne_bench 48000 128 20 --scenario full --quality 1
# pick the effects and distortion (reverbs only in slot B)
./build/dsp-only/nocturne_bench 48000 128 20 --scenario full --fx-a flanger1 --fx-b spring --dist 1
# the fixed matrix (every scenario x quality, then every effect type alone) as one JSON array
./build/dsp-only/nocturne_bench 48000 128 10 --suite --json out.json
```

`--fx-a`, `--fx-b` and `--dist` are rejected with `typical` / `worst` (engine only); `--suite` picks its own.
Each JSON row also records `load_avg_1m`, the 1-minute load average right after the row ran.

Effect names: `off bbd ddl chorus phaser1 phaser2 phaser3 ringmod flanger1 flanger2` (A and B), `hall room plate spring` (B only).

Text output, one line per configuration: thread-CPU mean / p50 / p99 / max in µs, the
real-time ratio (`rt`) at p99 and max, and the wall-clock ratio. JSON fields per row:
`sample_rate, block, voices, mode, quality, fx_a, fx_b, distortion, blocks, budget_us`,
wall clock `mean_us p50_us p99_us max_us p99_fraction`, thread CPU
`cpu_mean_us cpu_p50_us cpu_p99_us cpu_max_us cpu_mean_fraction cpu_p99_fraction cpu_max_fraction`.

## How to read the numbers

- **Real-time ratio** = time to render one block / the block's duration (`block / sampleRate`).
  1.0 means the render takes the whole buffer: a dropout. MASTER_PLAN §12 target: p99 ≤ 0.5
  at 48 kHz / 128 / 6 voices, Normal quality, on an M1.
- **Thread CPU vs wall clock.** Thread CPU (`CLOCK_THREAD_CPUTIME_ID`) counts only time the
  thread actually ran; wall clock also counts time it was descheduled. When wall ≫ CPU in a
  row, the machine was busy (another process took the core), not the DSP. Use thread CPU to
  judge the code, wall clock to see what a host on that machine would have suffered.
- **p99 vs mean/p50.** p99 is the target's statistic. On a busy Apple-silicon machine the
  per-block times become bimodal (the thread moves between performance and efficiency cores
  and shares caches with other jobs), and p99 then measures the machine more than the code.
  The tool asks for QoS user-interactive (as a host's audio thread would) to limit this; it
  cannot stop it under heavy load. Compare code changes with mean/p50 from back-to-back runs
  on the same machine; quote p99 only from a quiet machine.
- Cost scales roughly linearly with sample rate (all per-sample work) and is flat with
  block size (no per-block heavy work): compare the 32 / 128 / 512 rows.

## Profiling on macOS

The `dsp-only` build is `-O3 -DNDEBUG` without debug info. For readable stacks build a
symbolised copy (same optimisation, frame pointers kept):

```bash
clang++ -std=c++20 -O3 -DNDEBUG -g -fno-omit-frame-pointer -Isrc \
    tools/benchmarking/nocturne_bench.cpp -o /tmp/bench_prof
```

**`sample` (command line, no Xcode needed):**

```bash
/tmp/bench_prof 48000 128 120 --scenario full --quality 1 > /dev/null &
sample $! 10 1 -mayDie -file /tmp/sample.txt     # 10 s at 1 ms intervals
kill %1
```

Read the "Sort by top of stack" list at the end for self time, and the call graph above
it for inclusive time (indentation = call depth; numbers = samples, 1 sample ≈ 1 ms).

**Instruments (Time Profiler):**

```bash
xcrun xctrace record --template 'Time Profiler' --output /tmp/nocturne.trace \
    --launch -- /tmp/bench_prof 48000 128 30 --scenario full --quality 1
open /tmp/nocturne.trace
```

In Instruments use *Invert Call Tree* and *Hide System Libraries* off (libm's `tanh`, `exp2`,
`tan` matter here). Header-only code is heavily inlined, so many costs show up in
`Voice::renderBlock` itself; the line numbers in `sample` output (`Voice.h:NNN`) locate them.

## CPU guard (ctest)

`perf.cpu_guard_48k_128_6voices` is a **floor against dropout-level regressions**: it fails
when the patch gets about 2.7x more expensive on performance cores (9 / 3.3) or about 1.5x on
efficiency cores (9 / 5.8). An exact 2x regression passes on performance cores. It is not a
detector for 30–50 % regressions. Those need A/B runs
of `nocturne_bench` (mean / p50, same machine, back to back).

What it does: it renders the `full` scenario (Normal quality, chorus + hall, distortion 0.6,
flush-to-zero on) at 48 kHz / 128 for 1 s of audio. After every block it runs a fixed
reference workload (a dependent chain of libm `tanh` / `exp2` and FMAs, about 150–200 µs on
the M2's performance cores, 145 µs at low load) on the same thread. Per repetition it computes the **relative cost** =
render thread-CPU time / reference thread-CPU time. It repeats this 7 times and fails if the
best relative cost is **9 or more**. The absolute real-time ratio is printed but not checked.

Why relative, not absolute: thread CPU time still counts slow cycles. On the same M2 the
absolute ratio of the same code read 0.30–0.33 on performance cores and 0.42–0.85 when the
process was forced onto efficiency cores with `taskpolicy -c background` (the reviewer saw up
to 1.03). On a GitHub `macos-15` VM the host decides where the vCPUs run. The reference runs
microseconds after each block on the same core, so clock speed and core migration cancel out.
The performance-vs-efficiency core difference does not cancel: the render uses a wide core
better than the latency-bound reference does.

Calibration (dev M2, 2026-12-13, load average 25–120 from parallel builds of other branches):

| core placement | relative cost (7 runs) | absolute ratio | result |
|---|---|---|---|
| performance (QoS user-interactive, default) | 3.3–4.5 | 0.30–0.33 | pass |
| efficiency (`taskpolicy -c background`) | 5.8–6.1 | 0.42–0.85 | pass |
| mutant, performance: every block rendered twice (exactly 2x, reviewer) | 6.64 | — | pass |
| mutant, efficiency: every block rendered twice | 11.33 | — | **fail** |
| mutant, performance: +2000 float adds per sample (about 3x) | 10.0–10.4 | — | **fail** |
| mutant, efficiency: +2000 float adds per sample | 11.0 | — | **fail** |

The limit of 9 is 1.5x above the worst efficiency-core value seen and 2–2.7x above the
performance-core values, so detection depends on the core: about 2.7x on performance cores,
about 1.5x on efficiency cores. The busy-loop mutant shows detection at about 3x. The best of 7 drops a repetition hit by contention, which slows the
cache-heavy render more than the register-only reference. This is what was observed on one
machine under heavy load; it is not a proof. A host that slows the render much more than the
reference could still trip it. If that happens on CI, read the printed relative costs before
touching the limit. CI runs the guard binary directly after the test script, so its
relative cost appears in every "DSP unit tests" log (step *CPU guard (relative cost)*).
Collect about 10 CI values before treating the limit as settled. The 2026-12-13 mutation check used a temporary busy loop of 2000 float
adds per sample in the rig's render path: ctest reported **Failed** on performance and
efficiency cores, and it passed again once the loop was removed.

The guard is enforced only in optimised builds without sanitizers (`NOCTURNE_PERF_GUARD_ENFORCE`,
set by CMake for Release / RelWithDebInfo / MinSizeRel when `NOCTURNE_SANITIZERS` is off).
Anywhere else it exits 77 before measuring anything, and ctest reports it as *skipped*: a
Debug (-O0) build is about 7x slower, so its timings say nothing about the release build.

Run only the guard: `ctest --preset dsp-only -L performance --output-on-failure`.

## Results on this machine — 2026-12-13

**Local engineering measurement of the software** (not hardware MEASURED data, not an M1).

- Machine: Apple M2 (4 performance + 4 efficiency cores), 16 GB, macOS 26.6.
- Build: `dsp-only` preset (Release, `-O3 -DNDEBUG`), Apple clang 21.0.0, arm64. Code: branch
  `feature/63-cpu-benchmark` on main 5ed6f81.
- **Machine state: heavily loaded.** 1-minute load average 18–58 during the run (parallel
  compiles of other branches on 8 cores); each row's value is in the `load` column and in the
  JSON (`load_avg_1m`). p50 is about 1.2x the quiet-machine figure of the 2026-12-12 report
  (worst / Eco p50 394 µs vs 334 µs), and p99 is inflated more. Treat p99 here as a
  pessimistic upper bound and re-run on a quiet machine before quoting it as the target result.
- Flush-to-zero on, as in `processBlock`.
- Raw JSON: [`docs/validation/bench/2026-12-13-apple-m2-full/`](../validation/bench/2026-12-13-apple-m2-full/).

Thread CPU per block, µs (share of the real-time budget). 10 s of audio per row (3750 blocks at 48 kHz / 128); `load` = 1-minute load average after the row.

| scenario | quality | rate | block | budget µs | mean | p50 | p99 | max | load |
|---|---|---|---|---|---|---|---|---|---|
| typical | Eco | 48000 | 128 | 2667 | 372 (13.9%) | 367 (13.8%) | 423 (15.9%) | 806 (30.2%) | 19 |
| typical | Normal | 48000 | 128 | 2667 | 402 (15.1%) | 397 (14.9%) | 458 (17.2%) | 954 (35.8%) | 18 |
| typical | High | 48000 | 128 | 2667 | 565 (21.2%) | 552 (20.7%) | 1108 (41.5%) | 1331 (49.9%) | 18 |
| worst | Eco | 48000 | 128 | 2667 | 553 (20.7%) | 394 (14.8%) | 885 (33.2%) | 948 (35.6%) | 20 |
| worst | Normal | 48000 | 128 | 2667 | 590 (22.1%) | 429 (16.1%) | 1000 (37.5%) | 1096 (41.1%) | 20 |
| worst | High | 48000 | 128 | 2667 | 821 (30.8%) | 595 (22.3%) | 1347 (50.5%) | 1446 (54.2%) | 21 |
| full | Eco | 48000 | 128 | 2667 | 669 (25.1%) | 494 (18.5%) | 1071 (40.2%) | 1200 (45.0%) | 24 |
| **full** | Normal | 48000 | 128 | 2667 | **725 (27.2%)** | **566 (21.2%)** | **1180 (44.3%)** | 1293 (48.5%) | 25 |
| full | High | 48000 | 128 | 2667 | 944 (35.4%) | 797 (29.9%) | 1508 (56.6%) | 1590 (59.6%) | 27 |
| unison | Eco | 48000 | 128 | 2667 | 594 (22.3%) | 539 (20.2%) | 1043 (39.1%) | 1194 (44.8%) | 29 |
| unison | Normal | 48000 | 128 | 2667 | 858 (32.2%) | 718 (26.9%) | 1182 (44.3%) | 1249 (46.9%) | 30 |
| unison | High | 48000 | 128 | 2667 | 853 (32.0%) | 839 (31.5%) | 1456 (54.6%) | 1619 (60.7%) | 30 |
| full | Normal | 48000 | 32 | 667 | 148 (22.3%) | 148 (22.2%) | 173 (26.0%) | 222 (33.4%) | 41 |
| full | Normal | 48000 | 512 | 10667 | 2377 (22.3%) | 2392 (22.4%) | 2560 (24.0%) | 2911 (27.3%) | 38 |
| full | Normal | 96000 | 128 | 1333 | 555 (41.6%) | 556 (41.7%) | 626 (46.9%) | 998 (74.8%) | 35 |
| full | Normal | 192000 | 128 | 667 | 317 (47.6%) | 317 (47.5%) | 357 (53.5%) | 491 (73.6%) | 34 |

Per-effect rows (`--suite`, every type alone in its slot) are in the JSON. On this loaded
machine their differences (p50 633–848 µs, tracking the load from 26 to 58 more than the
effect type) are inside the run-to-run noise, so they do not rank the effects; the profile
below does.

**Reading.** At the target point (48 kHz / 128 / 6 voices / Normal) the full chain is at
p50 21 % and p99 44 % of the buffer *on a loaded M2*: under the 50 % target, but without the
wide margin the engine-only numbers suggested. High quality exceeds 50 % at p99 under this
load (57 %), and 192 kHz is at p50 48 % / p99 54 %; MASTER_PLAN sets no target for them, but
they are the first places a user on a busy machine would hear dropouts. (An earlier run at
load 32–52 put 96 kHz at p99 78 % and 192 kHz at 98 %: the high-rate rows move most with
load.) A quiet-machine and an M1 run are still owed.

## Hot spots (profile, 2026-12-13)

`sample`, 10 s at 1 ms, `full` / Normal / chorus + hall / distortion 0.6 at 48 kHz / 128,
symbolised `-O3` build, same loaded M2, taken before the rig set flush-to-zero (the voice output is not denormal in this patch, so the shares should not move; not re-profiled). 8458 samples in the render path:

| where | share | notes |
|---|---|---|
| Voice engine (`SynthEngine::render`) | **89 %** | 6 voices, per sample |
| — voice LPF (`lpf::Newton::step`, `TptNl::step`, their `tanh` calls) | ~48 % | 4 stages with a `tanh` each, Newton iterations, at 2x the host rate; libm `tanh` alone is ~25 % of all samples (plus ~3 % in its dyld stub) |
| — half-band resamplers (`HalfBand::filter`) | ~6 % | LPF 2x up/down and Normal-quality oscillator decimation |
| — oscillators (`VcoOscillator::process`, `skewCorners`) | ~8 % | |
| — `exp2` in `Voice::renderBlock` | ~7 % | per-sample pitch (Slop, glide, LFO / aftertouch / Poly Mod to frequency) and filter cutoff conversions (`Voice.h` 364–408, 509–510) |
| — rest of `Voice::renderBlock` (envelopes, mixer, VCA, modulation, Slop, inlined) | ~12 % | |
| Distortion (`fx::Distortion::process`) | **8 %** | two nested 2x IIR half-band stages per channel (4x oversampling) around the ADAA `tanh` shaper (`log1p` / `sinh` / `tanh`) |
| Effects chain (chorus + hall) | **3 %** | `FdnReverb::process` ~1.6 % |
| Master Volume + output stage | < 0.2 % | |

The effects and output stage are cheap; the voice filter dominates, and its cost is mostly
transcendental math.

## Follow-up optimisation ideas (not done here: DSP code is unchanged in this PR)

Every one needs an A/B with this benchmark (mean/p50, same machine, back to back) and the
existing accuracy tests (LPF self-oscillation ratio, alias tests) before it can land.

1. **Fast `tanh` in the LPF** (biggest lever, ~28 % of the total): a rational or
   spline approximation accurate to the filter's needs, or reuse the residual's `tanh` in
   more of the Newton iterations. Must keep `test_newton_lowpass` / `test_lpf_models` green.
2. **Fewer Newton iterations** when the state barely moves (early exit on a residual
   threshold), or a cheaper predictor for the first guess.
3. **Control-rate pitch and cutoff:** compute `exp2` for Slop, glide and slow modulation every
   N samples (with linear interpolation in log space) instead of every sample; keep audio-rate
   paths (Poly Mod from Osc 2) per sample.
4. **SIMD across voices:** the 6 voices run the same filter code; a structure-of-arrays layout
   with 4-wide NEON (`float64x2` or `float32x4`) would cut the filter and half-band cost.
5. **Distortion** (only while the amount is above 0; at 0 it already does no work): fewer
   allpass sections in the half-bands, or one 4x polyphase stage instead of two nested 2x
   stages, checked against the distortion alias tests.
6. **192 kHz / High quality:** the voice LPF already drops to 1x from 176.4 kHz; consider the
   same for oscillator quality at high host rates, or document High as "for 44.1/48 kHz".
7. **Re-measure:** a quiet-machine run on this M2, an M1 run (the MASTER_PLAN target machine),
   and an in-DAW `processBlock` measurement (plug-in overhead, GUI open).
