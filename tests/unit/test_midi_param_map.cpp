// Unit tests: received CC / NRPN parameter map and NRPN parser (NOC-MIDI-001, #57).
// The expected tables below are typed from docs/research/MIDI_IMPLEMENTATION.md
// (§4 CC map, §6-7 NRPN ranges) and the REFERENCES decisions, independently of
// src/midi/MidiParamMap.h, so a wrong or dropped row in the code fails here.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "midi/LiveParams.h"
#include "midi/MidiSettings.h"
#include "midi/ParamMailbox.h"
#include "midi/ParamReceiver.h"

using namespace nocturne;
using midi::ParamChange;
using midi::ParamReceiver;
using midi::isSequenceDataNrpn;
using midi::seqStepField;

namespace
{
int idx (const char* id)
{
    const auto i = state::indexOf (id);
    REQUIRE (i.has_value());
    return static_cast<int> (*i);
}

/** Feeds controller messages; keeps a value table like the plug-in's parameters. */
struct Rig
{
    ParamReceiver rx;
    std::map<int, float> values; // parameter index -> last value written
    std::vector<ParamChange> changes;
    std::vector<std::pair<int, int>> sequenceData; // (number, value) handed to the sequencer

    float current (int i) const
    {
        const auto it = values.find (i);
        return it != values.end() ? it->second : state::defaultValue ((std::size_t) i);
    }

    bool cc (int number, int value, int channel = 1)
    {
        ParamChange c;
        const bool hit = rx.controller (
            channel, number, value, [this] (int i) { return current (i); }, c,
            [this] (int n, int v) noexcept { sequenceData.emplace_back (n, v); });
        if (hit)
        {
            values[c.index] = c.value;
            changes.push_back (c);
        }
        return hit;
    }

    /** The full documented sequence: 99, 98, 6, 38. Returns the value applied, or -1. */
    float nrpn (int number, int value, int channel = 1)
    {
        const auto before = changes.size();
        cc (99, number >> 7, channel);
        cc (98, number & 127, channel);
        cc (6, value >> 7, channel);
        cc (38, value & 127, channel);
        return changes.size() > before ? changes.back().value : -1.0f;
    }

    int lastParam() const { return changes.empty() ? -1 : changes.back().index; }
};

struct CcRow
{
    int cc;
    const char* id;
    int max; // parameter range is 0..max
};

// OM p.76 (MIDI_IMPLEMENTATION §4): every parameter CC Nocturne has a parameter for.
const CcRow kExpectedCc[] = {
    { 5, pid::glideMode, 3 },     { 8, pid::subLevel, 127 },     { 9, pid::distortion, 127 },
    { 40, pid::aenvAmount, 127 }, { 41, pid::aenvVelocity, 1 },  { 43, pid::aenvA, 127 },
    { 44, pid::aenvD, 127 },      { 45, pid::aenvS, 127 },       { 46, pid::aenvR, 127 },
    { 47, pid::lpfEnvAmt, 254 },  { 50, pid::fenvA, 127 },       { 51, pid::fenvD, 127 },
    { 52, pid::fenvS, 127 },      { 53, pid::fenvR, 127 },       { 54, pid::hpfEnvAmt, 254 },
    { 58, pid::arpOn, 1 },        { 59, pid::arpMode, 4 },       { 60, pid::arpOctaves, 2 },
    { 62, pid::clockValue, 9 },
    { 65, pid::glideOn, 1 },      { 67, pid::osc1Freq, 60 },     { 69, pid::osc1Level, 127 },
    { 70, pid::osc1Shape, 254 },  { 71, pid::osc1Pw, 255 },      { 75, pid::osc2Freq, 60 },
    { 76, pid::osc2Fine, 254 },   { 77, pid::osc2Level, 127 },   { 78, pid::osc2Shape, 254 },
    { 79, pid::osc2Pw, 255 },     { 102, pid::lpfCutoff, 164 },  { 103, pid::lpfRes, 255 },
    { 104, pid::lpfKeyTrack, 2 }, { 105, pid::lpfVelocity, 1 },  { 106, pid::hpfCutoff, 164 },
    { 107, pid::hpfRes, 255 },    { 108, pid::hpfKeyTrack, 2 },  { 109, pid::hpfVelocity, 1 },
};

struct NrpnRow
{
    int number;
    const char* id;
    int max;        // receive range 0..max (parameter range)
    int printedMax; // OM p.78-80 as printed
    int min = 0;    // receive range min..max: 0 except BPM (30-250)
};

// OM p.79-80 program NRPNs and p.78 globals, with the REFERENCES decisions:
// 31 printed 0-24 clamps to 12 (#3); 119 / 127 receive 0-9 / 0-13 (#1);
// 157 identity 0-6 (#8); 1041 / 1042 accept 0-7 (#11, #5).
const NrpnRow kExpectedNrpn[] = {
    { 0, pid::osc1Freq, 60, 60 },        { 1, pid::osc1Sync, 1, 1 },          { 2, pid::osc1Level, 127, 127 },
    { 3, pid::osc1Shape, 254, 254 },     { 4, pid::osc1Pw, 255, 255 },        { 5, pid::osc2Freq, 60, 60 },
    { 6, pid::osc2Fine, 254, 254 },      { 7, pid::osc2Level, 127, 127 },     { 8, pid::osc2Shape, 254, 254 },
    { 9, pid::osc2Pw, 255, 255 },        { 10, pid::osc2LowFreq, 1, 1 },      { 11, pid::osc2Keyboard, 1, 1 },
    { 27, pid::subLevel, 127, 127 },     { 28, pid::glideMode, 3, 3 },        { 29, pid::glideOn, 1, 1 },
    { 30, pid::glideRate, 127, 127 },    { 31, pid::pbendRange, 12, 24 },     { 32, pid::noiseLevel, 127, 127 },
    { 33, pid::slop, 127, 127 },         { 45, pid::lpfCutoff, 164, 164 },    { 46, pid::lpfRes, 255, 255 },
    { 47, pid::lpfKeyTrack, 2, 2 },      { 48, pid::lpfVelocity, 1, 1 },      { 49, pid::hpfCutoff, 164, 164 },
    { 50, pid::hpfRes, 255, 255 },       { 51, pid::hpfKeyTrack, 2, 2 },      { 52, pid::hpfVelocity, 1, 1 },
    { 63, pid::panSpread, 127, 127 },    { 64, pid::distortion, 127, 127 },   { 66, pid::aenvAmount, 127, 127 },
    { 67, pid::aenvA, 127, 127 },        { 68, pid::aenvD, 127, 127 },        { 69, pid::aenvS, 127, 127 },
    { 70, pid::aenvR, 127, 127 },        { 71, pid::aenvVelocity, 1, 1 },     { 77, pid::lpfEnvAmt, 254, 254 },
    { 78, pid::fenvA, 127, 127 },        { 79, pid::fenvD, 127, 127 },        { 80, pid::fenvS, 127, 127 },
    { 81, pid::fenvR, 127, 127 },        { 82, pid::hpfEnvAmt, 254, 254 },    { 88, pid::lfoFreq, 254, 254 },
    { 89, pid::lfoInitialAmt, 255, 255 }, { 90, pid::lfoShape, 4, 4 },        { 91, pid::lfoSync, 1, 1 },
    { 93, pid::lfoDestFreq1, 1, 1 },     { 94, pid::lfoDestFreq2, 1, 1 },     { 95, pid::lfoDestPw12, 1, 1 },
    { 96, pid::lfoDestAmp, 1, 1 },       { 97, pid::lfoDestLpf, 1, 1 },       { 98, pid::lfoDestHpf, 1, 1 },
    { 109, pid::atAmount, 254, 254 },    { 110, pid::atFreq1, 1, 1 },         { 111, pid::atFreq2, 1, 1 },
    { 112, pid::atLpf, 1, 1 },           { 113, pid::atHpf, 1, 1 },           { 114, pid::atAmp, 1, 1 },
    { 115, pid::atLfoAmt, 1, 1 },        { 119, pid::fxAType, 9, 5 },         { 120, pid::fxAMix, 127, 127 },
    { 121, pid::fxAParam1, 255, 255 },   { 122, pid::fxAParam2, 127, 127 },   { 123, pid::fxASync, 1, 1 },
    { 127, pid::fxBType, 13, 9 },        { 128, pid::fxBMix, 127, 127 },      { 129, pid::fxBParam1, 255, 255 },
    { 130, pid::fxBParam2, 127, 127 },   { 131, pid::fxBSync, 1, 1 },         { 135, pid::fxOn, 1, 1 },
    { 143, pid::pmFenvAmt, 254, 254 },   { 144, pid::pmOsc2Amt, 254, 254 },   { 145, pid::pmDestFreq1, 1, 1 },
    { 146, pid::pmDestShape1, 1, 1 },    { 147, pid::pmDestPw1, 1, 1 },       { 148, pid::pmDestLpf, 1, 1 },
    { 149, pid::pmDestHpf, 1, 1 },       { 156, pid::unisonOn, 1, 1 },        { 157, pid::unisonMode, 6, 6 },
    { 158, pid::keyMode, 5, 5 },         { 1041, pid::velCurve, 7, 3 },       { 1042, pid::atCurve, 7, 3 },
    { 1043, pid::stereoMono, 1, 1 },
    // Arpeggiator (#48, OM p.80)
    { 160, pid::arpOn, 1, 1 },           { 161, pid::arpMode, 4, 4 },         { 162, pid::arpOctaves, 2, 2 },
    { 163, pid::clockValue, 9, 9 },
    // BPM (#202 item 2, OM p.80): printed 30-250, the tempo itself
    { 167, pid::bpm, 250, 250, 30 },
    // Sequencer Play (#49, OM p.80)
    { 168, pid::seqOn, 1, 1 },
};
} // namespace

TEST_CASE ("MIDI map: the code tables match the documented tables exactly", "[midi][map]")
{
    // Same rows, both ways: nothing dropped, nothing extra.
    REQUIRE (std::size (midi::kCcMap) == std::size (kExpectedCc));
    REQUIRE (std::size (midi::kNrpnMap) == std::size (kExpectedNrpn));
    ParamReceiver rx;
    for (const auto& row : kExpectedCc)
    {
        INFO ("CC " << row.cc);
        CHECK (rx.ccParam (row.cc) == idx (row.id));
        CHECK (state::kParams[(size_t) idx (row.id)].max == (float) row.max);
    }
    for (const auto& row : kExpectedNrpn)
    {
        INFO ("NRPN " << row.number);
        CHECK (rx.nrpnParam (row.number) == idx (row.id));
        CHECK (state::kParams[(size_t) idx (row.id)].max == (float) row.max);
        CHECK (state::kParams[(size_t) idx (row.id)].min == (float) row.min);
    }
}

TEST_CASE ("MIDI map: every mapped CC, value in -> parameter value", "[midi][cc]")
{
    for (const auto& row : kExpectedCc)
    {
        INFO ("CC " << row.cc << " -> " << row.id);
        const int p = idx (row.id);
        Rig r;
        REQUIRE (r.cc (row.cc, 0));
        CHECK (r.lastParam() == p);
        CHECK (r.values[p] == 0.0f);
        REQUIRE (r.cc (row.cc, 127));
        CHECK (r.values[p] == (float) row.max); // full range reached
        // Monotonic, whole steps, and every value of a small range reachable.
        std::set<float> seen;
        float prev = -1.0f;
        for (int v = 0; v < 128; ++v)
        {
            REQUIRE (r.cc (row.cc, v));
            const float x = r.values[p];
            CHECK (x >= prev);
            CHECK (x == (float) (int) x);
            prev = x;
            seen.insert (x);
        }
        if (row.max < 128)
            CHECK (seen.size() == (std::size_t) row.max + 1);
    }
}

TEST_CASE ("MIDI map: CC value bins, worked by hand", "[midi][cc]")
{
    // Expected values worked out by hand from the rule in the docs, not from
    // the code: continuous = round (v * max / 127); toggles, choices and
    // stepped parameters with n values = 128 / n equal bins.
    struct Case
    {
        int cc, in;
        float out;
    };
    const Case cases[] = {
        // Glide on (toggle): 0-63 off, 64-127 on.
        { 65, 0, 0 }, { 65, 63, 0 }, { 65, 64, 1 }, { 65, 127, 1 },
        // Glide mode (4 choices): 32 values each.
        { 5, 0, 0 }, { 5, 31, 0 }, { 5, 32, 1 }, { 5, 63, 1 }, { 5, 64, 2 }, { 5, 95, 2 }, { 5, 96, 3 }, { 5, 127, 3 },
        // LPF key amount (3 choices): 0-42, 43-85, 86-127.
        { 104, 42, 0 }, { 104, 43, 1 }, { 104, 85, 1 }, { 104, 86, 2 }, { 104, 127, 2 },
        // Osc 1 freq (61 steps): 0-2 -> 0, 3 -> 1, 64 -> 30, 125 -> 59, 126-127 -> 60.
        { 67, 2, 0 }, { 67, 3, 1 }, { 67, 64, 30 }, { 67, 125, 59 }, { 67, 126, 60 }, { 67, 127, 60 },
        // Continuous 0-127: identity.
        { 43, 0, 0 }, { 43, 1, 1 }, { 43, 64, 64 }, { 43, 127, 127 },
        // Continuous 0-164: 1 -> 1.29 -> 1, 64 -> 82.6 -> 83, 126 -> 162.7 -> 163.
        { 102, 1, 1 }, { 102, 12, 15 }, { 102, 64, 83 }, { 102, 126, 163 }, { 102, 127, 164 }, // 12 -> 15.496 -> 15
        // Continuous 0-255: 1 -> 2.0 -> 2, 64 -> 128.5 -> 129, 126 -> 253.0 -> 253.
        { 71, 1, 2 }, { 71, 63, 126 }, { 71, 64, 129 }, { 71, 126, 253 }, { 71, 127, 255 }, // 63 -> 126.496 -> 126
        // Continuous 0-254: exactly 2v.
        { 70, 1, 2 }, { 70, 64, 128 }, { 70, 127, 254 },
    };
    for (const auto& c : cases)
    {
        INFO ("CC " << c.cc << " value " << c.in);
        Rig r;
        REQUIRE (r.cc (c.cc, c.in));
        CHECK (r.changes.back().value == c.out);
    }
    // Out-of-range data bytes are clamped (not possible on the wire; defensive).
    Rig r;
    r.cc (69, 300);
    CHECK (r.values[idx (pid::osc1Level)] == 127.0f);
}

TEST_CASE ("MIDI map: unmapped and handled-elsewhere CCs change no parameter", "[midi][cc]")
{
    std::set<int> mapped;
    for (const auto& row : kExpectedCc)
        mapped.insert (row.cc);
    Rig r;
    for (int cc = 0; cc < 128; ++cc)
        if (! mapped.count (cc))
        {
            INFO ("CC " << cc);
            CHECK_FALSE (r.cc (cc, 64));
        }
    CHECK (r.changes.empty());
}

TEST_CASE ("MIDI map: every mapped NRPN, boundaries and clamp", "[midi][nrpn]")
{
    for (const auto& row : kExpectedNrpn)
    {
        INFO ("NRPN " << row.number << " -> " << row.id);
        const int p = idx (row.id);
        Rig r;
        // Below the receive range: clamped to its bottom (only BPM has one above 0).
        CHECK (r.nrpn (row.number, 0) == (float) row.min);
        CHECK (r.lastParam() == p);
        CHECK (r.nrpn (row.number, 1) == (float) std::max (1, row.min));
        CHECK (r.nrpn (row.number, row.min) == (float) row.min);
        if (row.min > 0)
        {
            CHECK (r.nrpn (row.number, row.min - 1) == (float) row.min);
            CHECK (r.nrpn (row.number, row.min + 1) == (float) (row.min + 1));
        }
        CHECK (r.nrpn (row.number, row.max) == (float) row.max);
        if (row.max > 1)
            CHECK (r.nrpn (row.number, row.max - 1) == (float) (row.max - 1));
        // Above the receive range: clamped to its top (INFERRED; REFERENCES #3 for NRPN 31).
        CHECK (r.nrpn (row.number, row.max + 1) == (float) row.max);
        // The printed top: received as is, or clamped where the receive range is narrower.
        CHECK (r.nrpn (row.number, row.printedMax) == (float) std::min (row.printedMax, row.max));
        CHECK (r.nrpn (row.number, 16383) == (float) row.max);
        CHECK (r.values[p] == (float) row.max);
    }
}

TEST_CASE ("MIDI map: REFERENCES decisions on contradictory NRPN ranges", "[midi][nrpn]")
{
    Rig r;
    // #3: pitch-bend range printed 0-24; 13-24 clamp to 12.
    for (int v = 13; v <= 24; ++v)
        CHECK (r.nrpn (31, v) == 12.0f);
    CHECK (r.nrpn (31, 7) == 7.0f);
    // #1: FX select over the full manual lists, above the printed 5 / 9.
    for (int v = 0; v <= 9; ++v)
        CHECK (r.nrpn (119, v) == (float) v);
    for (int v = 0; v <= 13; ++v)
        CHECK (r.nrpn (127, v) == (float) v);
    // #8: unison mode by identity, 6 = Chord.
    for (int v = 0; v <= 6; ++v)
        CHECK (r.nrpn (157, v) == (float) v);
    // #11 / #5: curves accept 0-7, above the printed 0-3.
    for (int v = 0; v <= 7; ++v)
    {
        CHECK (r.nrpn (1041, v) == (float) v);
        CHECK (r.nrpn (1042, v) == (float) v);
    }
    // #6: MIDI Clock and MIDI Out are ignored, whatever the value.
    const auto before = r.changes.size();
    for (int n : { 1027, 1033 })
        for (int v : { 0, 1, 3, 4, 127 })
            CHECK (r.nrpn (n, v) == -1.0f);
    CHECK (r.changes.size() == before);
    ParamReceiver rx;
    CHECK (rx.nrpnParam (1027) == -1);
    CHECK (rx.nrpnParam (1033) == -1);
}

TEST_CASE ("MIDI map: unmapped NRPNs change nothing", "[midi][nrpn]")
{
    std::set<int> mapped;
    for (const auto& row : kExpectedNrpn)
        mapped.insert (row.number);
    Rig r;
    for (int n = 0; n < 1100; ++n)
        if (! mapped.count (n) && n != midi::kSeqPlayStopNrpn) // 1088 below (#205)
        {
            INFO ("NRPN " << n);
            CHECK (r.nrpn (n, 1) == -1.0f);
        }
    CHECK (r.nrpn (16383, 1) == -1.0f);
    CHECK (r.changes.empty());
    // Of them, only 169 and 256-1023 (#205) reach the data callback (167 BPM is
    // a parameter since #202).
    std::set<int> seq;
    for (auto [n, v] : r.sequenceData)
    {
        CHECK (v == 1);
        seq.insert (n);
    }
    CHECK (seq.size() == 1 + 768);
    CHECK (*seq.begin() == 169);
    CHECK (*seq.upper_bound (169) == 256);
    CHECK (*seq.rbegin() == 1023);
}

TEST_CASE ("NRPN 1088 Seq Play/Stop sets Play; 170 / 171 Seq Mode / Play Mode change nothing (#205)", "[midi][nrpn][seq]")
{
    // 1088 (OM p.81, a control NRPN): 0 = stop, 1 = play, larger values clamp
    // to 1, as every NRPN value clamps to its parameter's range (INFERRED).
    CHECK (midi::kSeqPlayStopNrpn == 1088);
    Rig r;
    CHECK (r.nrpn (1088, 1) == 1.0f);
    CHECK (r.lastParam() == idx (pid::seqOn));
    CHECK (r.nrpn (1088, 0) == 0.0f);
    CHECK (r.nrpn (1088, 16383) == 1.0f);
    CHECK (r.rx.nrpnParam (1088) == idx (pid::seqOn));
    // CC 96 / 97 step it like any parameter NRPN (from the value played now).
    CHECK (r.cc (97, 0));
    CHECK (r.changes.back().value == 0.0f);
    CHECK (r.cc (96, 0));
    CHECK (r.changes.back().value == 1.0f);
    // Not a row of the printed program / global table.
    for (const auto& row : midi::kNrpnMap)
        CHECK (row.number != 1088);
    // 170 / 171: no parameter, no data, at any value, and they leave the
    // selection usable (running data entry on them still does nothing).
    Rig q;
    for (int n : { 170, 171 })
        for (int v : { 0, 1, 2, 127, 16383 })
        {
            INFO ("NRPN " << n << " = " << v);
            CHECK (q.nrpn (n, v) == -1.0f);
            CHECK_FALSE (q.cc (96, 0));
            CHECK_FALSE (q.cc (97, 0));
            CHECK_FALSE (q.cc (38, 1));
            CHECK (q.rx.nrpnParam (n) == -1);
        }
    CHECK (q.changes.empty());
    CHECK (q.sequenceData.empty());
    for (int n : midi::kUnimplementedSeqNrpns)
        CHECK ((n == 170 || n == 171));
}

TEST_CASE ("NRPN parser: sequence data goes to the sequencer, whole 14-bit values, no stepping (#205)", "[midi][nrpn][seq]")
{
    Rig r;
    for (int n : { 168, 170, 171, 236, 255, 1024, 1088 })
    {
        INFO ("NRPN " << n);
        r.nrpn (n, 1);
        CHECK (r.sequenceData.empty());
    }
    r.nrpn (169, 63);
    r.nrpn (256, 60);
    r.nrpn (1023, 16383); // unclamped here: the sequencer clamps
    REQUIRE (r.sequenceData.size() == 3);
    CHECK (r.sequenceData[0] == std::pair { 169, 63 });
    CHECK (r.sequenceData[1] == std::pair { 256, 60 });
    CHECK (r.sequenceData[2] == std::pair { 1023, 16383 });
    CHECK (r.changes.size() == 2); // only NRPN 168 and 1088 (Play, #205) are a parameter
    for (const auto& c : r.changes)
        CHECK (c.index == idx (pid::seqOn));
    // CC 6 alone applies nothing; running data entry repeats; 96 / 97 do not step sequence data.
    r.sequenceData.clear();
    r.cc (99, 2);
    r.cc (98, 0); // 256
    r.cc (6, 0);
    CHECK (r.sequenceData.empty());
    r.cc (38, 64);
    r.cc (38, 65);
    r.cc (96, 0);
    r.cc (97, 0);
    REQUIRE (r.sequenceData.size() == 2);
    CHECK (r.sequenceData[1] == std::pair { 256, 65 });
    // Off or CC-only receive drops it, like any NRPN.
    r.sequenceData.clear();
    r.rx.setMode (ParamReceiver::Mode::cc);
    r.nrpn (256, 60);
    CHECK (r.sequenceData.empty());
}

TEST_CASE ("Sequence NRPN dispatch: only 169 and 256-1023 reach the sequencer, at both ends (#205)", "[midi][nrpn][seq]")
{
    struct FakeSeq
    {
        std::vector<int> lengths;
        std::vector<std::array<int, 4>> steps; // step, slot, velocity, value
        void receiveLength (int v) { lengths.push_back (v); }
        void receiveStepData (int step, int slot, bool velocity, int v) { steps.push_back ({ step, slot, velocity ? 1 : 0, v }); }
    } seq;
    for (int n : { 168, 170, 255, 1024, 1088, 0, 16383 })
        midi::applySequenceNrpn (seq, n, 7);
    CHECK (seq.lengths.empty());
    CHECK (seq.steps.empty());
    midi::applySequenceNrpn (seq, 169, 5);
    midi::applySequenceNrpn (seq, 256, 60);  // step 1, note 1
    midi::applySequenceNrpn (seq, 1023, 99); // step 64, velocity 6
    REQUIRE (seq.lengths == std::vector<int> { 5 });
    REQUIRE (seq.steps.size() == 2);
    CHECK (seq.steps[0] == std::array<int, 4> { 0, 0, 0, 60 });
    CHECK (seq.steps[1] == std::array<int, 4> { 63, 5, 1, 99 });
}

TEST_CASE ("Sequence NRPN numbers decode as the printed table (#205)", "[midi][nrpn][seq]")
{
    // OM p.80: note 1 of steps 1-64 at 256-319, velocity 1 at 320-383, ...,
    // note 6 at 896-959, velocity 6 at 960-1023.
    struct Row
    {
        int first, slot;
        bool velocity;
    };
    const Row rows[] = { { 256, 0, false }, { 320, 0, true },  { 384, 1, false }, { 448, 1, true },
                         { 512, 2, false }, { 576, 2, true },  { 640, 3, false }, { 704, 3, true },
                         { 768, 4, false }, { 832, 4, true },  { 896, 5, false }, { 960, 5, true } };
    for (const auto& row : rows)
        for (int step = 0; step < 64; ++step)
        {
            const auto f = seqStepField (row.first + step);
            INFO ("NRPN " << row.first + step);
            CHECK (f.step == step);
            CHECK (f.slot == row.slot);
            CHECK (f.velocity == row.velocity);
        }
    CHECK_FALSE (isSequenceDataNrpn (168));
    CHECK (isSequenceDataNrpn (169));
    CHECK_FALSE (isSequenceDataNrpn (170));
    CHECK_FALSE (isSequenceDataNrpn (255));
    CHECK (isSequenceDataNrpn (256));
    CHECK (isSequenceDataNrpn (1023));
    CHECK_FALSE (isSequenceDataNrpn (1024));
}

TEST_CASE ("NRPN 167 is the bpm parameter: whole 14-bit value, clamped to 30-250, stepped by CC 96 / 97 (#202)", "[midi][nrpn][bpm]")
{
    // #193 handed 167 to a data callback; since #202 it is a parameter row, so
    // it reaches no data callback, is clamped like any NRPN, Param Rcv gates it
    // and CC 96 / 97 step it.
    CHECK (midi::kBpmNrpn == 167); // OM p.80 (DOCUMENTED)
    CHECK_FALSE (midi::isDataNrpn (167));
    CHECK_FALSE (midi::isSequenceDataNrpn (167));
    CHECK (midi::isDataNrpn (169));
    CHECK (midi::isDataNrpn (256));
    Rig r;
    const int p = idx (pid::bpm);
    CHECK (r.rx.nrpnParam (167) == p);
    CHECK (r.nrpn (167, 97) == 97.0f);
    CHECK (r.lastParam() == p);
    const std::pair<int, float> cases[] = { { 0, 30.0f },     { 29, 30.0f },   { 30, 30.0f },
                                            { 31, 31.0f },    { 249, 249.0f }, { 250, 250.0f },
                                            { 251, 250.0f },  { 1 * 128 + 2, 130.0f }, { 16383, 250.0f } };
    for (auto [in, out] : cases)
    {
        INFO ("value " << in);
        CHECK (r.nrpn (167, in) == out);
    }
    CHECK (r.sequenceData.empty());
    // CC 96 / 97 step it by one BPM, clamped.
    r.nrpn (167, 120);
    REQUIRE (r.cc (96, 0));
    CHECK (r.values[p] == 121.0f);
    REQUIRE (r.cc (97, 0));
    REQUIRE (r.cc (97, 0));
    CHECK (r.values[p] == 119.0f);
    r.nrpn (167, 250);
    REQUIRE (r.cc (96, 0));
    CHECK (r.values[p] == 250.0f);
    // CC-only receive drops it, like any NRPN; CC 3 (BPM in the CC table) is no row.
    const auto changes = r.changes.size();
    r.rx.setMode (ParamReceiver::Mode::cc);
    CHECK (r.nrpn (167, 100) == -1.0f);
    CHECK (r.rx.ccParam (3) == -1);
    r.rx.setMode (ParamReceiver::Mode::all);
    CHECK_FALSE (r.cc (3, 100));
    CHECK (r.changes.size() == changes);
}

TEST_CASE ("Data NRPNs: only sequence data reaches the sequencer (#205; BPM left in #202)", "[midi][nrpn][seq]")
{
    struct FakeSeq
    {
        int calls = 0;
        void receiveLength (int) { ++calls; }
        void receiveStepData (int, int, bool, int) { ++calls; }
    } seq;
    midi::applyDataNrpn (seq, 167, 97); // not data: nothing
    CHECK (seq.calls == 0);
    midi::applyDataNrpn (seq, 169, 3);
    midi::applyDataNrpn (seq, 168, 3); // a parameter: nothing
    midi::applyDataNrpn (seq, 300, 60);
    CHECK (seq.calls == 2);
}

TEST_CASE ("CC 7 and CC 74 are no parameter rows (performance controllers, #193)", "[midi][cc]")
{
    ParamReceiver rx;
    CHECK (rx.ccParam (midi::kVolumeCc) == -1);
    CHECK (rx.ccParam (midi::kBrightnessCc) == -1);
    CHECK (midi::kVolumeCc == 7);
    CHECK (midi::kBrightnessCc == 74);
}

TEST_CASE ("NRPN parser: 14-bit assembly, MSB first", "[midi][nrpn]")
{
    Rig r;
    const int cut = idx (pid::lpfRes);
    // 200 = MSB 1, LSB 72.
    r.cc (99, 0);
    r.cc (98, 46);
    r.cc (6, 1);
    CHECK (r.changes.empty()); // CC 6 alone applies nothing
    r.cc (38, 72);
    REQUIRE (r.changes.size() == 1);
    CHECK (r.values[cut] == 200.0f);
    // Swapped MSB/LSB bytes give a different number: 72 * 128 + 1 clamps to 255.
    r.cc (6, 72);
    r.cc (38, 1);
    CHECK (r.values[cut] == 255.0f);
    // A second NRPN with MSB 8 (1041 = 8 * 128 + 17).
    CHECK (r.nrpn (1041, 5) == 5.0f);
    CHECK (r.lastParam() == idx (pid::velCurve));
    // MSB 4 + LSB 17 is 529 (unmapped), not 1041.
    CHECK (r.nrpn (529, 5) == -1.0f);
}

TEST_CASE ("NRPN parser: remembered number, running data entry, increment / decrement", "[midi][nrpn]")
{
    Rig r;
    const int fx = idx (pid::fxAMix);
    REQUIRE (r.nrpn (120, 10) == 10.0f);
    // Remembered number: more data entry keeps editing NRPN 120.
    r.cc (6, 0);
    r.cc (38, 20);
    CHECK (r.values[fx] == 20.0f);
    r.cc (38, 21); // LSB alone reuses the latched MSB (0)
    CHECK (r.values[fx] == 21.0f);
    // CC 96 / 97 step from the present value; the data byte is ignored.
    r.cc (96, 0);
    CHECK (r.values[fx] == 22.0f);
    r.cc (96, 127);
    CHECK (r.values[fx] == 23.0f);
    r.cc (97, 5);
    CHECK (r.values[fx] == 22.0f);
    // Steps clamp at the range ends.
    r.nrpn (120, 127);
    r.cc (96, 1);
    CHECK (r.values[fx] == 127.0f);
    r.nrpn (120, 0);
    r.cc (97, 1);
    CHECK (r.values[fx] == 0.0f);
    // A running CC 98 keeps the MSB: 99=0 once, then 98 alone selects 121.
    r.cc (98, 121);
    r.cc (6, 1);
    r.cc (38, 0);
    CHECK (r.lastParam() == idx (pid::fxAParam1));
    CHECK (r.values[idx (pid::fxAParam1)] == 128.0f);
    // Selecting a new number resets the value MSB: a lone CC 38 is 7-bit.
    r.cc (98, 120);
    r.cc (38, 9);
    CHECK (r.values[fx] == 9.0f);
}

TEST_CASE ("NRPN parser: partial and garbage sequences change nothing", "[midi][nrpn]")
{
    Rig r;
    // Data entry with nothing selected.
    r.cc (6, 0);
    r.cc (38, 5);
    r.cc (96, 0);
    r.cc (97, 0);
    CHECK (r.changes.empty());
    // CC 98 before any CC 99.
    r.cc (98, 45);
    r.cc (6, 0);
    r.cc (38, 5);
    CHECK (r.changes.empty());
    // CC 99 without CC 98: number incomplete.
    r.cc (99, 0);
    r.cc (6, 0);
    r.cc (38, 5);
    CHECK (r.changes.empty());
    // Null NRPN 127/127 deselects.
    REQUIRE (r.nrpn (45, 10) == 10.0f);
    CHECK (r.rx.nrpnSelected (1));
    r.cc (99, 127);
    r.cc (98, 127);
    CHECK_FALSE (r.rx.nrpnSelected (1)); // null number: nothing selected
    r.cc (98, 45);                        // and a running CC 98 does not revive it
    CHECK_FALSE (r.rx.nrpnSelected (1));
    r.cc (6, 0);
    r.cc (38, 99);
    r.cc (96, 0);
    CHECK (r.values[idx (pid::lpfCutoff)] == 10.0f);
    CHECK (r.changes.size() == 1);
    // A new CC 99 needs its CC 98 again.
    REQUIRE (r.nrpn (45, 11) == 11.0f);
    r.cc (99, 0);
    r.cc (38, 12);
    CHECK (r.values[idx (pid::lpfCutoff)] == 11.0f);
    // RPN selection takes over data entry; RPN reset 127/127 leaves nothing selected.
    REQUIRE (r.nrpn (45, 13) == 13.0f);
    r.cc (101, 0);
    r.cc (100, 0); // RPN 0 (pitch-bend sensitivity elsewhere): not implemented
    r.cc (6, 0);
    r.cc (38, 50);
    CHECK (r.values[idx (pid::lpfCutoff)] == 13.0f);
    r.cc (101, 127);
    r.cc (100, 127);
    r.cc (38, 51);
    CHECK (r.values[idx (pid::lpfCutoff)] == 13.0f);
    // Reset (CC 121 in the plug-in) clears the selection.
    REQUIRE (r.nrpn (45, 14) == 14.0f);
    r.rx.resetChannel (1);
    r.cc (38, 60);
    CHECK (r.values[idx (pid::lpfCutoff)] == 14.0f);
    // Invalid channel and controller numbers.
    ParamChange c;
    auto zero = [] (int) { return 0.0f; };
    CHECK_FALSE (r.rx.controller (0, 69, 10, zero, c));
    CHECK_FALSE (r.rx.controller (17, 69, 10, zero, c));
    CHECK_FALSE (r.rx.controller (1, 128, 10, zero, c));
    CHECK_FALSE (r.rx.controller (1, -1, 10, zero, c));
}

TEST_CASE ("NRPN parser: each channel keeps its own selection", "[midi][nrpn]")
{
    Rig r;
    // Number selected on channel 1, data sent on channel 2: nothing.
    r.cc (99, 0, 1);
    r.cc (98, 45, 1);
    r.cc (6, 0, 2);
    r.cc (38, 50, 2);
    CHECK (r.changes.empty());
    // Data on channel 1 still reaches NRPN 45.
    r.cc (6, 0, 1);
    r.cc (38, 50, 1);
    CHECK (r.values[idx (pid::lpfCutoff)] == 50.0f);
    // Channel 2 selects its own number without disturbing channel 1.
    r.nrpn (46, 70, 2);
    r.cc (38, 51, 1);
    CHECK (r.values[idx (pid::lpfCutoff)] == 51.0f);
    CHECK (r.values[idx (pid::lpfRes)] == 70.0f);
    // Reset of channel 2 leaves channel 1 selected.
    r.rx.resetChannel (2);
    r.cc (38, 52, 1);
    CHECK (r.values[idx (pid::lpfCutoff)] == 52.0f);
    // Plain CCs are received on every channel (receive channel All).
    for (int ch = 1; ch <= 16; ++ch)
    {
        REQUIRE (r.cc (69, ch, ch));
        CHECK (r.values[idx (pid::osc1Level)] == (float) ch);
    }
}

TEST_CASE ("NRPN parser: receive channel and Param Rcv mode", "[midi][nrpn]")
{
    Rig r;
    r.rx.setReceiveChannel (3);
    CHECK_FALSE (r.cc (69, 10, 1));
    CHECK (r.nrpn (2, 10, 4) == -1.0f);
    CHECK (r.cc (69, 10, 3));
    CHECK (r.nrpn (2, 11, 3) == 11.0f);
    r.rx.setReceiveChannel (0);

    r.rx.setMode (ParamReceiver::Mode::off);
    CHECK_FALSE (r.cc (69, 12));
    CHECK (r.nrpn (2, 12) == -1.0f);

    r.rx.setMode (ParamReceiver::Mode::cc);
    CHECK (r.cc (69, 13));
    CHECK (r.nrpn (2, 14) == -1.0f);
    r.rx.setMode (ParamReceiver::Mode::all);
    REQUIRE (r.nrpn (2, 20) == 20.0f); // NRPN 2 selected ...
    r.rx.setMode (ParamReceiver::Mode::cc);
    r.cc (38, 21); // ... but data entry is NRPN receive: off in CC mode
    r.cc (96, 0);
    CHECK (r.values[idx (pid::osc1Level)] == 20.0f);

    r.rx.setMode (ParamReceiver::Mode::nrpn);
    CHECK_FALSE (r.cc (69, 15));
    CHECK (r.nrpn (2, 16) == 16.0f);

    r.rx.setMode (ParamReceiver::Mode::all);
    CHECK (r.cc (69, 17));
    CHECK (r.nrpn (2, 18) == 18.0f);
}

TEST_CASE ("Parameter mailbox: newest value per parameter, taken once", "[midi][mailbox]")
{
    midi::ParamMailbox<4> box;
    CHECK_FALSE (box.isPending (1));
    box.post (1, 3.0f);
    box.post (1, 5.0f); // a burst collapses to the newest value
    box.post (3, 7.0f);
    box.post (9, 1.0f); // out of range: ignored
    CHECK (box.isPending (1));
    CHECK_FALSE (box.isPending (2));
    CHECK_FALSE (box.isPending (9));
    std::vector<std::pair<std::size_t, float>> got;
    CHECK (box.take ([&] (std::size_t i, float x) { got.emplace_back (i, x); }) == 2);
    REQUIRE (got.size() == 2);
    CHECK (got[0] == std::make_pair (std::size_t (1), 5.0f));
    CHECK (got[1] == std::make_pair (std::size_t (3), 7.0f));
    CHECK_FALSE (box.isPending (1));
    CHECK (box.take ([] (std::size_t, float) {}) == 0);
    box.post (2, 1.0f);
    box.clear();
    CHECK (box.take ([] (std::size_t, float) {}) == 0);
}

TEST_CASE ("Live parameters: MIDI plays at once, host changes win at the next block", "[midi][live]")
{
    std::array<std::atomic<float>, 3> host;
    host[0] = 10.0f;
    host[1] = 20.0f;
    host[2] = 30.0f;
    midi::LiveParams<3> live;
    for (std::size_t i = 0; i < 3; ++i)
        live.bind (i, &host[i]);
    bool pending[3] = { false, false, false };
    auto isPending = [&] (std::size_t i) { return pending[i]; };
    CHECK (live.value (1) == 20.0f);

    // A received value plays at once and survives syncs while the host is unchanged.
    live.set (1, 50.0f);
    pending[1] = true;
    live.sync (isPending);
    CHECK (live.value (1) == 50.0f);
    CHECK (live.get (1)->load() == 50.0f);

    // The message thread catches up with an older MIDI value while a newer
    // one is pending: the live value does not step back.
    live.set (1, 60.0f);
    host[1] = 50.0f;
    live.sync (isPending);
    CHECK (live.value (1) == 60.0f);
    // ... and then writes the newest one.
    pending[1] = false;
    host[1] = 60.0f;
    live.sync (isPending);
    CHECK (live.value (1) == 60.0f);

    // A host change (automation, editor) with nothing pending wins.
    host[0] = 11.0f;
    live.sync (isPending);
    CHECK (live.value (0) == 11.0f);
    live.set (0, 99.0f); // MIDI, never delivered (no message loop)
    live.sync (isPending);
    CHECK (live.value (0) == 99.0f); // host unchanged: MIDI value stays
    host[0] = 12.0f;
    live.sync (isPending);
    CHECK (live.value (0) == 12.0f);

    // A full sync (state restore) copies host values even when unchanged.
    live.set (2, 77.0f);
    live.sync (isPending);
    CHECK (live.value (2) == 77.0f);
    live.requestFullSync();
    live.sync (isPending);
    CHECK (live.value (2) == 30.0f);
    CHECK (live.value (0) == 12.0f);
}

TEST_CASE ("MIDI settings: pack / unpack, sanitize and the state names (#193)", "[midi][settings]")
{
    using midi::MidiSettings;
    using Mode = ParamReceiver::Mode;
    const MidiSettings def;
    CHECK (def.channel == MidiSettings::kAllChannels);
    CHECK (def.paramRcv == Mode::all);
    for (int ch = 0; ch <= 16; ++ch)
        for (auto m : { Mode::off, Mode::cc, Mode::nrpn, Mode::all })
        {
            const MidiSettings s { ch, m };
            CHECK (MidiSettings::unpack (s.pack()) == s);
            midi::MidiSettingsStore store;
            store.store (s);
            CHECK (store.load() == s);
        }
    // Out of range: the defaults.
    CHECK (MidiSettings { 17, Mode::cc }.sanitized() == MidiSettings { 0, Mode::cc });
    CHECK (MidiSettings { -1, Mode::nrpn }.sanitized() == MidiSettings { 0, Mode::nrpn });
    CHECK (MidiSettings::unpack (31u).channel == 0);
    // accepts: All takes every channel, a set channel only its own.
    for (int ch = 1; ch <= 16; ++ch)
    {
        CHECK (def.accepts (ch));
        CHECK (MidiSettings { 7, Mode::all }.accepts (ch) == (ch == 7));
    }
    // State names.
    CHECK (midi::paramRcvName (Mode::off) == "off");
    CHECK (midi::paramRcvName (Mode::cc) == "cc");
    CHECK (midi::paramRcvName (Mode::nrpn) == "nrpn");
    CHECK (midi::paramRcvName (Mode::all) == "all");
    for (auto m : { Mode::off, Mode::cc, Mode::nrpn, Mode::all })
        CHECK (midi::paramRcvFromName (midi::paramRcvName (m), Mode::cc) == m);
    CHECK (midi::paramRcvFromName ("both", Mode::nrpn) == Mode::nrpn);
    CHECK (midi::paramRcvFromName ("", Mode::off) == Mode::off);
}

TEST_CASE ("NRPN parser: a Param Rcv mode change clears the selection, the same mode keeps it (#193)", "[midi][nrpn][settings]")
{
    Rig r;
    REQUIRE (r.nrpn (2, 20) == 20.0f); // NRPN 2 selected on channel 1
    r.rx.setMode (ParamReceiver::Mode::all); // the same mode
    CHECK (r.cc (38, 21));
    CHECK (r.values[idx (pid::osc1Level)] == 21.0f);
    REQUIRE (r.rx.nrpnSelected (1));
    r.rx.setMode (ParamReceiver::Mode::nrpn); // a new mode
    CHECK_FALSE (r.rx.nrpnSelected (1));
    CHECK_FALSE (r.cc (38, 22));
    CHECK (r.values[idx (pid::osc1Level)] == 21.0f);
}
