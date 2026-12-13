# 2026-12-13, Apple M2, full output chain

Local engineering benchmark of Nocturne's software (`tools/benchmarking/nocturne_bench`), not hardware MEASURED data, not an M1.

- Machine: Apple M2 (4 performance + 4 efficiency cores), 16 GB, macOS 26.6.
- Build: `dsp-only` preset (Release, `-O3 -DNDEBUG`), Apple clang 21.0.0, arm64. Branch `feature/63-cpu-benchmark` (base main 5ed6f81). Flush-to-zero on; the thread asks for QoS user-interactive.
- Machine load: **heavy**. The 1-minute load average was 18–58 while these files were written (parallel builds of other branches). Each JSON row records its own `load_avg_1m`.
- Files: `suite_48000_128.json` (`--suite`, 10 s of audio per row) and `full_q1_<rate>_<block>.json` (`--scenario full --quality 1`, 10 s).
- How to read and reproduce: [`docs/perf/BENCHMARK.md`](../../../perf/BENCHMARK.md).
