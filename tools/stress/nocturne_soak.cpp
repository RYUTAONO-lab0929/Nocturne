// nocturne_soak: long-run stress render of the whole audio path (NOC-QA-003, #64).
// See tools/stress/SoakRig.h for the workload and the checks, docs/perf/SOAK.md for usage.
//
//   nocturne_soak [--minutes M | --seconds S] [--seed N] [--probe-every S] [--no-ftz]
//                 [--inject none|nan|stuck|dc|offset|blowup|subnormal|alloff|dropout|cold|warm] [--inject-at S] [--expect CHECK]
//                 [--json FILE] [--quiet]
//
// Exit code: 0 when no check tripped (or, with --expect, when exactly that check
// tripped), 1 otherwise, 2 on bad arguments.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "SoakRig.h"

using namespace nocturne;

namespace
{
int usage()
{
    std::fprintf (stderr,
                  "usage: nocturne_soak [--minutes M | --seconds S] [--seed N] [--probe-every S] [--no-ftz]\n"
                  "                     [--inject none|nan|stuck|dc|offset|blowup|subnormal|alloff|dropout|cold|warm] [--inject-at S] [--expect CHECK]\n"
                  "                     [--json FILE] [--quiet]\n");
    return 2;
}

void writeJson (const char* path, const soak::Options& o, const soak::Summary& s, double cpu[4], double wall[4], double loadEnd)
{
    FILE* f = std::fopen (path, "w");
    if (! f)
    {
        std::fprintf (stderr, "cannot write %s\n", path);
        return;
    }
    std::fprintf (f, "{\n  \"seed\": %llu, \"ftz\": %s, \"inject\": \"%s\",\n", (unsigned long long) o.seed, o.ftz ? "true" : "false",
                  soak::injectName (o.inject));
    std::fprintf (f, "  \"passed\": %s, \"check\": \"%s\", \"message\": \"%s\", \"failed_at_s\": %.3f,\n", s.failed ? "false" : "true",
                  s.check, s.message, s.failedAt);
    std::fprintf (f, "  \"simulated_s\": %.3f, \"wall_s\": %.1f, \"load_avg_1m_end\": %.2f,\n", s.seconds, s.wallSeconds, loadEnd);
    std::fprintf (f, "  \"blocks\": %ld, \"events\": %ld, \"param_changes\": %ld, \"probes\": %ld, \"prepares\": %ld,\n", s.blocks,
                  s.events, s.paramChanges, s.probes, s.reprepares);
    std::fprintf (f, "  \"block_min\": %ld, \"block_max\": %ld,\n  \"seconds_per_rate\": {", s.minBlockSeen, s.maxBlockSeen);
    for (size_t i = 0; i < soak::kRates.size(); ++i)
        std::fprintf (f, "%s\"%.0f\": %ld", i ? ", " : "", soak::kRates[i], s.secondsPerRate[i]);
    std::fprintf (f, "},\n  \"peak\": {");
    for (int st = 0; st < soak::stCount; ++st)
        std::fprintf (f, "%s\"%s\": %.9g", st ? ", " : "", soak::stageName (st), (double) s.peak[st]);
    std::fprintf (f, "},\n  \"subnormals\": %ld, \"max_abs_dc_mean_10s\": %.6g, \"max_silence_wait_s\": %.3f, \"max_drain_s\": %.3f, "
                     "\"min_probe_rms\": %.6g, \"min_hot_master_peak\": %.6g,\n",
                  s.subnormals, s.maxAbsDcMean, s.maxSilenceWait, s.maxDrain, s.minProbeRms, s.minHotPeak);
    std::fprintf (f, "  \"cpu_ratio\": {\"p50\": %.4f, \"p99\": %.4f, \"p999\": %.4f, \"max\": %.4f, \"max_all_blocks\": %.4f, \"over_budget\": %ld},\n",
                  cpu[0], cpu[1], cpu[2], cpu[3], s.timing.maxCpuRatioAll, s.timing.overBudgetCpu);
    std::fprintf (f, "  \"wall_ratio\": {\"p50\": %.4f, \"p99\": %.4f, \"p999\": %.4f, \"max\": %.4f, \"max_all_blocks\": %.4f, \"over_budget\": %ld},\n",
                  wall[0], wall[1], wall[2], wall[3], s.timing.maxWallRatioAll, s.timing.overBudgetWall);
    const double active = s.timing.activeSamples > 0 ? s.timing.activeCpuUs / s.timing.activeSamples : 0;
    const double quiet = s.timing.quietSamples > 0 ? s.timing.quietCpuUs / s.timing.quietSamples : 0;
    std::fprintf (f, "  \"cpu_us_per_sample\": {\"workload\": %.4f, \"tails\": %.4f}\n}\n", active, quiet);
    std::fclose (f);
}
} // namespace

int main (int argc, char** argv)
{
    soak::Options o;
    o.progress = true;
    const char* json = nullptr;
    const char* expect = nullptr;
    for (int i = 1; i < argc; ++i)
    {
        const char* a = argv[i];
        const bool hasValue = i + 1 < argc;
        if (! std::strcmp (a, "--minutes") && hasValue)
            o.seconds = 60.0 * std::atof (argv[++i]);
        else if (! std::strcmp (a, "--seconds") && hasValue)
            o.seconds = std::atof (argv[++i]);
        else if (! std::strcmp (a, "--seed") && hasValue)
            o.seed = std::strtoull (argv[++i], nullptr, 10);
        else if (! std::strcmp (a, "--probe-every") && hasValue)
            o.probeEvery = std::atof (argv[++i]);
        else if (! std::strcmp (a, "--no-ftz"))
            o.ftz = false;
        else if (! std::strcmp (a, "--inject") && hasValue)
        {
            if (! soak::parseInject (argv[++i], o.inject))
                return usage();
        }
        else if (! std::strcmp (a, "--inject-at") && hasValue)
            o.injectAt = std::atof (argv[++i]);
        else if (! std::strcmp (a, "--expect") && hasValue)
            expect = argv[++i];
        else if (! std::strcmp (a, "--json") && hasValue)
            json = argv[++i];
        else if (! std::strcmp (a, "--quiet"))
            o.progress = false;
        else
            return usage();
    }
    if (! (o.seconds > 0.0) || ! (o.probeEvery > 0.0))
        return usage();

    bench::preferPerformanceCores();
    const double load0 = bench::loadAverage1m();
    std::printf ("nocturne_soak: %.1f s simulated, seed %llu, flush-to-zero %s, inject %s, load %.1f\n", o.seconds,
                 (unsigned long long) o.seed, o.ftz ? "on" : "off", soak::injectName (o.inject), load0);
    std::fflush (stdout);

    soak::Soak run (o);
    const soak::Summary s = run.run();
    const double loadEnd = bench::loadAverage1m();

    double cpu[4] = { s.timing.cpuRatio.percentile (0.5), s.timing.cpuRatio.percentile (0.99),
                      s.timing.cpuRatio.percentile (0.999), s.timing.cpuRatio.percentile (1.0) };
    double wall[4] = { s.timing.wallRatio.percentile (0.5), s.timing.wallRatio.percentile (0.99),
                       s.timing.wallRatio.percentile (0.999), s.timing.wallRatio.percentile (1.0) };

    std::printf ("simulated %.1f s in %.1f s wall (%.1fx real time), load %.1f at the end\n", s.seconds, s.wallSeconds,
                 s.wallSeconds > 0 ? s.seconds / s.wallSeconds : 0.0, loadEnd);
    std::printf ("blocks %ld (sizes %ld-%ld), MIDI events %ld, parameter changes %ld, probes %ld, prepares %ld\n", s.blocks,
                 s.minBlockSeen, s.maxBlockSeen, s.events, s.paramChanges, s.probes, s.reprepares);
    std::printf ("seconds per rate:");
    for (size_t i = 0; i < soak::kRates.size(); ++i)
        std::printf (" %.0f=%ld", soak::kRates[i], s.secondsPerRate[i]);
    std::printf ("\npeaks:");
    for (int st = 0; st < soak::stCount; ++st)
        std::printf (" %s %.7g%s", soak::stageName (st), (double) s.peak[st], st + 1 < soak::stCount ? "," : "");
    std::printf ("\nsubnormal samples %ld, max |DC| over 10 s %.3g, probe min RMS %.3g, hot patch min master peak %.3g, drain max %.3f s, silence wait max %.2f s\n",
                 s.subnormals, s.maxAbsDcMean, s.minProbeRms, s.minHotPeak, s.maxDrain, s.maxSilenceWait);
    std::printf ("CPU / real time per block (>= 32 samples, informational): p50 %.3f p99 %.3f p99.9 %.3f max %.3f; any block max %.3f; "
                 "over budget %ld\n",
                 cpu[0], cpu[1], cpu[2], cpu[3], s.timing.maxCpuRatioAll, s.timing.overBudgetCpu);
    std::printf ("wall / real time per block (>= 32 samples, informational): p50 %.3f p99 %.3f p99.9 %.3f max %.3f; any block max %.3f; "
                 "over budget %ld\n",
                 wall[0], wall[1], wall[2], wall[3], s.timing.maxWallRatioAll, s.timing.overBudgetWall);
    const double active = s.timing.activeSamples > 0 ? s.timing.activeCpuUs / s.timing.activeSamples : 0;
    const double quiet = s.timing.quietSamples > 0 ? s.timing.quietCpuUs / s.timing.quietSamples : 0;
    std::printf ("CPU us per sample: workload %.4f, decaying tails %.4f (a denormal stall would show as tails >> workload)\n", active, quiet);

    if (json)
        writeJson (json, o, s, cpu, wall, loadEnd);

    if (s.failed)
        std::printf ("FAIL [%s] at %.3f s (seed %llu): %s\n", s.check, s.failedAt, (unsigned long long) o.seed, s.message);
    else
        std::printf ("PASS: no check tripped\n");

    if (expect)
    {
        const bool ok = s.failed && ! std::strcmp (s.check, expect);
        std::printf ("%s: expected check '%s' to trip\n", ok ? "PASS" : "FAIL", expect);
        return ok ? 0 : 1;
    }
    return s.failed ? 1 : 0;
}
