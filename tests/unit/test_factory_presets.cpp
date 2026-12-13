// Factory preset checks (NOC-PRESET-001, #60). JUCE-free: runs in the dsp-only
// and ASan builds.
//
// Every file under assets/presets/ (the committed source of truth that CMake copies
// into each bundle's Contents/Resources/Presets) must:
//   - sit in one of the MASTER_PLAN §10 category banks, with exactly that many presets;
//   - parse with the strict reader, be exactly what Nocturne itself writes for its
//     values (canonical text: every parameter, schema order, exact numbers), have a
//     unique name and the file name the preset library would give that name;
//   - hold every value inside its parameter's range (stepped / choice values whole),
//     actions off and the globals at their defaults (loading a preset sets them);
//   - be listed in assets/presets/MANIFEST.csv with a purpose and the UNVERIFIED
//     (not human-auditioned) tag;
//   - render a short phrase through the plug-in's whole audio path (the soak rig,
//     kept bit-identical to NocturneProcessor by test_soak_equivalence) at 48 kHz
//     with no NaN / Inf at any stage, no peak above 0 dBFS before the output stage
//     and an output that is clearly not silent (thresholds below).
// The analysis itself is checked on synthetic signals first, so a check that can no
// longer fail is caught ("Factory preset checks reject ...").
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../../tools/stress/SoakRig.h"
#include "state/PresetLibrary.h"
#include "state/StateFormat.h"

#ifndef NOCTURNE_SOURCE_DIR
#error "NOCTURNE_SOURCE_DIR must point at the source tree"
#endif

namespace fs = std::filesystem;
using namespace nocturne;

namespace
{
/** MASTER_PLAN §10: category bank -> number of presets. */
const std::map<std::string, int> kCategories = {
    { "Ambient and Drone", 25 }, { "Pads and Strings", 20 }, { "Cinematic", 15 }, { "Bass", 10 },
    { "Lead", 10 },              { "Brass", 5 },             { "Keys and Organ", 5 }, { "Experimental", 10 },
};
constexpr int kMinimumTotal = 100;

/** Parameters that are global on the hardware but written to preset files, so a
    preset load sets them: factory presets leave them at their defaults. */
const char* const kGlobals[] = { pid::masterVolume, pid::stereoMono, pid::vintageMode,
                                 pid::velCurve,     pid::atCurve,    pid::oscQuality };

// ---------------------------------------------------------------- thresholds
// Clipping: the output stage (OutputStage.h) is the identity below -1 dBFS and rounds
// peaks off toward full scale above it. A patch whose signal reaches past 0 dBFS
// *before* that stage depends on it as a limiter, i.e. it clips; at most the top
// 1 dB of soft rounding is allowed. The phrase plays five notes at once at high
// velocity, more than most of these sounds are meant for, so this is a worst case.
constexpr float kMaxPreStagePeak = 1.0f; // 0 dBFS at Master Volume's output
constexpr float kMaxOutputPeak = 1.0f;   // the stage keeps |x| < 1; checked anyway
// Silence: RMS over the whole 3 s phrase (both channels) of at least -50 dBFS, and a
// peak of at least -30 dBFS. Every preset is meant to be heard on its own; the
// slowest swells (amp attack up to ~5 s) reach well above this inside 3 s, while a
// preset with its sources off, or an amp envelope or VCA that never opens, sits at
// 0 or below -100 dBFS.
constexpr double kMinRmsDb = -50.0;
constexpr double kMinPeakDb = -30.0;

constexpr double kRate = 48000.0;
constexpr int kBlock = 256;
constexpr double kSeconds = 3.0;

fs::path presetRoot() { return fs::path (NOCTURNE_SOURCE_DIR) / "assets" / "presets"; }

std::string readFile (const fs::path& p)
{
    std::ifstream in (p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

struct FactoryFile
{
    std::string bank;
    fs::path path;
};

std::vector<FactoryFile> factoryFiles()
{
    std::vector<FactoryFile> out;
    for (const auto& e : fs::recursive_directory_iterator (presetRoot()))
        if (e.is_regular_file() && e.path().extension() == state::kPresetExtension)
            out.push_back ({ e.path().parent_path().filename().string(), e.path() });
    std::sort (out.begin(), out.end(), [] (const auto& a, const auto& b) { return a.path < b.path; });
    return out;
}

double toDb (double x) { return x > 0.0 ? 20.0 * std::log10 (x) : -400.0; }

// ---------------------------------------------------------------- render analysis
struct Analysis
{
    bool finite = true;
    float preStagePeak = 0.0f; // at Master Volume's output, before the output stage
    float outputPeak = 0.0f;
    double sumSquares = 0.0;
    long samples = 0;

    double rmsDb() const { return toDb (samples > 0 ? std::sqrt (sumSquares / (double) samples) : 0.0); }
    double peakDb() const { return toDb (outputPeak); }

    /** Empty when every check passes, else the first failure. */
    std::string verdict() const
    {
        char buf[160];
        if (! finite)
            return "NaN or Inf in the signal";
        if (! (preStagePeak <= kMaxPreStagePeak))
        {
            std::snprintf (buf, sizeof buf, "clips: peak %.2f dBFS before the output stage", toDb (preStagePeak));
            return buf;
        }
        if (! (outputPeak <= kMaxOutputPeak))
            return "output above full scale";
        if (! (rmsDb() >= kMinRmsDb) || ! (peakDb() >= kMinPeakDb))
        {
            std::snprintf (buf, sizeof buf, "silent: RMS %.1f dBFS, peak %.1f dBFS", rmsDb(), peakDb());
            return buf;
        }
        return {};
    }
};

struct Tap : soak::StageTap
{
    Analysis a;
    void stage (int st, float* l, float* r, int n) noexcept override
    {
        for (int i = 0; i < n; ++i)
            for (float x : { l[i], r[i] })
            {
                if (! std::isfinite (x))
                    a.finite = false;
                if (st == soak::stMaster)
                    a.preStagePeak = std::max (a.preStagePeak, std::fabs (x));
                if (st == soak::stOutput)
                {
                    a.outputPeak = std::max (a.outputPeak, std::fabs (x));
                    a.sumSquares += (double) x * x;
                    ++a.samples;
                }
            }
    }
};

/** The test phrase at 48 kHz: a low C held for 2 s, a four-note chord on top of it
    from 0.3 s to 1.8 s (five notes at once, chord at full velocity), then a short high
    note, and 0.6 s of release tail. */
Analysis renderPhrase (const state::LoadResult& preset)
{
    struct Timed
    {
        double t;
        soak::Event::Kind kind;
        int note;
        float vel;
    };
    const std::vector<Timed> phrase = {
        { 0.0, soak::Event::noteOn, 48, 0.8f },  { 0.3, soak::Event::noteOn, 55, 1.0f },
        { 0.3, soak::Event::noteOn, 60, 1.0f },  { 0.3, soak::Event::noteOn, 64, 1.0f },
        { 0.3, soak::Event::noteOn, 67, 1.0f },  { 1.8, soak::Event::noteOff, 55, 0.0f },
        { 1.8, soak::Event::noteOff, 60, 0.0f }, { 1.8, soak::Event::noteOff, 64, 0.0f },
        { 1.8, soak::Event::noteOff, 67, 0.0f }, { 2.0, soak::Event::noteOff, 48, 0.0f },
        { 2.0, soak::Event::noteOn, 72, 0.9f },  { 2.4, soak::Event::noteOff, 72, 0.0f },
    };
    auto chain = std::make_unique<soak::Chain>();
    chain->loadState (preset.values, preset.sequence);
    chain->prepare (kRate, kBlock, false);
    Tap tap;
    const bench::ScopedFlushToZero ftz; // as juce::ScopedNoDenormals in processBlock
    const long total = std::lround (kSeconds * kRate);
    std::size_t next = 0;
    std::vector<soak::Event> events;
    for (long start = 0; start < total; start += kBlock)
    {
        const int n = (int) std::min<long> (kBlock, total - start);
        events.clear();
        while (next < phrase.size() && std::lround (phrase[next].t * kRate) < start + n)
        {
            soak::Event e;
            e.pos = (int) (std::lround (phrase[next].t * kRate) - start);
            e.kind = phrase[next].kind;
            e.note = phrase[next].note;
            e.value = phrase[next].vel;
            events.push_back (e);
            ++next;
        }
        chain->process (n, events.data(), (int) events.size(), dsp::HostClock::Transport {}, tap);
    }
    return tap.a;
}

void renderBank (const std::string& bank)
{
    int rendered = 0;
    for (const auto& f : factoryFiles())
    {
        if (f.bank != bank)
            continue;
        const auto preset = state::parsePresetText (readFile (f.path));
        INFO (f.path.filename().string());
        REQUIRE (preset.ok);
        const auto a = renderPhrase (preset);
        std::printf ("  %-22s %-28s pre-stage peak %6.2f dBFS, out peak %6.2f, RMS %6.1f dBFS\n", bank.c_str(),
                     preset.name.c_str(), toDb (a.preStagePeak), a.peakDb(), a.rmsDb());
        CHECK (a.verdict() == "");
        ++rendered;
    }
    CHECK (rendered == kCategories.at (bank));
}

std::vector<std::string> splitCsvLine (const std::string& line)
{
    std::vector<std::string> cells;
    std::string cell;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        const char c = line[i];
        if (quoted)
        {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"')
                cell += '"', ++i;
            else if (c == '"')
                quoted = false;
            else
                cell += c;
        }
        else if (c == '"')
            quoted = true;
        else if (c == ',')
            cells.push_back (cell), cell.clear();
        else
            cell += c;
    }
    cells.push_back (cell);
    return cells;
}

std::string fold (std::string s)
{
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char) (c - 'A' + 'a');
    return s;
}
} // namespace

// ---------------------------------------------------------------- the checks can fail
TEST_CASE ("Factory preset checks reject NaN, clipping and silence", "[presets][factory]")
{
    auto make = [] (float pre, float out, double rmsLinear) {
        Analysis a;
        a.preStagePeak = pre;
        a.outputPeak = out;
        a.samples = 1000;
        a.sumSquares = rmsLinear * rmsLinear * 1000.0;
        return a;
    };
    CHECK (make (0.5f, 0.5f, 0.1).verdict() == ""); // a healthy render passes

    auto nan = make (0.5f, 0.5f, 0.1);
    nan.finite = false;
    CHECK (nan.verdict().find ("NaN") != std::string::npos);

    CHECK (make (1.3f, 0.99f, 0.2).verdict().find ("clips") != std::string::npos); // 2.3 dB over, rounded off by the stage
    CHECK (make (1.0f, 0.95f, 0.2).verdict() == "");                                // exactly 0 dBFS is allowed
    CHECK (make (std::numeric_limits<float>::quiet_NaN(), 0.5f, 0.1).verdict() != "");
    CHECK (make (0.9f, 1.5f, 0.2).verdict() != "");

    CHECK (make (0.0f, 0.0f, 0.0).verdict().find ("silent") != std::string::npos);
    CHECK (make (3e-4f, 3e-4f, 1e-4).verdict().find ("silent") != std::string::npos); // -70 dBFS: inaudible in a mix
    CHECK (make (0.5f, 0.5f, 0.002).verdict().find ("silent") != std::string::npos);  // one click, else -54 dBFS
    CHECK (make (0.02f, 0.02f, 0.005).verdict().find ("silent") != std::string::npos); // -34 dBFS peak
}

// ---------------------------------------------------------------- files
TEST_CASE ("Factory presets: banks and counts follow MASTER_PLAN section 10", "[presets][factory]")
{
    REQUIRE (fs::is_directory (presetRoot()));
    std::map<std::string, int> counts;
    int total = 0;
    for (const auto& e : fs::recursive_directory_iterator (presetRoot()))
    {
        const auto rel = fs::relative (e.path(), presetRoot());
        INFO (rel.string());
        if (e.is_directory())
        {
            CHECK (std::distance (rel.begin(), rel.end()) == 1); // banks are one level deep
            CHECK (kCategories.count (rel.string()) == 1);       // and only the categories
            continue;
        }
        REQUIRE (e.is_regular_file());
        if (rel == "MANIFEST.csv")
            continue;
        CHECK (e.path().extension() == state::kPresetExtension); // nothing else ships
        CHECK (std::distance (rel.begin(), rel.end()) == 2);
        ++counts[rel.begin()->string()];
        ++total;
    }
    for (const auto& [bank, n] : kCategories)
    {
        INFO (bank);
        CHECK (counts[bank] == n);
    }
    CHECK (counts.size() == kCategories.size());
    CHECK (total >= kMinimumTotal);
}

TEST_CASE ("Factory presets: strict parse, canonical text, unique names, sane file names", "[presets][factory]")
{
    const auto files = factoryFiles();
    REQUIRE (files.size() >= (std::size_t) kMinimumTotal);
    std::set<std::string> names;
    for (const auto& f : files)
    {
        const auto file = f.path.filename().string();
        INFO (f.bank + "/" + file);
        const auto text = readFile (f.path);
        const auto r = state::parsePresetText (text);
        REQUIRE (r.ok);
        CHECK (r.version == state::kCurrentVersion);
        CHECK (r.unknownIds.empty());
        // Exactly what Nocturne writes: every parameter in schema order, exact numbers.
        CHECK (text == state::writePresetText (r.values, r.name, r.sequence));
        CHECK (names.insert (fold (r.name)).second); // unique across all banks, case folded
        // The file name the library gives the name; plain printable ASCII, no
        // leading or trailing space or dot.
        CHECK (file == state::PresetLibrary::fileNameFor (r.name));
        for (unsigned char c : file)
            CHECK ((c >= 0x20 && c < 0x7f));
        CHECK (file.front() != ' ');
        CHECK (file.front() != '.');
        CHECK (r.name.size() >= 3);
    }
}

TEST_CASE ("Factory presets: every value inside its parameter's range", "[presets][factory]")
{
    const auto defaults = state::defaults();
    for (const auto& f : factoryFiles())
    {
        INFO (f.bank + "/" + f.path.filename().string());
        const auto text = readFile (f.path);
        const auto r = state::parsePresetText (text);
        REQUIRE (r.ok);
        // The raw text, not only the parsed (clamped, rounded) values: the reader
        // tolerates 1e-4 of the range and rounds stepped values, the files must not need it.
        std::istringstream lines (text);
        std::string line;
        int seen = 0;
        while (std::getline (lines, line))
        {
            const auto space = line.find (' ');
            const auto idx = state::indexOf (line.substr (0, space));
            if (! idx)
                continue;
            ++seen;
            const auto& spec = state::kParams[*idx];
            double v = 0.0;
            REQUIRE (state::detail::parseNumber (line.substr (space + 1), v));
            INFO (spec.id << " = " << v);
            CHECK (v >= spec.min);
            CHECK (v <= spec.max);
            if (spec.kind != state::Kind::continuous)
                CHECK (v == std::round (v));
            if (state::isActionParam (*idx))
                CHECK (v == 0.0);
        }
        CHECK (seen == (int) state::kParamCount);
        for (const char* g : kGlobals)
        {
            INFO (g);
            CHECK (r.values[*state::indexOf (g)] == defaults[*state::indexOf (g)]);
        }
    }
}

TEST_CASE ("Factory presets: manifest lists each preset with a purpose, not human-auditioned", "[presets][factory]")
{
    std::ifstream in (presetRoot() / "MANIFEST.csv");
    REQUIRE (in.good());
    std::string line;
    REQUIRE (std::getline (in, line));
    CHECK (line == "bank,file,name,purpose,auditioned");
    std::map<std::string, std::vector<std::string>> rows; // bank/file -> cells
    while (std::getline (in, line))
    {
        const auto cells = splitCsvLine (line);
        INFO (line);
        REQUIRE (cells.size() == 5);
        CHECK (rows.emplace (cells[0] + "/" + cells[1], cells).second);
    }
    const auto files = factoryFiles();
    CHECK (rows.size() == files.size());
    for (const auto& f : files)
    {
        const auto key = f.bank + "/" + f.path.filename().string();
        INFO (key);
        REQUIRE (rows.count (key) == 1);
        const auto& c = rows[key];
        CHECK (c[2] == state::parsePresetText (readFile (f.path)).name);
        CHECK (c[3].size() >= 20); // a defined musical purpose, not a placeholder
        CHECK (c[4].rfind ("UNVERIFIED", 0) == 0);
    }
}

TEST_CASE ("Factory presets: the preset library lists them all as factory banks", "[presets][factory]")
{
    // The reader of #55 on this folder as the factory root (no user root).
    state::PresetLibrary lib (presetRoot(), {});
    lib.scan();
    CHECK (lib.issues().empty());
    REQUIRE (lib.banks().size() == kCategories.size());
    int total = 0;
    for (const auto& b : lib.banks())
    {
        INFO (b.name);
        CHECK (! b.isUser());
        REQUIRE (b.name.rfind ("Factory/", 0) == 0);
        CHECK (kCategories.count (b.name.substr (8)) == 1);
        CHECK ((int) b.presets.size() == kCategories.at (b.name.substr (8)));
        total += (int) b.presets.size();
    }
    CHECK (total == (int) factoryFiles().size());
}

// ---------------------------------------------------------------- renders (one test per bank, so ctest runs them in parallel)
TEST_CASE ("Factory presets render cleanly: Ambient and Drone", "[presets][factory][render]") { renderBank ("Ambient and Drone"); }
TEST_CASE ("Factory presets render cleanly: Pads and Strings", "[presets][factory][render]") { renderBank ("Pads and Strings"); }
TEST_CASE ("Factory presets render cleanly: Cinematic", "[presets][factory][render]") { renderBank ("Cinematic"); }
TEST_CASE ("Factory presets render cleanly: Bass", "[presets][factory][render]") { renderBank ("Bass"); }
TEST_CASE ("Factory presets render cleanly: Lead", "[presets][factory][render]") { renderBank ("Lead"); }
TEST_CASE ("Factory presets render cleanly: Brass", "[presets][factory][render]") { renderBank ("Brass"); }
TEST_CASE ("Factory presets render cleanly: Keys and Organ", "[presets][factory][render]") { renderBank ("Keys and Organ"); }
TEST_CASE ("Factory presets render cleanly: Experimental", "[presets][factory][render]") { renderBank ("Experimental"); }
