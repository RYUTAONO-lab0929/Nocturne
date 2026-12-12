// NOC-DSP-ENV-002 (#25), part 1: the knob -> time mapping, end to end
// (panel value -> hw::envSeconds -> AdsrEnvelope stage durations), and part 2:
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
struct Times { double attack, decay99, release99; };

// Seconds from note-on until the level first reaches 1.0; from the decay's start
// until 99 % of the way from 1.0 to sustain; from note-off until 1 % of the
// level at note-off.
Times measure (float knob, double sr, float sustain = 0.0f)
{
    const float t = hw::envSeconds (knob);
    AdsrEnvelope env;
    env.prepare (sr);
    env.setParams ({ t, t, sustain, t });
    env.noteOn();
    long n = 0;
    while (env.process() < 1.0f)
        ++n;
    const double attack = (double) (n + 1) / sr;
    const float target = sustain + 0.01f * (1.0f - sustain);
    long m = 0;
    while (env.process() > target)
        ++m;
    const double decay = (double) (m + 1) / sr;
    // Release from a held level of 0.5 (sustain 0.5 render).
    AdsrEnvelope rel;
    rel.prepare (sr);
    rel.setParams ({ 0.0005f, 0.0005f, 0.5f, t });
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

TEST_CASE ("Envelope curves: knob values give the mapped stage times at any rate", "[envelope][env002]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const float knob : { 0.0f, 16.0f, 40.0f, 64.0f, 80.0f, 100.0f, 127.0f })
        {
            const double t = hw::envSeconds (knob);
            const Times m = measure (knob, sr);
            CAPTURE (sr, knob, t, m.attack, m.decay99, m.release99);
            const double tol = 0.01 * t + 2.0 / sr; // 1 % plus the sample grid
            CHECK (std::abs (m.attack - t) <= tol);
            CHECK (std::abs (m.decay99 - t) <= tol);
            CHECK (std::abs (m.release99 - t) <= tol);
        }
}

namespace
{
std::vector<float> renderSweep (float lpfEnv, float polyModEnv, bool toLpf)
{
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = 200.0f;
    p.lpfEnvAmount = lpfEnv;
    p.polyMod.filterEnvAmount = polyModEnv;
    p.polyMod.toLpf = toLpf;
    p.filterEnv = { 0.01f, 0.4f, 0.2f, 0.2f };
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    voice.start (45, 1.0f, 1);
    std::vector<float> y (24000, 0.0f);
    voice.render (p, y.data(), 24000);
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
    // (once U-ENV-5 is measured) must change it on purpose.
    STATIC_CHECK (static_cast<double> (Voice::kEnvOctaves) == Voice::kPolyModFilterOctaves);
    const auto procedure = renderSweep (0.6f, -0.2f, true);
    const auto plainSmaller = renderSweep (0.4f, 0.0f, false);
    const auto plainFull = renderSweep (0.6f, 0.0f, false);
    const double same = maxDiff (procedure, plainSmaller), differs = maxDiff (procedure, plainFull);
    CAPTURE (same, differs);
    CHECK (same < 1e-4);   // rounding only
    CHECK (differs > 0.05); // the Poly Mod path is live
}
