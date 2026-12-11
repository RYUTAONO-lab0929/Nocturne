# Performance report — DSP engine baseline

**Evidence class:** benchmark of *Nocturne's own engine* on one computer. This is not "MEASURED" in the MASTER_PLAN sense (that tag is reserved for Prophet-6 hardware measurements, none exist yet). Tool: `tools/benchmarking/nocturne_bench` (NOC-PERF-001). Raw results: [`bench/2026-12-12-apple-m2/`](bench/2026-12-12-apple-m2/) (one JSON per row).

## Environment
- Mac: **Apple M2** (`machdep.cpu.brand_string`), 16 GB, macOS 26.6. MASTER_PLAN targets an **M1**; these are not M1 results.
- Build: `dsp-only` preset (Release, Apple clang, arm64), benchmarked code = branch base 3ad6aa6 (before Slop was merged).
- Load average during the run ≈ 3 (other apps open; not an idle machine).
- Scenario: 6 held voices (6-note chord, sustain 1.0), 200 warm-up blocks, then steady state; the tool fails if fewer than 6 voices are active at the end or the output is silent. *worst*: sync, all 5 Poly Mod destinations, sub, noise, env→LPF, HPF. *typical*: two oscillators + sub + resonant LPF. Slop/Vintage are not in this run.

## Results (per audio block; % = share of the real-time budget)
| mode | sample rate | block | budget µs | CPU p50 | CPU p99 | CPU max | wall p99 | wall max |
|---|---|---|---|---|---|---|---|---|
| typical | 48000 | 128 | 2667 | 66.9 (2.5%) | 87.4 (3.3%) | 115 (4.3%) | 87.4 (3.3%) | 115 (4.3%) |
| worst | 44100 | 32 | 726 | 19.0 (2.6%) | 27.0 (3.7%) | 56 (7.8%) | 26.9 (3.7%) | 56 (7.7%) |
| worst | 44100 | 128 | 2902 | 75.4 (2.6%) | 98.0 (3.4%) | 117 (4.0%) | 97.9 (3.4%) | 117 (4.0%) |
| worst | 44100 | 512 | 11610 | 304.0 (2.6%) | 356.2 (3.1%) | 377 (3.3%) | 356.0 (3.1%) | 377 (3.2%) |
| worst | 48000 | 32 | 667 | 19.0 (2.8%) | 27.2 (4.1%) | 51 (7.6%) | 27.1 (4.1%) | 51 (7.6%) |
| worst | 48000 | 128 | 2667 | 75.3 (2.8%) | 96.8 (3.6%) | 113 (4.2%) | 96.7 (3.6%) | 113 (4.2%) |
| worst | 48000 | 512 | 10667 | 300.6 (2.8%) | 364.5 (3.4%) | 405 (3.8%) | 364.4 (3.4%) | 405 (3.8%) |
| worst | 96000 | 32 | 333 | 18.6 (5.6%) | 26.9 (8.1%) | 60 (18.1%) | 26.8 (8.0%) | 60 (18.0%) |
| worst | 96000 | 128 | 1333 | 73.7 (5.5%) | 96.8 (7.3%) | 119 (8.9%) | 96.6 (7.2%) | 119 (8.9%) |
| worst | 96000 | 512 | 5333 | 293.8 (5.5%) | 347.7 (6.5%) | 378 (7.1%) | 347.5 (6.5%) | 378 (7.1%) |
| worst | 192000 | 32 | 167 | 18.0 (10.8%) | 26.0 (15.6%) | 55 (32.8%) | 25.8 (15.5%) | 55 (32.8%) |
| worst | 192000 | 128 | 667 | 71.4 (10.7%) | 94.1 (14.1%) | 140 (21.0%) | 94.0 (14.1%) | 160 (24.0%) |
| worst | 192000 | 512 | 2667 | 285.4 (10.7%) | 337.0 (12.6%) | 383 (14.3%) | 337.3 (12.7%) | 382 (14.3%) |

CPU = thread CPU time (`CLOCK_THREAD_CPUTIME_ID`, 42 ns resolution measured by the reviewer); wall = `steady_clock`.

## Assessment against MASTER_PLAN §12 target
- Target: 48 kHz / 128 / 6 voices, p99 ≤ 50 % of the buffer (Normal quality).
- Result on this M2, engine only: **worst-case p99 3.6 %, typical 3.3 %** — met with wide margin *for the current feature set*.
- Cost ≈ 0.1 µs per voice-sample, linear in sample rate (192 kHz worst-case p99 ≈ 14 %).
- In this run wall-clock and thread-CPU columns agree closely (no scheduling outliers). An earlier, unarchived run under heavy load (load ≈ 12, parallel build) showed wall maxima of ~1.9 ms while thread-CPU maxima stayed ≈ 0.15 ms; that observation motivated recording both clocks but is not part of the evidence here.

## Not yet measured
- Apple **M1** (target hardware), an idle machine, plug-in processBlock overhead inside a DAW, effects, oversampling, Slop/Vintage, GUI open.
- Profiling (hot spots) — required before any optimisation (MASTER_PLAN §7).

## Reproduce
```bash
cmake --preset dsp-only && cmake --build --preset dsp-only --target nocturne_bench
out=docs/validation/bench/$(date +%F)-$(sysctl -n machdep.cpu.brand_string | tr ' ' '-' | tr 'A-Z' 'a-z')
mkdir -p "$out"
for sr in 44100 48000 96000 192000; do for b in 32 128 512; do
  ./build/dsp-only/nocturne_bench $sr $b 10 --worst --json "$out/worst_${sr}_${b}.json"
done; done
./build/dsp-only/nocturne_bench 48000 128 20 --typical --json "$out/typical_48000_128.json"
```
