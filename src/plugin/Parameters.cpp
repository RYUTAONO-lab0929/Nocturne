#include "Parameters.h"

#include "ParameterText.h"
#include "dsp/params/HardwareMapping.h"

namespace nocturne
{
namespace hw = dsp::hw;
namespace
{
using juce::NormalisableRange;
using APF = juce::AudioParameterFloat;

constexpr int kVersion = 1;

std::unique_ptr<APF> makeFloat (const char* id, const char* name, NormalisableRange<float> range, float def,
                                const char* unit = "", bool automatable = true)
{
    // The value text (ParameterText.h) carries the unit, so `unit` is normally empty.
    const bool stepped = range.interval > 0.0f;
    return std::make_unique<APF> (juce::ParameterID { id, kVersion }, name, range, def,
                                  floatTextAttributes (id, stepped).withLabel (unit).withAutomatable (automatable));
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
    // Built from the JUCE-free schema (state/ParameterSchema.h): IDs, ranges and
    // defaults have one source shared with state loading and preset files.
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (std::size_t i = 0; i < state::kParamCount; ++i)
    {
        const auto& p = state::kParams[i];
        const auto def = state::defaultValue (i);
        const juce::ParameterID id { p.id, kVersion };
        switch (p.kind)
        {
            case state::Kind::toggle:
                layout.add (std::make_unique<juce::AudioParameterBool> (
                    id, p.name, def >= 0.5f, juce::AudioParameterBoolAttributes().withAutomatable (p.automatable)));
                break;
            case state::Kind::choice:
            {
                juce::StringArray names;
                for (int c = 0; c <= (int) p.max; ++c)
                    names.add (p.choices[c]);
                layout.add (std::make_unique<juce::AudioParameterChoice> (
                    id, p.name, names, (int) def, juce::AudioParameterChoiceAttributes().withAutomatable (p.automatable)));
                break;
            }
            case state::Kind::stepped:
                layout.add (makeFloat (p.id, p.name, NormalisableRange<float> (p.min, p.max, 1.0f), def, "", p.automatable));
                break;
            case state::Kind::continuous:
                layout.add (makeFloat (p.id, p.name, NormalisableRange<float> (p.min, p.max), def, "", p.automatable));
                break;
        }
    }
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
      o2Low (raw (s, pid::osc2LowFreq)), o2Key (raw (s, pid::osc2Keyboard)), lfoSync (raw (s, pid::lfoSync)),
      fxOn (raw (s, pid::fxOn)),
      fxA { raw (s, pid::fxAType), raw (s, pid::fxAMix), raw (s, pid::fxAParam1), raw (s, pid::fxAParam2), raw (s, pid::fxASync) },
      fxB { raw (s, pid::fxBType), raw (s, pid::fxBMix), raw (s, pid::fxBParam1), raw (s, pid::fxBParam2), raw (s, pid::fxBSync) },
      ampAmt (raw (s, pid::aenvAmount)), ampVel (raw (s, pid::aenvVelocity)), lpfVel (raw (s, pid::lpfVelocity)),
      oscQuality (raw (s, pid::oscQuality)),
      hpfEnvAmt (raw (s, pid::hpfEnvAmt)), hpfKey (raw (s, pid::hpfKeyTrack)), hpfVel (raw (s, pid::hpfVelocity)),
      dist (raw (s, pid::distortion)),
      pbRange (raw (s, pid::pbendRange)), atAmt (raw (s, pid::atAmount)), atF1 (raw (s, pid::atFreq1)),
      atF2 (raw (s, pid::atFreq2)), atLp (raw (s, pid::atLpf)), atHp (raw (s, pid::atHpf)), atAmpD (raw (s, pid::atAmp)),
      atLfo (raw (s, pid::atLfoAmt)),
      glOn (raw (s, pid::glideOn)), glRate (raw (s, pid::glideRate)), glMode (raw (s, pid::glideMode)),
      pan (raw (s, pid::panSpread)), uniOn (raw (s, pid::unisonOn)), uniMode (raw (s, pid::unisonMode)),
      keyMode (raw (s, pid::keyMode)), stereoMono (raw (s, pid::stereoMono)),
      velCurve (raw (s, pid::velCurve)), atCurve (raw (s, pid::atCurve)),
      chordSize (raw (s, pid::chordSize)), learn (raw (s, pid::chordLearn))
{
    for (std::size_t i = 0; i < chordNotes.size(); ++i)
        chordNotes[i] = raw (s, pid::chordNotes[i]);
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
    h.lfoSync = on (lfoSync);
    h.ampEnvAmount = ampAmt->load();
    h.ampVelocity = on (ampVel);
    h.lpfVelocity = on (lpfVel);
    h.oscQuality = oscQuality->load();
    h.hpfEnvAmount = hpfEnvAmt->load();
    h.hpfKeyAmount = hpfKey->load();
    h.hpfVelocity = on (hpfVel);
    h.atAmount = atAmt->load();
    h.atFreq1 = on (atF1);
    h.atFreq2 = on (atF2);
    h.atLpf = on (atLp);
    h.atHpf = on (atHp);
    h.atAmp = on (atAmpD);
    h.atLfoAmt = on (atLfo);
    h.glideOn = on (glOn);
    h.glideRate = glRate->load();
    h.glideMode = glMode->load();
    h.panSpread = pan->load();
    h.unisonOn = on (uniOn);
    h.unisonMode = uniMode->load();
    h.keyMode = keyMode->load();
    h.stereoMono = stereoMono->load();
    h.velCurve = velCurve->load();
    h.atCurve = atCurve->load();
    h.chordSize = chordSize->load();
    for (std::size_t i = 0; i < chordNotes.size(); ++i)
        h.chordNotes[i] = chordNotes[i]->load();
    h.chordLearn = on (learn);
    return hw::toSynthParams (h, pitchBendSemis);
}

void ParameterSnapshot::applyEffects (dsp::fx::EffectsChain& chain) const noexcept
{
    auto slot = [] (const FxSlot& f) {
        return hw::toFxSlot ({ f.type->load(), f.mix->load(), f.param1->load(), f.param2->load(), f.sync->load() >= 0.5f });
    };
    chain.setSlot (0, slot (fxA));
    chain.setSlot (1, slot (fxB));
    chain.setEnabled (fxOn->load() >= 0.5f);
}

float ParameterSnapshot::pitchBendRange() const noexcept
{
    return hw::pitchBendRange (pbRange->load());
}

float ParameterSnapshot::distortionAmount() const noexcept
{
    return hw::distortionAmount (dist->load());
}
} // namespace nocturne
