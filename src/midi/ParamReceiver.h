// Nocturne — CC / NRPN parameter receiver (NOC-MIDI-001, #57).
//
// JUCE-free, allocation-free and lock-free: runs on the audio thread. Turns
// controller messages into parameter changes using the map in MidiParamMap.h.
//
// NRPN protocol (OM p.77-78; MIDI_IMPLEMENTATION §5). Per MIDI channel:
//  - CC 99 selects the parameter number MSB and clears the LSB; CC 98 sets the
//    LSB and completes the number. A CC 98 alone keeps the last MSB, so a
//    sender can step through numbers of one MSB (running selection); a CC 98
//    before any CC 99 is ignored (INFERRED: the number would be a guess).
//  - CC 6 latches the value MSB; CC 38 adds the value LSB and applies
//    value = MSB * 128 + LSB. The manual sends 6 then 38, so the LSB completes
//    the value (INFERRED: a CC 6 alone applies nothing, so a 14-bit value is
//    never applied half-built). Selecting a number resets the value MSB to 0;
//    later CC 38s reuse the last MSB.
//  - The receiver remembers the selected number: more 6/38 pairs keep editing
//    it. CC 96 / 97 step its value up / down by one (the data byte is ignored,
//    INFERRED after the MIDI 1.0 spec), clamped to the range.
//  - CC 101 / 100 select an RPN: data entry then goes to that RPN, which
//    Nocturne does not implement, so it is dropped. RPN 127/127 (the reset)
//    and NRPN 127/127 (the null number) clear the selection. CC 121 (Reset
//    All Controllers) clears it too (resetChannel; MIDI RP-015, INFERRED).
//  - Data entry with nothing selected, or for an unmapped number (including
//    1027 / 1033, REFERENCES #6), changes nothing.
//  - 1088 Seq Play/Stop (a control NRPN, OM p.81) sets the Play switch,
//    seq_on, like 168 (INFERRED, #205; kSeqPlayStopNrpn). 170 / 171 (Seq Mode /
//    Seq Play Mode, U-SEQ-5) are unmapped: they change nothing.
//  - Sequence data (169 Seq Length, 256-1023 steps, #205) and BPM (167,
//    #193), isDataNrpn, are no parameter change. Only CC 38 completes them:
//    the 14-bit value (MSB * 128 + LSB) then goes to the caller's data
//    callback. A lone CC 6 does nothing, as for parameters, and CC 96 / 97 do
//    not step them (INFERRED: sequence data has no single present value to
//    step from, and the tempo in use may be the host's, not a received one).
//
// Param Rcv (OM p.13-14): Off / CC / NRPN, plus Nocturne's CC + NRPN
// (Mode::all, the default, INFERRED: the CC and NRPN numbers do not collide,
// so both can be live). The processor sets the mode from its global MIDI
// settings (midi/MidiSettings.h, #193) and filters the MIDI Channel itself,
// before any message reaches this receiver, so it leaves receiveChannel at 0
// (All). Each channel keeps its own NRPN selection, as the MIDI spec requires.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "midi/MidiParamMap.h"

namespace nocturne::midi
{
struct ParamChange
{
    int index = -1;     // into state::kParams
    float value = 0.0f; // in parameter units (state::kParams[index].min..max)
};

class ParamReceiver
{
public:
    enum class Mode
    {
        off,  // Param Rcv Off
        cc,   // Param Rcv CC: parameter CCs only
        nrpn, // Param Rcv NRPN: NRPNs only
        all   // Nocturne: both (default)
    };

    ParamReceiver() noexcept
    {
        ccTarget.fill (-1);
        for (const auto& m : kCcMap)
            ccTarget[(size_t) m.cc] = static_cast<int16_t> (paramIndex (m.paramId));
        nrpnCount = 0;
        for (const auto& m : kNrpnMap)
            nrpns[nrpnCount++] = { m.number, static_cast<int16_t> (paramIndex (m.paramId)) };
        std::sort (nrpns.begin(), nrpns.begin() + nrpnCount,
                   [] (const NrpnSlot& a, const NrpnSlot& b) { return a.number < b.number; });
        reset();
    }

    /** A different mode clears every channel's NRPN selection (#193 review):
        a number selected under the old mode is not resumed by a later data
        entry. Setting the same mode keeps it. */
    void setMode (Mode m) noexcept
    {
        if (m != mode)
            reset();
        mode = m;
    }
    Mode getMode() const noexcept { return mode; }
    /** 0 = all channels (default), 1-16 = only that channel. */
    void setReceiveChannel (int ch) noexcept { receiveChannel = std::clamp (ch, 0, 16); }

    void reset() noexcept
    {
        for (int ch = 1; ch <= 16; ++ch)
            resetChannel (ch);
    }

    /** Clears the channel's NRPN selection and value MSB. */
    void resetChannel (int channel) noexcept
    {
        if (channel >= 1 && channel <= 16)
            channels[(size_t) (channel - 1)] = {};
    }

    /** True while the channel has an NRPN number selected (diagnostics, tests). */
    bool nrpnSelected (int channel) const noexcept
    {
        return channel >= 1 && channel <= 16 && channels[(size_t) (channel - 1)].select == Select::nrpn;
    }

    /** The parameter a 7-bit CC maps to, or -1. */
    int ccParam (int cc) const noexcept { return cc >= 0 && cc < 128 ? ccTarget[(size_t) cc] : -1; }

    /** The parameter an NRPN number maps to, or -1. */
    int nrpnParam (int number) const noexcept
    {
        if (number == kSeqPlayStopNrpn)
            return seqOnParam; // the control NRPN (#205)
        const auto* end = nrpns.begin() + nrpnCount;
        const auto* it = std::lower_bound (nrpns.begin(), end, number,
                                           [] (const NrpnSlot& s, int n) { return s.number < n; });
        return it != end && it->number == number ? it->param : -1;
    }

    /** 7-bit CC value -> parameter value (INFERRED, MIDI_IMPLEMENTATION §4).
        Continuous parameters: linear onto min..max, rounded to a whole
        hardware step, so 0 and 127 reach both ends and 0-127 parameters are
        the identity. Toggles, choices and stepped parameters with n values:
        128 / n equal bins (v * n / 128), so every value gets the same share
        of the knob; toggles switch at 64. */
    static float ccToValue (int param, int value) noexcept
    {
        const auto& p = state::kParams[(size_t) param];
        const int v = std::clamp (value, 0, 127);
        const int lo = static_cast<int> (p.min), hi = static_cast<int> (p.max);
        if (p.kind == state::Kind::continuous)
            return static_cast<float> (lo + ((hi - lo) * v + 63) / 127);
        return static_cast<float> (lo + (hi - lo + 1) * v / 128);
    }

    /** Hardware NRPN value -> parameter value: identity, clamped to the range. */
    static float nrpnToValue (int param, int value) noexcept
    {
        const auto& p = state::kParams[(size_t) param];
        return std::clamp (static_cast<float> (value), p.min, p.max);
    }

    /** One controller message. Returns true and fills `out` when it changes a
        parameter. `current (index)` returns a parameter's present value; it is
        called only for CC 96 / 97. Sequence data and BPM are dropped. */
    template <typename CurrentFn>
    bool controller (int channel, int cc, int value, CurrentFn&& current, ParamChange& out) noexcept
    {
        return controller (channel, cc, value, current, out, [] (int, int) noexcept {});
    }

    /** As above; a completed data NRPN (sequence data or BPM, isDataNrpn)
        calls `dataNrpn (number, value)` (value 0-16383, unclamped) and
        returns false. */
    template <typename CurrentFn, typename DataFn>
    bool controller (int channel, int cc, int value, CurrentFn&& current, ParamChange& out,
                     DataFn&& dataNrpn) noexcept
    {
        if (mode == Mode::off || channel < 1 || channel > 16 || cc < 0 || cc > 127)
            return false;
        if (receiveChannel != 0 && channel != receiveChannel)
            return false;
        value = std::clamp (value, 0, 127);
        auto& s = channels[(size_t) (channel - 1)];
        const bool nrpnOn = mode == Mode::nrpn || mode == Mode::all;
        const bool ccOn = mode == Mode::cc || mode == Mode::all;

        switch (cc)
        {
            case 99: // NRPN number MSB
                if (! nrpnOn)
                    return false;
                s.select = Select::nrpnMsb;
                s.numberMsb = value;
                s.dataMsb = 0;
                return false;
            case 98: // NRPN number LSB
                if (! nrpnOn || (s.select != Select::nrpnMsb && s.select != Select::nrpn))
                    return false;
                s.number = s.numberMsb * 128 + value;
                s.select = s.number == kNullNumber ? Select::none : Select::nrpn;
                s.dataMsb = 0;
                return false;
            case 101: // RPN number MSB
            case 100: // RPN number LSB
                if (! nrpnOn)
                    return false;
                if (cc == 101)
                    s.rpnMsb = value;
                else
                    s.rpnLsb = value;
                // An RPN takes over data entry; RPN 127/127 is the reset (none).
                s.select = (s.rpnMsb == 127 && s.rpnLsb == 127) ? Select::none : Select::rpn;
                return false;
            case 6: // data entry MSB
                if (! nrpnOn || s.select != Select::nrpn)
                    return false;
                s.dataMsb = value;
                return false;
            case 38: // data entry LSB: completes the value
                if (! nrpnOn || s.select != Select::nrpn)
                    return false;
                if (isDataNrpn (s.number))
                {
                    dataNrpn (s.number, s.dataMsb * 128 + value);
                    return false;
                }
                return apply (nrpnParam (s.number), s.dataMsb * 128 + value, out);
            case 96: // data increment
            case 97: // data decrement
            {
                if (! nrpnOn || s.select != Select::nrpn)
                    return false;
                const int param = nrpnParam (s.number);
                if (param < 0)
                    return false;
                // current() is the value the audio thread plays, which this
                // thread alone writes, so steps never race each other.
                const int now = static_cast<int> (std::lround (current (param)));
                return apply (param, cc == 96 ? now + 1 : now - 1, out);
            }
            default:
            {
                if (! ccOn)
                    return false;
                const int param = ccParam (cc);
                if (param < 0)
                    return false;
                out = { param, ccToValue (param, value) };
                return true;
            }
        }
    }

private:
    static constexpr int kNullNumber = 127 * 128 + 127;
    enum class Select : uint8_t
    {
        none,
        nrpnMsb, // CC 99 seen, waiting for CC 98
        nrpn,
        rpn
    };
    struct Channel
    {
        Select select = Select::none;
        int numberMsb = 0, number = 0, dataMsb = 0;
        int rpnMsb = 127, rpnLsb = 127;
    };
    struct NrpnSlot
    {
        int number = -1;
        int16_t param = -1;
    };

    static bool apply (int param, int hwValue, ParamChange& out) noexcept
    {
        if (param < 0)
            return false;
        out = { param, nrpnToValue (param, hwValue) };
        return true;
    }

    std::array<int16_t, 128> ccTarget {};
    std::array<NrpnSlot, std::size (kNrpnMap)> nrpns {};
    std::size_t nrpnCount = 0;
    static constexpr int16_t seqOnParam = static_cast<int16_t> (paramIndex (pid::seqOn));
    static_assert (seqOnParam >= 0);
    std::array<Channel, 16> channels {};
    Mode mode = Mode::all;
    int receiveChannel = 0;
};
} // namespace nocturne::midi
