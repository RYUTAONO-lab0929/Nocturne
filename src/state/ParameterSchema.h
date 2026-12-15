// Nocturne — parameter schema (NOC-STATE-001).
//
// One JUCE-free table of every plug-in parameter: permanent ID, display name,
// range, kind and the HardwareValues field it stores. The plug-in layout
// (Parameters.cpp), state loading/migration and preset files all read this
// table, so ranges and defaults cannot drift apart. Defaults come from
// hw::HardwareValues (single source).
//
// Parameter IDs are PERMANENT: never rename or reuse one. Append new entries
// at the end; after the first tagged release they need a higher version hint.
#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

#include "dsp/params/HardwareMapping.h"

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
inline constexpr const char* osc1Sync = "osc1_sync";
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
inline constexpr const char* lfoSync = "lfo_sync"; // NOC-MOD-LFO-001 sync (OM p.35, NRPN 91)
// NOC-FX-001 effects (OM p.28-33, NRPN 119-135), appended
inline constexpr const char* fxOn = "fx_on";
inline constexpr const char* aenvAmount = "aenv_amount";     // NOC-DSP-VCA-001 (OM p.28)
inline constexpr const char* aenvVelocity = "aenv_velocity"; // NOC-DSP-VCA-001 (OM p.28)
inline constexpr const char* lpfVelocity = "lpf_velocity";   // NOC-DSP-VCA-001 (OM p.23)
inline constexpr const char* fxAType = "fx_a_type";
inline constexpr const char* fxAMix = "fx_a_mix";
inline constexpr const char* fxAParam1 = "fx_a_param1";
inline constexpr const char* fxAParam2 = "fx_a_param2";
inline constexpr const char* fxASync = "fx_a_sync";
inline constexpr const char* fxBType = "fx_b_type";
inline constexpr const char* fxBMix = "fx_b_mix";
inline constexpr const char* fxBParam1 = "fx_b_param1";
inline constexpr const char* fxBParam2 = "fx_b_param2";
inline constexpr const char* fxBSync = "fx_b_sync";
// NOC-DSP-OSC-006 part 3 (#24): a Nocturne setting, not a hardware control, appended
inline constexpr const char* oscQuality = "osc_quality";
// NOC-DSP-VCA-001 part 3 (#20): the HPF's env amount, key tracking and velocity (OM p.23), appended
inline constexpr const char* hpfEnvAmt = "hpf_env_amount";
inline constexpr const char* hpfKeyTrack = "hpf_key_track";
inline constexpr const char* hpfVelocity = "hpf_velocity";
// NOC-DSP-DIST-001 (#26): the distortion amount (OM p.48), appended
inline constexpr const char* distortion = "distortion";
// NOC-MOD-EXP-001 (#29): pitch wheel range and aftertouch (OM p.59-61), appended
inline constexpr const char* pbendRange = "pbend_range";
inline constexpr const char* atAmount = "at_amount";
inline constexpr const char* atFreq1 = "at_dest_freq1";
inline constexpr const char* atFreq2 = "at_dest_freq2";
inline constexpr const char* atLpf = "at_dest_lpf";
inline constexpr const char* atHpf = "at_dest_hpf";
inline constexpr const char* atAmp = "at_dest_amp";
inline constexpr const char* atLfoAmt = "at_dest_lfo_amt";
// NOC-VOICE-003 (#33): glide (OM p.49-50), appended
inline constexpr const char* glideOn = "glide_on";
inline constexpr const char* glideRate = "glide_rate";
inline constexpr const char* glideMode = "glide_mode";
// NOC-STEREO-001 (#35): Pan Spread (OM p.59), appended
inline constexpr const char* panSpread = "pan_spread";
// NOC-VOICE-002 (#32): Unison (OM p.50-53), appended
inline constexpr const char* unisonOn = "unison_on";
inline constexpr const char* unisonMode = "unison_mode";
// NOC-VOICE-004 (#34): Key Mode (OM p.52, p.59), appended
inline constexpr const char* keyMode = "key_mode";
// NOC-STEREO-001 part 2 (#35): global Stereo/Mono (OM p.17), appended
inline constexpr const char* stereoMono = "stereo_mono";
// NOC-MOD-EXP-001 part 2 (#29): global velocity (OM p.16) and aftertouch (ADD p.5) curves, appended
inline constexpr const char* velCurve = "vel_curve";
inline constexpr const char* atCurve = "at_curve";
// NOC-VOICE-002 part 2 (#32): Unison chord memory (OM p.51-52) and its capture switch, appended
inline constexpr const char* chordSize = "unison_chord_size";
inline constexpr const char* chordNote1 = "unison_chord_note1";
inline constexpr const char* chordNote2 = "unison_chord_note2";
inline constexpr const char* chordNote3 = "unison_chord_note3";
inline constexpr const char* chordNote4 = "unison_chord_note4";
inline constexpr const char* chordNote5 = "unison_chord_note5";
inline constexpr const char* chordNote6 = "unison_chord_note6";
inline constexpr const char* chordLearn = "chord_learn";
// NOC-SEQ-001 (#48): arpeggiator (OM p.38-41, NRPN 160-163) and Hold (OM p.49), appended
inline constexpr const char* arpOn = "arp_on";
inline constexpr const char* arpMode = "arp_mode";
inline constexpr const char* arpOctaves = "arp_octaves";
inline constexpr const char* clockValue = "clock_value";
inline constexpr const char* hold = "hold";
// NOC-SEQ-002 (#49): step sequencer (OM p.41-46, NRPN 168), appended
inline constexpr const char* seqOn = "seq_on";
inline constexpr const char* seqRecord = "seq_record";
inline constexpr const char* seqRestTie = "seq_rest_tie";
inline constexpr const char* seqStepBack = "seq_step_back";
// #202 item 3: Arp Beat Sync (OM p.39, global), appended
inline constexpr const char* arpBeatSync = "arp_beat_sync";
// #202 item 2 / #205 item 6: the clock's BPM (OM p.39-40, NRPN 167), appended
inline constexpr const char* bpm = "bpm";
inline constexpr const char* chordNotes[] = { chordNote1, chordNote2, chordNote3, chordNote4, chordNote5, chordNote6 };
} // namespace pid

namespace state
{
using dsp::hw::HardwareValues;

enum class Kind
{
    continuous, // float range
    stepped,    // float range, integer steps
    choice,     // index 0..max, names in `choices`
    toggle      // 0 / 1
};

struct ParamSpec
{
    const char* id;
    const char* name;
    float min, max;
    Kind kind;
    const char* const* choices; // choice only, max + 1 names
    float (*get) (const HardwareValues&);
    void (*set) (HardwareValues&, float);
    /** False: hidden from host automation (program data or an action, not a
        sound control). Still saved and settable by the plug-in itself. */
    bool automatable = true;
};

namespace detail
{
inline constexpr const char* kKeyAmount[] = { "Off", "Half", "Full" };
inline constexpr const char* kOscQuality[] = { "Eco", "Normal", "High" };
inline constexpr const char* kGlideModes[] = { "Fixed Rate", "Fixed Rate Auto", "Fixed Time", "Fixed Time Auto" };
inline constexpr const char* kUnisonModes[] = { "1 Voice", "2 Voices", "3 Voices", "4 Voices", "5 Voices", "6 Voices", "Chord" };
inline constexpr const char* kKeyModes[] = { "Low", "Low Retrig", "High", "High Retrig", "Last", "Last Retrig" };
inline constexpr const char* kStereoMono[] = { "Stereo", "Mono" };
inline constexpr const char* kCurves[] = { "Curve 1", "Curve 2", "Curve 3", "Curve 4", "Curve 5", "Curve 6", "Curve 7", "Curve 8" };
inline constexpr const char* kLfoShapes[] = { "Triangle", "Sawtooth", "Reverse Sawtooth", "Square", "Random" };
inline constexpr const char* kArpModes[] = { "Up", "Down", "Up+Down", "Random", "Assign" };
inline constexpr const char* kArpOctaves[] = { "1 Octave", "2 Octaves", "3 Octaves" };
inline constexpr const char* kClockValues[] = { "Half", "Quarter", "8th", "8th Dotted", "8th Swing",
                                                "8th Triplet", "16th", "16th Swing", "16th Triplet", "32nd" };
// Effect type names in fx::Type order (manual order, OM p.29-30); slot A uses the first 10.
inline constexpr const char* kFxTypes[] = { "Off", "BBD Delay", "Digital Delay", "Chorus", "Phaser 1", "Phaser 2",
                                            "Phaser 3", "Ring Mod", "Flanger 1", "Flanger 2", "Hall", "Room",
                                            "Plate", "Spring" };
inline void store (float& dst, float v) noexcept { dst = v; }
inline void store (bool& dst, float v) noexcept { dst = v >= 0.5f; }
} // namespace detail

// get/set lambdas for a HardwareValues member expression.
#define NOCTURNE_FIELD(member)                                                                                     \
    [] (const HardwareValues& h) { return static_cast<float> (h.member); },                                       \
        [] (HardwareValues& h, float v) { detail::store (h.member, v); }

inline constexpr ParamSpec kParams[] = {
    { pid::osc1Freq, "Osc 1 Frequency", 0, 60, Kind::stepped, nullptr, NOCTURNE_FIELD (osc1.freq) },
    { pid::osc1Fine, "Osc 1 Fine", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (osc1.fine) },
    { pid::osc1Shape, "Osc 1 Shape", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (osc1.shape) },
    { pid::osc1Pw, "Osc 1 Pulse Width", 0, 255, Kind::continuous, nullptr, NOCTURNE_FIELD (osc1.pw) },
    { pid::osc1Level, "Osc 1 Level", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (osc1.level) },
    { pid::osc2Freq, "Osc 2 Frequency", 0, 60, Kind::stepped, nullptr, NOCTURNE_FIELD (osc2.freq) },
    { pid::osc2Fine, "Osc 2 Fine", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (osc2.fine) },
    { pid::osc2Shape, "Osc 2 Shape", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (osc2.shape) },
    { pid::osc2Pw, "Osc 2 Pulse Width", 0, 255, Kind::continuous, nullptr, NOCTURNE_FIELD (osc2.pw) },
    { pid::osc2Level, "Osc 2 Level", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (osc2.level) },
    { pid::subLevel, "Sub Level", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (subLevel) },
    { pid::noiseLevel, "Noise Level", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (noiseLevel) },
    { pid::lpfCutoff, "LPF Cutoff", 0, 164, Kind::continuous, nullptr, NOCTURNE_FIELD (lpfCutoff) },
    { pid::lpfRes, "LPF Resonance", 0, 255, Kind::continuous, nullptr, NOCTURNE_FIELD (lpfResonance) },
    { pid::lpfEnvAmt, "LPF Env Amount", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (lpfEnvAmount) },
    { pid::lpfKeyTrack, "LPF Key Amount", 0, 2, Kind::choice, detail::kKeyAmount, NOCTURNE_FIELD (lpfKeyAmount) },
    { pid::hpfCutoff, "HPF Cutoff", 0, 164, Kind::continuous, nullptr, NOCTURNE_FIELD (hpfCutoff) },
    { pid::hpfRes, "HPF Resonance", 0, 255, Kind::continuous, nullptr, NOCTURNE_FIELD (hpfResonance) },
    { pid::fenvA, "Filter Env Attack", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (filterEnv.attack) },
    { pid::fenvD, "Filter Env Decay", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (filterEnv.decay) },
    { pid::fenvS, "Filter Env Sustain", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (filterEnv.sustain) },
    { pid::fenvR, "Filter Env Release", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (filterEnv.release) },
    { pid::aenvA, "Amp Env Attack", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (ampEnv.attack) },
    { pid::aenvD, "Amp Env Decay", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (ampEnv.decay) },
    { pid::aenvS, "Amp Env Sustain", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (ampEnv.sustain) },
    { pid::aenvR, "Amp Env Release", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (ampEnv.release) },
    // Master volume is a global hardware knob, not a program parameter: kept 0..1 (Nocturne).
    { pid::masterVolume, "Master Volume", 0, 1, Kind::continuous, nullptr, NOCTURNE_FIELD (masterVolume) },
    { pid::osc1Sync, "Osc 1 Sync", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (osc1Sync) },
    { pid::pmFenvAmt, "Poly Mod Filter Env", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (polyModFilterEnv) },
    { pid::pmOsc2Amt, "Poly Mod Osc 2", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (polyModOsc2) },
    { pid::pmDestFreq1, "Poly Mod Dest Freq 1", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (pmFreq1) },
    { pid::pmDestShape1, "Poly Mod Dest Shape 1", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (pmShape1) },
    { pid::pmDestPw1, "Poly Mod Dest PW 1", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (pmPw1) },
    { pid::pmDestLpf, "Poly Mod Dest LP Filter", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (pmLpf) },
    { pid::pmDestHpf, "Poly Mod Dest HP Filter", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (pmHpf) },
    { pid::slop, "Slop", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (slop) },
    // Vintage mode is global on the hardware (ADD p.5; storage UNVERIFIED); saved with the state here.
    { pid::vintageMode, "Vintage Mode", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (vintage) },
    { pid::lfoFreq, "LFO Frequency", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (lfoFreq) },
    { pid::lfoShape, "LFO Shape", 0, 4, Kind::choice, detail::kLfoShapes, NOCTURNE_FIELD (lfoShape) },
    { pid::lfoInitialAmt, "LFO Initial Amount", 0, 255, Kind::continuous, nullptr, NOCTURNE_FIELD (lfoInitialAmount) },
    { pid::lfoDestFreq1, "LFO Dest Freq 1", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (lfoFreq1) },
    { pid::lfoDestFreq2, "LFO Dest Freq 2", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (lfoFreq2) },
    { pid::lfoDestPw12, "LFO Dest PW 1+2", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (lfoPw12) },
    { pid::lfoDestAmp, "LFO Dest Amp", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (lfoAmp) },
    { pid::lfoDestLpf, "LFO Dest LP Filter", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (lfoLpf) },
    { pid::lfoDestHpf, "LFO Dest HP Filter", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (lfoHpf) },
    { pid::osc2LowFreq, "Osc 2 Low Freq", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (osc2LowFreq) },
    { pid::osc2Keyboard, "Osc 2 Keyboard", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (osc2Keyboard) },
    { pid::lfoSync, "LFO Sync", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (lfoSync) },
    { pid::fxOn, "Effects On", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (fxOn) },
    { pid::fxAType, "Effect A Type", 0, dsp::fx::kSlotATypeCount - 1, Kind::choice, detail::kFxTypes, NOCTURNE_FIELD (fxA.type) },
    { pid::fxAMix, "Effect A Mix", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (fxA.mix) },
    { pid::fxAParam1, "Effect A Param 1", 0, 255, Kind::continuous, nullptr, NOCTURNE_FIELD (fxA.param1) },
    { pid::fxAParam2, "Effect A Param 2", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (fxA.param2) },
    { pid::fxASync, "Effect A Clock Sync", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (fxA.sync) },
    { pid::fxBType, "Effect B Type", 0, dsp::fx::kSlotBTypeCount - 1, Kind::choice, detail::kFxTypes, NOCTURNE_FIELD (fxB.type) },
    { pid::fxBMix, "Effect B Mix", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (fxB.mix) },
    { pid::fxBParam1, "Effect B Param 1", 0, 255, Kind::continuous, nullptr, NOCTURNE_FIELD (fxB.param1) },
    { pid::fxBParam2, "Effect B Param 2", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (fxB.param2) },
    { pid::fxBSync, "Effect B Clock Sync", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (fxB.sync) },
    { pid::aenvAmount, "Amp Env Amount", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (ampEnvAmount) },
    { pid::aenvVelocity, "Amp Velocity", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (ampVelocity) },
    { pid::lpfVelocity, "LPF Velocity", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (lpfVelocity) },
    // Oscillator oversampling (docs/validation/OSC_ALIASING.md); not part of the hardware.
    { pid::oscQuality, "Oscillator Quality", 0, 2, Kind::choice, detail::kOscQuality, NOCTURNE_FIELD (oscQuality) },
    { pid::hpfEnvAmt, "HPF Env Amount", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (hpfEnvAmount) },
    { pid::hpfKeyTrack, "HPF Key Amount", 0, 2, Kind::choice, detail::kKeyAmount, NOCTURNE_FIELD (hpfKeyAmount) },
    { pid::hpfVelocity, "HPF Velocity", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (hpfVelocity) },
    { pid::distortion, "Distortion", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (distortion) },
    { pid::pbendRange, "Pitch Wheel Range", 0, 12, Kind::stepped, nullptr, NOCTURNE_FIELD (pbendRange) },
    { pid::atAmount, "Aftertouch Amount", 0, 254, Kind::continuous, nullptr, NOCTURNE_FIELD (atAmount) },
    { pid::atFreq1, "Aftertouch Freq 1", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (atFreq1) },
    { pid::atFreq2, "Aftertouch Freq 2", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (atFreq2) },
    { pid::atLpf, "Aftertouch LPF", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (atLpf) },
    { pid::atHpf, "Aftertouch HPF", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (atHpf) },
    { pid::atAmp, "Aftertouch Amp", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (atAmp) },
    { pid::atLfoAmt, "Aftertouch LFO Amt", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (atLfoAmt) },
    { pid::glideOn, "Glide", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (glideOn) },
    { pid::glideRate, "Glide Rate", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (glideRate) },
    { pid::glideMode, "Glide Mode", 0, 3, Kind::choice, detail::kGlideModes, NOCTURNE_FIELD (glideMode) },
    { pid::panSpread, "Pan Spread", 0, 127, Kind::continuous, nullptr, NOCTURNE_FIELD (panSpread) },
    { pid::unisonOn, "Unison", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (unisonOn) },
    { pid::unisonMode, "Unison Mode", 0, 6, Kind::choice, detail::kUnisonModes, NOCTURNE_FIELD (unisonMode) },
    { pid::keyMode, "Key Mode", 0, 5, Kind::choice, detail::kKeyModes, NOCTURNE_FIELD (keyMode) },
    // Stereo/Mono is global on the hardware (OM p.17), like Vintage mode; saved with the state here.
    { pid::stereoMono, "Stereo/Mono", 0, 1, Kind::choice, detail::kStereoMono, NOCTURNE_FIELD (stereoMono) },
    // Velocity and aftertouch curves are global on the hardware (OM p.16, ADD p.5); saved with the state here.
    { pid::velCurve, "Velocity Curve", 0, 7, Kind::choice, detail::kCurves, NOCTURNE_FIELD (velCurve) },
    { pid::atCurve, "Aftertouch Curve", 0, 7, Kind::choice, detail::kCurves, NOCTURNE_FIELD (atCurve) },
    // Chord memory: saved with the program; the notes are MIDI note numbers in capture order.
    // Not automatable: they are stored program data with no hardware NRPN (U-UNI-2), and every
    // change releases the chord sounding, so automating them would only cut notes off.
    { pid::chordSize, "Unison Chord Size", 0, 6, Kind::stepped, nullptr, NOCTURNE_FIELD (chordSize), false },
    { pid::chordNote1, "Unison Chord Note 1", 0, 127, Kind::stepped, nullptr, NOCTURNE_FIELD (chordNotes[0]), false },
    { pid::chordNote2, "Unison Chord Note 2", 0, 127, Kind::stepped, nullptr, NOCTURNE_FIELD (chordNotes[1]), false },
    { pid::chordNote3, "Unison Chord Note 3", 0, 127, Kind::stepped, nullptr, NOCTURNE_FIELD (chordNotes[2]), false },
    { pid::chordNote4, "Unison Chord Note 4", 0, 127, Kind::stepped, nullptr, NOCTURNE_FIELD (chordNotes[3]), false },
    { pid::chordNote5, "Unison Chord Note 5", 0, 127, Kind::stepped, nullptr, NOCTURNE_FIELD (chordNotes[4]), false },
    { pid::chordNote6, "Unison Chord Note 6", 0, 127, Kind::stepped, nullptr, NOCTURNE_FIELD (chordNotes[5]), false },
    // Chord Learn (Nocturne capture switch, stands in for the hardware gesture): on = collect the
    // keys pressed, off = store them as the chord (PluginProcessor). An action, not a sound
    // parameter: not automatable, always loaded off and written as 0 (StateFormat.h).
    { pid::chordLearn, "Chord Learn", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (chordLearn), false },
    // Arpeggiator (NOC-SEQ-001, #48): off by default, so older states load with it off.
    { pid::arpOn, "Arpeggiator", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (arpOn) },
    { pid::arpMode, "Arp Mode", 0, 4, Kind::choice, detail::kArpModes, NOCTURNE_FIELD (arpMode) },
    { pid::arpOctaves, "Arp Octaves", 0, 2, Kind::choice, detail::kArpOctaves, NOCTURNE_FIELD (arpOctaves) },
    { pid::clockValue, "Clock Value", 0, 9, Kind::choice, detail::kClockValues, NOCTURNE_FIELD (clockValue) },
    // Hold (OM p.49): latches the arpeggio; with the arpeggiator off it holds notes like the sustain pedal.
    { pid::hold, "Hold", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (hold) },
    // Step sequencer (NOC-SEQ-002, #49). Play is a program parameter (NRPN 168), off by
    // default, so older states load with the sequencer off (and an empty sequence, StateFormat.h).
    { pid::seqOn, "Sequencer Play", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (seqOn) },
    // Record and the two step-entry buttons are actions (like Chord Learn): not automatable,
    // always loaded off and written as 0. Rest/Tie and Step Back act on every change of value
    // (one press per click of the switch), only while recording.
    { pid::seqRecord, "Sequencer Record", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (seqRecord), false },
    { pid::seqRestTie, "Sequencer Rest/Tie", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (seqRestTie), false },
    { pid::seqStepBack, "Sequencer Step Back", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (seqStepBack), false },
    // Arp Beat Sync (#202): global on the hardware (OM p.39), like Stereo/Mono; saved with the
    // state here. Off by default, so older states and presets load with it off.
    { pid::arpBeatSync, "Arp Beat Sync", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (arpBeatSync) },
    // BPM (#202 item 2): the internal clock's tempo, used while the host reports
    // none. Saved with the program here (INFERRED, U-CLK-1: the OM p.79-80 NRPN
    // table also lists globals 1024-1044, so it does not prove this; 167 sits
    // among the 160-171 arp / seq program NRPNs, and 168 Seq On/Off is saved
    // the same way). Default 120, the tempo the
    // clock free-ran at before it existed, so older states and presets keep it.
    { pid::bpm, "BPM", 30, 250, Kind::stepped, nullptr, NOCTURNE_FIELD (bpm) },
};
#undef NOCTURNE_FIELD

inline constexpr std::size_t kParamCount = std::size (kParams);
using ParamValues = std::array<float, kParamCount>;

inline std::optional<std::size_t> indexOf (std::string_view id) noexcept
{
    for (std::size_t i = 0; i < kParamCount; ++i)
        if (id == kParams[i].id)
            return i;
    return std::nullopt;
}

inline float defaultValue (std::size_t i) noexcept { return kParams[i].get (HardwareValues {}); }

inline ParamValues defaults() noexcept
{
    ParamValues v {};
    for (std::size_t i = 0; i < kParamCount; ++i)
        v[i] = defaultValue (i);
    return v;
}

inline HardwareValues toHardwareValues (const ParamValues& v) noexcept
{
    HardwareValues h;
    for (std::size_t i = 0; i < kParamCount; ++i)
        kParams[i].set (h, v[i]);
    return h;
}

inline ParamValues fromHardwareValues (const HardwareValues& h) noexcept
{
    ParamValues v {};
    for (std::size_t i = 0; i < kParamCount; ++i)
        v[i] = kParams[i].get (h);
    return v;
}
} // namespace state
} // namespace nocturne
