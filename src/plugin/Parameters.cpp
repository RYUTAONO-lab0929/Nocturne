#include "Parameters.h"

#include "dsp/params/HardwareMapping.h"

namespace nocturne
{
namespace hw = dsp::hw;
namespace
{
using juce::NormalisableRange;
using APF = juce::AudioParameterFloat;
using Attr = juce::AudioParameterFloatAttributes;

constexpr int kVersion = 1;

std::unique_ptr<APF> makeFloat (const char* id, const char* name, NormalisableRange<float> range, float def,
                                const char* unit = "")
{
    return std::make_unique<APF> (juce::ParameterID { id, kVersion }, name, range, def, Attr().withLabel (unit));
}

std::atomic<float>* raw (juce::AudioProcessorValueTreeState& s, const char* id)
{
    auto* p = s.getRawParameterValue (id);
    jassert (p != nullptr);
    return p;
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const hw::HardwareValues kDef; // defaults: single source in HardwareMapping.h
    auto addOsc = [&] (const char* f, const char* fi, const char* sh, const char* pw, const char* lv, const char* label,
                       float defLevel) {
        juce::String l (label);
        // Hardware program ranges (OM p.79-80); conversion in dsp/params/HardwareMapping.h.
        layout.add (makeFloat (f, (l + " Frequency").toRawUTF8(), NormalisableRange<float> (0.0f, 60.0f, 1.0f), kDef.osc1.freq));
        layout.add (makeFloat (fi, (l + " Fine").toRawUTF8(), NormalisableRange<float> (0.0f, 254.0f), kDef.osc1.fine));
        layout.add (makeFloat (sh, (l + " Shape").toRawUTF8(), NormalisableRange<float> (0.0f, 254.0f), kDef.osc1.shape));
        layout.add (makeFloat (pw, (l + " Pulse Width").toRawUTF8(), NormalisableRange<float> (0.0f, 255.0f), kDef.osc1.pw));
        layout.add (makeFloat (lv, (l + " Level").toRawUTF8(), NormalisableRange<float> (0.0f, 127.0f), defLevel));
    };
    addOsc (pid::osc1Freq, pid::osc1Fine, pid::osc1Shape, pid::osc1Pw, pid::osc1Level, "Osc 1", kDef.osc1.level);
    addOsc (pid::osc2Freq, pid::osc2Fine, pid::osc2Shape, pid::osc2Pw, pid::osc2Level, "Osc 2", kDef.osc2.level);
    layout.add (makeFloat (pid::subLevel, "Sub Level", NormalisableRange<float> (0.0f, 127.0f), 0.0f));
    layout.add (makeFloat (pid::noiseLevel, "Noise Level", NormalisableRange<float> (0.0f, 127.0f), 0.0f));

    layout.add (makeFloat (pid::lpfCutoff, "LPF Cutoff", NormalisableRange<float> (0.0f, 164.0f), kDef.lpfCutoff));
    layout.add (makeFloat (pid::lpfRes, "LPF Resonance", NormalisableRange<float> (0.0f, 255.0f), 0.0f));
    layout.add (makeFloat (pid::lpfEnvAmt, "LPF Env Amount", NormalisableRange<float> (0.0f, 254.0f), kDef.lpfEnvAmount));
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { pid::lpfKeyTrack, kVersion },
                                                              "LPF Key Amount", juce::StringArray { "Off", "Half", "Full" }, 0));
    layout.add (makeFloat (pid::hpfCutoff, "HPF Cutoff", NormalisableRange<float> (0.0f, 164.0f), kDef.hpfCutoff));
    layout.add (makeFloat (pid::hpfRes, "HPF Resonance", NormalisableRange<float> (0.0f, 255.0f), 0.0f));

    auto addEnv = [&] (const char* a, const char* d, const char* s, const char* r, const char* label, const hw::HardwareValues::Env& e) {
        juce::String l (label);
        layout.add (makeFloat (a, (l + " Attack").toRawUTF8(), NormalisableRange<float> (0.0f, 127.0f), e.attack));
        layout.add (makeFloat (d, (l + " Decay").toRawUTF8(), NormalisableRange<float> (0.0f, 127.0f), e.decay));
        layout.add (makeFloat (s, (l + " Sustain").toRawUTF8(), NormalisableRange<float> (0.0f, 127.0f), e.sustain));
        layout.add (makeFloat (r, (l + " Release").toRawUTF8(), NormalisableRange<float> (0.0f, 127.0f), e.release));
    };
    addEnv (pid::fenvA, pid::fenvD, pid::fenvS, pid::fenvR, "Filter Env", kDef.filterEnv);
    addEnv (pid::aenvA, pid::aenvD, pid::aenvS, pid::aenvR, "Amp Env", kDef.ampEnv);

    // Master volume is a global hardware knob, not a program parameter: kept 0..1 (Nocturne).
    layout.add (makeFloat (pid::masterVolume, "Master Volume", NormalisableRange<float> (0.0f, 1.0f), kDef.masterVolume));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::osc1Sync, kVersion }, "Osc 1 Sync", false));

    layout.add (makeFloat (pid::pmFenvAmt, "Poly Mod Filter Env", NormalisableRange<float> (0.0f, 254.0f), kDef.polyModFilterEnv));
    layout.add (makeFloat (pid::pmOsc2Amt, "Poly Mod Osc 2", NormalisableRange<float> (0.0f, 254.0f), kDef.polyModOsc2));
    auto addBool = [&] (const char* id, const char* name) {
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, kVersion }, name, false));
    };
    addBool (pid::pmDestFreq1, "Poly Mod Dest Freq 1");
    addBool (pid::pmDestShape1, "Poly Mod Dest Shape 1");
    addBool (pid::pmDestPw1, "Poly Mod Dest PW 1");
    addBool (pid::pmDestLpf, "Poly Mod Dest LP Filter");
    addBool (pid::pmDestHpf, "Poly Mod Dest HP Filter");

    layout.add (makeFloat (pid::slop, "Slop", NormalisableRange<float> (0.0f, 127.0f), 0.0f));
    // Vintage mode is a global setting on the hardware (ADD p.5; storage UNVERIFIED).
    // Here it is saved with the plug-in state like every other parameter.
    addBool (pid::vintageMode, "Vintage Mode");

    // LFO (NOC-MOD-LFO-001). 0-254 -> 0.05-500 Hz (INFERRED); clock sync later (NOC-CLOCK-001).
    {
        layout.add (makeFloat (pid::lfoFreq, "LFO Frequency", NormalisableRange<float> (0.0f, 254.0f), kDef.lfoFreq));
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { pid::lfoShape, kVersion }, "LFO Shape",
            juce::StringArray { "Triangle", "Sawtooth", "Reverse Sawtooth", "Square", "Random" }, 0));
        layout.add (makeFloat (pid::lfoInitialAmt, "LFO Initial Amount", NormalisableRange<float> (0.0f, 255.0f), 0.0f));
        addBool (pid::lfoDestFreq1, "LFO Dest Freq 1");
        addBool (pid::lfoDestFreq2, "LFO Dest Freq 2");
        addBool (pid::lfoDestPw12, "LFO Dest PW 1+2");
        addBool (pid::lfoDestAmp, "LFO Dest Amp");
        addBool (pid::lfoDestLpf, "LFO Dest LP Filter");
        addBool (pid::lfoDestHpf, "LFO Dest HP Filter");
    }

    addBool (pid::osc2LowFreq, "Osc 2 Low Freq");
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::osc2Keyboard, kVersion }, "Osc 2 Keyboard", kDef.osc2Keyboard));
    return layout;
}

ParameterSnapshot::ParameterSnapshot (juce::AudioProcessorValueTreeState& s)
    : o1 { raw (s, pid::osc1Freq), raw (s, pid::osc1Fine), raw (s, pid::osc1Shape), raw (s, pid::osc1Pw), raw (s, pid::osc1Level) },
      o2 { raw (s, pid::osc2Freq), raw (s, pid::osc2Fine), raw (s, pid::osc2Shape), raw (s, pid::osc2Pw), raw (s, pid::osc2Level) },
      sub (raw (s, pid::subLevel)), noise (raw (s, pid::noiseLevel)), cut (raw (s, pid::lpfCutoff)),
      res (raw (s, pid::lpfRes)), envAmt (raw (s, pid::lpfEnvAmt)), key (raw (s, pid::lpfKeyTrack)),
      hpCut (raw (s, pid::hpfCutoff)), hpRes (raw (s, pid::hpfRes)), fa (raw (s, pid::fenvA)), fd (raw (s, pid::fenvD)),
      fs (raw (s, pid::fenvS)), fr (raw (s, pid::fenvR)), aa (raw (s, pid::aenvA)), ad (raw (s, pid::aenvD)),
      as (raw (s, pid::aenvS)), ar (raw (s, pid::aenvR)), vol (raw (s, pid::masterVolume)),
      sync (raw (s, pid::osc1Sync)), pmEnv (raw (s, pid::pmFenvAmt)), pmOsc2 (raw (s, pid::pmOsc2Amt)),
      pmFreq1 (raw (s, pid::pmDestFreq1)), pmShape1 (raw (s, pid::pmDestShape1)), pmPw1 (raw (s, pid::pmDestPw1)),
      pmLpf (raw (s, pid::pmDestLpf)), pmHpf (raw (s, pid::pmDestHpf)), slop (raw (s, pid::slop)), vintage (raw (s, pid::vintageMode)),
      lfoFreq (raw (s, pid::lfoFreq)), lfoShape (raw (s, pid::lfoShape)), lfoAmt (raw (s, pid::lfoInitialAmt)),
      lfoF1 (raw (s, pid::lfoDestFreq1)), lfoF2 (raw (s, pid::lfoDestFreq2)), lfoPw (raw (s, pid::lfoDestPw12)),
      lfoAmp (raw (s, pid::lfoDestAmp)), lfoLpf (raw (s, pid::lfoDestLpf)), lfoHpf (raw (s, pid::lfoDestHpf)),
      o2Low (raw (s, pid::osc2LowFreq)), o2Key (raw (s, pid::osc2Keyboard))
{
}

dsp::SynthParams ParameterSnapshot::read (float pitchBendSemis) const noexcept
{
    auto on = [] (const std::atomic<float>* v) { return v->load() >= 0.5f; };
    auto readOsc = [] (const Osc& o) {
        return hw::HardwareValues::Osc { o.freq->load(), o.fine->load(), o.shape->load(), o.pw->load(), o.level->load() };
    };
    hw::HardwareValues h;
    h.osc1 = readOsc (o1);
    h.osc2 = readOsc (o2);
    h.subLevel = sub->load();
    h.noiseLevel = noise->load();
    h.lpfCutoff = cut->load();
    h.lpfResonance = res->load();
    h.lpfEnvAmount = envAmt->load();
    h.lpfKeyAmount = key->load();
    h.hpfCutoff = hpCut->load();
    h.hpfResonance = hpRes->load();
    h.filterEnv = { fa->load(), fd->load(), fs->load(), fr->load() };
    h.ampEnv = { aa->load(), ad->load(), as->load(), ar->load() };
    h.masterVolume = vol->load();
    h.osc1Sync = on (sync);
    h.osc2LowFreq = on (o2Low);
    h.osc2Keyboard = on (o2Key);
    h.polyModFilterEnv = pmEnv->load();
    h.polyModOsc2 = pmOsc2->load();
    h.pmFreq1 = on (pmFreq1);
    h.pmShape1 = on (pmShape1);
    h.pmPw1 = on (pmPw1);
    h.pmLpf = on (pmLpf);
    h.pmHpf = on (pmHpf);
    h.slop = slop->load();
    h.vintage = on (vintage);
    h.lfoFreq = lfoFreq->load();
    h.lfoShape = lfoShape->load();
    h.lfoInitialAmount = lfoAmt->load();
    h.lfoFreq1 = on (lfoF1);
    h.lfoFreq2 = on (lfoF2);
    h.lfoPw12 = on (lfoPw);
    h.lfoAmp = on (lfoAmp);
    h.lfoLpf = on (lfoLpf);
    h.lfoHpf = on (lfoHpf);
    return hw::toSynthParams (h, pitchBendSemis);
}
} // namespace nocturne
