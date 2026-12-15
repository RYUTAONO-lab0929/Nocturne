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
    : ParameterSnapshot ([&s] (const char* id) { return raw (s, id); })
{
}

ParameterSnapshot::ParameterSnapshot (const Source& src)
    : o1 { src (pid::osc1Freq), src (pid::osc1Fine), src (pid::osc1Shape), src (pid::osc1Pw), src (pid::osc1Level) },
      o2 { src (pid::osc2Freq), src (pid::osc2Fine), src (pid::osc2Shape), src (pid::osc2Pw), src (pid::osc2Level) },
      sub (src (pid::subLevel)), noise (src (pid::noiseLevel)), cut (src (pid::lpfCutoff)),
      res (src (pid::lpfRes)), envAmt (src (pid::lpfEnvAmt)), key (src (pid::lpfKeyTrack)),
      hpCut (src (pid::hpfCutoff)), hpRes (src (pid::hpfRes)), fa (src (pid::fenvA)), fd (src (pid::fenvD)),
      fs (src (pid::fenvS)), fr (src (pid::fenvR)), aa (src (pid::aenvA)), ad (src (pid::aenvD)),
      as (src (pid::aenvS)), ar (src (pid::aenvR)), vol (src (pid::masterVolume)),
      sync (src (pid::osc1Sync)), pmEnv (src (pid::pmFenvAmt)), pmOsc2 (src (pid::pmOsc2Amt)),
      pmFreq1 (src (pid::pmDestFreq1)), pmShape1 (src (pid::pmDestShape1)), pmPw1 (src (pid::pmDestPw1)),
      pmLpf (src (pid::pmDestLpf)), pmHpf (src (pid::pmDestHpf)), slop (src (pid::slop)), vintage (src (pid::vintageMode)),
      lfoFreq (src (pid::lfoFreq)), lfoShape (src (pid::lfoShape)), lfoAmt (src (pid::lfoInitialAmt)),
      lfoF1 (src (pid::lfoDestFreq1)), lfoF2 (src (pid::lfoDestFreq2)), lfoPw (src (pid::lfoDestPw12)),
      lfoAmp (src (pid::lfoDestAmp)), lfoLpf (src (pid::lfoDestLpf)), lfoHpf (src (pid::lfoDestHpf)),
      o2Low (src (pid::osc2LowFreq)), o2Key (src (pid::osc2Keyboard)), lfoSync (src (pid::lfoSync)),
      fxOn (src (pid::fxOn)),
      fxA { src (pid::fxAType), src (pid::fxAMix), src (pid::fxAParam1), src (pid::fxAParam2), src (pid::fxASync) },
      fxB { src (pid::fxBType), src (pid::fxBMix), src (pid::fxBParam1), src (pid::fxBParam2), src (pid::fxBSync) },
      ampAmt (src (pid::aenvAmount)), ampVel (src (pid::aenvVelocity)), lpfVel (src (pid::lpfVelocity)),
      oscQuality (src (pid::oscQuality)),
      hpfEnvAmt (src (pid::hpfEnvAmt)), hpfKey (src (pid::hpfKeyTrack)), hpfVel (src (pid::hpfVelocity)),
      dist (src (pid::distortion)),
      pbRange (src (pid::pbendRange)), atAmt (src (pid::atAmount)), atF1 (src (pid::atFreq1)),
      atF2 (src (pid::atFreq2)), atLp (src (pid::atLpf)), atHp (src (pid::atHpf)), atAmpD (src (pid::atAmp)),
      atLfo (src (pid::atLfoAmt)),
      glOn (src (pid::glideOn)), glRate (src (pid::glideRate)), glMode (src (pid::glideMode)),
      pan (src (pid::panSpread)), uniOn (src (pid::unisonOn)), uniMode (src (pid::unisonMode)),
      keyMode (src (pid::keyMode)), stereoMono (src (pid::stereoMono)),
      velCurve (src (pid::velCurve)), atCurve (src (pid::atCurve)),
      chordSize (src (pid::chordSize)), learn (src (pid::chordLearn)),
      arpOn (src (pid::arpOn)), arpMode (src (pid::arpMode)), arpOctaves (src (pid::arpOctaves)),
      clockValue (src (pid::clockValue)), hold (src (pid::hold)), arpBeatSync (src (pid::arpBeatSync)),
      seqOn (src (pid::seqOn)), seqRecord (src (pid::seqRecord)), seqRestTie (src (pid::seqRestTie)),
      seqStepBack (src (pid::seqStepBack)), bpmValue (src (pid::bpm))
{
    for (std::size_t i = 0; i < chordNotes.size(); ++i)
        chordNotes[i] = src (pid::chordNotes[i]);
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

dsp::ArpSettings ParameterSnapshot::arpSettings() const noexcept
{
    hw::HardwareValues h;
    h.arpOn = arpOn->load() >= 0.5f;
    h.arpMode = arpMode->load();
    h.arpOctaves = arpOctaves->load();
    h.clockValue = clockValue->load();
    h.hold = hold->load() >= 0.5f;
    h.arpBeatSync = arpBeatSync->load() >= 0.5f;
    return hw::toArpSettings (h);
}

dsp::SeqSettings ParameterSnapshot::seqSettings() const noexcept
{
    hw::HardwareValues h;
    h.seqOn = seqOn->load() >= 0.5f;
    h.seqRecord = seqRecord->load() >= 0.5f;
    h.seqRestTie = seqRestTie->load() >= 0.5f;
    h.seqStepBack = seqStepBack->load() >= 0.5f;
    h.unisonOn = uniOn->load() >= 0.5f;
    h.clockValue = clockValue->load();
    return hw::toSeqSettings (h);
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
