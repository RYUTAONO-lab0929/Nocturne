// The engine's last line of defence against non-finite values (NOC-QA-003, #64):
// SynthEngine sanitises its output, so a non-finite parameter that reaches the
// voices must never come out as NaN / Inf. The plug-in's mapping keeps such values
// out (hw::toSynthParams clamps), so nothing else in the suite feeds one in: with
// sanitize() letting NaN / Inf through, every other test still passed (#187 review).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
/** Renders note 60 for 40 blocks of 256 with the poked parameters; returns the count of non-finite samples. */
template <typename Poke>
int nonFiniteSamples (Poke poke)
{
    SynthEngine e;
    e.prepare (48000.0, 256);
    SynthParams p = e.getParams();
    poke (p);
    e.setParams (p);
    e.noteOn (60, 0.8f);
    std::vector<float> l (256), r (256);
    int bad = 0;
    for (int b = 0; b < 40; ++b)
    {
        e.render (l.data(), r.data(), 256);
        for (int i = 0; i < 256; ++i)
            bad += (! std::isfinite (l[(size_t) i]) || ! std::isfinite (r[(size_t) i])) ? 1 : 0;
    }
    return bad;
}

constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
} // namespace

TEST_CASE ("Engine output stays finite with non-finite parameters", "[engine][nonfinite]")
{
    CHECK (nonFiniteSamples ([] (SynthParams& p) { p.ampEnvAmount = kInf; }) == 0);
    CHECK (nonFiniteSamples ([] (SynthParams& p) { p.ampEnvAmount = kNaN; }) == 0);
    CHECK (nonFiniteSamples ([] (SynthParams& p) { p.osc1.level = kInf; }) == 0);
    CHECK (nonFiniteSamples ([] (SynthParams& p) { p.noiseLevel = kInf; }) == 0);
    CHECK (nonFiniteSamples ([] (SynthParams& p) { p.subLevel = kInf; }) == 0);
    CHECK (nonFiniteSamples ([] (SynthParams& p) { p.lpfResonance = kNaN; }) == 0);
    CHECK (nonFiniteSamples ([] (SynthParams& p) { p.masterVolume = kInf; }) == 0);
}
