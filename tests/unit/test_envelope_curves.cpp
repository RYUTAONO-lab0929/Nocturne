// NOC-DSP-ENV-002 (#25), part 1: the knob -> time mapping, end to end
// (panel value -> hw::toSynthParams -> AdsrEnvelope stage durations), and part 2:
// the filter-envelope "response" procedure (OM p.25-26) in the current model.
// Times, ranges and curves are INFERRED (docs/architecture/ENVELOPES.md).
#include "dsp/envelopes/AdsrEnvelope.h"
#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/Voice.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace nocturne::dsp;

namespace
{
// The documented mapping (docs/architecture/ENVELOPES.md §1), computed here
// independently of hw::envSeconds: 0.5 ms x 40000^(v/127).
double expectedSeconds (float knob) { return 0.0005 * std::pow (40000.0, (double) knob / 127.0); }

struct Times { double attack, decay99, release99; };

// Seconds from note-on until the level first reaches 1.0; from the decay's start
// until 99 % of the way from 1.0 to sustain; from note-off until 1 % of the
// held level.
double attackTime (AdsrEnvelope& env, double sr)
{
    env.noteOn();
    long n = 0;
    while (env.process() < 1.0f)
        ++n;
    return (double) (n + 1) / sr;
}

// Through the panel mapping: hw::toSynthParams -> the envelope's parameters.
// isFilter picks the filter or the amp envelope (each has its own knobs).
Times measure (float knob, double sr, bool isFilter)
{
    auto paramsFor = [isFilter] (float a, float d, float sus, float r) {
        hw::HardwareValues h;
        hw::HardwareValues::Env& e = isFilter ? h.filterEnv : h.ampEnv;
        e = { a, d, sus, r };
        const SynthParams p = hw::toSynthParams (h);
        return isFilter ? p.filterEnv : p.ampEnv;
    };
    AdsrEnvelope env;
    env.prepare (sr);
    env.setParams (paramsFor (knob, knob, 0.0f, 0.0f)); // sustain 0
    const double attack = attackTime (env, sr);
    long m = 0;
    while (env.process() > 0.01f) // 99 % of the way from 1.0 to 0
        ++m;
    const double decay = (double) (m + 1) / sr;
    AdsrEnvelope rel;
    rel.prepare (sr);
    rel.setParams (paramsFor (0.0f, 0.0f, 63.5f, knob)); // held at 0.5
    rel.noteOn();
    for (int i = 0; i < (int) (0.1 * sr); ++i)
        rel.process();
    rel.noteOff();
    long r = 0;
    while (rel.process() > 0.005f)
        ++r;
    return { attack, decay, (double) (r + 1) / sr };
}
} // namespace

TEST_CASE ("Envelope curves: the documented table, from panel value to stage times", "[envelope][env002]")
{
    // Spot values of the table in ENVELOPES.md (literal, rounded as printed there).
    CHECK (expectedSeconds (0.0f) == Catch::Approx (0.0005));
    CHECK (expectedSeconds (64.0f) == Catch::Approx (0.104).epsilon (0.005));
    CHECK (expectedSeconds (96.0f) == Catch::Approx (1.51).epsilon (0.005));
    CHECK (expectedSeconds (127.0f) == Catch::Approx (20.0));
    for (const bool isFilter : { true, false })
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
            for (const float knob : { 0.0f, 16.0f, 40.0f, 64.0f, 80.0f, 100.0f, 127.0f })
            {
                const double t = expectedSeconds (knob);
                const Times m = measure (knob, sr, isFilter);
                CAPTURE (isFilter, sr, knob, t, m.attack, m.decay99, m.release99);
                const double tol = 0.01 * t + 2.0 / sr; // 1 % plus the sample grid
                CHECK (std::abs (m.attack - t) <= tol);
                CHECK (std::abs (m.decay99 - t) <= tol);
                CHECK (std::abs (m.release99 - t) <= tol);
            }
}

namespace
{
std::vector<float> renderSweep (float lpfEnv, float polyModEnv, bool toLpf, double sr = 48000.0, int quality = 0,
                                bool lpfVelocity = false, float velocity = 1.0f)
{
    Voice voice;
    voice.prepare (sr, 0x1234u);
    voice.setQuality (quality);
    SynthParams p;
    p.oscQuality = quality;
    p.lpfVelocity = lpfVelocity;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = 200.0f;
    p.lpfEnvAmount = lpfEnv;
    p.polyMod.filterEnvAmount = polyModEnv;
    p.polyMod.toLpf = toLpf;
    p.filterEnv = { 0.01f, 0.4f, 0.2f, 0.2f };
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    voice.start (45, velocity, 1);
    std::vector<float> y ((size_t) (sr / 2.0), 0.0f);
    voice.render (p, y.data(), (int) y.size());
    return y;
}

double maxDiff (const std::vector<float>& a, const std::vector<float>& b)
{
    double m = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
        m = std::max (m, (double) std::abs (a[i] - b[i]));
    return m;
}
} // namespace

TEST_CASE ("Envelope response procedure: in this model the two paths only add", "[envelope][env002][polymod]")
{
    // OM p.25-26 describes changing the filter envelope's feel by turning
    // the Poly Mod Filter Env amount (LP its only destination) slightly
    // negative against the LPF Env Amount. Hypothesis E1
    // (docs/research/ENVELOPE_MODEL.md): that only works if the two paths
    // differ. Here they carry the same envelope with the same scaling
    // (kEnvOctaves == kPolyModFilterOctaves), so the procedure is just a
    // smaller env amount. This pins that fact: a mechanism added later
    // (once U-ENV-3 is measured) must change it on purpose.
    STATIC_CHECK (static_cast<double> (Voice::kEnvOctaves) == Voice::kPolyModFilterOctaves);
    struct Case { double sr; int quality; };
    for (const Case c : { Case { 48000.0, 0 }, Case { 48000.0, 1 }, Case { 48000.0, 2 }, Case { 96000.0, 1 },
                          Case { 44100.0, 2 } })
    {
        const auto procedure = renderSweep (0.6f, -0.2f, true, c.sr, c.quality);
        const auto plainSmaller = renderSweep (0.4f, 0.0f, false, c.sr, c.quality);
        const auto plainFull = renderSweep (0.6f, 0.0f, false, c.sr, c.quality);
        const double same = maxDiff (procedure, plainSmaller), differs = maxDiff (procedure, plainFull);
        CAPTURE (c.sr, c.quality, same, differs);
        CHECK (same < 1e-4);    // rounding only
        CHECK (differs > 0.05); // the Poly Mod path is live
    }
}

TEST_CASE ("Envelope response procedure: LPF Velocity scales only the direct path", "[envelope][env002][polymod]")
{
    // With LPF Velocity on the depth is 7 fe (A v + B): an offset, not a depth
    // proportional to velocity. At v = 0.5, LPF Env 0.6 with Poly Mod -0.2
    // equals a fixed LPF Env of 0.1 with velocity off, and not 0.4 x v.
    const auto procedure = renderSweep (0.6f, -0.2f, true, 48000.0, 0, true, 0.5f);
    const auto offset = renderSweep (0.1f, 0.0f, false, 48000.0, 0, false, 0.5f);
    const auto proportional = renderSweep (0.4f, 0.0f, false, 48000.0, 0, true, 0.5f);
    const double same = maxDiff (procedure, offset), differs = maxDiff (procedure, proportional);
    CAPTURE (same, differs);
    CHECK (same < 1e-4);
    CHECK (differs > 0.05);
}
