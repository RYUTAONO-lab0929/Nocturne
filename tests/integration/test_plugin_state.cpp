// Integration tests: the real NocturneProcessor saves, migrates and rejects
// session state through getStateInformation / setStateInformation (NOC-STATE-001).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "plugin/PluginProcessor.h"
#include "state/StateFormat.h"

using namespace nocturne;

namespace
{
struct JuceSession
{
    juce::ScopedJuceInitialiser_GUI init;
};

float value (NocturneProcessor& p, const char* id)
{
    return p.getState().getRawParameterValue (id)->load();
}

juce::MemoryBlock binaryFromXml (const juce::String& xmlText)
{
    juce::MemoryBlock mb;
    const auto xml = juce::parseXML (xmlText);
    REQUIRE (xml != nullptr);
    juce::AudioProcessor::copyXmlToBinary (*xml, mb);
    return mb;
}

juce::String stateTag (NocturneProcessor& p) { return p.getState().state.getType().toString(); }
} // namespace

TEST_CASE ("Plug-in exposes exactly the schema parameters with schema defaults", "[plugin][state]")
{
    JuceSession s;
    NocturneProcessor p;
    CHECK ((std::size_t) p.getParameters().size() == state::kParamCount);
    for (std::size_t i = 0; i < state::kParamCount; ++i)
    {
        INFO (state::kParams[i].id);
        auto* raw = p.getState().getRawParameterValue (state::kParams[i].id);
        REQUIRE (raw != nullptr);
        CHECK (raw->load() == Catch::Approx (state::defaultValue (i)).margin (1e-4));
    }
}

TEST_CASE ("Plug-in state round-trips and is written as the current version", "[plugin][state]")
{
    JuceSession s;
    NocturneProcessor a;
    auto set = [&] (const char* id, float v) {
        auto* prm = a.getState().getParameter (id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    };
    set (pid::lpfCutoff, 90.0f);
    set (pid::lfoShape, 4.0f);
    set (pid::vintageMode, 1.0f);
    juce::MemoryBlock mb;
    a.getStateInformation (mb);
    const auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    REQUIRE (xml != nullptr);
    CHECK (xml->getIntAttribute ("stateVersion") == state::kCurrentVersion);

    NocturneProcessor b;
    b.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (value (b, pid::lpfCutoff) == Catch::Approx (90.0f).margin (1e-3));
    CHECK (value (b, pid::lfoShape) == 4.0f);
    CHECK (value (b, pid::vintageMode) == 1.0f);
}

TEST_CASE ("Plug-in migrates a version-1 session (engine units)", "[plugin][state]")
{
    JuceSession s;
    NocturneProcessor p;
    const auto tag = stateTag (p);
    const auto mb = binaryFromXml ("<" + tag + " stateVersion=\"1\">"
                                   "<PARAM id=\"lpf_cutoff\" value=\"1000\"/>"
                                   "<PARAM id=\"aenv_attack\" value=\"0.5\"/>"
                                   "<PARAM id=\"osc1_freq\" value=\"-12\"/>"
                                   "<PARAM id=\"lpf_key_track\" value=\"1\"/>"
                                   "<PARAM id=\"master_volume\" value=\"0.5\"/>"
                                   "</" + tag + ">");
    p.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (dsp::hw::cutoffHz (value (p, pid::lpfCutoff)) == Catch::Approx (1000.0f).epsilon (1e-3));
    CHECK (dsp::hw::envSeconds (value (p, pid::aenvA)) == Catch::Approx (0.5f).epsilon (1e-3));
    CHECK (value (p, pid::osc1Freq) == 12.0f);
    CHECK (value (p, pid::lpfKeyTrack) == 2.0f);
    CHECK (value (p, pid::masterVolume) == Catch::Approx (0.5f));
    // A session saved before versioning (no attribute) is treated as version 1.
    NocturneProcessor q;
    // 1000 Hz: read as version 1 it becomes step ~114; read as version 2 it would clamp to 164.
    const auto unversioned = binaryFromXml ("<" + tag + "><PARAM id=\"lpf_cutoff\" value=\"1000\"/></" + tag + ">");
    q.setStateInformation (unversioned.getData(), (int) unversioned.getSize());
    CHECK (dsp::hw::cutoffHz (value (q, pid::lpfCutoff)) == Catch::Approx (1000.0f).epsilon (1e-3));
}

TEST_CASE ("Plug-in keeps hardware-unit sessions labelled version 1 (builds #83-#85)", "[plugin][state]")
{
    JuceSession s;
    NocturneProcessor src;
    auto* cut = src.getState().getParameter (pid::lpfCutoff);
    cut->setValueNotifyingHost (cut->convertTo0to1 (100.0f));
    juce::MemoryBlock mb;
    src.getStateInformation (mb);
    auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    REQUIRE (xml != nullptr);
    xml->setAttribute ("stateVersion", 1); // what those builds wrote
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary (*xml, old);

    NocturneProcessor dst;
    dst.setStateInformation (old.getData(), (int) old.getSize());
    CHECK (value (dst, pid::lpfCutoff) == Catch::Approx (100.0f).margin (1e-3));
    CHECK (value (dst, pid::osc1Fine) == Catch::Approx (127.0f));
    CHECK (value (dst, pid::osc1Freq) == 24.0f);

    // Unreadable version text is treated as a missing version, not rejected.
    xml->setAttribute ("stateVersion", "abc");
    juce::MemoryBlock odd;
    juce::AudioProcessor::copyXmlToBinary (*xml, odd);
    NocturneProcessor third;
    third.setStateInformation (odd.getData(), (int) odd.getSize());
    CHECK (value (third, pid::lpfCutoff) == Catch::Approx (100.0f).margin (1e-3));
}

TEST_CASE ("Plug-in ignores malformed session data without crashing", "[plugin][state]")
{
    JuceSession s;
    NocturneProcessor p;
    const auto tag = stateTag (p);
    auto before = [&] { return value (p, pid::lpfCutoff); };
    const float original = before();

    // Garbage bytes, wrong root tag, version 0: state unchanged.
    const char junk[] = "this is not a plug-in state";
    p.setStateInformation (junk, (int) sizeof (junk));
    p.setStateInformation (nullptr, 10);
    p.setStateInformation (junk, 0);
    auto wrongTag = binaryFromXml ("<OTHER stateVersion=\"2\"><PARAM id=\"lpf_cutoff\" value=\"1\"/></OTHER>");
    p.setStateInformation (wrongTag.getData(), (int) wrongTag.getSize());
    auto v0 = binaryFromXml ("<" + tag + " stateVersion=\"0\"><PARAM id=\"lpf_cutoff\" value=\"1\"/></" + tag + ">");
    p.setStateInformation (v0.getData(), (int) v0.getSize());
    CHECK (before() == original);

    // Bad values inside a valid session: repaired (clamped / default), others applied.
    auto bad = binaryFromXml ("<" + tag + " stateVersion=\"2\">"
                              "<PARAM id=\"lpf_cutoff\" value=\"nan\"/>"
                              "<PARAM id=\"lpf_resonance\" value=\"9999\"/>"
                              "<PARAM id=\"slop\" value=\"12abc\"/>"
                              "<PARAM id=\"unknown\" value=\"5\"/>"
                              "<PARAM id=\"sub_level\" value=\"64\"/>"
                              "</" + tag + ">");
    p.setStateInformation (bad.getData(), (int) bad.getSize());
    CHECK (value (p, pid::lpfCutoff) == Catch::Approx (state::defaultValue (*state::indexOf (pid::lpfCutoff))));
    CHECK (value (p, pid::lpfRes) == 255.0f);
    CHECK (value (p, pid::slop) == 0.0f);
    CHECK (value (p, pid::subLevel) == Catch::Approx (64.0f));
}

TEST_CASE ("Plug-in passes Amp Env Amount, Amp Velocity and LPF Velocity to the engine", "[plugin][state][vca]")
{
    // NOC-DSP-VCA-001: the parameter tree -> ParameterSnapshot -> SynthParams path.
    JuceSession session;
    NocturneProcessor p;
    ParameterSnapshot snap (p.getState());
    auto set = [&] (const char* id, float v) {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (v));
    };
    const auto defaults = snap.read (0.0f);
    CHECK (defaults.ampEnvAmount == 1.0f);
    CHECK (defaults.ampVelocity);
    CHECK (! defaults.lpfVelocity);
    set (pid::aenvAmount, 63.5f);
    set (pid::aenvVelocity, 0.0f);
    set (pid::lpfVelocity, 1.0f);
    const auto changed = snap.read (0.0f);
    CHECK (changed.ampEnvAmount == Catch::Approx (0.5f).margin (1e-3));
    CHECK (! changed.ampVelocity);
    CHECK (changed.lpfVelocity);
}

TEST_CASE ("Plug-in passes the HPF env amount, key amount and velocity to the engine", "[plugin][state][hpf]")
{
    // NOC-DSP-VCA-001 part 3: hpf_env_amount / hpf_key_track / hpf_velocity -> SynthParams.
    JuceSession session;
    NocturneProcessor p;
    ParameterSnapshot snap (p.getState());
    auto set = [&] (const char* id, float v) {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (v));
    };
    const auto defaults = snap.read (0.0f);
    CHECK (defaults.hpfEnvAmount == 0.0f);
    CHECK (defaults.hpfKeyTrack == 0.0f);
    CHECK (! defaults.hpfVelocity);
    set (pid::hpfEnvAmt, 254.0f);
    set (pid::hpfKeyTrack, 2.0f);
    set (pid::hpfVelocity, 1.0f);
    const auto changed = snap.read (0.0f);
    CHECK (changed.hpfEnvAmount == Catch::Approx (1.0f).margin (1e-3));
    CHECK (changed.hpfKeyTrack == Catch::Approx (1.0f));
    CHECK (changed.hpfVelocity);
    CHECK (changed.lpfEnvAmount == defaults.lpfEnvAmount); // separate from the LPF's
    CHECK (! changed.lpfVelocity);
}

TEST_CASE ("Plug-in reads the distortion amount (default 0)", "[plugin][state][dist]")
{
    // NOC-DSP-DIST-001: distortion 0-127 -> ParameterSnapshot::distortionAmount 0-1.
    JuceSession session;
    NocturneProcessor p;
    ParameterSnapshot snap (p.getState());
    CHECK (snap.distortionAmount() == 0.0f);
    auto* param = p.getState().getParameter (pid::distortion);
    REQUIRE (param != nullptr);
    param->setValueNotifyingHost (param->convertTo0to1 (127.0f));
    CHECK (snap.distortionAmount() == Catch::Approx (1.0f));
    param->setValueNotifyingHost (param->convertTo0to1 (63.5f));
    CHECK (snap.distortionAmount() == Catch::Approx (0.5f).margin (1e-3));
}

TEST_CASE ("Plug-in passes Oscillator Quality to the engine (default Normal)", "[plugin][state][quality]")
{
    // NOC-DSP-OSC-006 part 3: osc_quality -> ParameterSnapshot -> SynthParams::oscQuality.
    JuceSession session;
    NocturneProcessor p;
    ParameterSnapshot snap (p.getState());
    auto* param = p.getState().getParameter (pid::oscQuality);
    REQUIRE (param != nullptr);
    CHECK (snap.read (0.0f).oscQuality == 1);
    for (const int q : { 0, 2, 1 })
    {
        param->setValueNotifyingHost (param->convertTo0to1 ((float) q));
        CHECK (snap.read (0.0f).oscQuality == q);
    }
}

TEST_CASE ("Plug-in passes aftertouch amount and destinations to the engine (default off)", "[plugin][state][aftertouch]")
{
    // NOC-MOD-EXP-001: at_amount / at_dest_* -> ParameterSnapshot -> SynthParams::aftertouch.
    JuceSession session;
    NocturneProcessor p;
    ParameterSnapshot snap (p.getState());
    auto set = [&] (const char* id, float v) {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (v));
    };
    const auto defaults = snap.read (0.0f).aftertouch;
    CHECK (defaults.amount == 0.0f);
    CHECK_FALSE (defaults.anyVoiceDest());
    CHECK_FALSE (defaults.toLfoAmt);
    CHECK (snap.pitchBendRange() == 2.0f);
    set (pid::atAmount, 0.0f);
    set (pid::atFreq2, 1.0f);
    set (pid::atHpf, 1.0f);
    set (pid::atLfoAmt, 1.0f);
    set (pid::pbendRange, 12.0f);
    const auto changed = snap.read (0.0f).aftertouch;
    CHECK (changed.amount == Catch::Approx (-1.0f));
    CHECK_FALSE (changed.toFreq1);
    CHECK (changed.toFreq2);
    CHECK_FALSE (changed.toLpf);
    CHECK (changed.toHpf);
    CHECK_FALSE (changed.toAmp);
    CHECK (changed.toLfoAmt);
    CHECK (snap.pitchBendRange() == 12.0f);
}

TEST_CASE ("Plug-in scales the pitch wheel by Pitch Wheel Range and routes channel pressure", "[plugin][state][aftertouch]")
{
    JuceSession session;
    NocturneProcessor p;
    p.prepareToPlay (48000.0, 256);
    juce::AudioBuffer<float> buf (2, 256);
    auto block = [&] (juce::MidiBuffer midi) {
        buf.clear();
        p.processBlock (buf, midi);
    };
    auto set = [&] (const char* id, float v) {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (v));
    };
    const float fullUp = 8191.0f / 8192.0f;

    // Wheel fully down at the default range (2 semitones).
    juce::MidiBuffer down;
    down.addEvent (juce::MidiMessage::pitchWheel (1, 0), 0);
    block (down);
    CHECK (p.getEngine().getParams().pitchBendSemis == Catch::Approx (-2.0f));

    // Wheel fully up at range 7.
    set (pid::pbendRange, 7.0f);
    juce::MidiBuffer up;
    up.addEvent (juce::MidiMessage::pitchWheel (1, 16383), 0);
    block (up);
    CHECK (p.getEngine().getParams().pitchBendSemis == Catch::Approx (7.0f * fullUp));

    // The range changes with the wheel held still: the next block follows it.
    set (pid::pbendRange, 12.0f);
    block ({});
    CHECK (p.getEngine().getParams().pitchBendSemis == Catch::Approx (12.0f * fullUp));
    set (pid::pbendRange, 0.0f);
    block ({});
    CHECK (p.getEngine().getParams().pitchBendSemis == 0.0f);

    // Channel pressure reaches the engine: Amp destination at full amount with
    // Amp Env Amount at half doubles the voice level (0.5 -> 1) after the glide.
    juce::MidiBuffer centre;
    centre.addEvent (juce::MidiMessage::pitchWheel (1, 8192), 0);
    block (centre);
    set (pid::atAmount, 254.0f);
    set (pid::atAmp, 1.0f);
    set (pid::aenvAmount, 63.5f);
    set (pid::distortion, 0.0f);
    set (pid::fxOn, 0.0f);
    set (pid::masterVolume, 0.5f); // stays under the output stage's knee at the doubled level
    auto level = [&] (int pressure) {
        juce::MidiBuffer m;
        m.addEvent (juce::MidiMessage::channelPressureChange (1, pressure), 0);
        block (m);
        for (int i = 0; i < 100; ++i)
            block ({});
        double s = 0.0;
        for (int b = 0; b < 20; ++b)
        {
            block ({});
            for (int i = 0; i < 256; ++i)
                s += (double) buf.getSample (0, i) * buf.getSample (0, i);
        }
        return std::sqrt (s / (20.0 * 256.0));
    };
    juce::MidiBuffer note;
    note.addEvent (juce::MidiMessage::noteOn (1, 57, (juce::uint8) 127), 0);
    block (note);
    const double none = level (0), full = level (127);
    INFO ("level none=" << none << " full=" << full);
    REQUIRE (none > 1.0e-3);
    CHECK (full / none == Catch::Approx (2.0).epsilon (0.02));
}

TEST_CASE ("Plug-in: Reset All Controllers (pressure, wheel, bend, sustain) and prepareToPlay clear held controllers (#173)", "[plugin][state][aftertouch]")
{
    JuceSession session;
    NocturneProcessor p;
    p.prepareToPlay (48000.0, 256);
    juce::AudioBuffer<float> buf (2, 256);
    auto block = [&] (juce::MidiBuffer midi) {
        buf.clear();
        p.processBlock (buf, midi);
    };
    auto press = [&] {
        juce::MidiBuffer m;
        m.addEvent (juce::MidiMessage::controllerEvent (1, 1, 127), 0);
        m.addEvent (juce::MidiMessage::channelPressureChange (1, 127), 1);
        block (m);
        REQUIRE (p.getEngine().getModWheel() == 1.0f);
        REQUIRE (p.getEngine().getPressure() == 1.0f);
    };

    // CC 121 (INFERRED): pressure and mod wheel back to 0.
    press();
    juce::MidiBuffer reset;
    reset.addEvent (juce::MidiMessage::controllerEvent (1, 121, 0), 0);
    block (reset);
    CHECK (p.getEngine().getModWheel() == 0.0f);
    CHECK (p.getEngine().getPressure() == 0.0f);

    // CC 121 also centres the pitch bend and releases the sustain pedal
    // (INFERRED, MIDI RP-015): a note kept by the pedal is released, and the
    // next note plays unbent.
    juce::MidiBuffer held;
    held.addEvent (juce::MidiMessage::pitchWheel (1, 16383), 0);
    held.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 1);
    held.addEvent (juce::MidiMessage::noteOn (1, 57, (juce::uint8) 127), 2);
    held.addEvent (juce::MidiMessage::noteOff (1, 57), 3);
    block (held);
    REQUIRE (p.getEngine().lowestHeldNote() == 57); // kept by the pedal
    REQUIRE (p.getEngine().getParams().pitchBendSemis > 1.9f);
    block (reset);
    CHECK (p.getEngine().lowestHeldNote() == -1); // pedal up: released
    CHECK (p.getEngine().getParams().pitchBendSemis == 0.0f);
    juce::MidiBuffer next;
    next.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 127), 0);
    next.addEvent (juce::MidiMessage::noteOff (1, 60), 1);
    block (next);
    CHECK (p.getEngine().getParams().pitchBendSemis == 0.0f); // in tune
    CHECK (p.getEngine().lowestHeldNote() == -1);              // the pedal stays up

    // The host stops with pressure held and prepares again: the pressure is
    // gone, the mod wheel stays where it was left.
    press();
    p.prepareToPlay (48000.0, 256);
    CHECK (p.getEngine().getPressure() == 0.0f);
    CHECK (p.getEngine().getModWheel() == 1.0f);

    // All Sound Off (CC 120) clears it too.
    press();
    juce::MidiBuffer off;
    off.addEvent (juce::MidiMessage::allSoundOff (1), 0);
    block (off);
    CHECK (p.getEngine().getPressure() == 0.0f);
    CHECK (p.getEngine().getModWheel() == 1.0f);
}

TEST_CASE ("Plug-in passes glide on, rate and mode to the engine (default off)", "[plugin][state][glide]")
{
    // NOC-VOICE-003: glide_on / glide_rate / glide_mode -> SynthParams::glide.
    JuceSession session;
    NocturneProcessor p;
    ParameterSnapshot snap (p.getState());
    auto set = [&] (const char* id, float v) {
        auto* param = p.getState().getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (v));
    };
    CHECK_FALSE (snap.read (0.0f).glide.on);
    set (pid::glideOn, 1.0f);
    set (pid::glideRate, 127.0f);
    set (pid::glideMode, 3.0f);
    auto g = snap.read (0.0f).glide;
    CHECK (g.on);
    CHECK (g.mode == 3);
    CHECK (g.seconds == Catch::Approx (5.0f));
    set (pid::glideRate, 0.0f);
    set (pid::glideMode, 1.0f);
    g = snap.read (0.0f).glide;
    CHECK (g.mode == 1);
    CHECK (g.seconds == 0.0f);
}
