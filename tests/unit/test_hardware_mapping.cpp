// Tests for hardware-unit -> engine-unit parameter mapping (NOC-RES-002).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>

#include "dsp/params/HardwareMapping.h"

using namespace nocturne::dsp;

TEST_CASE ("Oscillator frequency: 61 semitone steps, 24 = played note", "[mapping]")
{
    CHECK (hw::freqSemitones (0) == -24.0f);
    CHECK (hw::freqSemitones (24) == 0.0f);
    CHECK (hw::freqSemitones (60) == 36.0f);
    CHECK (hw::freqSemitones (24.4f) == 0.0f); // stepped
    CHECK (hw::freqSemitones (24.6f) == 1.0f);
    CHECK (hw::freqSemitones (-5) == -24.0f);  // clamped
    CHECK (hw::freqSemitones (99) == 36.0f);
}

TEST_CASE ("Bipolar and fine controls are centred at 127", "[mapping]")
{
    CHECK (hw::bipolar (127) == 0.0f);
    CHECK (hw::bipolar (0) == -1.0f);
    CHECK (hw::bipolar (254) == 1.0f);
    CHECK (hw::fineCents (127) == 0.0f);
    CHECK (hw::fineCents (0) == -50.0f);
    CHECK (hw::fineCents (254) == 50.0f);
}

TEST_CASE ("Pulse width is square at the centre and narrow at both ends", "[mapping]")
{
    CHECK (hw::pulseWidth (127.5f) == Catch::Approx (0.5f));
    CHECK (hw::pulseWidth (0) == Catch::Approx (0.05f));
    CHECK (hw::pulseWidth (255) == Catch::Approx (0.95f));
}

TEST_CASE ("Filter cutoff: one semitone per step, 164 = 20 kHz", "[mapping]")
{
    CHECK (hw::cutoffHz (164) == Catch::Approx (20000.0f));
    for (float v : { 10.0f, 80.0f, 150.0f })
        CHECK (hw::cutoffHz (v + 12.0f) / hw::cutoffHz (v) == Catch::Approx (2.0f)); // 12 steps = 1 octave
    CHECK (hw::cutoffHz (0) == Catch::Approx (20000.0f * std::exp2 (-164.0f / 12.0f)));
    float prev = 0.0f;
    for (int v = 0; v <= 164; ++v)
    {
        CHECK (hw::cutoffHz ((float) v) > prev);
        prev = hw::cutoffHz ((float) v);
    }
}

TEST_CASE ("Key amount off / half / full", "[mapping]")
{
    CHECK (hw::keyTrack (0) == 0.0f);
    CHECK (hw::keyTrack (1) == 0.5f);
    CHECK (hw::keyTrack (2) == 1.0f);
    CHECK (hw::keyTrack (1.4f) == 0.5f);
}

TEST_CASE ("Envelope time and LFO rate are exponential over their ranges", "[mapping]")
{
    CHECK (hw::envSeconds (0) == Catch::Approx (0.0005f));
    CHECK (hw::envSeconds (127) == Catch::Approx (20.0f));
    // equal steps -> equal ratios
    CHECK (hw::envSeconds (40) / hw::envSeconds (20) == Catch::Approx (hw::envSeconds (120) / hw::envSeconds (100)));
    CHECK (hw::lfoHz (0) == Catch::Approx (0.05f));
    CHECK (hw::lfoHz (254) == Catch::Approx (500.0f));
    CHECK (hw::lfoHz (127) == Catch::Approx (5.0f)); // geometric centre
}

TEST_CASE ("Unipolar controls map 0..max to 0..1 and clamp", "[mapping]")
{
    CHECK (hw::unit (0, 127) == 0.0f);
    CHECK (hw::unit (127, 127) == 1.0f);
    CHECK (hw::unit (300, 255) == 1.0f);
    CHECK (hw::unit (-1, 255) == 0.0f);
}

TEST_CASE ("Default program converts to the intended engine settings", "[mapping]")
{
    const auto p = hw::toSynthParams (hw::HardwareValues {});
    CHECK (p.osc1.semitones == 0.0f);
    CHECK (p.osc1.fineCents == 0.0f);
    CHECK (p.osc1.shape == Catch::Approx (0.5f));
    CHECK (p.osc1.pulseWidth == Catch::Approx (0.5f));
    CHECK (p.osc1.level == Catch::Approx (0.803f).margin (0.001));
    CHECK (p.osc2.level == 0.0f);
    CHECK (p.lpfCutoffHz == Catch::Approx (20000.0f));
    CHECK (p.hpfCutoffHz < 2.0f);
    CHECK (p.lpfEnvAmount == 0.0f);
    CHECK (p.lpfKeyTrack == 0.0f);
    CHECK (p.ampEnv.attack == Catch::Approx (0.00207f).epsilon (0.01));
    CHECK (p.ampEnv.decay == Catch::Approx (0.396f).epsilon (0.01));
    CHECK (p.ampEnv.sustain == 1.0f);
    CHECK (p.ampEnv.release == Catch::Approx (0.308f).epsilon (0.01));
    CHECK (p.filterEnv.sustain == 0.0f);
    CHECK (p.polyMod.filterEnvAmount == 0.0f);
    CHECK (p.polyMod.osc2Amount == 0.0f);
    CHECK (p.lfo.rateHz == Catch::Approx (2.02f).epsilon (0.01));
    CHECK (p.lfo.initialAmount == 0.0f);
    CHECK (p.osc2Keyboard);
    CHECK_FALSE (p.osc2LowFreq);
    CHECK (p.slop == 0.0f);
}

TEST_CASE ("Every hardware field reaches its engine parameter through the mapping", "[mapping]")
{
    // Change one hardware field at a time and check that its engine field gets
    // the mapped value (switch fields are additionally checked for cross-wiring below).
    const hw::HardwareValues d;
    auto conv = [] (auto edit) { hw::HardwareValues h; edit (h); return hw::toSynthParams (h, 0.0f); };
    CHECK (conv ([] (auto& h) { h.osc1.freq = 60; }).osc1.semitones == 36.0f);
    CHECK (conv ([] (auto& h) { h.osc2.freq = 0; }).osc2.semitones == -24.0f);
    CHECK (conv ([] (auto& h) { h.osc1.fine = 254; }).osc1.fineCents == 50.0f);
    CHECK (conv ([] (auto& h) { h.osc2.fine = 0; }).osc2.fineCents == -50.0f);
    CHECK (conv ([] (auto& h) { h.osc2.shape = 254; }).osc2.shape == 1.0f);
    CHECK (conv ([] (auto& h) { h.osc2.pw = 0; }).osc2.pulseWidth == Catch::Approx (0.05f));
    CHECK (conv ([] (auto& h) { h.osc2.level = 127; }).osc2.level == 1.0f);
    CHECK (conv ([] (auto& h) { h.subLevel = 127; }).subLevel == 1.0f);
    CHECK (conv ([] (auto& h) { h.noiseLevel = 127; }).noiseLevel == 1.0f);
    CHECK (conv ([] (auto& h) { h.lpfCutoff = 152; }).lpfCutoffHz == Catch::Approx (10000.0f));
    CHECK (conv ([] (auto& h) { h.hpfCutoff = 152; }).hpfCutoffHz == Catch::Approx (10000.0f));
    CHECK (conv ([] (auto& h) { h.lpfResonance = 255; }).lpfResonance == 1.0f);
    CHECK (conv ([] (auto& h) { h.hpfResonance = 255; }).hpfResonance == 1.0f);
    CHECK (conv ([] (auto& h) { h.lpfEnvAmount = 0; }).lpfEnvAmount == -1.0f);
    CHECK (conv ([] (auto& h) { h.lpfKeyAmount = 2; }).lpfKeyTrack == 1.0f);
    CHECK (conv ([] (auto& h) { h.filterEnv.attack = 127; }).filterEnv.attack == Catch::Approx (20.0f));
    CHECK (conv ([] (auto& h) { h.filterEnv.decay = 127; }).filterEnv.decay == Catch::Approx (20.0f));
    CHECK (conv ([] (auto& h) { h.filterEnv.sustain = 127; }).filterEnv.sustain == 1.0f);
    CHECK (conv ([] (auto& h) { h.filterEnv.release = 127; }).filterEnv.release == Catch::Approx (20.0f));
    CHECK (conv ([] (auto& h) { h.ampEnv.attack = 127; }).ampEnv.attack == Catch::Approx (20.0f));
    CHECK (conv ([] (auto& h) { h.ampEnv.decay = 0; }).ampEnv.decay == Catch::Approx (0.0005f));
    CHECK (conv ([] (auto& h) { h.ampEnv.sustain = 0; }).ampEnv.sustain == 0.0f);
    CHECK (conv ([] (auto& h) { h.ampEnv.release = 127; }).ampEnv.release == Catch::Approx (20.0f));
    CHECK (conv ([] (auto& h) { h.polyModFilterEnv = 254; }).polyMod.filterEnvAmount == 1.0f);
    CHECK (conv ([] (auto& h) { h.polyModOsc2 = 0; }).polyMod.osc2Amount == -1.0f);
    CHECK (conv ([] (auto& h) { h.slop = 127; }).slop == 1.0f);
    CHECK (conv ([] (auto& h) { h.lfoFreq = 254; }).lfo.rateHz == Catch::Approx (500.0f));
    CHECK (conv ([] (auto& h) { h.lfoShape = 4; }).lfo.shape == 4);
    CHECK (conv ([] (auto& h) { h.lfoInitialAmount = 255; }).lfo.initialAmount == 1.0f);
    CHECK (conv ([] (auto& h) { h.masterVolume = 0.25f; }).masterVolume == 0.25f);
    // switches
    CHECK (conv ([] (auto& h) { h.osc1Sync = true; }).osc1Sync);
    CHECK (conv ([] (auto& h) { h.osc2LowFreq = true; }).osc2LowFreq);
    CHECK_FALSE (conv ([] (auto& h) { h.osc2Keyboard = false; }).osc2Keyboard);
    CHECK (conv ([] (auto& h) { h.vintage = true; }).vintage);
    CHECK (conv ([] (auto& h) { h.lfoSync = true; }).lfo.sync);
    CHECK_FALSE (conv ([] (auto& h) { h.lfoFreq = 0; }).lfo.sync);
    // lfo_freq selects the synced period (not a default that happens to match)
    CHECK (conv ([] (auto& h) { h.lfoFreq = 0; }).lfo.syncPeriodPpq == 32.0);
    CHECK (conv ([] (auto& h) { h.lfoFreq = 190; }).lfo.syncPeriodPpq == 0.25);
    CHECK (conv ([] (auto& h) { h.lfoFreq = 254; h.lfoShape = 4; }).lfo.syncPeriodPpq == 0.0625);
    // Each destination switch alone sets exactly its own engine flag.
    using PM = SynthParams::PolyMod;
    auto pmFlags = [] (const PM& m) { return std::array<bool, 5> { m.toFreq1, m.toShape1, m.toPw1, m.toLpf, m.toHpf }; };
    bool hw::HardwareValues::*pmSwitch[5] = { &hw::HardwareValues::pmFreq1, &hw::HardwareValues::pmShape1,
                                               &hw::HardwareValues::pmPw1, &hw::HardwareValues::pmLpf,
                                               &hw::HardwareValues::pmHpf };
    for (int i = 0; i < 5; ++i)
    {
        hw::HardwareValues h;
        h.*pmSwitch[i] = true;
        const auto f = pmFlags (hw::toSynthParams (h).polyMod);
        for (int j = 0; j < 5; ++j)
            CHECK (f[(size_t) j] == (i == j));
    }
    using LF = SynthParams::Lfo;
    auto lfoFlags = [] (const LF& l) { return std::array<bool, 6> { l.toFreq1, l.toFreq2, l.toPw12, l.toAmp, l.toLpf, l.toHpf }; };
    bool hw::HardwareValues::*lfoSwitch[6] = { &hw::HardwareValues::lfoFreq1, &hw::HardwareValues::lfoFreq2,
                                                &hw::HardwareValues::lfoPw12, &hw::HardwareValues::lfoAmp,
                                                &hw::HardwareValues::lfoLpf, &hw::HardwareValues::lfoHpf };
    for (int i = 0; i < 6; ++i)
    {
        hw::HardwareValues h;
        h.*lfoSwitch[i] = true;
        const auto f = lfoFlags (hw::toSynthParams (h).lfo);
        for (int j = 0; j < 6; ++j)
            CHECK (f[(size_t) j] == (i == j));
    }
    CHECK (hw::toSynthParams (d, 2.0f).pitchBendSemis == 2.0f);
    // One field must not leak into another: osc1 edits leave osc2 alone.
    const auto p = conv ([] (auto& h) { h.osc1.level = 0; h.osc1.shape = 0; });
    CHECK (p.osc2.level == 0.0f);
    CHECK (p.osc2.shape == Catch::Approx (0.5f));
    CHECK (p.osc1.level == 0.0f);
}

TEST_CASE ("Mid-range values and clamps go through the right curve", "[mapping]")
{
    auto conv = [] (auto edit) { hw::HardwareValues h; edit (h); return hw::toSynthParams (h); };
    // mid values distinguish /255 from /254 etc.
    CHECK (conv ([] (auto& h) { h.hpfResonance = 51; }).hpfResonance == Catch::Approx (0.2f));
    CHECK (conv ([] (auto& h) { h.lpfResonance = 51; }).lpfResonance == Catch::Approx (0.2f));
    CHECK (conv ([] (auto& h) { h.lfoInitialAmount = 51; }).lfo.initialAmount == Catch::Approx (0.2f));
    CHECK (conv ([] (auto& h) { h.osc1.shape = 63.5f; }).osc1.shape == Catch::Approx (0.25f));
    CHECK (conv ([] (auto& h) { h.subLevel = 63.5f; }).subLevel == Catch::Approx (0.5f));
    // clamps and rounding
    CHECK (conv ([] (auto& h) { h.masterVolume = 3.0f; }).masterVolume == 1.0f);
    CHECK (conv ([] (auto& h) { h.masterVolume = -1.0f; }).masterVolume == 0.0f);
    CHECK (conv ([] (auto& h) { h.lfoShape = 2.6f; }).lfo.shape == 3);
    CHECK (conv ([] (auto& h) { h.lfoShape = 9.0f; }).lfo.shape == 4);
    CHECK (conv ([] (auto& h) { h.lpfKeyAmount = 0.6f; }).lpfKeyTrack == 0.5f);
}

TEST_CASE ("Effects slot: panel units to chain values", "[mapping][fx]")
{
    namespace fx = nocturne::dsp::fx;
    hw::HardwareValues::FxSlot s;
    auto p = hw::toFxSlot (s); // defaults
    CHECK (p.type == fx::Type::off);
    CHECK (p.mix == Catch::Approx (64.0 / 127.0));
    CHECK (p.param1 == Catch::Approx (128.0 / 255.0));
    CHECK (p.param2 == Catch::Approx (64.0 / 127.0));
    CHECK_FALSE (p.sync);

    s = { 3.0f, 127.0f, 255.0f, 0.0f, true };
    p = hw::toFxSlot (s);
    CHECK (p.type == fx::Type::chorus);
    CHECK (p.mix == 1.0f);
    CHECK (p.param1 == 1.0f);
    CHECK (p.param2 == 0.0f);
    CHECK (p.sync);

    s = { 12.6f, 31.75f, 51.0f, 254.0f, false }; // rounds to Spring; param2 clamps
    p = hw::toFxSlot (s);
    CHECK (p.type == fx::Type::spring);
    CHECK (p.mix == Catch::Approx (0.25));
    CHECK (p.param1 == Catch::Approx (0.2));
    CHECK (p.param2 == 1.0f);

    for (float bad : { -1.0f, 14.0f, 99.0f, NAN, INFINITY })
    {
        s.type = bad;
        CHECK (hw::toFxSlot (s).type == fx::Type::off);
    }
}
