// Nocturne parameter registry.
// Parameter IDs are PERMANENT: never rename or reuse one. Saved projects and
// DAW automation reference these strings. Version hint 1 covers every
// parameter added before the first tagged release (none shipped yet); after
// the first release, new parameters MUST use a higher version hint.
// Record retired IDs in docs/specs/PARAMETER_ID_HISTORY.md.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "dsp/effects/EffectsChain.h"
#include "dsp/sequencing/Arpeggiator.h"
#include "dsp/sequencing/Sequencer.h"
#include "dsp/voices/SynthParams.h"
#include "state/ParameterSchema.h"

namespace nocturne
{
// Parameter IDs (namespace pid) and ranges live in state/ParameterSchema.h.

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Cached raw parameter pointers for lock-free reads on the audio thread. */
class ParameterSnapshot
{
public:
    explicit ParameterSnapshot (juce::AudioProcessorValueTreeState& apvts);
    /** Reads the values `source (id)` points to (constructor only; the
        pointers must outlive the snapshot). The processor passes the
        values the audio thread plays (midi::LiveParams). */
    using Source = std::function<std::atomic<float>* (const char*)>;
    explicit ParameterSnapshot (const Source& source);
    dsp::SynthParams read (float pitchBendSemis) const noexcept;
    /** Pushes the effects parameters into the chain (call on the audio thread). */
    void applyEffects (dsp::fx::EffectsChain& chain) const noexcept;
    /** Distortion amount 0-1 for fx::Distortion (NOC-DSP-DIST-001). */
    float distortionAmount() const noexcept;
    /** Pitch wheel range in semitones, 0-12 (NOC-MOD-EXP-001). */
    float pitchBendRange() const noexcept;
    /** Chord Learn switch (NOC-VOICE-002 part 2): on while capturing a chord. */
    bool chordLearn() const noexcept { return learn->load() >= 0.5f; }
    /** Arpeggiator and Hold (NOC-SEQ-001, #48). */
    dsp::ArpSettings arpSettings() const noexcept;
    /** The BPM parameter, 30-250 (#202): the clock's tempo while the host reports none. */
    double bpm() const noexcept { return bpmValue->load(); }
    /** Step sequencer switches (NOC-SEQ-002, #49); clock value and Unison as they stand. */
    dsp::SeqSettings seqSettings() const noexcept;

private:
    struct Osc { std::atomic<float>* freq; std::atomic<float>* fine; std::atomic<float>* shape; std::atomic<float>* pw; std::atomic<float>* level; };
    Osc o1, o2;
    std::atomic<float> *sub, *noise, *cut, *res, *envAmt, *key, *hpCut, *hpRes;
    std::atomic<float> *fa, *fd, *fs, *fr, *aa, *ad, *as, *ar, *vol, *sync;
    std::atomic<float> *pmEnv, *pmOsc2, *pmFreq1, *pmShape1, *pmPw1, *pmLpf, *pmHpf, *slop, *vintage;
    std::atomic<float> *lfoFreq, *lfoShape, *lfoAmt, *lfoF1, *lfoF2, *lfoPw, *lfoAmp, *lfoLpf, *lfoHpf, *o2Low, *o2Key, *lfoSync;
    struct FxSlot { std::atomic<float>* type; std::atomic<float>* mix; std::atomic<float>* param1; std::atomic<float>* param2; std::atomic<float>* sync; };
    std::atomic<float>* fxOn;
    FxSlot fxA, fxB;
    std::atomic<float> *ampAmt, *ampVel, *lpfVel;
    std::atomic<float>* oscQuality;
    std::atomic<float> *hpfEnvAmt, *hpfKey, *hpfVel;
    std::atomic<float>* dist;
    std::atomic<float> *pbRange, *atAmt, *atF1, *atF2, *atLp, *atHp, *atAmpD, *atLfo;
    std::atomic<float> *glOn, *glRate, *glMode, *pan, *uniOn, *uniMode, *keyMode, *stereoMono, *velCurve, *atCurve;
    std::atomic<float> *chordSize, *learn;
    std::array<std::atomic<float>*, 6> chordNotes;
    std::atomic<float> *arpOn, *arpMode, *arpOctaves, *clockValue, *hold, *arpBeatSync;
    std::atomic<float> *seqOn, *seqRecord, *seqRestTie, *seqStepBack;
    std::atomic<float>* bpmValue;
};
} // namespace nocturne
