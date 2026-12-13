// CPU guard (NOC-PERF-001): a floor against dropout-level CPU regressions of the
// 6-voice worst-case patch with the whole output chain (BenchRig "full": all
// sources, sync, Poly Mod, LFO + aftertouch to every destination, Slop/Vintage,
// distortion, chorus + hall, Master Volume, output stage) at 48 kHz / 128 samples,
// Normal oscillator quality. It is NOT a detector for 30-50 % regressions: use
// nocturne_bench A/B runs for those (docs/perf/BENCHMARK.md).
//
// Metric: render cost relative to a fixed reference workload timed in the same
// thread, interleaved block by block (render one block, then run the reference
// once). The absolute real-time ratio depends on which core the scheduler picks
// and at what clock: on the dev M2 it read 0.30-0.85 for the same code depending
// on load and core type. The relative cost cancels clock speed and migration
// (both workloads run on the same core within microseconds of each other); what
// is left is the performance-vs-efficiency core difference in how well the DSP
// uses the wider core.
//
// Calibration (dev Apple M2, 2026-12-13, load average 25-120 from parallel builds):
//   performance cores (QoS user-interactive): relative cost 3.3-4.5 (absolute ratio 0.30-0.33)
//   efficiency cores (`taskpolicy -c background`): relative cost 5.8-6.1 (absolute 0.42-0.85)
// Limit 9: 1.5x above the worst efficiency-core value seen, 2-2.7x above the
// performance-core values. The best of 7 repetitions is checked, so one run hit by a
// burst of contention (which slows the cache-heavy render more than the reference)
// does not fail it. That is what was observed on one machine, not a proof: a host that
// slows the render far more than the reference could still trip it. It fails when the
// patch gets about 2.7x (P cores, 9 / 3.3) to 1.5x (E cores, 9 / 5.8) more expensive.
// Data points: rendering every block twice (exactly 2x, reviewer's mutant) read 6.64 on
// P cores (passes) and 11.33 on E cores (fails); a busy loop of 2000 float adds per
// sample (about 3x) read 10.0-10.4 (P) and 11.0 (E), both failing.
// CI prints this test's output on every run (ci.yml); collect ~10 CI values before
// treating the limit as settled.
//
// Only enforced in optimised builds without sanitizers (NOCTURNE_PERF_GUARD_ENFORCE,
// set by CMake); elsewhere it exits 77 at once, which ctest records as skipped.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../../tools/benchmarking/BenchRig.h"

namespace
{
volatile double sink = 0.0;
volatile double seed = 0.1; // read each call, so the compiler cannot hoist or fold the reference

/** Fixed reference workload: a dependent chain of libm tanh / exp2 and FMAs, the
    same kinds of operations that dominate the voice filter. About 150-200 us on
    the dev M2's performance cores (145 us at low load). Never change it without re-calibrating kLimit. */
double referenceWork() noexcept
{
    double x = seed, y = 0.2;
    for (int i = 0; i < 4000; ++i)
    {
        x = std::tanh (x * 1.7 + 0.3 * y);
        y = y * 0.999 + std::exp2 (-std::abs (x)) * 1.0e-3;
    }
    return x + y;
}
} // namespace

int main()
{
#if ! defined(NOCTURNE_PERF_GUARD_ENFORCE)
    std::printf ("SKIP: not an optimised build without sanitizers; timing not enforced\n");
    return 77;
#else
    using namespace nocturne::bench;
    constexpr double kLimit = 9.0; // render cost / reference cost, see the calibration above
    constexpr int kRepeats = 7;

    Config cfg;
    cfg.sampleRate = 48000.0;
    cfg.block = 128;
    cfg.scenario = Scenario::full;
    cfg.quality = 1;
    cfg.fxA = nocturne::dsp::fx::Type::chorus;
    cfg.fxB = nocturne::dsp::fx::Type::hall;
    cfg.distortion = 0.6;
    const int blocks = (int) (cfg.sampleRate / cfg.block); // 1 s of audio
    const double budgetUs = 1.0e6 * cfg.block / cfg.sampleRate;

    preferPerformanceCores();
    const ScopedFlushToZero ftz;
    std::printf ("load average (1 min): %.1f\n", loadAverage1m());
    double best = 1.0e9;
    for (int k = 0; k < kRepeats; ++k)
    {
        Rig rig (cfg);
        for (int i = 0; i < 200; ++i)
            rig.renderBlock();
        sink = referenceWork();
        double renderUs = 0.0, refUs = 0.0, energy = 0.0;
        for (int i = 0; i < blocks; ++i)
        {
            const double c0 = threadCpuUs();
            rig.renderBlock();
            const double c1 = threadCpuUs();
            sink = referenceWork();
            const double c2 = threadCpuUs();
            renderUs += c1 - c0;
            refUs += c2 - c1;
            const float s = rig.outLeft()[(size_t) (i % cfg.block)];
            energy += (double) s * s;
        }
        if (rig.activeVoices() != 6 || ! (energy > 0.0) || ! std::isfinite (energy))
        {
            std::printf ("FAIL: scenario did not render 6 voices of finite audio (voices %d)\n", rig.activeVoices());
            return 1;
        }
        const double relative = renderUs / refUs;
        std::printf ("run %d: render %.1f us/block (absolute real-time ratio %.3f), reference %.1f us -> relative cost %.2f\n",
                     k + 1, renderUs / blocks, renderUs / blocks / budgetUs, refUs / blocks, relative);
        best = std::min (best, relative);
    }
    std::printf ("best relative cost %.2f, limit %.1f\n", best, kLimit);
    if (! (best < kLimit))
    {
        std::printf ("FAIL: the 6-voice full-chain render costs %.1fx the reference workload (limit %.1fx)\n", best, kLimit);
        return 1;
    }
    return 0;
#endif
}
