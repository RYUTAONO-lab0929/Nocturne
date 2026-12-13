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
//     with no NaN / Inf at any stage, no peak above the output stage's -1 dBFS knee
//     before it, an output that is clearly not silent overall and in every note's
//     window, and a tail that decays once every key is up (thresholds below).
// The analysis is checked first on synthetic signals, then through the tap with
// synthetic stage buffers, then on a rendered clipping patch and a silent patch, so a
// check that can no longer fail is caught ("Factory preset checks ...").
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
// Clipping: the output stage (OutputStage.h) is the identity, bit for bit, up to its
// knee at -1 dBFS and rounds peaks off toward full scale above it. A factory preset
// must leave it exact, so its peak at Master Volume's output (before the stage) must
// not pass the knee. The phrase plays five notes at once, the chord at full velocity,
// more than most of these sounds are meant for, so this is a worst case.
constexpr float kMaxPreStagePeak = dsp::OutputStage::kKnee; // -1 dBFS
constexpr float kMaxOutputPeak = 1.0f;                      // the stage keeps |x| < 1; checked anyway
// Silence, over the whole phrase (both channels): RMS of at least -50 dBFS and a peak
// of at least -30 dBFS. A preset with its sources off, or an amp envelope or VCA that
// never opens, sits at 0 or below -70 dBFS.
constexpr double kMinRmsDb = -50.0;
constexpr double kMinPeakDb = -30.0;
// Silence, note by note: in each note window of the phrase the output must sound for at
// least kMinSoundingSeconds: 10 ms frames at or above kAudibleFrameDb and within
// kAudibleRangeDb of the window's loudest frame. A preset that only clicks at each
// note-on fails even when the whole phrase averages above -50 dBFS: an amp envelope
// with decay 65 (~0.11 s) and no sustain stays within 20 dB for 0.21-0.24 s. The
// shortest factory plucks (Felt Hammer, Toy Harpsichord, Smoky Clav) measure 0.6 s or
// more, and slow swells count from where they come within 20 dB of their level.
constexpr double kAudibleFrameDb = -60.0;
constexpr double kAudibleRangeDb = 20.0;
constexpr double kMinSoundingSeconds = 0.3;
struct Window
{
    const char* what;
    double from, to; // seconds
};
// The phrase (seconds).
constexpr double kLowOn = 0.0, kChordOn = 0.8, kChordOff = 2.0, kHighOn = 2.2, kHighOff = 2.6;
constexpr Window kNoteWindows[] = { { "low note alone", kLowOn, kChordOn },
                                    { "chord", kChordOn, kChordOff },
                                    { "high note", kHighOn, kHighOff } };
// Stability (§10): every key is up from 2.6 s. The tail must be decaying: the RMS of
// the last 0.5 s may not exceed that of 2.8-3.3 s by more than kMaxTailGrowthDb (room
// for a slow amplitude LFO or a delay repeat landing late, not for a feedback build-up
// or a self-oscillating tail that never ends).
constexpr double kTailEarlyFrom = 2.8, kTailEarlyTo = 3.3;
constexpr double kMaxTailGrowthDb = 1.0;

constexpr double kRate = 48000.0;
constexpr int kBlock = 256;
constexpr double kSeconds = 4.0;
constexpr int kFrame = 480; // 10 ms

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
    std::vector<double> frameSquares; // output, per 10 ms frame, both channels
    std::vector<long> frameSamples;
    long samples = 0;

    /** Adds output samples (both channels counted) at the current position. */
    void addOutput (float l, float r)
    {
        const auto f = (std::size_t) (samples / kFrame);
        if (f >= frameSquares.size())
        {
            frameSquares.resize (f + 1, 0.0);
            frameSamples.resize (f + 1, 0);
        }
        frameSquares[f] += (double) l * l + (double) r * r;
        frameSamples[f] += 2;
        ++samples;
    }

    double rmsDb (double from, double to) const
    {
        double sq = 0.0;
        long n = 0;
        for (auto f = (std::size_t) std::lround (from * kRate / kFrame);
             f < std::min (frameSquares.size(), (std::size_t) std::lround (to * kRate / kFrame)); ++f)
            sq += frameSquares[f], n += frameSamples[f];
        return toDb (n > 0 ? std::sqrt (sq / (double) n) : 0.0);
    }
    double rmsDb() const { return rmsDb (0.0, 1e9); }
    double peakDb() const { return toDb (outputPeak); }
    double frameDb (std::size_t f) const
    {
        return frameSamples[f] > 0 ? toDb (std::sqrt (frameSquares[f] / (double) frameSamples[f])) : -400.0;
    }
    /** Time in [from, to) with 10 ms frames at or above kAudibleFrameDb and within
        kAudibleRangeDb of the loudest frame in that window: a sound that rings or
        swells counts, a click at the note-on does not. */
    double soundingSeconds (double from, double to) const
    {
        const auto f0 = (std::size_t) std::lround (from * kRate / kFrame);
        const auto f1 = std::min (frameSquares.size(), (std::size_t) std::lround (to * kRate / kFrame));
        double loudest = -400.0;
        for (auto f = f0; f < f1; ++f)
            loudest = std::max (loudest, frameDb (f));
        const double threshold = std::max (kAudibleFrameDb, loudest - kAudibleRangeDb);
        int audible = 0;
        for (auto f = f0; f < f1; ++f)
            if (frameDb (f) >= threshold)
                ++audible;
        return audible * (double) kFrame / kRate;
    }
    double tailGrowthDb() const { return rmsDb (kSeconds - 0.5, kSeconds) - rmsDb (kTailEarlyFrom, kTailEarlyTo); }

    /** Empty when every check passes, else the first failure. */
    std::string verdict() const
    {
        char buf[200];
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
        for (const auto& w : kNoteWindows)
            if (! (soundingSeconds (w.from, w.to) >= kMinSoundingSeconds))
            {
                std::snprintf (buf, sizeof buf, "silent in the %s: audible for %.2f s of %.1f-%.1f s", w.what,
                               soundingSeconds (w.from, w.to), w.from, w.to);
                return buf;
            }
        if (! (tailGrowthDb() <= kMaxTailGrowthDb))
        {
            std::snprintf (buf, sizeof buf, "tail does not decay: +%.1f dB after the last release", tailGrowthDb());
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
        {
            for (float x : { l[i], r[i] })
            {
                if (! std::isfinite (x))
                    a.finite = false;
                if (st == soak::stMaster)
                    a.preStagePeak = std::max (a.preStagePeak, std::fabs (x));
                if (st == soak::stOutput)
                    a.outputPeak = std::max (a.outputPeak, std::fabs (x));
            }
            if (st == soak::stOutput)
                a.addOutput (l[i], r[i]);
        }
    }
};

/** The test phrase at 48 kHz: a low C alone for 0.8 s and held to 2.2 s, a four-note
    chord on top of it from 0.8 s to 2.0 s (five notes at once, chord at full velocity),
    a high C from 2.2 s to 2.6 s, then 1.4 s of release tail. */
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
        { kLowOn, soak::Event::noteOn, 48, 0.8f },    { kChordOn, soak::Event::noteOn, 55, 1.0f },
        { kChordOn, soak::Event::noteOn, 60, 1.0f },  { kChordOn, soak::Event::noteOn, 64, 1.0f },
        { kChordOn, soak::Event::noteOn, 67, 1.0f },  { kChordOff, soak::Event::noteOff, 55, 0.0f },
        { kChordOff, soak::Event::noteOff, 60, 0.0f }, { kChordOff, soak::Event::noteOff, 64, 0.0f },
        { kChordOff, soak::Event::noteOff, 67, 0.0f }, { kHighOn, soak::Event::noteOff, 48, 0.0f },
        { kHighOn, soak::Event::noteOn, 72, 0.9f },    { kHighOff, soak::Event::noteOff, 72, 0.0f },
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
        std::printf ("  %-18s %-20s pre-stage peak %6.2f dBFS, RMS %6.1f dBFS, sounding %.2f/%.2f/%.2f s, tail %+5.1f dB\n",
                     bank.c_str(), preset.name.c_str(), toDb (a.preStagePeak), a.rmsDb(), a.soundingSeconds (kLowOn, kChordOn),
                     a.soundingSeconds (kChordOn, kChordOff), a.soundingSeconds (kHighOn, kHighOff), a.tailGrowthDb());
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
namespace
{
/** A synthetic analysis: `level(t)` RMS per 10 ms frame over the whole phrase. */
template <typename Level>
Analysis synthetic (float pre, float out, Level level)
{
    Analysis a;
    a.preStagePeak = pre;
    a.outputPeak = out;
    const long n = std::lround (kSeconds * kRate);
    for (long i = 0; i < n; ++i)
    {
        const auto x = (float) level ((double) i / kRate);
        a.addOutput (x, x);
    }
    return a;
}
Analysis steady (float pre, float out, double rms) { return synthetic (pre, out, [rms] (double) { return rms; }); }

state::ParamValues patch (std::initializer_list<std::pair<const char*, float>> changes)
{
    auto v = state::defaults();
    for (const auto& [id, value] : changes)
        v[*state::indexOf (id)] = value;
    return v;
}
Analysis renderValues (const state::ParamValues& v)
{
    state::LoadResult r;
    r.ok = true;
    r.values = v;
    return renderPhrase (r);
}
} // namespace

TEST_CASE ("Factory preset checks reject NaN, clipping and silence", "[presets][factory]")
{
    CHECK (steady (0.5f, 0.5f, 0.1).verdict() == ""); // a healthy render passes

    auto nan = steady (0.5f, 0.5f, 0.1);
    nan.finite = false;
    CHECK (nan.verdict().find ("NaN") != std::string::npos);

    CHECK (steady (1.3f, 0.99f, 0.2).verdict().find ("clips") != std::string::npos);  // 2.3 dB over
    CHECK (steady (0.95f, 0.94f, 0.2).verdict().find ("clips") != std::string::npos); // between the knee and full scale
    CHECK (steady (0.89f, 0.89f, 0.2).verdict() == "");                                // just under the -1 dBFS knee
    CHECK (steady (std::numeric_limits<float>::quiet_NaN(), 0.5f, 0.1).verdict() != "");
    CHECK (steady (0.9f, 1.5f, 0.2).verdict() != "");

    CHECK (steady (0.0f, 0.0f, 0.0).verdict().find ("silent") != std::string::npos);
    CHECK (steady (3e-4f, 3e-4f, 1e-4).verdict().find ("silent") != std::string::npos);  // -80 dBFS: inaudible
    CHECK (steady (0.02f, 0.02f, 0.005).verdict().find ("silent") != std::string::npos); // -34 dBFS peak
    CHECK (synthetic (0.5f, 0.5f, [] (double t) { return t < 0.01 ? 0.5 : 0.0; }).verdict().find ("silent")
           != std::string::npos); // one click, then nothing
    // A click of 100 ms at each note: loud enough over the whole phrase, but silent per note.
    const auto clicks = synthetic (0.5f, 0.5f, [] (double t) {
        for (const auto& w : kNoteWindows)
            if (t >= w.from && t < w.from + 0.1)
                return 0.05;
        return 0.0;
    });
    CHECK (clicks.rmsDb() > kMinRmsDb);
    CHECK (clicks.verdict().find ("silent in the") != std::string::npos);
    // A click that decays exponentially (tau 60 ms): above -60 dBFS for ~0.34 s, but within
    // 20 dB of its start for only ~0.14 s.
    const auto decaying = synthetic (0.5f, 0.5f, [] (double t) {
        for (const auto& w : kNoteWindows)
            if (t >= w.from && t < w.to)
                return 0.3 * std::exp (-(t - w.from) / 0.06);
        return 0.0;
    });
    CHECK (decaying.rmsDb() > kMinRmsDb);
    CHECK (decaying.soundingSeconds (kLowOn, kChordOn) < kMinSoundingSeconds);
    CHECK (decaying.verdict().find ("silent in the") != std::string::npos);
    // A tail that grows after every key is up (feedback build-up).
    const auto growing = synthetic (0.5f, 0.5f, [] (double t) { return t < kTailEarlyTo ? 0.02 : 0.04; });
    CHECK (growing.verdict().find ("does not decay") != std::string::npos);
    CHECK (synthetic (0.5f, 0.5f, [] (double t) { return t < 2.4 ? 0.05 : 0.05 * std::exp (2.4 - t); }).verdict() == "");
}

TEST_CASE ("Factory preset checks: the tap measures the right stages", "[presets][factory]")
{
    std::vector<float> l (64, 0.1f), r (64, 0.1f);
    {
        Tap tap; // above the knee at Master Volume's output, before the output stage
        l[10] = 1.2f;
        tap.stage (soak::stMaster, l.data(), r.data(), 64);
        l[10] = 0.1f;
        tap.stage (soak::stOutput, l.data(), r.data(), 64);
        CHECK (toDb (tap.a.preStagePeak) > 1.0);
        CHECK (tap.a.outputPeak < 0.2f);
        CHECK (tap.a.verdict().find ("clips") != std::string::npos);
    }
    {
        Tap tap; // a NaN inside the chain, repaired before the output
        r[20] = std::numeric_limits<float>::quiet_NaN();
        tap.stage (soak::stDistortion, l.data(), r.data(), 64);
        r[20] = 0.1f;
        tap.stage (soak::stMaster, l.data(), r.data(), 64);
        tap.stage (soak::stOutput, l.data(), r.data(), 64);
        CHECK_FALSE (tap.a.finite);
        CHECK (tap.a.verdict().find ("NaN") != std::string::npos);
    }
    {
        Tap tap; // stages other than Master Volume's output do not count as the pre-stage peak
        l[5] = 0.99f;
        tap.stage (soak::stEffects, l.data(), r.data(), 64);
        CHECK (tap.a.preStagePeak == 0.0f);
    }
    {
        Tap tap; // loudness is the output stage's output, not an earlier stage's
        tap.stage (soak::stMaster, l.data(), r.data(), 64);
        CHECK (tap.a.samples == 0);
        std::vector<float> zero (64, 0.0f);
        tap.stage (soak::stOutput, zero.data(), zero.data(), 64);
        CHECK (tap.a.samples == 64);
        CHECK (tap.a.rmsDb() < -300.0);
    }
}

TEST_CASE ("Factory preset checks: a rendered clipping patch and a silent patch fail", "[presets][factory]")
{
    using namespace nocturne::pid;
    const auto hot = renderValues (patch ({ { osc1Level, 127 }, { osc2Level, 127 }, { subLevel, 127 }, { noiseLevel, 127 },
                                            { unisonOn, 1 }, { distortion, 127 }, { aenvVelocity, 0 }, { fxOn, 1 },
                                            { fxBType, 12 }, { fxBMix, 127 }, { fxBParam1, 255 } }));
    INFO (hot.verdict());
    CHECK (hot.verdict().find ("clips") != std::string::npos);
    const auto off = renderValues (patch ({ { osc1Level, 0 }, { osc2Level, 0 }, { subLevel, 0 }, { noiseLevel, 0 } }));
    CHECK (off.verdict().find ("silent") != std::string::npos);
    const auto init = renderValues (state::defaults()); // the init patch is neither
    CHECK (init.verdict() == "");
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
