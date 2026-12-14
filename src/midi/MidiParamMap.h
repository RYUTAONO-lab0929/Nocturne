// Nocturne — received CC / NRPN parameter map (NOC-MIDI-001, #57).
//
// JUCE-free tables: which documented controller (OM p.76) and NRPN (OM p.78-80)
// numbers reach which plug-in parameter. Numbers and printed ranges come from
// docs/research/MIDI_IMPLEMENTATION.md §4, §6, §7; where the printed range
// disagrees with the parameter range, the decision in docs/research/REFERENCES.md
// (Known inconsistencies) is applied. Receive only: Nocturne transmits no MIDI.
//
// Every row carries the weakest evidence tag of its two halves (number ->
// parameter, and value -> parameter value):
//   documented  number and value meaning both in the manual
//   inferred    a Nocturne decision (a rescale, a clamp, an index order taken
//               from the manual's listing order)
//   unverified  the value order is not documented anywhere (U-MIDI-1, U-LFO-1)
#pragma once

#include <cstddef>
#include <string_view>

#include "state/ParameterSchema.h"

namespace nocturne::midi
{
enum class Evidence
{
    documented,
    inferred,
    unverified
};

/** A parameter CC (Param Rcv = CC, OM p.76). The 7-bit value 0-127 is spread
    over the parameter's whole range (ParamReceiver::ccToValue): linear and
    rounded for continuous parameters (identity for 0-127 ones), equal bins for
    toggles, choices and stepped ones (toggles: 0-63 off, 64-127 on). The
    rescale is INFERRED (MIDI_IMPLEMENTATION §4: CC scaling for parameters with
    other ranges is UNVERIFIED). */
struct CcMapping
{
    int cc;
    const char* paramId;
    Evidence evidence;
};

/** A program or global NRPN (OM p.78-80). The 14-bit value is the hardware
    value itself (no rescale) and is clamped into the parameter's range: every
    mapped parameter uses the printed range, except where REFERENCES widens or
    narrows it (NRPN 31, 119, 127, 157, 1041, 1042; see the rows). Values
    above the printed range clamp too (INFERRED: the manual does not say what
    the hardware does with them). */
struct NrpnMapping
{
    int number;
    const char* paramId;
    Evidence evidence;
};

using E = Evidence;

// CC numbers with no row here are not parameters in Nocturne (yet): 0/32 bank
// select and program change (no program banks), 3 BPM (not received: a 7-bit
// value cannot hold 30-250 and the manual gives no scaling; NRPN 167 carries
// the tempo, kBpmNrpn below), 4 foot controller, 39 volume LSB (ignored: CC 7
// alone sets the volume, INFERRED), 61 (no documented assignment), 122 local
// control and 124-127 mode messages (no meaning in a plug-in). 1, 64, 120, 121
// and 123 are handled by the processor itself, and so are the performance
// controllers 7 (volume) and 74 (brightness), kVolumeCc / kBrightnessCc below;
// 6, 38, 96-101 drive the NRPN parser.
inline constexpr CcMapping kCcMap[] = {
    { 5, pid::glideMode, E::inferred },     // 0-3 in 4 bins; mode order INFERRED (OM p.49-50)
    { 8, pid::subLevel, E::documented },
    { 9, pid::distortion, E::documented },
    { 40, pid::aenvAmount, E::documented },
    { 41, pid::aenvVelocity, E::inferred }, // on/off from a 7-bit value (>= 64 = on)
    { 43, pid::aenvA, E::documented },
    { 44, pid::aenvD, E::documented },
    { 45, pid::aenvS, E::documented },
    { 46, pid::aenvR, E::documented },
    { 47, pid::lpfEnvAmt, E::inferred },    // 0-254 rescaled
    { 50, pid::fenvA, E::documented },
    { 51, pid::fenvD, E::documented },
    { 52, pid::fenvS, E::documented },
    { 53, pid::fenvR, E::documented },
    { 54, pid::hpfEnvAmt, E::inferred },    // 0-254 rescaled
    { 58, pid::arpOn, E::inferred },        // on/off (#48)
    { 59, pid::arpMode, E::inferred },      // 0-4 in 5 bins; mode order INFERRED (OM p.41)
    { 60, pid::arpOctaves, E::inferred },   // 0-2 in 3 bins (1-3 octaves)
    { 62, pid::clockValue, E::inferred },   // 0-9 in 10 bins; value order INFERRED (OM p.40)
    { 65, pid::glideOn, E::inferred },      // on/off
    { 67, pid::osc1Freq, E::inferred },     // 0-60 in 61 bins
    { 69, pid::osc1Level, E::documented },
    { 70, pid::osc1Shape, E::inferred },    // 0-254 rescaled
    { 71, pid::osc1Pw, E::inferred },       // 0-255 rescaled
    { 75, pid::osc2Freq, E::inferred },     // 0-60 in 61 bins
    { 76, pid::osc2Fine, E::inferred },     // 0-254 rescaled
    { 77, pid::osc2Level, E::documented },
    { 78, pid::osc2Shape, E::inferred },    // 0-254 rescaled
    { 79, pid::osc2Pw, E::inferred },       // 0-255 rescaled
    { 102, pid::lpfCutoff, E::inferred },   // 0-164 rescaled
    { 103, pid::lpfRes, E::inferred },      // 0-255 rescaled
    { 104, pid::lpfKeyTrack, E::inferred }, // 0-2 in 3 bins
    { 105, pid::lpfVelocity, E::inferred }, // on/off
    { 106, pid::hpfCutoff, E::inferred },   // 0-164 rescaled
    { 107, pid::hpfRes, E::inferred },      // 0-255 rescaled
    { 108, pid::hpfKeyTrack, E::inferred }, // 0-2 in 3 bins
    { 109, pid::hpfVelocity, E::inferred }, // on/off
};

// NRPNs with no row are not parameters: 62 program volume (no parameter
// yet), 167 BPM (no parameter: ParamReceiver hands it to the processor's
// clock, kBpmNrpn below, #193), 170-171 Seq Mode
// and Seq Play Mode (meanings unknown, U-SEQ-5, kUnimplementedSeqNrpns below),
// 236-255 name characters, 1024-1040 and 1044 globals that select hardware
// ports, pot behaviour, jacks or tuning Nocturne does not have: all ignored on
// receive. 1088 Seq Play/Stop, a control NRPN, has no row either but is
// received: it sets seq_on (kSeqPlayStopNrpn below, #205). 169 Seq Length and 256-1023 step data are sequence data, not
// parameters: ParamReceiver hands them to the sequencer (kSeqLengthNrpn below,
// #205). 1027 (MIDI Clock) and 1033 (MIDI Out) are listed in kIgnoredNrpns:
// REFERENCES #6 requires them to be ignored, never acted on.
inline constexpr NrpnMapping kNrpnMap[] = {
    { 0, pid::osc1Freq, E::documented },
    { 1, pid::osc1Sync, E::documented },
    { 2, pid::osc1Level, E::documented },
    { 3, pid::osc1Shape, E::documented },
    { 4, pid::osc1Pw, E::documented },
    { 5, pid::osc2Freq, E::documented },
    { 6, pid::osc2Fine, E::documented },
    { 7, pid::osc2Level, E::documented },
    { 8, pid::osc2Shape, E::documented },
    { 9, pid::osc2Pw, E::documented },
    { 10, pid::osc2LowFreq, E::documented },
    { 11, pid::osc2Keyboard, E::documented },
    { 27, pid::subLevel, E::documented },
    { 28, pid::glideMode, E::inferred },    // 0-3 = FR, FRA, FT, FTA: manual order (OM p.49-50)
    { 29, pid::glideOn, E::documented },
    { 30, pid::glideRate, E::documented },
    { 31, pid::pbendRange, E::inferred },   // printed 0-24; 13 and up clamp to 12 (REFERENCES #3)
    { 32, pid::noiseLevel, E::documented },
    { 33, pid::slop, E::documented },
    { 45, pid::lpfCutoff, E::documented },
    { 46, pid::lpfRes, E::documented },
    { 47, pid::lpfKeyTrack, E::documented },
    { 48, pid::lpfVelocity, E::documented },
    { 49, pid::hpfCutoff, E::documented },
    { 50, pid::hpfRes, E::documented },
    { 51, pid::hpfKeyTrack, E::documented },
    { 52, pid::hpfVelocity, E::documented },
    { 63, pid::panSpread, E::documented },
    { 64, pid::distortion, E::documented },
    { 66, pid::aenvAmount, E::documented },
    { 67, pid::aenvA, E::documented },
    { 68, pid::aenvD, E::documented },
    { 69, pid::aenvS, E::documented },
    { 70, pid::aenvR, E::documented },
    { 71, pid::aenvVelocity, E::documented },
    { 77, pid::lpfEnvAmt, E::documented },
    { 78, pid::fenvA, E::documented },
    { 79, pid::fenvD, E::documented },
    { 80, pid::fenvS, E::documented },
    { 81, pid::fenvR, E::documented },
    { 82, pid::hpfEnvAmt, E::documented },
    { 88, pid::lfoFreq, E::documented },
    { 89, pid::lfoInitialAmt, E::documented },
    { 90, pid::lfoShape, E::unverified },   // shape index order U-LFO-1
    { 91, pid::lfoSync, E::documented },
    { 93, pid::lfoDestFreq1, E::documented },
    { 94, pid::lfoDestFreq2, E::documented },
    { 95, pid::lfoDestPw12, E::documented },
    { 96, pid::lfoDestAmp, E::documented },
    { 97, pid::lfoDestLpf, E::documented },
    { 98, pid::lfoDestHpf, E::documented },
    { 109, pid::atAmount, E::documented },
    { 110, pid::atFreq1, E::documented },
    { 111, pid::atFreq2, E::documented },
    { 112, pid::atLpf, E::documented },
    { 113, pid::atHpf, E::documented },
    { 114, pid::atAmp, E::documented },
    { 115, pid::atLfoAmt, E::documented },
    { 119, pid::fxAType, E::unverified },   // receives 0-9 in manual order (REFERENCES #1); index order U-MIDI-1
    { 120, pid::fxAMix, E::documented },
    { 121, pid::fxAParam1, E::documented },
    { 122, pid::fxAParam2, E::documented },
    { 123, pid::fxASync, E::documented },
    { 127, pid::fxBType, E::unverified },   // receives 0-13 in manual order (REFERENCES #1); index order U-MIDI-1
    { 128, pid::fxBMix, E::documented },
    { 129, pid::fxBParam1, E::documented },
    { 130, pid::fxBParam2, E::documented },
    { 131, pid::fxBSync, E::documented },
    { 135, pid::fxOn, E::documented },
    { 143, pid::pmFenvAmt, E::documented },
    { 144, pid::pmOsc2Amt, E::documented },
    { 145, pid::pmDestFreq1, E::documented },
    { 146, pid::pmDestShape1, E::documented },
    { 147, pid::pmDestPw1, E::documented },
    { 148, pid::pmDestLpf, E::documented },
    { 149, pid::pmDestHpf, E::documented },
    { 156, pid::unisonOn, E::documented },
    { 157, pid::unisonMode, E::inferred },  // identity 0-6 (REFERENCES #8); hardware order U-MIDI-1
    { 158, pid::keyMode, E::inferred },     // identity 0-5, order INFERRED (U-MIDI-1, NOC-VOICE-004)
    { 160, pid::arpOn, E::documented },
    { 161, pid::arpMode, E::inferred },     // 0-4 = Up, Down, Up+Down, Random, Assign: manual order (OM p.41)
    { 162, pid::arpOctaves, E::inferred },  // 0-2 = 1-3 octaves (INFERRED)
    { 163, pid::clockValue, E::inferred },  // 0-9 = Half … 32nd: manual order (OM p.40)
    { 168, pid::seqOn, E::inferred },       // Seq On/Off read as the Play switch (#49, U-SEQ-5)
    { 1041, pid::velCurve, E::inferred },   // printed 0-3; accepts 0-7 (REFERENCES #11)
    { 1042, pid::atCurve, E::inferred },    // printed 0-3; accepts 0-7 (REFERENCES #5)
    { 1043, pid::stereoMono, E::unverified }, // identity 0 = Stereo, 1 = Mono; value order undocumented
};

/** Received and deliberately dropped (REFERENCES #6). Listed so a later row
    cannot map them by accident: the tests check they stay unmapped. */
inline constexpr int kIgnoredNrpns[] = { 1027, 1033 };

/** Sequence data over NRPN (OM p.80; MIDI_IMPLEMENTATION §6, #205). Numbers
    and printed ranges are DOCUMENTED: 169 Seq Length 0-63; 256-1023 in twelve
    blocks of 64 numbers, one number per step (steps 1-64): note 1 (256-319),
    velocity 1 (320-383), note 2 (384-447), ... velocity 6 (960-1023); notes
    12-108, velocities 0-127. What the values mean beyond that is INFERRED
    (U-SEQ-6): the sequencer's receiveLength / receiveStepData. */
inline constexpr int kSeqLengthNrpn = 169;
inline constexpr int kSeqStepFirstNrpn = 256;
inline constexpr int kSeqStepLastNrpn = 1023;

constexpr bool isSequenceDataNrpn (int number) noexcept
{
    return number == kSeqLengthNrpn || (number >= kSeqStepFirstNrpn && number <= kSeqStepLastNrpn);
}

/** BPM over NRPN (OM p.80; MIDI_IMPLEMENTATION §6, #193): number 167 and the
    printed range 30-250 are DOCUMENTED. Nocturne has no BPM parameter (the
    host tempo rules, docs/specs/CLOCK.md), so the value is no parameter
    change: ParamReceiver hands it to the caller like sequence data, and the
    processor uses it as the clock's tempo while the host reports none
    (INFERRED; see receivedBpm). The 14-bit value is the tempo itself, clamped
    to 30-250 like any NRPN value (INFERRED). */
inline constexpr int kBpmNrpn = 167;
inline constexpr int kMinBpm = 30, kMaxBpm = 250;

constexpr double receivedBpm (int value) noexcept
{
    return static_cast<double> (value < kMinBpm ? kMinBpm : value > kMaxBpm ? kMaxBpm : value);
}

/** Control NRPN 1088 Seq Play/Stop (OM p.81, DOCUMENTED: number, range 0-1,
    received and not saved with a program, only in the normal seq-jack mode).
    In the normal mode a footswitch on the seq jack starts and stops the
    sequencer (OM p.15), so 1088 is read as the Play switch (INFERRED, #205):
    Nocturne has no seq jack and acts as in the normal mode, and its Play
    switch is `seq_on`, so 1088 sets `seq_on` like 168 does (value clamped to
    0-1). Not a kNrpnMap row: that table is the program and global NRPNs as
    printed on p.78-80 (ParamReceiver::nrpnParam adds it). */
inline constexpr int kSeqPlayStopNrpn = 1088;

/** Seq Mode (170) and Seq Play Mode (171), 0-1 each (OM p.80): the manual
    prints only the names and ranges and describes no such modes anywhere, so
    Nocturne receives them and does nothing (UNVERIFIED, U-SEQ-5, #205). Listed
    so a later row cannot map them by accident. */
inline constexpr int kUnimplementedSeqNrpns[] = { 170, 171 };

/** NRPNs that carry data, not a parameter value: sequence data and BPM. */
constexpr bool isDataNrpn (int number) noexcept { return isSequenceDataNrpn (number) || number == kBpmNrpn; }

/** Performance controllers (OM p.74, MIDI_IMPLEMENTATION §3, #193): received,
    and not parameters. CC 7 volume is combined with Master Volume; CC 74
    brightness is added to the low-pass cutoff (both DOCUMENTED). How much is
    INFERRED: dsp::SynthEngine::setMidiVolume / setBrightness. */
inline constexpr int kVolumeCc = 7;
inline constexpr int kBrightnessCc = 74;

/** Where a step-data NRPN (256-1023) writes: step 0-63, note slot 0-5, note or velocity. */
struct SeqStepField
{
    int step = 0, slot = 0;
    bool velocity = false;
};

constexpr SeqStepField seqStepField (int number) noexcept
{
    const int i = number - kSeqStepFirstNrpn, block = i / 64;
    return { i % 64, block / 2, block % 2 != 0 };
}

/** Hands a received sequence-data NRPN to the sequencer (the processor and
    the soak rig both call this). `seq` takes receiveLength (value) and
    receiveStepData (step, slot, velocity, value); other numbers do nothing. */
template <typename Seq>
void applySequenceNrpn (Seq& seq, int number, int value) noexcept
{
    if (! isSequenceDataNrpn (number))
        return;
    if (number == kSeqLengthNrpn)
        seq.receiveLength (value);
    else
    {
        const auto f = seqStepField (number);
        seq.receiveStepData (f.step, f.slot, f.velocity, value);
    }
}

/** Hands a received data NRPN (isDataNrpn) on: BPM (167) to `bpm` (the
    processor's received tempo, receivedBpm), sequence data to `seq` as
    applySequenceNrpn. The processor and the soak rig both call this. */
template <typename Seq>
void applyDataNrpn (Seq& seq, double& bpm, int number, int value) noexcept
{
    if (number == kBpmNrpn)
        bpm = receivedBpm (value);
    else
        applySequenceNrpn (seq, number, value);
}

/** Index of a parameter ID in state::kParams, or -1. */
constexpr int paramIndex (const char* id) noexcept
{
    for (std::size_t i = 0; i < state::kParamCount; ++i)
        if (std::string_view (state::kParams[i].id) == id)
            return static_cast<int> (i);
    return -1;
}

namespace detail
{
/** CCs the processor or the NRPN parser own: never parameter rows. */
constexpr bool reservedCc (int cc) noexcept
{
    return cc == 1 || cc == 6 || cc == 38 || cc == 64 || (cc >= 96 && cc <= 101) || cc >= 120;
}

constexpr bool targetOk (const char* id) noexcept
{
    const int i = paramIndex (id);
    return i >= 0 && state::kParams[(std::size_t) i].automatable; // no program data or actions
}

constexpr bool ccMapIsValid() noexcept
{
    for (std::size_t a = 0; a < std::size (kCcMap); ++a)
    {
        const auto& m = kCcMap[a];
        if (! targetOk (m.paramId) || m.cc < 0 || m.cc > 127 || reservedCc (m.cc) || m.cc == kVolumeCc
            || m.cc == kBrightnessCc)
            return false; // the performance controllers are no parameter rows
        for (std::size_t b = a + 1; b < std::size (kCcMap); ++b)
            if (kCcMap[b].cc == m.cc)
                return false; // duplicate CC
    }
    return true;
}

constexpr bool nrpnMapIsValid() noexcept
{
    for (std::size_t a = 0; a < std::size (kNrpnMap); ++a)
    {
        const auto& m = kNrpnMap[a];
        if (! targetOk (m.paramId) || m.number < 0 || m.number >= 127 * 128 + 127) // 16383 = null
            return false;
        for (int ignored : kIgnoredNrpns)
            if (m.number == ignored)
                return false;
        if (isDataNrpn (m.number))
            return false; // sequence data or BPM, never a parameter row
        if (m.number == kSeqPlayStopNrpn)
            return false; // the control NRPN is added by ParamReceiver, not a row
        for (int unimplemented : kUnimplementedSeqNrpns)
            if (m.number == unimplemented)
                return false;
        for (std::size_t b = a + 1; b < std::size (kNrpnMap); ++b)
            if (kNrpnMap[b].number == m.number)
                return false; // duplicate NRPN
    }
    return true;
}
} // namespace detail
static_assert (detail::ccMapIsValid(), "CC rows: known automatable parameter, unreserved CC, not 7 / 74, no duplicates");
static_assert (detail::nrpnMapIsValid(), "NRPN rows: known automatable parameter, not ignored, null, sequence data, BPM, 1088 or 170 / 171, no duplicates");
static_assert (! isDataNrpn (kSeqPlayStopNrpn) && ! isDataNrpn (170) && ! isDataNrpn (171));
} // namespace nocturne::midi
