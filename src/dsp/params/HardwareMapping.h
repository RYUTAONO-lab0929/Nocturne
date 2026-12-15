// Nocturne — hardware-unit parameter values -> engine units (NOC-RES-002).
//
// Plug-in parameters use the Prophet-6 program ranges (OM p.79-80, DOCUMENTED),
// so NRPN, presets and the GUI can share one value space. The conversion to
// engine units lives here, JUCE-free and unit-tested. Every curve below is
// INFERRED (the hardware's internal scaling is UNVERIFIED); see
// docs/specs/PARAMETER_MAPPING.md for the table and rationale.
#pragma once

#include <cmath>
#include <iterator>

#include "../core/DspMath.h"
#include "../effects/EffectsChain.h"
#include "../sequencing/Arpeggiator.h"
#include "../sequencing/Sequencer.h"
#include "../voices/SynthParams.h"

namespace nocturne::dsp::hw
{
// Oscillator Frequency 0-60 semitone steps. INFERRED: 24 = the played note.
inline constexpr float kFreqUnison = 24.0f;
inline float freqSemitones (float v) noexcept { return std::round (clamp (v, 0.0f, 60.0f)) - kFreqUnison; }

// Fine 0-254: span +-50 cents DOCUMENTED (OM p.18); centre 127 = 0 and linear INFERRED.
inline float fineCents (float v) noexcept { return (clamp (v, 0.0f, 254.0f) - 127.0f) / 127.0f * 50.0f; }

// Generic unipolar 0..max -> 0..1 (levels, shape, sustain, resonance, slop, LFO amount).
inline float unit (float v, float max) noexcept { return clamp (v, 0.0f, max) / max; }

// Bipolar 0-254, centre 127 = 0 -> -1..1 (env amounts, Poly Mod amounts).
inline float bipolar (float v) noexcept { return (clamp (v, 0.0f, 254.0f) - 127.0f) / 127.0f; }

// Pulse width 0-255: centre = square, narrow at both ends (DOCUMENTED); linear (INFERRED).
inline float pulseWidth (float v) noexcept { return 0.05f + 0.9f * unit (v, 255.0f); }

// Filter cutoff 0-164 in semitone steps (INFERRED from the key-track note, OM p.23);
// top step = 20 kHz (INFERRED), so 0 = ~1.5 Hz.
inline constexpr float kCutoffTopHz = 20000.0f;
inline float cutoffHz (float v) noexcept
{
    return kCutoffTopHz * std::exp2 ((clamp (v, 0.0f, 164.0f) - 164.0f) / 12.0f);
}

// Key amount 0/1/2 = off / half / full (DOCUMENTED); full = 1 octave per octave.
inline float keyTrack (float v) noexcept { return 0.5f * std::round (clamp (v, 0.0f, 2.0f)); }

// Envelope times 0-127 -> 0.5 ms .. 20 s, exponential (INFERRED, range UNVERIFIED).
inline constexpr float kEnvMinSeconds = 0.0005f, kEnvMaxSeconds = 20.0f;
inline float envSeconds (float v) noexcept
{
    return kEnvMinSeconds * std::pow (kEnvMaxSeconds / kEnvMinSeconds, unit (v, 127.0f));
}

// LFO frequency 0-254 -> 0.05 .. 500 Hz, exponential (INFERRED, range UNVERIFIED).
inline constexpr float kLfoMinHz = 0.05f, kLfoMaxHz = 500.0f;
inline float lfoHz (float v) noexcept { return kLfoMinHz * std::pow (kLfoMaxHz / kLfoMinHz, unit (v, 254.0f)); }

// LFO Sync on: the Freq knob selects a clock division (OM p.35 says only that the
// rate follows the BPM; this table and its spacing are INFERRED). Cycle length in
// quarter notes, slow -> fast; 0-254 split into equal ranges.
inline constexpr double kLfoSyncDivisions[] = {
    32.0, 16.0, 8.0, 4.0,     // 8, 4, 2, 1 bars
    3.0, 2.0, 1.5, 4.0 / 3.0, // dotted half, half, dotted quarter, half triplet
    1.0, 0.75, 2.0 / 3.0,     // quarter, dotted 8th, quarter triplet
    0.5, 0.375, 1.0 / 3.0,    // 8th, dotted 16th, 8th triplet
    0.25, 1.0 / 6.0, 0.125,   // 16th, 16th triplet, 32nd
    1.0 / 12.0, 0.0625        // 32nd triplet, 64th
}; // strictly decreasing: turning the knob up never slows the LFO
inline constexpr int kLfoSyncDivisionCount = static_cast<int> (std::size (kLfoSyncDivisions));
inline int lfoSyncIndex (float v) noexcept
{
    const int i = static_cast<int> (clamp (v, 0.0f, 254.0f) / 255.0f * kLfoSyncDivisionCount);
    return i < kLfoSyncDivisionCount ? i : kLfoSyncDivisionCount - 1;
}
inline double lfoSyncPeriodPpq (float v) noexcept { return kLfoSyncDivisions[lfoSyncIndex (v)]; }

/** One program in hardware units. Field defaults are the plug-in parameter
    defaults (single source: Parameters.cpp reads them from here). */
struct HardwareValues
{
    struct Osc
    {
        float freq = 24.0f, fine = 127.0f, shape = 127.0f, pw = 127.5f, level = 0.0f;
    };
    struct Env
    {
        float attack = 17.0f, decay = 80.0f, sustain = 0.0f, release = 77.0f;
    };
    Osc osc1 { 24.0f, 127.0f, 127.0f, 127.5f, 102.0f }, osc2;
    float subLevel = 0.0f, noiseLevel = 0.0f;
    float lpfCutoff = 164.0f, lpfResonance = 0.0f, lpfEnvAmount = 127.0f, lpfKeyAmount = 0.0f;
    float hpfCutoff = 0.0f, hpfResonance = 0.0f;
    Env filterEnv, ampEnv { 17.0f, 80.0f, 127.0f, 77.0f };
    float masterVolume = 0.7f; // global knob, 0..1 (not a program parameter)
    bool osc1Sync = false, osc2LowFreq = false, osc2Keyboard = true;
    float polyModFilterEnv = 127.0f, polyModOsc2 = 127.0f;
    bool pmFreq1 = false, pmShape1 = false, pmPw1 = false, pmLpf = false, pmHpf = false;
    float slop = 0.0f;
    bool vintage = false;
    float lfoFreq = 102.0f, lfoShape = 0.0f, lfoInitialAmount = 0.0f;
    bool lfoSync = false;
    bool lfoFreq1 = false, lfoFreq2 = false, lfoPw12 = false, lfoAmp = false, lfoLpf = false, lfoHpf = false;

    /** One effects slot in panel units (NRPN ranges, OM p.80). Defaults INFERRED. */
    struct FxSlot
    {
        float type = 0.0f;    // index into fx::Type (0 = Off)
        float mix = 64.0f;    // 0..127
        float param1 = 128.0f; // 0..255
        float param2 = 64.0f; // 0..127
        bool sync = false;
    };
    bool fxOn = false;
    FxSlot fxA, fxB;
    // NOC-DSP-VCA-001. Defaults keep the sound of states saved before these
    // parameters existed: full amp env depth, velocity on the VCA, not on the LPF.
    float ampEnvAmount = 127.0f;
    bool ampVelocity = true, lpfVelocity = false;
    // NOC-DSP-OSC-006 part 3: 0 Eco, 1 Normal, 2 High. Default Normal: states
    // saved before it existed load as Normal (less aliasing, slightly more CPU).
    float oscQuality = 1.0f;
    // NOC-DSP-VCA-001 part 3 (OM p.23). Defaults keep the sound of states saved
    // before these existed: no HPF env amount (centre), no key tracking, no velocity.
    float hpfEnvAmount = 127.0f, hpfKeyAmount = 0.0f;
    bool hpfVelocity = false;
    // NOC-DSP-DIST-001 (OM p.48): distortion amount 0-127. Default 0 keeps the
    // sound of states saved before it existed (bit-exact bypass).
    float distortion = 0.0f;
    // NOC-MOD-EXP-001 (OM p.59-61). Pitch wheel range 0-12 semitones; default 2,
    // the range used before it was a parameter. Aftertouch amount 0-254 (centre
    // 127 = 0) and six destinations, all off by default.
    float pbendRange = 2.0f;
    float atAmount = 127.0f;
    bool atFreq1 = false, atFreq2 = false, atLpf = false, atHpf = false, atAmp = false, atLfoAmt = false;
    // NOC-VOICE-003 (OM p.49-50): glide off by default, so old states keep their sound.
    bool glideOn = false;
    float glideRate = 64.0f; // 0-127
    float glideMode = 0.0f;  // 0 FR, 1 FRA, 2 FT, 3 FTA
    // NOC-STEREO-001 (OM p.59): Pan Spread 0-127; 0 = all voices centred (old sound).
    float panSpread = 0.0f;
    // NOC-VOICE-002 (OM p.50-53): Unison on/off and mode. Mode 0-5 = 1-6 voices,
    // 6 = Chord (index meaning INFERRED, U-MIDI-1); default all six voices.
    bool unisonOn = false;
    float unisonMode = 5.0f;
    // NOC-VOICE-004 (OM p.52, p.59): Key Mode 0-5 = LO, LOr, Hi, Hir, LAS, LAr
    // (index order INFERRED, U-MIDI-1); default LAr.
    float keyMode = 5.0f;
    // NOC-STEREO-001 part 2 (OM p.17): global Stereo/Mono, 0 = Stereo, 1 = Mono.
    float stereoMono = 0.0f;
    // NOC-MOD-EXP-001 part 2 (#29): global velocity curve (OM p.16) and
    // aftertouch curve (ADD p.5), 0-7 = curves 1-8; default 3, linear, the
    // response before they existed. Shapes INFERRED (U-VEL-1, U-AT-1).
    float velCurve = 3.0f;
    float atCurve = 3.0f;
    // NOC-VOICE-002 part 2 (#32): Unison chord memory (OM p.51-52). Size 0-6
    // (0 = no chord: Chord mode plays as 6 voices, the sound before chord
    // memory existed) and six MIDI notes 0-127 in capture order; notes past
    // the size are ignored. Chord Learn is the Nocturne capture switch.
    float chordSize = 0.0f;
    float chordNotes[6] = { 60.0f, 60.0f, 60.0f, 60.0f, 60.0f, 60.0f };
    bool chordLearn = false; // capture switch for the plug-in only: toSynthParams does not read it
    // NOC-SEQ-001 (#48): arpeggiator (OM p.38-41, NRPN 160-163) and Hold (OM p.49).
    // Off by default, so states saved before it existed play as before. Mode
    // 0-4 = Up, Down, Up+Down, Random, Assign; octaves 0-2 = 1-3; clock value
    // 0-9 = Half … 32nd (index orders INFERRED from the manual's listing order);
    // default 16th (INFERRED). Read by toArpSettings, not toSynthParams.
    bool arpOn = false;
    float arpMode = 0.0f;
    float arpOctaves = 0.0f;
    float clockValue = 6.0f;
    bool hold = false;
    // NOC-SEQ-002 (#49): sequencer Play (NRPN 168, stored with the program; off
    // by default) and the Record / Rest-Tie / Step Back actions (never stored).
    // Read by toSeqSettings, not toSynthParams.
    bool seqOn = false;
    bool seqRecord = false;
    bool seqRestTie = false;
    bool seqStepBack = false;
    // #202 item 3: Arp Beat Sync (OM p.39), a global setting, off by default
    // so states saved before it existed play as before. Read by toArpSettings.
    bool arpBeatSync = false;
    // #202 item 2: the internal clock's tempo, 30-250 BPM (OM p.39-40, NRPN
    // 167; saved with the program, INFERRED, U-CLK-1). 120 = HostClock::kDefaultBpm, the tempo the
    // clock free-ran at before it existed. Read by the processor's clock (the
    // tempo while the host reports none), not by toSynthParams.
    float bpm = 120.0f;
};

/** Glide Rate 0-127 -> seconds (INFERRED, U-GLD-1): 0 = instant, otherwise
    exponential from ~1 ms to kGlideMaxSeconds at 127. FR reads it as seconds
    per octave, FT as seconds per glide. */
inline constexpr float kGlideMaxSeconds = 5.0f;
inline float glideSeconds (float v) noexcept
{
    if (! std::isfinite (v) || v <= 0.0f)
        return 0.0f;
    return 0.001f * std::pow (kGlideMaxSeconds / 0.001f, clamp (v, 0.0f, 127.0f) / 127.0f);
}

/** Pitch wheel range in semitones, 0-12 (OM p.59), whole steps. */
inline float pitchBendRange (float v) noexcept { return std::isfinite (v) ? std::round (clamp (v, 0.0f, 12.0f)) : 2.0f; }

/** Panel distortion amount 0-127 -> fx::Distortion amount 0-1 (linear, INFERRED, U-DIST-1). */
inline float distortionAmount (float v) noexcept { return std::isfinite (v) ? unit (v, 127.0f) : 0.0f; }

/** Panel units -> one effects slot (types outside the slot's list become Off in the chain). */
inline fx::SlotParams toFxSlot (const HardwareValues::FxSlot& s) noexcept
{
    fx::SlotParams p;
    const float t = std::isfinite (s.type) ? std::round (s.type) : 0.0f;
    p.type = t >= 0.0f && t < static_cast<float> (fx::kTypeCount) ? static_cast<fx::Type> (static_cast<int> (t)) : fx::Type::off;
    p.mix = unit (s.mix, 127.0f);
    p.param1 = unit (s.param1, 255.0f);
    p.param2 = unit (s.param2, 127.0f);
    p.sync = s.sync;
    return p;
}

/** Hardware units -> arpeggiator settings (NOC-SEQ-001); out-of-range or
    non-finite values fall back to the defaults' meaning or the nearest index. */
inline ArpSettings toArpSettings (const HardwareValues& h) noexcept
{
    auto index = [] (float v, int hi, int fallback) {
        return std::isfinite (v) ? static_cast<int> (std::round (clamp (v, 0.0f, static_cast<float> (hi)))) : fallback;
    };
    ArpSettings a;
    a.on = h.arpOn;
    a.mode = static_cast<ArpMode> (index (h.arpMode, 4, 0));
    a.octaves = index (h.arpOctaves, 2, 0) + 1;
    a.clockValue = index (h.clockValue, kArpClockValueCount - 1, 6);
    a.hold = h.hold;
    a.beatSync = h.arpBeatSync;
    return a;
}

/** Hardware units -> sequencer settings (NOC-SEQ-002): the clock value is
    the arpeggiator's (shared, OM p.46); Unison makes keys transpose (OM p.43). */
inline SeqSettings toSeqSettings (const HardwareValues& h) noexcept
{
    SeqSettings s;
    s.play = h.seqOn;
    s.record = h.seqRecord;
    s.restTie = h.seqRestTie;
    s.stepBack = h.seqStepBack;
    s.unison = h.unisonOn;
    s.clockValue = toArpSettings (h).clockValue;
    return s;
}

/** Hardware units -> engine parameters. */
inline SynthParams toSynthParams (const HardwareValues& h, float pitchBendSemis = 0.0f) noexcept
{
    auto osc = [] (const HardwareValues::Osc& o) {
        return OscParams { freqSemitones (o.freq), fineCents (o.fine), unit (o.shape, 254.0f), pulseWidth (o.pw),
                           unit (o.level, 127.0f) };
    };
    auto env = [] (const HardwareValues::Env& e) {
        return AdsrEnvelope::Params { envSeconds (e.attack), envSeconds (e.decay), unit (e.sustain, 127.0f),
                                      envSeconds (e.release) };
    };
    SynthParams p;
    p.osc1 = osc (h.osc1);
    p.osc2 = osc (h.osc2);
    p.subLevel = unit (h.subLevel, 127.0f);
    p.noiseLevel = unit (h.noiseLevel, 127.0f);
    p.lpfCutoffHz = cutoffHz (h.lpfCutoff);
    p.lpfResonance = unit (h.lpfResonance, 255.0f);
    p.lpfEnvAmount = bipolar (h.lpfEnvAmount);
    p.lpfKeyTrack = keyTrack (h.lpfKeyAmount);
    p.hpfCutoffHz = cutoffHz (h.hpfCutoff);
    p.hpfResonance = unit (h.hpfResonance, 255.0f);
    p.hpfEnvAmount = bipolar (h.hpfEnvAmount);
    p.hpfKeyTrack = keyTrack (h.hpfKeyAmount);
    p.filterEnv = env (h.filterEnv);
    p.ampEnv = env (h.ampEnv);
    p.masterVolume = clamp (h.masterVolume, 0.0f, 1.0f);
    p.osc1Sync = h.osc1Sync;
    p.osc2LowFreq = h.osc2LowFreq;
    p.osc2Keyboard = h.osc2Keyboard;
    p.polyMod.filterEnvAmount = bipolar (h.polyModFilterEnv);
    p.polyMod.osc2Amount = bipolar (h.polyModOsc2);
    p.polyMod.toFreq1 = h.pmFreq1;
    p.polyMod.toShape1 = h.pmShape1;
    p.polyMod.toPw1 = h.pmPw1;
    p.polyMod.toLpf = h.pmLpf;
    p.polyMod.toHpf = h.pmHpf;
    p.slop = unit (h.slop, 127.0f);
    p.vintage = h.vintage;
    p.lfo.rateHz = lfoHz (h.lfoFreq);
    p.lfo.shape = static_cast<int> (std::round (clamp (h.lfoShape, 0.0f, 4.0f)));
    p.lfo.initialAmount = unit (h.lfoInitialAmount, 255.0f);
    p.lfo.sync = h.lfoSync;
    // Hidden noise only at the very top of the knob (254 after rounding, so a
    // continuous host value like 253.999 counts), Random shape, not synced
    // (INFERRED: synced, 254 selects the fastest division instead).
    p.lfo.noise = ! h.lfoSync && p.lfo.shape == 4 && std::round (h.lfoFreq) >= 254.0f;
    p.lfo.syncPeriodPpq = lfoSyncPeriodPpq (h.lfoFreq);
    p.lfo.toFreq1 = h.lfoFreq1;
    p.lfo.toFreq2 = h.lfoFreq2;
    p.lfo.toPw12 = h.lfoPw12;
    p.lfo.toAmp = h.lfoAmp;
    p.lfo.toLpf = h.lfoLpf;
    p.lfo.toHpf = h.lfoHpf;
    p.ampEnvAmount = unit (h.ampEnvAmount, 127.0f);
    p.ampVelocity = h.ampVelocity;
    p.lpfVelocity = h.lpfVelocity;
    p.hpfVelocity = h.hpfVelocity;
    {
        const float q = std::isfinite (h.oscQuality) ? std::round (h.oscQuality) : 1.0f;
        p.oscQuality = q <= 0.0f ? 0 : (q >= 2.0f ? 2 : 1);
    }
    p.aftertouch.amount = std::isfinite (h.atAmount) ? bipolar (h.atAmount) : 0.0f;
    p.aftertouch.toFreq1 = h.atFreq1;
    p.aftertouch.toFreq2 = h.atFreq2;
    p.aftertouch.toLpf = h.atLpf;
    p.aftertouch.toHpf = h.atHpf;
    p.aftertouch.toAmp = h.atAmp;
    p.aftertouch.toLfoAmt = h.atLfoAmt;
    p.glide.on = h.glideOn;
    p.glide.mode = std::isfinite (h.glideMode) ? static_cast<int> (std::round (clamp (h.glideMode, 0.0f, 3.0f))) : 0;
    p.glide.seconds = glideSeconds (h.glideRate);
    p.panSpread = std::isfinite (h.panSpread) ? unit (h.panSpread, 127.0f) : 0.0f; // linear (INFERRED, U-OUT-1)
    p.unison.on = h.unisonOn;
    {
        const int m = std::isfinite (h.unisonMode) ? static_cast<int> (std::round (clamp (h.unisonMode, 0.0f, 6.0f))) : 5;
        p.unison.chord = m == 6;
        p.unison.voices = m == 6 ? 6 : m + 1;
    }
    {
        auto& c = p.unison.chordMemory;
        c.size = std::isfinite (h.chordSize) ? static_cast<int> (std::round (clamp (h.chordSize, 0.0f, 6.0f))) : 0;
        for (int i = 0; i < 6; ++i)
            c.notes[(size_t) i] = std::isfinite (h.chordNotes[i])
                                      ? static_cast<int> (std::round (clamp (h.chordNotes[i], 0.0f, 127.0f)))
                                      : 60;
    }
    p.unison.keyMode = std::isfinite (h.keyMode) ? static_cast<int> (std::round (clamp (h.keyMode, 0.0f, 5.0f))) : 5;
    p.monoOutput = std::isfinite (h.stereoMono) && h.stereoMono >= 0.5f;
    p.velocityCurve = std::isfinite (h.velCurve) ? static_cast<int> (std::round (clamp (h.velCurve, 0.0f, 7.0f))) : 3;
    p.aftertouch.curve = std::isfinite (h.atCurve) ? static_cast<int> (std::round (clamp (h.atCurve, 0.0f, 7.0f))) : 3;
    p.pitchBendSemis = pitchBendSemis;
    return p;
}
} // namespace nocturne::dsp::hw
