// nocturne_bench — real-time CPU benchmark for the JUCE-free engine (NOC-PERF-001).
// Measures every audio block while 6 voices play and reports wall-clock and
// thread-CPU percentiles as a fraction of the block's real-time budget.
// usage: nocturne_bench [sampleRate=48000] [blockSize=128] [seconds=20] [--worst|--typical] [--quality 0|1|2] [--json out.json]
// --quality: oscillator quality (0 Eco, the default here; 1 Normal; 2 High), NOC-DSP-OSC-006 part 3.
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <time.h>

#include "dsp/voices/SynthEngine.h"

namespace
{
bool parseNumber (const char* s, double& out)
{
    char* end = nullptr;
    errno = 0;
    const double v = std::strtod (s, &end);
    if (end == s || *end != '\0' || errno != 0 || ! std::isfinite (v))
        return false;
    out = v;
    return true;
}

double threadCpuUs()
{
    timespec ts {};
    clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
    return (double) ts.tv_sec * 1.0e6 + (double) ts.tv_nsec / 1.0e3;
}

double percentile (const std::vector<double>& sorted, double q)
{
    const size_t idx = (size_t) std::min ((double) sorted.size() - 1.0, q * (double) sorted.size());
    return sorted[idx];
}

int usage (const char* msg)
{
    std::fprintf (stderr,
                  "error: %s\nusage: nocturne_bench [sampleRate] [blockSize] [seconds] [--worst|--typical] [--quality 0|1|2] [--json out.json]\n",
                  msg);
    return 2;
}
} // namespace

int main (int argc, char** argv)
{
    double sr = 48000.0, blockD = 128.0, seconds = 20.0;
    bool worst = true;
    int quality = 0;
    const char* jsonPath = nullptr;
    int positional = 0;
    for (int i = 1; i < argc; ++i)
    {
        if (! std::strcmp (argv[i], "--worst"))
            worst = true;
        else if (! std::strcmp (argv[i], "--typical"))
            worst = false;
        else if (! std::strcmp (argv[i], "--quality"))
        {
            if (i + 1 >= argc || std::strlen (argv[i + 1]) != 1 || argv[i + 1][0] < '0' || argv[i + 1][0] > '2')
                return usage ("--quality needs 0, 1 or 2");
            quality = argv[++i][0] - '0';
        }
        else if (! std::strcmp (argv[i], "--json"))
        {
            if (i + 1 >= argc || argv[i + 1][0] == '-')
                return usage ("--json needs a file path");
            jsonPath = argv[++i];
        }
        else
        {
            double* slot = positional == 0 ? &sr : positional == 1 ? &blockD : positional == 2 ? &seconds : nullptr;
            if (slot == nullptr)
                return usage ("too many arguments");
            if (! parseNumber (argv[i], *slot))
                return usage ("arguments must be plain numbers");
            ++positional;
        }
    }
    if (sr < 8000 || sr > 384000 || blockD < 1 || blockD > 8192 || blockD != std::floor (blockD) || seconds <= 0)
        return usage ("out of range (8000..384000 Hz, integer block 1..8192, seconds > 0)");
    const int block = (int) blockD;
    const double blocksD = seconds * sr / block;
    if (blocksD < 1.0 || blocksD > 1.0e8)
        return usage ("duration must cover 1 .. 1e8 blocks");
    const int blocks = (int) blocksD;

    // Open the report file before measuring, so a bad path fails fast.
    FILE* json = nullptr;
    if (jsonPath && ! (json = std::fopen (jsonPath, "w")))
    {
        std::fprintf (stderr, "error: cannot write %s\n", jsonPath);
        return 1;
    }

    nocturne::dsp::SynthEngine engine;
    engine.prepare (sr, block);
    nocturne::dsp::SynthParams p;
    p.osc2.level = 0.7f;
    p.subLevel = 0.5f;
    p.lpfCutoffHz = 2000.0f;
    p.lpfResonance = 0.5f;
    p.ampEnv = { 0.01f, 0.5f, 1.0f, 0.5f };
    p.oscQuality = quality;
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
    std::vector<double> us, cpu;
    us.reserve ((size_t) blocks);
    cpu.reserve ((size_t) blocks);
    double energy = 0.0; // consumed below so the render cannot be optimised away
    for (int i = 0; i < 200; ++i) // warm-up (attack finishes, caches warm)
        engine.render (l.data(), r.data(), block);
    for (int i = 0; i < blocks; ++i)
    {
        const double c0 = threadCpuUs();
        const auto t0 = std::chrono::steady_clock::now();
        engine.render (l.data(), r.data(), block);
        const auto t1 = std::chrono::steady_clock::now();
        cpu.push_back (threadCpuUs() - c0);
        us.push_back (std::chrono::duration<double, std::micro> (t1 - t0).count());
        const float s = l[(size_t) (i % block)];
        energy += (double) s * s;
    }
    if (engine.activeVoiceCount() != 6)
    {
        std::fprintf (stderr, "error: expected 6 active voices, got %d\n", engine.activeVoiceCount());
        return 1;
    }
    if (! (energy > 0.0) || ! std::isfinite (energy))
    {
        std::fprintf (stderr, "error: engine output was silent or non-finite\n");
        return 1;
    }
    std::sort (us.begin(), us.end());
    std::sort (cpu.begin(), cpu.end());
    const double budget = 1.0e6 * block / sr;
    const double p50 = percentile (us, 0.50), p99 = percentile (us, 0.99), mx = us.back();
    const double c50 = percentile (cpu, 0.50), c99 = percentile (cpu, 0.99), cmx = cpu.back();
    std::printf ("config: %.0f Hz, block %d, 6 voices, %s, quality %d, %d blocks, budget %.1f us\n", sr, block,
                 worst ? "worst-case" : "typical", quality, blocks, budget);
    std::printf ("wall clock | p50 %.1f us (%.1f%%) | p99 %.1f us (%.1f%%) | max %.1f us (%.1f%%)\n", p50,
                 100 * p50 / budget, p99, 100 * p99 / budget, mx, 100 * mx / budget);
    std::printf ("thread CPU | p50 %.1f us (%.1f%%) | p99 %.1f us (%.1f%%) | max %.1f us (%.1f%%)\n", c50,
                 100 * c50 / budget, c99, 100 * c99 / budget, cmx, 100 * cmx / budget);
    if (json)
    {
        const int w = std::fprintf (json,
                                    "{\"sample_rate\":%.0f,\"block\":%d,\"voices\":6,\"mode\":\"%s\",\"quality\":%d,\"blocks\":%d,"
                                    "\"budget_us\":%.3f,\"p50_us\":%.3f,\"p99_us\":%.3f,\"max_us\":%.3f,"
                                    "\"p99_fraction\":%.5f,\"cpu_p50_us\":%.3f,\"cpu_p99_us\":%.3f,"
                                    "\"cpu_max_us\":%.3f,\"cpu_p99_fraction\":%.5f}\n",
                                    sr, block, worst ? "worst" : "typical", quality, blocks, budget, p50, p99, mx, p99 / budget,
                                    c50, c99, cmx, c99 / budget);
        const int c = std::fclose (json);
        if (w < 0 || c != 0)
        {
            std::fprintf (stderr, "error: failed writing %s\n", jsonPath);
            return 1;
        }
    }
    return 0;
}
