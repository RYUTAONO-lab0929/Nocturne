// nocturne_bench — real-time CPU benchmark for the JUCE-free engine (NOC-PERF-001).
// Measures the wall-clock time of every audio block while 6 voices play, and
// reports percentiles as a fraction of the block's real-time budget.
// usage: nocturne_bench [sampleRate=48000] [blockSize=128] [seconds=20] [--worst|--typical] [--json out.json]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <time.h>

#include "dsp/voices/SynthEngine.h"

int main (int argc, char** argv)
{
    double sr = 48000.0;
    int block = 128;
    double seconds = 20.0;
    bool worst = true;
    const char* jsonPath = nullptr;
    int positional = 0;
    for (int i = 1; i < argc; ++i)
    {
        if (! std::strcmp (argv[i], "--worst")) worst = true;
        else if (! std::strcmp (argv[i], "--typical")) worst = false;
        else if (! std::strcmp (argv[i], "--json") && i + 1 < argc) jsonPath = argv[++i];
        else if (positional == 0) { sr = std::atof (argv[i]); ++positional; }
        else if (positional == 1) { block = std::atoi (argv[i]); ++positional; }
        else if (positional == 2) { seconds = std::atof (argv[i]); ++positional; }
        else { std::fprintf (stderr, "error: unexpected argument '%s'\n", argv[i]); return 2; }
    }
    if (sr < 8000 || sr > 384000 || block < 1 || block > 8192 || seconds <= 0)
    {
        std::fprintf (stderr, "error: invalid arguments\n");
        return 2;
    }

    nocturne::dsp::SynthEngine engine;
    engine.prepare (sr, block);
    nocturne::dsp::SynthParams p;
    p.osc2.level = 0.7f;
    p.subLevel = 0.5f;
    p.lpfCutoffHz = 2000.0f;
    p.lpfResonance = 0.5f;
    p.ampEnv = { 0.01f, 0.5f, 1.0f, 0.5f };
    if (worst)
    {
        // every per-sample path that exists on this branch is active
        p.noiseLevel = 0.2f;
        p.osc1Sync = true;
        p.polyMod = { 0.3f, 0.2f, true, true, true, true, true };
        p.lpfEnvAmount = 0.5f;
        p.hpfCutoffHz = 80.0f;
    }
    engine.setParams (p);
    for (int n : { 48, 52, 55, 59, 62, 67 })
        engine.noteOn (n, 0.8f);

    std::vector<float> l ((size_t) block), r ((size_t) block);
    const int blocks = (int) (seconds * sr / block);
    std::vector<double> us, cpu;
    us.reserve ((size_t) blocks);
    cpu.reserve ((size_t) blocks);
    // Thread CPU time excludes time the OS spent running other work, which
    // separates DSP cost from scheduling noise on a busy machine.
    auto threadCpuUs = [] {
        timespec ts {};
        clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
        return ts.tv_sec * 1.0e6 + ts.tv_nsec / 1.0e3;
    };
    for (int i = 0; i < 200; ++i) // warm-up
        engine.render (l.data(), r.data(), block);
    for (int i = 0; i < blocks; ++i)
    {
        const double c0 = threadCpuUs();
        const auto t0 = std::chrono::steady_clock::now();
        engine.render (l.data(), r.data(), block);
        const auto t1 = std::chrono::steady_clock::now();
        cpu.push_back (threadCpuUs() - c0);
        us.push_back (std::chrono::duration<double, std::micro> (t1 - t0).count());
    }
    if (engine.activeVoiceCount() != 6)
    {
        std::fprintf (stderr, "error: expected 6 active voices, got %d\n", engine.activeVoiceCount());
        return 1;
    }
    std::sort (us.begin(), us.end());
    std::sort (cpu.begin(), cpu.end());
    const double budget = 1.0e6 * block / sr;
    auto pctOf = [] (const std::vector<double>& v, double q) {
        return v[(size_t) std::min ((double) v.size() - 1, q * (double) v.size())];
    };
    auto pct = [&] (double q) { return pctOf (us, q); };
    const double p50 = pct (0.50), p99 = pct (0.99), mx = us.back();
    const double c50 = pctOf (cpu, 0.50), c99 = pctOf (cpu, 0.99), cmx = cpu.back();
    std::printf ("config: %.0f Hz, block %d, 6 voices, %s, %d blocks\n", sr, block, worst ? "worst-case" : "typical", blocks);
    std::printf ("budget %.1f us | p50 %.1f us (%.1f%%) | p99 %.1f us (%.1f%%) | max %.1f us (%.1f%%)\n", budget, p50,
                 100 * p50 / budget, p99, 100 * p99 / budget, mx, 100 * mx / budget);
    std::printf ("thread CPU    | p50 %.1f us (%.1f%%) | p99 %.1f us (%.1f%%) | max %.1f us (%.1f%%)\n", c50,
                 100 * c50 / budget, c99, 100 * c99 / budget, cmx, 100 * cmx / budget);
    if (jsonPath)
    {
        FILE* f = std::fopen (jsonPath, "w");
        if (! f) { std::fprintf (stderr, "error: cannot write %s\n", jsonPath); return 1; }
        std::fprintf (f, "{\"sample_rate\":%.0f,\"block\":%d,\"voices\":6,\"mode\":\"%s\",\"blocks\":%d,"
                         "\"budget_us\":%.3f,\"p50_us\":%.3f,\"p99_us\":%.3f,\"max_us\":%.3f,\"p99_fraction\":%.5f,"
                         "\"cpu_p50_us\":%.3f,\"cpu_p99_us\":%.3f,\"cpu_max_us\":%.3f,\"cpu_p99_fraction\":%.5f}\n",
                     sr, block, worst ? "worst" : "typical", blocks, budget, p50, p99, mx, p99 / budget, c50, c99, cmx,
                     c99 / budget);
        std::fclose (f);
    }
    return 0;
}
