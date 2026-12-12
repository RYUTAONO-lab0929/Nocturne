// Nocturne parameter registry.
// Parameter IDs are PERMANENT: never rename or reuse one. Saved projects and
// DAW automation reference these strings. Version hint 1 covers every
// parameter added before the first tagged release (none shipped yet); after
// the first release, new parameters MUST use a higher version hint.
// Record retired IDs in docs/specs/PARAMETER_ID_HISTORY.md.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "dsp/voices/SynthParams.h"

namespace nocturne
{
namespace pid
{
inline constexpr const char* osc1Freq = "osc1_freq";
inline constexpr const char* osc1Fine = "osc1_fine";
inline constexpr const char* osc1Shape = "osc1_shape";
inline constexpr const char* osc1Pw = "osc1_pw";
inline constexpr const char* osc1Level = "osc1_level";
inline constexpr const char* osc2Freq = "osc2_freq";
inline constexpr const char* osc2Fine = "osc2_fine";
inline constexpr const char* osc2Shape = "osc2_shape";
inline constexpr const char* osc2Pw = "osc2_pw";
inline constexpr const char* osc2Level = "osc2_level";
inline constexpr const char* subLevel = "sub_level";
inline constexpr const char* noiseLevel = "noise_level";
inline constexpr const char* lpfCutoff = "lpf_cutoff";
inline constexpr const char* lpfRes = "lpf_resonance";
inline constexpr const char* lpfEnvAmt = "lpf_env_amount";
inline constexpr const char* lpfKeyTrack = "lpf_key_track";
inline constexpr const char* hpfCutoff = "hpf_cutoff";
inline constexpr const char* hpfRes = "hpf_resonance";
inline constexpr const char* fenvA = "fenv_attack";
inline constexpr const char* fenvD = "fenv_decay";
inline constexpr const char* fenvS = "fenv_sustain";
inline constexpr const char* fenvR = "fenv_release";
inline constexpr const char* aenvA = "aenv_attack";
inline constexpr const char* aenvD = "aenv_decay";
inline constexpr const char* aenvS = "aenv_sustain";
inline constexpr const char* aenvR = "aenv_release";
inline constexpr const char* masterVolume = "master_volume";
inline constexpr const char* osc1Sync = "osc1_sync"; // added v1 (NOC-DSP-OSC-002)
inline constexpr const char* pmFenvAmt = "polymod_fenv_amt";
inline constexpr const char* pmOsc2Amt = "polymod_osc2_amt";
inline constexpr const char* pmDestFreq1 = "polymod_dest_freq1";
inline constexpr const char* pmDestShape1 = "polymod_dest_shape1";
inline constexpr const char* pmDestPw1 = "polymod_dest_pw1";
inline constexpr const char* pmDestLpf = "polymod_dest_lpf";
inline constexpr const char* pmDestHpf = "polymod_dest_hpf";
inline constexpr const char* slop = "slop";
inline constexpr const char* vintageMode = "vintage_mode";
inline constexpr const char* lfoFreq = "lfo_freq";
inline constexpr const char* lfoShape = "lfo_shape";
inline constexpr const char* lfoInitialAmt = "lfo_initial_amt";
inline constexpr const char* lfoDestFreq1 = "lfo_dest_freq1";
inline constexpr const char* lfoDestFreq2 = "lfo_dest_freq2";
inline constexpr const char* lfoDestPw12 = "lfo_dest_pw12";
inline constexpr const char* lfoDestAmp = "lfo_dest_amp";
inline constexpr const char* lfoDestLpf = "lfo_dest_lpf";
inline constexpr const char* lfoDestHpf = "lfo_dest_hpf";
inline constexpr const char* osc2LowFreq = "osc2_low_freq";
inline constexpr const char* osc2Keyboard = "osc2_keyboard";
} // namespace pid

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Cached raw parameter pointers for lock-free reads on the audio thread. */
class ParameterSnapshot
{
public:
    explicit ParameterSnapshot (juce::AudioProcessorValueTreeState& apvts);
    dsp::SynthParams read (float pitchBendSemis) const noexcept;

private:
    struct Osc { std::atomic<float>* freq; std::atomic<float>* fine; std::atomic<float>* shape; std::atomic<float>* pw; std::atomic<float>* level; };
    Osc o1, o2;
    std::atomic<float> *sub, *noise, *cut, *res, *envAmt, *key, *hpCut, *hpRes;
    std::atomic<float> *fa, *fd, *fs, *fr, *aa, *ad, *as, *ar, *vol, *sync;
    std::atomic<float> *pmEnv, *pmOsc2, *pmFreq1, *pmShape1, *pmPw1, *pmLpf, *pmHpf, *slop, *vintage;
    std::atomic<float> *lfoFreq, *lfoShape, *lfoAmt, *lfoF1, *lfoF2, *lfoPw, *lfoAmp, *lfoLpf, *lfoHpf, *o2Low, *o2Key;
};
} // namespace nocturne
