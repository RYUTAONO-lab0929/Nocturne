// CPU guard (NOC-PERF-001): the 6-voice worst-case patch with the whole output
// chain (BenchRig "full": all sources, sync, Poly Mod, LFO + aftertouch to every
// destination, Slop/Vintage, distortion, chorus + hall, Master Volume, output
// stage) at 48 kHz / 128 samples, Normal oscillator quality, must cost less
// than half of real time.
//
// Metric and threshold (see docs/perf/BENCHMARK.md, "CPU guard"):
//  - mean thread-CPU time per block / block duration, over 375 blocks (1 s of
//    audio), best of 3 repetitions. Thread CPU excludes time the thread was
//    descheduled; the mean (not p99) and the best of 3 ignore core migrations and
//    one-off stalls, so a busy CI runner cannot fail it by noise alone.
//  - limit 0.5 = the MASTER_PLAN target (p99 <= 50 % of the buffer, Normal), applied
//    to the mean. On the dev Apple M2 this metric is about 0.18-0.20 even with the
//    machine heavily loaded, so the limit leaves ~2.5x headroom for slower runners
//    (GitHub macos-15 M1 VMs). It fails when the engine gets ~2.5x more expensive,
//    which would also break the p99 target.
// Only enforced in optimised builds without sanitizers (NOCTURNE_PERF_GUARD_ENFORCE,
// set by CMake): Debug / ASan timings say nothing about real-time cost. Elsewhere
// the test reports and exits 77, which ctest records as skipped.
#include <algorithm>
#include <cstdio>

#include "../../tools/benchmarking/BenchRig.h"

int main()
{
    using namespace nocturne::bench;
    constexpr double kLimit = 0.5;
    constexpr int kRepeats = 3;

    Config cfg;
    cfg.sampleRate = 48000.0;
    cfg.block = 128;
    cfg.scenario = Scenario::full;
    cfg.quality = 1;
    cfg.fxA = nocturne::dsp::fx::Type::chorus;
    cfg.fxB = nocturne::dsp::fx::Type::hall;
    cfg.distortion = 0.6;
    const int blocks = (int) (cfg.sampleRate / cfg.block); // 1 s of audio

    preferPerformanceCores();
    double best = 1.0e9;
    for (int k = 0; k < kRepeats; ++k)
    {
        const Result r = measure (cfg, blocks);
        if (! r.ok())
        {
            std::printf ("FAIL: scenario did not render 6 voices of finite audio (voices %d)\n", r.activeVoices);
            return 1;
        }
        const double ratio = r.cpu.mean / r.budgetUs;
        std::printf ("run %d: thread-CPU mean %.1f us, p99 %.1f us of %.1f us -> real-time ratio %.3f (p99 %.3f)\n", k + 1,
                     r.cpu.mean, r.cpu.p99, r.budgetUs, ratio, r.cpu.p99 / r.budgetUs);
        best = std::min (best, ratio);
    }
    std::printf ("best mean real-time ratio %.3f, limit %.2f\n", best, kLimit);
#if defined(NOCTURNE_PERF_GUARD_ENFORCE)
    if (! (best < kLimit))
    {
        std::printf ("FAIL: 6-voice full-chain render costs %.0f %% of real time (limit %.0f %%)\n", 100 * best, 100 * kLimit);
        return 1;
    }
    return 0;
#else
    std::printf ("SKIP: not an optimised build without sanitizers; timing not enforced\n");
    return 77;
#endif
}
