# Performance report — DSP engine baseline

**Status: MEASURED on one machine, engine only (no plug-in/host overhead).** Generated with `tools/benchmarking/nocturne_bench` (NOC-PERF-001).

## Environment
- Mac: **Apple M2** (`machdep.cpu.brand_string`), 16 GB, macOS 26.6. Note: MASTER_PLAN targets an M1; M2 results are not M1 results.
- Build: `dsp-only` preset (Release, Apple clang 21, arm64), commit base 3ad6aa6.
- Machine was **not idle** (load average ≈ 10–12: other builds running). Wall-clock tails (max) include OS preemption; *thread CPU time* is reported to separate DSP cost from scheduling noise.
- Scenario: 6 held voices (6-note chord), steady state after 200 warm-up blocks. *worst*: sync, all 5 Poly Mod destinations, sub, noise, env→LPF, HPF active. *typical*: two oscillators + sub + resonant LPF. Slop (PR #77) not yet included.

## Results (per audio block; % = fraction of the real-time budget)
| mode | sample rate | block | budget µs | thread-CPU p50 | thread-CPU p99 | wall p99 | wall max µs |
|---|---|---|---|---|---|---|---|
| typical | 48000 | 128 | 2667 | 70.6 (2.6%) | 87.3 (3.3%) | 87.3 (3.3%) | 121 |
| worst | 44100 | 32 | 726 | 20.0 (2.8%) | 27.1 (3.7%) | 27.0 (3.7%) | 55 |
| worst | 44100 | 128 | 2902 | 77.5 (2.7%) | 98.1 (3.4%) | 98.0 (3.4%) | 153 |
| worst | 44100 | 512 | 11610 | 326.2 (2.8%) | 367.2 (3.2%) | 372.1 (3.2%) | 395 |
| worst | 48000 | 32 | 667 | 20.8 (3.1%) | 31.0 (4.7%) | 30.9 (4.6%) | 75 |
| worst | 48000 | 128 | 2667 | 80.1 (3.0%) | 92.4 (3.5%) | 92.7 (3.5%) | 1730 |
| worst | 48000 | 512 | 10667 | 317.0 (3.0%) | 358.8 (3.4%) | 359.1 (3.4%) | 423 |
| worst | 96000 | 32 | 333 | 19.5 (5.8%) | 26.9 (8.1%) | 26.8 (8.0%) | 98 |
| worst | 96000 | 128 | 1333 | 80.0 (6.0%) | 96.9 (7.3%) | 97.3 (7.3%) | 149 |
| worst | 96000 | 512 | 5333 | 310.0 (5.8%) | 345.3 (6.5%) | 347.4 (6.5%) | 425 |
| worst | 192000 | 32 | 167 | 19.0 (11.4%) | 25.8 (15.5%) | 25.7 (15.4%) | 131 |
| worst | 192000 | 128 | 667 | 75.7 (11.3%) | 94.5 (14.2%) | 94.5 (14.2%) | 1895 |
| worst | 192000 | 512 | 2667 | 308.8 (11.6%) | 341.7 (12.8%) | 342.8 (12.9%) | 1251 |

## Assessment against MASTER_PLAN §12 target
- Target: 48 kHz / 128 samples / 6 voices, p99 ≤ 50 % of the buffer (Normal quality).
- Measured (M2, engine only): **p99 3.5 % (worst case), 3.3 % (typical)** — met by a wide margin *for the current feature set*.
- Cost is ≈ 0.1 µs per voice-sample and scales linearly with sample rate (192 kHz worst ≈ 14 % p99).
- Wall-clock maxima up to ~1.9 ms appeared at 48 k/128 and 192 k/128 under load; thread CPU did not show them, so they are preemption, not DSP spikes. A host's real-time audio thread is scheduled differently; this must be re-checked inside a DAW.

## Not yet measured
- An Apple **M1** (target hardware), an idle machine, plug-in processBlock overhead, effects, oversampling, Slop/Vintage, GUI open.
- Profiling (hot spots) — required before any optimisation (MASTER_PLAN §7).

## Reproduce
```bash
cmake --preset dsp-only && cmake --build --preset dsp-only --target nocturne_bench
./build/dsp-only/nocturne_bench 48000 128 20 --worst --json build/bench.json
```
