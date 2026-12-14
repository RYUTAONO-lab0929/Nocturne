// Unit tests: CC 7 volume and CC 74 brightness, the engine side (#193).
// OM p.74 (DOCUMENTED): CC 7 is combined with Master Volume, CC 74 is added to
// the low-pass cutoff. How much (value / 127, one semitone per unit) is
// INFERRED (SynthEngine::setMidiVolume / setBrightness).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <vector>

#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
SynthParams darkPatch()
{
    SynthParams p;
    p.masterVolume = 0.7f;
    p.lpfCutoffHz = 400.0f; // dark, so opening the low-pass shows
    return p;
}

struct Out
{
    std::vector<float> l, r;
};

/** Renders `blocks` blocks of 256 with notes 48 / 55 held; `before` runs after prepare and setParams. */
template <typename Before>
Out render (const SynthParams& p, int blocks, Before&& before)
{
    SynthEngine e;
    e.prepare (48000.0, 256);
    e.setParams (p);
    before (e);
    e.noteOn (48, 0.9f);
    e.noteOn (55, 0.9f);
    Out o { std::vector<float> ((size_t) (256 * blocks)), std::vector<float> ((size_t) (256 * blocks)) };
    for (int b = 0; b < blocks; ++b)
        e.render (o.l.data() + 256 * b, o.r.data() + 256 * b, 256);
    return o;
}

bool same (const Out& a, const Out& b)
{
    return a.l.size() == b.l.size() && std::memcmp (a.l.data(), b.l.data(), a.l.size() * sizeof (float)) == 0
           && std::memcmp (a.r.data(), b.r.data(), a.r.size() * sizeof (float)) == 0;
}

double energy (const std::vector<float>& x, std::size_t from)
{
    double s = 0.0;
    for (std::size_t i = from; i < x.size(); ++i)
        s += (double) x[i] * x[i];
    return s;
}
} // namespace

TEST_CASE ("CC 7 / 74: none received changes nothing, bit for bit", "[midi][perf]")
{
    // The defaults (unity volume, no brightness) and setting them explicitly
    // to those values give the engine's output exactly as before #193.
    const auto p = darkPatch();
    const auto plain = render (p, 20, [] (SynthEngine&) {});
    const auto set = render (p, 20, [] (SynthEngine& e) {
        e.setMidiVolume (1.0f);
        e.setBrightness (0.0f);
    });
    CHECK (same (plain, set));
    SynthEngine e;
    CHECK (e.getMidiVolume() == 1.0f);
    CHECK (e.getBrightness() == 0.0f);
}

TEST_CASE ("CC 7: multiplies Master Volume (outputVolume), clamped, non-finite = unity", "[midi][perf]")
{
    SynthEngine e;
    auto p = darkPatch();
    e.prepare (48000.0, 256);
    e.setParams (p);
    CHECK (e.outputVolume() == 0.7f);
    e.setMidiVolume (64.0f / 127.0f);
    CHECK (e.outputVolume() == Catch::Approx (0.7 * 64.0 / 127.0).epsilon (1e-6));
    p.masterVolume = 0.5f; // the knob moves: the product follows
    e.setParams (p);
    CHECK (e.outputVolume() == Catch::Approx (0.5 * 64.0 / 127.0).epsilon (1e-6));
    e.setMidiVolume (2.0f);
    CHECK (e.getMidiVolume() == 1.0f);
    e.setMidiVolume (-1.0f);
    CHECK (e.getMidiVolume() == 0.0f);
    e.setMidiVolume (std::nanf (""));
    CHECK (e.getMidiVolume() == 1.0f);

    // In the engine's own volume stage: half the CC 7 = half the output, once
    // the 20 ms volume glide has settled (from 400 ms on).
    const auto full = render (darkPatch(), 120, [] (SynthEngine&) {});
    const auto half = render (darkPatch(), 120, [] (SynthEngine& x) { x.setMidiVolume (0.5f); });
    const auto zero = render (darkPatch(), 120, [] (SynthEngine& x) { x.setMidiVolume (0.0f); });
    const std::size_t from = 256 * 75;
    REQUIRE (energy (full.l, from) > 1e-3);
    CHECK (energy (half.l, from) == Catch::Approx (0.25 * energy (full.l, from)).epsilon (1e-4));
    CHECK (energy (zero.l, from) < 1e-12 * energy (full.l, from));
}

TEST_CASE ("CC 74: brightness b plays as the cutoff raised by b semitones, bit for bit", "[midi][perf]")
{
    // The documented "added to the low-pass cutoff", one panel unit (a
    // semitone) per value, the unit the MPE Y axis uses (INFERRED).
    for (const int b : { 1, 12, 64, 127 })
    {
        CAPTURE (b);
        const auto p = darkPatch();
        auto raised = p;
        raised.lpfCutoffHz = p.lpfCutoffHz * std::exp2 ((float) b * SynthEngine::kYCutoffOctavesPerUnit);
        const auto bright = render (p, 12, [b] (SynthEngine& e) { e.setBrightness ((float) b); });
        const auto knob = render (raised, 12, [] (SynthEngine&) {});
        CHECK (same (bright, knob));
    }
    // And it does brighten: more energy through the opened filter.
    const auto p = darkPatch();
    const auto dark = render (p, 20, [] (SynthEngine&) {});
    const auto bright = render (p, 20, [] (SynthEngine& e) { e.setBrightness (48.0f); });
    CHECK (energy (bright.l, 256 * 10) > 1.5 * energy (dark.l, 256 * 10));
}

TEST_CASE ("CC 74: follows the cutoff knob after it is set; clamped; non-finite = none", "[midi][perf]")
{
    // A knob move after the brightness keeps the offset on the new cutoff.
    auto p = darkPatch();
    auto moved = p;
    moved.lpfCutoffHz = 800.0f;
    auto raised = moved;
    raised.lpfCutoffHz = moved.lpfCutoffHz * std::exp2 (24.0f * SynthEngine::kYCutoffOctavesPerUnit);
    const auto bright = render (p, 12, [&moved] (SynthEngine& e) {
        e.setBrightness (24.0f);
        e.setParams (moved);
    });
    const auto knob = render (raised, 12, [] (SynthEngine&) {});
    CHECK (same (bright, knob));

    SynthEngine e;
    e.setBrightness (500.0f);
    CHECK (e.getBrightness() == 127.0f);
    e.setBrightness (-3.0f);
    CHECK (e.getBrightness() == 0.0f);
    e.setBrightness (std::nanf (""));
    CHECK (e.getBrightness() == 0.0f);
}

TEST_CASE ("CC 7 / 74 stay through CC 121, All Notes / Sound Off and prepare, as the mod wheel", "[midi][perf]")
{
    // MIDI RP-015 leaves volume and the sound controllers (70-79) at Reset All
    // Controllers (INFERRED for the hardware, which the manual does not say).
    SynthEngine e;
    e.prepare (48000.0, 256);
    e.setParams (darkPatch());
    e.setMidiVolume (0.25f);
    e.setBrightness (90.0f);
    e.resetControllers();
    e.allNotesOff();
    e.allSoundOff();
    e.prepare (44100.0, 128);
    CHECK (e.getMidiVolume() == 0.25f);
    CHECK (e.getBrightness() == 90.0f);
    CHECK (e.outputVolume() == Catch::Approx (0.7 * 0.25).epsilon (1e-6));
}
