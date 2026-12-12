// Integration tests: the real NocturneProcessor saves, migrates and rejects
// session state through getStateInformation / setStateInformation (NOC-STATE-001).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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
