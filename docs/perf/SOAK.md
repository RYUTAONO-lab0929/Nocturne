# Stress and long-run soak (NOC-QA-003, #64)

Checks that Nocturne's audio path stays correct over a long, hostile session: no NaN/Inf, no
runaway level, no DC build-up, no voice that never stops, no engine that goes silent, no
denormal stall. It renders offline, so it judges **correctness over time**; CPU time is
recorded for information only (for speed see [`BENCHMARK.md`](BENCHMARK.md)).

- Tool: `tools/stress/nocturne_soak` (JUCE-free, built by every preset).
- Rig, workload and checks: `tools/stress/SoakRig.h`.
- ctest: label `stress` (`ctest --preset dsp-only -L stress`), also run by the `asan` preset.

## What runs

`soak::Chain` is the plug-in's audio path without JUCE, step for step as
`NocturneProcessor::prepareToPlay` / `handleMidi` / `processBlock`: the parameter values
live in a `state::ParamValues` array (the table the plug-in's APVTS is built from, so every
parameter and its full range is covered), are converted with `hw::toSynthParams` at the start
of the block and after every MIDI event, MIDI is sample-accurate, then distortion -> effects A + B
(stereo, or the mono-bus fold) -> Master Volume -> output stage. Keep it in step with
`src/plugin/PluginProcessor.cpp`.

The workload is seeded (splitmix64, the same on every platform: a seed reproduces a run) and is
a random sequence of 1-6 s scenes:

| scene | what it does |
|---|---|
| storm | up to 8 note on/offs per block at random offsets, notes 0-127, velocity 0 included |
| chords | chords of 1-10 notes (more than 6 steal voices), sustain pedal toggles |
| unison | Unison on, random voice count / Chord mode and key mode, overlapping legato lines |
| sweeps | pitch wheel (full range, both ends), mod wheel and aftertouch, several events per block |
| chaos | 1-12 random parameters changed every block |
| preset | every parameter set at once (a preset change) |
| reprepare | new sample rate (44.1 / 48 / 88.2 / 96 / 176.4 / 192 kHz), new maximum block (1, 7, 32 ... 4096), 10 % on a mono bus |
| tiny | 1-3 sample blocks |
| controllers | All Sound Off (CC 120), Reset All Controllers (CC 121), All Notes Off (CC 123), host transport changes |

In every scene 25 % of blocks also move 1-3 random parameters (hosts automate while notes
play). Random parameter values hit the minimum or the maximum 15 % of the time each. Block
sizes per scene: the prepared maximum, random 1..max, odd sizes (1, 2, 3, 5, 17, 31, 63, 127,
129, 1001) or random 1-64. The host transport changes tempo (including out-of-range values,
which the clock clamps), play state and position. Flush-to-zero is on, as
`juce::ScopedNoDenormals` in `processBlock` (`--no-ftz` turns it off).

## Checks (all hard)

| check | fails when |
|---|---|
| `nonfinite` | any NaN / Inf after the engine, distortion, effects, Master Volume or output stage, or in any voice's envelope level |
| `bound` | a peak of 16 (+24 dBFS) or more before the output stage, or 1.0 or more after it |
| `subnormal` | a subnormal sample at any stage while flush-to-zero is on |
| `dc` | the output's mean over a 10 s window above 0.2 |
| `dropout` | the probe chord on a known patch is below -60 dBFS RMS or not on 5 voices |
| `stuck` | voices still active 1.5 s after the probe chord's release (about 0.25 s), or 45 s after All Notes Off |
| `alloff` | a voice still active right after All Sound Off |
| `silence` | output and Master Volume output not below -80 dBFS for 50 ms within 20 s once every voice is idle |

**Probes.** Because the engine sanitises its output (a non-finite voice sum becomes 0) and the
output stage maps NaN to 0, a voice whose state went bad would only show up as silence. So every
15 s (or a third of a shorter run) the workload stops: the parameters go to their defaults
(keeping the effect types, effects on/off, oscillator quality and stereo/mono in use) with a
short amp release, Reset All Controllers + All Notes Off, the voices must drain and the output
fall silent (this catches DC building up anywhere and tails that never end), a 5-note chord
must sound, released it must drain within 1.5 s and fall silent again, and every second probe
checks All Sound Off the same way.

**Informational, never a gate.** Per block: thread-CPU and wall-clock time / the block's real
duration, p50 / p99 / p99.9 / max for blocks of 32 samples or more (1-sample blocks are
dominated by per-block overhead and listed separately as "any block max"), and how many of them
went over budget. CPU per sample in the workload vs during the probes' decaying tails: a
denormal stall would make the tails far more expensive per sample than the workload. Offline on
a shared machine none of this is a real-time measurement.

## Run

```bash
cmake --preset dsp-only && cmake --build --preset dsp-only --target nocturne_soak
./build/dsp-only/nocturne_soak --minutes 60 --seed 64 --json soak.json   # the 1 h soak
./build/dsp-only/nocturne_soak --seconds 10 --seed 1 --quiet               # what ctest runs
```

Options: `--minutes M | --seconds S` (simulated time), `--seed N`, `--probe-every S`, `--no-ftz`,
`--inject none|nan|stuck|dc|offset|blowup`, `--inject-at S`, `--expect CHECK`, `--json FILE`,
`--quiet`. Exit code 0 = no check tripped (with `--expect`: exactly that check tripped).
A failure prints the check, the simulated time and the seed; the same seed replays the run.

## ctest

| test | what |
|---|---|
| `stress.soak_short_seed1`, `stress.soak_short_seed2` | 10 s simulated each, every check hard |
| `stress.soak_detects_nan` | `--inject nan` must trip `nonfinite` |
| `stress.soak_detects_stuck_voice` | `--inject stuck` (one probe note-off lost) must trip `stuck` |
| `stress.soak_detects_growing_dc` | `--inject dc` (offset growing 1e-6 per block) must trip `silence` |
| `stress.soak_detects_dc_offset` | `--inject offset` (constant 0.3) must trip `dc` |
| `stress.soak_detects_runaway` | `--inject blowup` (gain growing as e^3t) must trip `bound` |

Faults are injected by the rig after Master Volume, never in `src/dsp`. The tests run in the
`asan` preset too (Debug + ASan/UBSan, `UBSAN_OPTIONS=halt_on_error=1`): about 10-30 s per short
soak there, about 4 s for all seven in `dsp-only`.

## Mutation check (2026-12-13)

Temporary edits in `src/dsp`, each built and run for 60 s simulated with seeds 1, 2 and 3,
then reverted with `git checkout -- src`:

| mutant | result |
|---|---|
| `Voice::release()` ignores note 60 | **caught** by `stuck`, 3/3 seeds (first probe) |
| `AdsrEnvelope` release never reaches idle (`level < 0`) | **caught** by `stuck`, 3/3 seeds (45 s drain bound) |
| `MasterVolume` adds a DC growing 1e-9 per sample | **caught** by `silence`, 3/3 seeds |
| `Distortion` writes NaN when the amount is at its maximum | **caught** by `nonfinite`, 3/3 seeds (0.01-1.8 s) |
| `OutputStage` no longer limits | **caught** by `bound` on 1/3 seeds in 60 s: random patches rarely exceed full scale before the output stage |
| `sanitize()` lets NaN through | **not caught**, 0/3: nothing in the DSP produced a NaN for it to pass on |

## Result: 60-minute local run

**PASS: no check tripped in 60 simulated minutes.** This is a local engineering run of the
software, not hardware MEASURED data and not a real-time measurement.

- Machine: Apple M2 (4P + 4E), 16 GB, macOS 26.6, Apple clang 21.0.0, arm64, `dsp-only` preset
  (Release `-O3`), flush-to-zero on. Code: branch `feature/64-stress-tests` on main d86d342.
- Machine state: **heavily loaded** by parallel builds of other branches (1-minute load
  average 38 at the start, 21 at the end).
- Command: `nocturne_soak --minutes 60 --seed 64 --json ...`; 593 s wall (6.1x faster than real time).
- Raw JSON: [`docs/validation/soak/2026-12-13-apple-m2-60min-seed64.json`](../validation/soak/2026-12-13-apple-m2-60min-seed64.json).

| | |
|---|---|
| simulated time | 3600 s: 44.1 kHz 448 s, 48 kHz 505 s, 88.2 kHz 499 s, 96 kHz 603 s, 176.4 kHz 688 s, 192 kHz 854 s |
| blocks | 7 407 716, sizes 1-4096; 148 prepares (sample-rate / block-size / mono-bus changes) |
| workload | 5 115 511 MIDI events, 8 932 429 parameter changes |
| probes | 221 (All Notes Off drain, chord, release drain, silence; 110 with All Sound Off) |
| NaN / Inf | 0 at every stage and in every envelope |
| subnormal samples | 0 |
| peaks | engine 7.67, distortion 7.67, effects 5.85, Master Volume 4.89 (limit 16); output stage < 1 |
| largest \|DC\| over 10 s | 0.0095 (limit 0.2) |
| probe chord, lowest RMS | 0.024 (-32 dBFS; limit -60 dBFS) |
| slowest drain after release | 0.153 s (limit 1.5 s) |
| slowest return to silence | 2.71 s (limit 20 s) |
| CPU per sample, workload vs tails | 1.28 µs vs 0.22 µs: no denormal stall |
| thread CPU / real time, blocks >= 32 | p50 0.060, p99 0.61, p99.9 0.95, max 2.44; 2553 blocks over budget |
| wall / real time, blocks >= 32 | p50 0.060, p99 0.69, p99.9 3.5, max 343; 13 145 blocks over budget |

Reading the timing rows: they are informational and come from a machine with load 21-38. The tool
does not break the over-budget blocks down by rate or patch (INFERRED: most are high-rate blocks
on the heaviest random patches, Oscillator Quality High with every modulation path on, where
`BENCHMARK.md` already shows about half the budget used on a quieter machine); the huge wall-clock maxima are the
thread being descheduled (thread CPU max 2.4 vs wall max 343). They say nothing about a
host on a quiet machine; use `nocturne_bench` for that.

Notes from the run:
- The engine output reached 7.67 (+17.7 dBFS) before the output stage on extreme random patches
  (resonance, sub, noise and both oscillators at full, unison). It is finite and bounded, and the
  output stage brings it under full scale, but it is far above the -1 dBFS knee.
- With `--no-ftz` (5 min, seed 64, informational) the stages produced 2.5 million subnormal
  samples, yet CPU per sample in the tails stayed below the workload's (0.25 vs 1.26 µs) and no
  check tripped. The plug-in always runs with flush-to-zero (`juce::ScopedNoDenormals`).
