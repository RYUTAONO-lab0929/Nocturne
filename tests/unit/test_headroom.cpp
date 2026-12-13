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
/** Peak of the engine output over `seconds` (after a 0.2 s onset) with the
    given notes held at velocity 1. Free-running VCO phases keep realigning,
    so peaks need long windows (10 s). */
double enginePeak (const std::function<void (SynthParams&)>& patch, const std::vector<int>& notes, float master,
                   int seconds = 10)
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
    for (int b = 0; b < 48000 * seconds / 512; ++b)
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

void pulseLowVoicing (SynthParams& p) // found in review: the loudest non-resonant case so far
{
    allSourcesOpen (p);
    p.osc1.shape = p.osc2.shape = 1.0f;
    p.osc1.pulseWidth = p.osc2.pulseWidth = 0.2f;
    p.osc2.semitones = 7.0f;
}

void hpfResonant (SynthParams& p) // found in review: the loudest resonant case so far
{
    allSourcesOpen (p);
    p.osc1.shape = p.osc2.shape = 1.0f;
    p.hpfCutoffHz = 100.0f;
    p.hpfResonance = 1.0f;
}
} // namespace

TEST_CASE ("Headroom: the reference chord peaks at full scale (+-1 dB) with Master Volume at 1", "[headroom]")
{
    // Defines the nominal voice-bus gain: all four sources at full level (saw),
    // filter open, six voices (simulated 0.92 at Master 1 with the mixer's
    // summing stage, MIX-001 part 2; 1.06 before it).
    // A nominal reference, not a bound on every patch (see below).
    const double peak = enginePeak (allSourcesOpen, kChord, 1.0f);
    CAPTURE (peak);
    CHECK (peak > 0.891); // -1 dB
    CHECK (peak < 1.122); // +1 dB
}

TEST_CASE ("Headroom: the default patch leaves room for chords", "[headroom]")
{
    const double one = enginePeak ([] (SynthParams&) {}, { 57 }, 1.0f);
    const double six = enginePeak ([] (SynthParams&) {}, kChord, 1.0f);
    CAPTURE (one, six);
    CHECK (six < 0.5);  // about -9 dBFS: a 6-note chord of the init sound does not clip
    CHECK (one > 0.05); // and one note is still clearly audible (about -21 dBFS)
}

TEST_CASE ("Headroom: known engine-output cases above full scale stay as documented (before the output stage)", "[headroom]")
{
    // Characterisation, not acceptance: these exceed full scale today and are
    // listed in docs/architecture/HEADROOM.md and project/blockers.md. The
    // ranges keep that record true: a fix (#20) or a level change must update
    // the doc and these bounds together.
    const std::vector<int> low { 24, 31, 36, 43, 48, 55 }, cluster { 40, 41, 42, 43, 44, 45 };
    const double pulse = enginePeak (pulseLowVoicing, low, 1.0f);
    const double hpf = enginePeak (hpfResonant, cluster, 1.0f);
    CAPTURE (pulse, hpf);
    // The mixer's summing stage (NOC-DSP-MIX-001 part 2) lowered both: pulse
    // 1.71 -> 1.15, HPF 5.12 -> 4.28 (docs/architecture/MIXER_MODEL.md).
    // The in-phase pulse of the Shape morph (#140, NOC-DSP-OSC-005) then
    // raised the pulse voicing: 1.146 -> 1.270 in this 10 s window (bisected,
    // #145); about +0.08 on average over twelve 10 s windows. The range is the
    // record +-10 %. It is not a revert detector: the pre-#140 waveform also
    // peaks above 1.15 in other windows (up to 1.19).
    CHECK (pulse > 1.15); // simulated 1.270 (+2.1 dBFS)
    CHECK (pulse < 1.40);
    CHECK (hpf > 3.8); // simulated 4.28 (+12.6 dBFS)
    CHECK (hpf < 4.8);
}
