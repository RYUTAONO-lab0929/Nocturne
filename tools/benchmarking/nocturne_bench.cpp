// nocturne_bench — real-time CPU benchmark for the JUCE-free engine (NOC-PERF-001).
// Measures every audio block while 6 voices play and reports wall-clock and
// thread-CPU statistics (mean, p50, p99, max) and the real-time ratio
// (block time / block duration). Scenarios: see BenchRig.h.
//
// usage: nocturne_bench [sampleRate=48000] [blockSize=128] [seconds=20]
//          [--worst|--typical|--scenario typical|worst|full|unison] [--quality 0|1|2]
//          [--fx-a TYPE] [--fx-b TYPE] [--dist 0..1] [--suite] [--json out.json]
// --quality: oscillator quality (0 Eco, the default here; 1 Normal; 2 High).
// --fx-a/--fx-b: off bbd ddl chorus phaser1 phaser2 phaser3 ringmod flanger1 flanger2
//                (B also hall room plate spring); defaults chorus / hall. full/unison only.
// --fx-a/--fx-b/--dist are rejected for typical/worst (engine-only scenarios).
// Each JSON row records the 1-minute load average after it ran (load_avg_1m).
// --suite: run a fixed matrix (scenarios x quality, then every effect type) at the
//          given rate/block; --json then writes one JSON array.
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "BenchRig.h"

namespace
{
using nocturne::bench::Config;
using nocturne::bench::Result;
using nocturne::bench::Scenario;
using nocturne::dsp::fx::Type;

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

int usage (const char* msg)
{
    std::fprintf (stderr,
                  "error: %s\nusage: nocturne_bench [sampleRate] [blockSize] [seconds] [--worst|--typical|--scenario NAME]"
                  " [--quality 0|1|2] [--fx-a TYPE] [--fx-b TYPE] [--dist 0..1] [--suite] [--json out.json]\n",
                  msg);
    return 2;
}

std::string label (const Config& c)
{
    std::string s = nocturne::bench::scenarioName (c.scenario);
    s += " q" + std::to_string (c.quality);
    if (c.scenario == Scenario::full || c.scenario == Scenario::unison)
    {
        s += std::string (" fxA=") + nocturne::bench::fxName (c.fxA) + " fxB=" + nocturne::bench::fxName (c.fxB);
        char d[32];
        std::snprintf (d, sizeof d, " dist=%.2f", c.distortion);
        s += d;
    }
    return s;
}

void printResult (const Result& r)
{
    const double b = r.budgetUs;
    std::printf ("%-52s | cpu mean %7.1f p50 %7.1f p99 %7.1f max %7.1f us | rt p99 %5.1f%% max %5.1f%% | wall p99 %5.1f%% max %6.1f%%\n",
                 label (r.config).c_str(), r.cpu.mean, r.cpu.p50, r.cpu.p99, r.cpu.max, 100 * r.cpu.p99 / b,
                 100 * r.cpu.max / b, 100 * r.wall.p99 / b, 100 * r.wall.max / b);
}

void writeJson (FILE* f, const Result& r, double load)
{
    const auto& c = r.config;
    const bool chain = c.scenario == Scenario::full || c.scenario == Scenario::unison;
    const double b = r.budgetUs;
    std::fprintf (f,
                  "{\"sample_rate\":%.0f,\"block\":%d,\"voices\":6,\"mode\":\"%s\",\"quality\":%d,"
                  "\"fx_a\":\"%s\",\"fx_b\":\"%s\",\"distortion\":%.3f,\"blocks\":%d,\"budget_us\":%.3f,"
                  "\"mean_us\":%.3f,\"p50_us\":%.3f,\"p99_us\":%.3f,\"max_us\":%.3f,\"p99_fraction\":%.5f,"
                  "\"cpu_mean_us\":%.3f,\"cpu_p50_us\":%.3f,\"cpu_p99_us\":%.3f,\"cpu_max_us\":%.3f,"
                  "\"cpu_mean_fraction\":%.5f,\"cpu_p99_fraction\":%.5f,\"cpu_max_fraction\":%.5f,\"load_avg_1m\":%.2f}",
                  c.sampleRate, c.block, nocturne::bench::scenarioName (c.scenario), c.quality,
                  chain ? nocturne::bench::fxName (c.fxA) : "off", chain ? nocturne::bench::fxName (c.fxB) : "off",
                  chain ? c.distortion : 0.0, r.blocks, b, r.wall.mean, r.wall.p50, r.wall.p99, r.wall.max, r.wall.p99 / b,
                  r.cpu.mean, r.cpu.p50, r.cpu.p99, r.cpu.max, r.cpu.mean / b, r.cpu.p99 / b, r.cpu.max / b, load);
}

/** Fixed matrix for --suite: every scenario at every quality, then every effect
    type alone in its slot (the other slot Off, distortion on) at Normal quality. */
std::vector<Config> suite (const Config& base)
{
    std::vector<Config> out;
    for (auto s : { Scenario::typical, Scenario::worst, Scenario::full, Scenario::unison })
        for (int q = 0; q <= 2; ++q)
        {
            Config c = base;
            c.scenario = s;
            c.quality = q;
            out.push_back (c);
        }
    for (int slot = 0; slot < 2; ++slot)
        for (int t = 0; t < nocturne::dsp::fx::kTypeCount; ++t)
        {
            const auto type = static_cast<Type> (t);
            if (! nocturne::dsp::fx::allowedInSlot (slot, type) || (slot == 1 && type == Type::off))
                continue; // A=off B=off is listed once, under slot A
            Config c = base;
            c.scenario = Scenario::full;
            c.quality = 1;
            c.fxA = slot == 0 ? type : Type::off;
            c.fxB = slot == 1 ? type : Type::off;
            out.push_back (c);
        }
    {
        Config c = base; // no effects and no distortion: compare with the A=off B=off row (distortion on)
        c.scenario = Scenario::full;
        c.quality = 1;
        c.fxA = c.fxB = Type::off;
        c.distortion = 0.0;
        out.push_back (c);
    }
    return out;
}
} // namespace

int main (int argc, char** argv)
{
    Config cfg;
    cfg.scenario = Scenario::worst; // historical default
    double blockD = 128.0, seconds = 20.0;
    bool runSuite = false;
    bool chainOptions = false; // --fx-a / --fx-b / --dist given
    const char* jsonPath = nullptr;
    int positional = 0;
    for (int i = 1; i < argc; ++i)
    {
        const char* a = argv[i];
        const bool hasNext = i + 1 < argc;
        if (! std::strcmp (a, "--worst"))
            cfg.scenario = Scenario::worst;
        else if (! std::strcmp (a, "--typical"))
            cfg.scenario = Scenario::typical;
        else if (! std::strcmp (a, "--suite"))
            runSuite = true;
        else if (! std::strcmp (a, "--scenario"))
        {
            if (! hasNext || ! nocturne::bench::parseScenario (argv[++i], cfg.scenario))
                return usage ("--scenario needs typical, worst, full or unison");
        }
        else if (! std::strcmp (a, "--quality"))
        {
            if (! hasNext || std::strlen (argv[i + 1]) != 1 || argv[i + 1][0] < '0' || argv[i + 1][0] > '2')
                return usage ("--quality needs 0, 1 or 2");
            cfg.quality = argv[++i][0] - '0';
        }
        else if (! std::strcmp (a, "--fx-a") || ! std::strcmp (a, "--fx-b"))
        {
            const int slot = a[5] == 'a' ? 0 : 1;
            Type t {};
            if (! hasNext || ! nocturne::bench::parseFx (argv[++i], t) || ! nocturne::dsp::fx::allowedInSlot (slot, t))
                return usage ("unknown effect type for this slot (reverbs only in B)");
            (slot == 0 ? cfg.fxA : cfg.fxB) = t;
            chainOptions = true;
        }
        else if (! std::strcmp (a, "--dist"))
        {
            if (! hasNext || ! parseNumber (argv[++i], cfg.distortion) || cfg.distortion < 0 || cfg.distortion > 1)
                return usage ("--dist needs a number 0..1");
            chainOptions = true;
        }
        else if (! std::strcmp (a, "--json"))
        {
            if (! hasNext || argv[i + 1][0] == '-')
                return usage ("--json needs a file path");
            jsonPath = argv[++i];
        }
        else
        {
            double* slot = positional == 0 ? &cfg.sampleRate : positional == 1 ? &blockD : positional == 2 ? &seconds : nullptr;
            if (slot == nullptr)
                return usage ("too many arguments");
            if (! parseNumber (a, *slot))
                return usage ("arguments must be plain numbers");
            ++positional;
        }
    }
    if (cfg.sampleRate < 8000 || cfg.sampleRate > 384000 || blockD < 1 || blockD > 8192 || blockD != std::floor (blockD)
        || seconds <= 0)
        return usage ("out of range (8000..384000 Hz, integer block 1..8192, seconds > 0)");
    if (chainOptions && ! runSuite && cfg.scenario != Scenario::full && cfg.scenario != Scenario::unison)
        return usage ("--fx-a, --fx-b and --dist need --scenario full or unison (typical and worst are engine only)");
    cfg.block = (int) blockD;
    const double blocksD = seconds * cfg.sampleRate / cfg.block;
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

    const bool qos = nocturne::bench::preferPerformanceCores();
    const std::vector<Config> configs = runSuite ? suite (cfg) : std::vector<Config> { cfg };
    std::printf ("%.0f Hz, block %d, 6 voices, %d timed blocks per row (%.1f s of audio), budget %.1f us per block\n",
                 cfg.sampleRate, cfg.block, blocks, seconds, 1.0e6 * cfg.block / cfg.sampleRate);
    std::printf ("load average (1 min) at start: %.1f\n", nocturne::bench::loadAverage1m());
    std::printf ("rt = thread-CPU time / block duration (real-time ratio); thread QoS user-interactive: %s\n",
                 qos ? "yes" : "no");
    bool failed = false;
    if (json && runSuite)
        std::fputs ("[\n", json);
    for (size_t k = 0; k < configs.size(); ++k)
    {
        const Result r = nocturne::bench::measure (configs[k], blocks);
        printResult (r);
        if (! r.ok())
        {
            std::fprintf (stderr, "error: %s: expected 6 active voices and audible finite output (voices %d)\n",
                          label (r.config).c_str(), r.activeVoices);
            failed = true;
        }
        if (json)
        {
            writeJson (json, r, nocturne::bench::loadAverage1m());
            std::fputs (runSuite && k + 1 < configs.size() ? ",\n" : "\n", json);
        }
    }
    if (json)
    {
        if (runSuite)
            std::fputs ("]\n", json);
        const bool writeError = std::ferror (json) != 0;
        if (std::fclose (json) != 0 || writeError)
        {
            std::fprintf (stderr, "error: failed writing %s\n", jsonPath);
            return 1;
        }
    }
    return failed ? 1 : 0;
}
