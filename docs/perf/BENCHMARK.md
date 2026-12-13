# CPU benchmark and profiling guide (NOC-PERF-001)

How to measure what Nocturne's DSP costs, how to profile it, and how to read the
numbers. All of this times **Nocturne's own software**. It is not hardware data:
the MASTER_PLAN tag MEASURED is kept for Prophet-6 measurements, and none exist.

- Tool: `tools/benchmarking/nocturne_bench` (JUCE-free, built by every preset, never run by ctest).
- Shared scenario code: `tools/benchmarking/BenchRig.h`.
- Guard test: `tests/performance/test_cpu_guard.cpp` (ctest `perf.cpu_guard_48k_128_6voices`).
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

`perf.cpu_guard_48k_128_6voices` renders the `full` scenario (Normal quality, chorus + hall,
distortion 0.6) at 48 kHz / 128 for 1 s of audio, 3 times, and fails if the **best mean
thread-CPU real-time ratio** is not below **0.5**.

Why this metric and limit cannot flake on CI noise, yet can fail:
- Thread CPU excludes time the thread was descheduled, so a loaded runner does not add the
  other jobs' time. The mean (not p99) is insensitive to a few slow blocks, and the best of
  3 runs discards a run that was hit by a burst of contention.
- 0.5 is the MASTER_PLAN budget (p99 ≤ 50 %), applied to the mean, so the guard is looser
  than the target, never stricter. On the dev Apple M2 the guard reads 0.23–0.26 even with
  the load average at 55–65 (six parallel build jobs), so a slower GitHub `macos-15` M1 VM
  has about 2x headroom.
- It fails when the full patch gets about 2x more expensive, which would also break the
  real-time target. Mutation check (2026-12-13): a temporary busy loop of 2000 float adds per
  sample in the render path took the guard to 0.693 and ctest reported it as **Failed**;
  reverting it passed again.
- It is enforced only in optimised builds without sanitizers (`NOCTURNE_PERF_GUARD_ENFORCE`,
  set by CMake for Release / RelWithDebInfo / MinSizeRel when `NOCTURNE_SANITIZERS` is off). A
  Debug (-O0) build reads about 1.8 on the same machine, so the `asan` preset reports the test
  as *skipped* (exit 77) instead of passing or failing on meaningless timings.

Run only the guard: `ctest --preset dsp-only -L performance --output-on-failure`.

## Results on this machine — 2026-12-13

**Local engineering measurement of the software** (not hardware MEASURED data, not an M1).

- Machine: Apple M2 (4 performance + 4 efficiency cores), 16 GB, macOS 26.6.
- Build: `dsp-only` preset (Release, `-O3 -DNDEBUG`), Apple clang 21.0.0, arm64. Code: branch
  `feature/63-cpu-benchmark` on main 5ed6f81.
- **Machine state: heavily loaded.** Load average 32–52 during the run (several parallel
  compiles on 8 cores). p50 is about 1.4x the quiet-machine figure of the 2026-12-12 report
  (worst / Eco p50 488 µs vs 334 µs), and p99 is inflated far more. Treat p99 here as a
  pessimistic upper bound and re-run on a quiet machine before quoting it as the target result.
- Raw JSON: [`docs/validation/bench/2026-12-13-apple-m2-full/`](../validation/bench/2026-12-13-apple-m2-full/).

Thread CPU per block, µs (share of the real-time budget). 10 s of audio per row (3750 blocks at 48 kHz / 128).

| scenario | quality | rate | block | budget µs | mean | p50 | p99 | max |
|---|---|---|---|---|---|---|---|---|
| typical | Eco | 48000 | 128 | 2667 | 371 (13.9%) | 368 (13.8%) | 422 (15.8%) | 811 (30.4%) |
| typical | Normal | 48000 | 128 | 2667 | 402 (15.1%) | 400 (15.0%) | 450 (16.9%) | 888 (33.3%) |
| typical | High | 48000 | 128 | 2667 | 537 (20.1%) | 532 (19.9%) | 626 (23.5%) | 1168 (43.8%) |
| worst | Eco | 48000 | 128 | 2667 | 584 (21.9%) | 488 (18.3%) | 882 (33.1%) | 1068 (40.0%) |
| worst | Normal | 48000 | 128 | 2667 | 676 (25.4%) | 560 (21.0%) | 970 (36.4%) | 1045 (39.2%) |
| worst | High | 48000 | 128 | 2667 | 719 (27.0%) | 680 (25.5%) | 1255 (47.1%) | 1348 (50.5%) |
| full | Eco | 48000 | 128 | 2667 | 657 (24.6%) | 600 (22.5%) | 1022 (38.3%) | 1106 (41.5%) |
| **full** | **Normal** | **48000** | **128** | 2667 | **736 (27.6%)** | **644 (24.2%)** | **1129 (42.3%)** | 1419 (53.2%) |
| full | High | 48000 | 128 | 2667 | 923 (34.6%) | 846 (31.7%) | 1434 (53.8%) | 1538 (57.7%) |
| unison | Eco | 48000 | 128 | 2667 | 711 (26.7%) | 583 (21.9%) | 1077 (40.4%) | 1371 (51.4%) |
| unison | Normal | 48000 | 128 | 2667 | 797 (29.9%) | 660 (24.7%) | 1162 (43.6%) | 1233 (46.2%) |
| unison | High | 48000 | 128 | 2667 | 878 (32.9%) | 826 (31.0%) | 1442 (54.1%) | 1533 (57.5%) |
| full | Normal | 48000 | 32 | 667 | 201 (30.1%) | 163 (24.5%) | 304 (45.6%) | 403 (60.5%) |
| full | Normal | 48000 | 512 | 10667 | 3306 (31.0%) | 3172 (29.7%) | 4477 (42.0%) | 4786 (44.9%) |
| full | Normal | 96000 | 128 | 1333 | 740 (55.5%) | 604 (45.3%) | 1040 (78.0%) | 1139 (85.4%) |
| full | Normal | 192000 | 128 | 667 | 437 (65.6%) | 363 (54.4%) | 652 (97.8%) | 776 (116.4%) |

Per-effect rows (`--suite`, every type alone in its slot) are in the JSON. On this loaded
machine their differences (p50 486–659 µs) are inside the run-to-run noise, so they do not
rank the effects; the profile below does.

**Reading.** At the target point (48 kHz / 128 / 6 voices / Normal) the full chain is at
p50 24 % and p99 42 % of the buffer *on a loaded M2* — under the 50 % target, but without the
wide margin the engine-only numbers suggested. High quality and 96 / 192 kHz exceed 50 % at
p99 under this load; MASTER_PLAN sets no target for them, but they are the first places
a user on a busy machine would hear dropouts. A quiet-machine and an M1 run are still owed.

## Hot spots (profile, 2026-12-13)

`sample`, 10 s at 1 ms, `full` / Normal / chorus + hall / distortion 0.6 at 48 kHz / 128,
symbolised `-O3` build, same loaded M2. 8458 samples in the render path:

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
