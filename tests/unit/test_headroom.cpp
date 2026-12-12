// NOC-DSP-MIX-001 part 1: gain staging of the 6-voice sum (docs/architecture/HEADROOM.md).
// Levels are simulated engine output, not hardware measurements.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
/** Peak of the engine output over 2 s (after a 0.2 s onset) with the given
    notes held at velocity 1. */
double enginePeak (const std::function<void (SynthParams&)>& patch, const std::vector<int>& notes, float master)
{
    SynthEngine e;
    e.prepare (48000.0, 512);
    SynthParams p;
    p.masterVolume = master;
    patch (p);
    e.setParams (p);
    for (const int n : notes)
        e.noteOn (n, 1.0f);
    std::vector<float> l (512), r (512);
    double peak = 0.0;
    for (int b = 0; b < 48000 * 2 / 512; ++b)
    {
        std::fill (l.begin(), l.end(), 0.0f);
        e.render (l.data(), r.data(), 512);
        if (b >= 19)
            for (const float v : l)
                peak = std::max (peak, (double) std::abs (v));
    }
    return peak;
}

const std::vector<int> kChord { 48, 52, 55, 60, 64, 67 }; // six voices

void allSourcesOpen (SynthParams& p)
{
    p.osc1.level = p.osc2.level = p.subLevel = p.noiseLevel = 1.0f;
    p.lpfCutoffHz = 20000.0f;
}

void resonantPolyMod (SynthParams& p)
{
    p.osc1.level = p.osc2.level = 1.0f;
    p.lpfCutoffHz = 300.0f;
    p.lpfResonance = 1.0f;
    p.polyMod.osc2Amount = 1.0f;
    p.polyMod.toLpf = true;
}
} // namespace

TEST_CASE ("Headroom: the loudest non-resonant chord peaks at about full scale with Master Volume at 1", "[headroom]")
{
    // Defines the voice-bus gain: all four sources at full level, filter open,
    // six voices (simulated 3.54 before the bus gain).
    const double peak = enginePeak (allSourcesOpen, kChord, 1.0f);
    CAPTURE (peak);
    CHECK (peak > 0.85);
    CHECK (peak < 1.1);
}

TEST_CASE ("Headroom: the default patch leaves room for chords", "[headroom]")
{
    const double one = enginePeak ([] (SynthParams&) {}, { 57 }, 1.0f);
    const double six = enginePeak ([] (SynthParams&) {}, kChord, 1.0f);
    CAPTURE (one, six);
    CHECK (six < 0.5);  // about -9 dBFS: a 6-note chord of the init sound does not clip
    CHECK (one > 0.05); // and one note is still clearly audible (about -21 dBFS)
}

TEST_CASE ("Headroom: resonant audio-rate Poly Mod chords stay below full scale at the default Master Volume", "[headroom]")
{
    // The loudest case found (Osc 2 -> LPF at res 1, six voices: 4.08 before
    // the bus gain). At Master Volume 1 it exceeds full scale by about 1 dB;
    // that remainder belongs to the output-stage decision (VCA-001, #20).
    SynthParams defaults;
    const double atDefault = enginePeak (resonantPolyMod, kChord, defaults.masterVolume);
    const double atFull = enginePeak (resonantPolyMod, kChord, 1.0f);
    CAPTURE (atDefault, atFull);
    CHECK (atDefault < 1.0);
    CHECK (atFull < 1.3);
}
