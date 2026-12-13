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

## After NOC-DSP-LPF-002 part 2b (Newton LPF at 2x in every voice)
Same machine and scenario, build of branch `feature/22-newton-in-voice` (base c7cbe4d, Slop merged but not in the scenario), load average ≈ 3.6. Raw results: [`bench/2026-12-12-apple-m2-newton-lpf/`](bench/2026-12-12-apple-m2-newton-lpf/).

| mode | sample rate | block | budget µs | CPU p50 | CPU p99 | CPU max | wall p99 | wall max |
|---|---|---|---|---|---|---|---|---|
| typical | 48000 | 128 | 2667 | 325.2 (12.2%) | 363.8 (13.6%) | 442.1 (16.6%) | 363.7 (13.6%) | 483.1 (18.1%) |
| worst | 44100 | 32 | 726 | 82.9 (11.4%) | 106.5 (14.7%) | 179.1 (24.7%) | 106.4 (14.7%) | 184.9 (25.5%) |
| worst | 44100 | 128 | 2902 | 337.0 (11.6%) | 397.8 (13.7%) | 549.2 (18.9%) | 405.7 (14.0%) | 2117 (72.9%) |
| worst | 44100 | 512 | 11610 | 1363 (11.7%) | 1471 (12.7%) | 1759 (15.2%) | 1473 (12.7%) | 1790 (15.4%) |
| worst | 48000 | 32 | 667 | 83.9 (12.6%) | 107.2 (16.1%) | 129.8 (19.5%) | 107.3 (16.1%) | 154.8 (23.2%) |
| worst | 48000 | 128 | 2667 | 337.2 (12.6%) | 382.7 (14.4%) | 430.7 (16.2%) | 382.5 (14.3%) | 433.4 (16.3%) |
| worst | 48000 | 512 | 10667 | 1364 (12.8%) | 1483 (13.9%) | 1667 (15.6%) | 1486 (13.9%) | 1772 (16.6%) |
| worst | 96000 | 32 | 333 | 83.8 (25.2%) | 102.9 (30.9%) | 137.7 (41.3%) | 102.9 (30.9%) | 1347 (404.0%) |
| worst | 96000 | 128 | 1333 | 334.5 (25.1%) | 383.5 (28.8%) | 425.0 (31.9%) | 383.4 (28.8%) | 442.5 (33.2%) |
| worst | 96000 | 512 | 5333 | 1353 (25.4%) | 1458 (27.3%) | 1639 (30.7%) | 1458 (27.3%) | 1639 (30.7%) |
| worst | 192000 | 32 | 167 | 82.5 (49.5%) | 100.3 (60.2%) | 147.4 (88.5%) | 100.2 (60.1%) | 172.9 (103.7%) |
| worst | 192000 | 128 | 667 | 330.6 (49.6%) | 370.8 (55.6%) | 658.8 (98.8%) | 370.9 (55.6%) | 1290 (193.5%) |
| worst | 192000 | 512 | 2667 | 1335 (50.1%) | 1430 (53.6%) | 1627 (61.0%) | 1430 (53.6%) | 1627 (61.0%) |

- 48 kHz / 128 worst-case p99 goes from 3.6 % to about 14 % of the buffer: the target (≤ 50 %) is still met. The filter is now most of the engine's cost (about 310 ns per voice-sample, `tools/analysis/lpf_compare`).
- Cost stays linear in sample rate (the filter always runs at 2x the host rate). **192 kHz is at risk:** worst-case p99 is above half the buffer, and the thread-CPU maximum reaches 88.5 % at 192k/32 and 98.8 % at 192k/128. 192 kHz has no target in MASTER_PLAN, but a quality mode (NOC-DSP-OSC-006, #24) or profiling (NOC-PERF-001) should address it.
- The wall-clock maxima of 404 % (96k/32), 193.5 % (192k/128), 103.7 % (192k/32) and 72.9 % (44.1k/128) are scheduling outliers (the thread was descheduled): in each of those rows the thread-CPU maximum stays far lower (below 100 %), and the p99 columns of both clocks agree.
- The control-signal delays added in review (LPF, HPF and VCA controls aligned with the filter latency) cost nothing measurable: a rerun of 48k/128 worst gives thread-CPU p99 384.5 µs (14.4 %).

## After NOC-DSP-OSC-006 part 1 (LPF at 1x from 176.4 kHz, #24)

Same machine and tool: a software benchmark on the dev M2, not a hardware measurement. Engine built from the PR #132 branch. Raw JSON: `docs/validation/bench/2026-12-12-apple-m2-osc006/`. Thread-CPU columns; % of the real-time budget:

| mode | sample rate | block | CPU p50 | CPU p99 | CPU max | p99 before (2x, #122) |
|---|---|---|---|---|---|---|
| worst | 48000 | 128 | 334.1 (12.5%) | 395.2 (14.8%) | 551.6 (20.7%) | 14.4 % |
| worst | 96000 | 128 | 333.8 (25.0%) | 391.9 (29.4%) | 421.8 (31.6%) | — |
| worst | 176400 | 128 | 185.7 (25.6%) | 222.0 (30.6%) | 455.2 (62.7%) | — |
| worst | 192000 | 32 | 46.5 (27.9%) | 60.3 (36.2%) | 86.6 (51.9%) | 60.2 % |
| worst | 192000 | 128 | 185.3 (27.8%) | 221.8 (33.3%) | 269.8 (40.5%) | 55.6 % |
| worst | 192000 | 512 | 741.0 (27.8%) | 842.8 (31.6%) | 928.7 (34.8%) | 53.6 % |

- At 176.4–192 kHz the voice LPF runs at 1x, so its cost per second of audio halves. The 192 kHz worst-case p99 goes from about 55 % of the buffer to about 33 %. Run to run, p99 varies by a couple of points on this busy machine; the first run for the PR gave 35.0 % at 192k/128.
- 44.1–96 kHz still run at 2x. The 48 kHz row matches the earlier 14.4 %.
- **Why optimise without a profile.** MASTER_PLAN asks for profiling before optimising. Here the hot spot was already shown by an A/B benchmark: adding the 2x LPF (#122) took 48k/128 worst-case p99 from 3.6 % to about 14 %. This change removes half of that work at the top rates and changes nothing else.
- **Not free.** At the same 192 kHz host rate, 1x lets hot input (about ±10) alias more than 2x did: up to about 25–30 dB more; at ±4 the gap is about 24 dB but still near −130 dB, simulated in the PR #132 review. It is inaudible at today's voice levels (±2 at most). At 192 kHz the aliases are exactly those of a 96 kHz host at 2x, which is what `kOneXRate` is chosen for (`LPF_MODELS.md`).
- 1x at 88.2–96 kHz was rejected: at a 20 kHz cutoff the self-oscillation mode-locks (ratio 0.80 instead of 0.851). The 96 kHz test pins this ("NewtonLowpass: 96 kHz host keeps the self-oscillation ratio"), and 96 kHz already has room (p99 about 30 %).

## Full output chain, every quality mode, profile (2026-12-13)

Software benchmark on the same dev M2, **heavily loaded** (load average 18–58, recorded per row), not a hardware measurement. New `full` and `unison` scenarios add LFO and aftertouch to every destination, glide, Slop + Vintage, and the plug-in's chain (distortion -> effects A + B -> Master Volume -> output stage). Method, full table, profile and follow-ups: [`docs/perf/BENCHMARK.md`](../perf/BENCHMARK.md). Raw JSON: [`bench/2026-12-13-apple-m2-full/`](bench/2026-12-13-apple-m2-full/).

| scenario | quality | rate / block | CPU mean | CPU p50 | CPU p99 |
|---|---|---|---|---|---|
| full (chorus + hall, distortion 0.6) | Normal | 48000 / 128 | 725 (27.2%) | 566 (21.2%) | 1180 (44.3%) |
| full | High | 48000 / 128 | 944 (35.4%) | 797 (29.9%) | 1508 (56.6%) |
| unison | Normal | 48000 / 128 | 858 (32.2%) | 718 (26.9%) | 1182 (44.3%) |
| full | Normal | 96000 / 128 | 555 (41.6%) | 556 (41.7%) | 626 (46.9%) |
| full | Normal | 192000 / 128 | 317 (47.6%) | 317 (47.5%) | 357 (53.5%) |

- The target point (48k / 128 / 6 voices / Normal) stays under 50 % at p99 even on the loaded machine, with less margin than the engine-only rows suggested. p99 is inflated by the load (worst / Eco p50 is 394 µs here vs 334 µs on 2026-12-12), so quote these as an upper bound. High quality (p99 57 %) and 192 kHz (p99 54 %) go over half the buffer under this load.
- Profile: the voice engine is 89 % of the time, the voice LPF alone about half (libm `tanh` ≈ 28 %); distortion 8 %, effects 3 %.
- A ctest guard (`perf.cpu_guard_48k_128_6voices`) now catches dropout-level regressions in optimised builds. It fails when the full patch costs 9x or more of a fixed reference workload timed on the same thread; today that reads 3.3–4.5 on performance cores and about 6 on efficiency cores (see BENCHMARK.md).

## Not yet measured
- Apple **M1** (target hardware), a quiet machine for the full chain, plug-in processBlock overhead inside a DAW, GUI open.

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
