#include "Parameters.h"

namespace nocturne
{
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

NormalisableRange<float> skewed (float lo, float hi, float centre)
{
    NormalisableRange<float> r (lo, hi);
    r.setSkewForCentre (centre);
    return r;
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
    auto addOsc = [&] (const char* f, const char* fi, const char* sh, const char* pw, const char* lv, const char* label,
                       float defLevel) {
        juce::String l (label);
        layout.add (makeFloat (f, (l + " Frequency").toRawUTF8(), NormalisableRange<float> (-24.0f, 24.0f, 1.0f), 0.0f, "st"));
        layout.add (makeFloat (fi, (l + " Fine").toRawUTF8(), NormalisableRange<float> (-50.0f, 50.0f), 0.0f, "ct"));
        layout.add (makeFloat (sh, (l + " Shape").toRawUTF8(), NormalisableRange<float> (0.0f, 1.0f), 0.5f));
        layout.add (makeFloat (pw, (l + " Pulse Width").toRawUTF8(), NormalisableRange<float> (0.05f, 0.95f), 0.5f));
        layout.add (makeFloat (lv, (l + " Level").toRawUTF8(), NormalisableRange<float> (0.0f, 1.0f), defLevel));
    };
    addOsc (pid::osc1Freq, pid::osc1Fine, pid::osc1Shape, pid::osc1Pw, pid::osc1Level, "Osc 1", 0.8f);
    addOsc (pid::osc2Freq, pid::osc2Fine, pid::osc2Shape, pid::osc2Pw, pid::osc2Level, "Osc 2", 0.0f);
    layout.add (makeFloat (pid::subLevel, "Sub Level", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    layout.add (makeFloat (pid::noiseLevel, "Noise Level", NormalisableRange<float> (0.0f, 1.0f), 0.0f));

    layout.add (makeFloat (pid::lpfCutoff, "LPF Cutoff", skewed (20.0f, 20000.0f, 1000.0f), 8000.0f, "Hz"));
    layout.add (makeFloat (pid::lpfRes, "LPF Resonance", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    layout.add (makeFloat (pid::lpfEnvAmt, "LPF Env Amount", NormalisableRange<float> (-1.0f, 1.0f), 0.0f));
    layout.add (makeFloat (pid::lpfKeyTrack, "LPF Key Track", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    layout.add (makeFloat (pid::hpfCutoff, "HPF Cutoff", skewed (20.0f, 20000.0f, 500.0f), 20.0f, "Hz"));
    layout.add (makeFloat (pid::hpfRes, "HPF Resonance", NormalisableRange<float> (0.0f, 1.0f), 0.0f));

    auto addEnv = [&] (const char* a, const char* d, const char* s, const char* r, const char* label, float defS) {
        juce::String l (label);
        layout.add (makeFloat (a, (l + " Attack").toRawUTF8(), skewed (0.0005f, 20.0f, 0.5f), 0.002f, "s"));
        layout.add (makeFloat (d, (l + " Decay").toRawUTF8(), skewed (0.001f, 20.0f, 0.8f), 0.4f, "s"));
        layout.add (makeFloat (s, (l + " Sustain").toRawUTF8(), NormalisableRange<float> (0.0f, 1.0f), defS));
        layout.add (makeFloat (r, (l + " Release").toRawUTF8(), skewed (0.001f, 20.0f, 0.8f), 0.3f, "s"));
    };
    addEnv (pid::fenvA, pid::fenvD, pid::fenvS, pid::fenvR, "Filter Env", 0.0f);
    addEnv (pid::aenvA, pid::aenvD, pid::aenvS, pid::aenvR, "Amp Env", 1.0f);

    layout.add (makeFloat (pid::masterVolume, "Master Volume", NormalisableRange<float> (0.0f, 1.0f), 0.7f));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::osc1Sync, kVersion }, "Osc 1 Sync", false));

    layout.add (makeFloat (pid::pmFenvAmt, "Poly Mod Filter Env", NormalisableRange<float> (-1.0f, 1.0f), 0.0f));
    layout.add (makeFloat (pid::pmOsc2Amt, "Poly Mod Osc 2", NormalisableRange<float> (-1.0f, 1.0f), 0.0f));
    auto addBool = [&] (const char* id, const char* name) {
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, kVersion }, name, false));
    };
    addBool (pid::pmDestFreq1, "Poly Mod Dest Freq 1");
    addBool (pid::pmDestShape1, "Poly Mod Dest Shape 1");
    addBool (pid::pmDestPw1, "Poly Mod Dest PW 1");
    addBool (pid::pmDestLpf, "Poly Mod Dest LP Filter");
    addBool (pid::pmDestHpf, "Poly Mod Dest HP Filter");

    layout.add (makeFloat (pid::slop, "Slop", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    // Vintage mode is a global setting on the hardware (ADD p.5; storage UNVERIFIED).
    // Here it is saved with the plug-in state like every other parameter.
    addBool (pid::vintageMode, "Vintage Mode");

    // LFO (NOC-MOD-LFO-001). Rate range INFERRED (0.05-500 Hz); clock sync later (NOC-CLOCK-001).
    {
        NormalisableRange<float> rate (0.05f, 500.0f);
        rate.setSkewForCentre (2.0f);
        layout.add (makeFloat (pid::lfoFreq, "LFO Frequency", rate, 2.0f, "Hz"));
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { pid::lfoShape, kVersion }, "LFO Shape",
            juce::StringArray { "Triangle", "Sawtooth", "Reverse Sawtooth", "Square", "Random" }, 0));
        layout.add (makeFloat (pid::lfoInitialAmt, "LFO Initial Amount", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
        addBool (pid::lfoDestFreq1, "LFO Dest Freq 1");
        addBool (pid::lfoDestFreq2, "LFO Dest Freq 2");
        addBool (pid::lfoDestPw12, "LFO Dest PW 1+2");
        addBool (pid::lfoDestAmp, "LFO Dest Amp");
        addBool (pid::lfoDestLpf, "LFO Dest LP Filter");
        addBool (pid::lfoDestHpf, "LFO Dest HP Filter");
    }

    addBool (pid::osc2LowFreq, "Osc 2 Low Freq");
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::osc2Keyboard, kVersion }, "Osc 2 Keyboard", true));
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
    auto readOsc = [] (const Osc& o) {
        return dsp::OscParams { o.freq->load(), o.fine->load(), o.shape->load(), o.pw->load(), o.level->load() };
    };
    dsp::SynthParams p;
    p.osc1 = readOsc (o1);
    p.osc2 = readOsc (o2);
    p.subLevel = sub->load();
    p.noiseLevel = noise->load();
    p.lpfCutoffHz = cut->load();
    p.lpfResonance = res->load();
    p.lpfEnvAmount = envAmt->load();
    p.lpfKeyTrack = key->load();
    p.hpfCutoffHz = hpCut->load();
    p.hpfResonance = hpRes->load();
    p.filterEnv = { fa->load(), fd->load(), fs->load(), fr->load() };
    p.ampEnv = { aa->load(), ad->load(), as->load(), ar->load() };
    p.masterVolume = vol->load();
    p.osc1Sync = sync->load() >= 0.5f;
    p.polyMod.filterEnvAmount = pmEnv->load();
    p.polyMod.osc2Amount = pmOsc2->load();
    p.polyMod.toFreq1 = pmFreq1->load() >= 0.5f;
    p.polyMod.toShape1 = pmShape1->load() >= 0.5f;
    p.polyMod.toPw1 = pmPw1->load() >= 0.5f;
    p.polyMod.toLpf = pmLpf->load() >= 0.5f;
    p.polyMod.toHpf = pmHpf->load() >= 0.5f;
    p.slop = slop->load();
    p.vintage = vintage->load() >= 0.5f;
    p.lfo.rateHz = lfoFreq->load();
    p.lfo.shape = static_cast<int> (lfoShape->load() + 0.5f);
    p.lfo.initialAmount = lfoAmt->load();
    p.lfo.toFreq1 = lfoF1->load() >= 0.5f;
    p.lfo.toFreq2 = lfoF2->load() >= 0.5f;
    p.lfo.toPw12 = lfoPw->load() >= 0.5f;
    p.lfo.toAmp = lfoAmp->load() >= 0.5f;
    p.lfo.toLpf = lfoLpf->load() >= 0.5f;
    p.lfo.toHpf = lfoHpf->load() >= 0.5f;
    p.osc2LowFreq = o2Low->load() >= 0.5f;
    p.osc2Keyboard = o2Key->load() >= 0.5f;
    p.pitchBendSemis = pitchBendSemis;
    return p;
}
} // namespace nocturne
