// Nocturne — global MIDI settings: MIDI Channel and Param Rcv (#193 item 3).
//
// JUCE-free. MidiSettingsStore crosses from the message thread to the audio
// thread (one atomic word, as MpeSettingsStore).
//
// Hardware (OM p.13-14; summaries only):
//  - MIDI Channel: All, 1-16 selects the channel the synth sends and receives
//    on; All receives on all 16 channels. DOCUMENTED. OS 1.6.7 adds "mpe" as
//    the last value (ADD p.2): in Nocturne that value is the MPE element's
//    switch (Mpe.h), so this setting holds All and 1-16 only, and MPE on
//    overrides it (the zone decides the channels). INFERRED: on the hardware
//    the two are one setting, so they can never both apply.
//  - Param Rcv: Off, CC, NR(PN) sets how parameter changes are received.
//    DOCUMENTED. The hardware's default is not documented (UNVERIFIED).
//  - Param Xmit: Off, CC, NR. Not implemented (deferred, #193 item 1: a
//    plug-in needs a MIDI output bus to send anything; see
//    docs/research/MIDI_IMPLEMENTATION.md §10).
//
// Nocturne (INFERRED choices):
//  - Defaults: All channels and "CC + NRPN" (ParamReceiver::Mode::all), which
//    is what Nocturne did before the setting existed. All is kept because a
//    host routes MIDI per track and many senders use channels other than 1:
//    a fixed channel would silently drop their notes. CC + NRPN has no
//    hardware value; it is kept because the CC and NRPN numbers never
//    collide, so both can be live.
//  - A plug-in setting saved with the session (MIDI element), not a
//    parameter: global on the hardware, so presets leave it alone and a host
//    cannot automate it (as MPE, #58).
//  - The channel filters every channel message: notes, pitch bend, pressure,
//    CCs (also learned CCs and CC 7 / 74) and the channel-mode messages (All
//    Notes Off / All Sound Off on another channel are dropped too; with MPE on
//    they pass from any channel, Mpe.h). Realtime messages (Start / Stop)
//    have no channel and always pass; so does the MPE Configuration Message
//    on channel 1 (Mpe.h: taken whether MPE is on or off).
//  - A change of the input filter (the channel with MPE off, or MPE switched
//    on or off) acts as CC 123 + CC 121, since a note-off or pedal-up on a
//    channel the new filter drops could never arrive.
//  - Param Rcv gates the parameter CCs and every NRPN (ParamReceiver::Mode),
//    so with CC or Off the data NRPNs are dropped too: sequence data (169,
//    256-1023), BPM (167) and Seq Play/Stop (1088). Learned CCs (the user's
//    own assignment), the wheels, the pedal and the performance controllers
//    CC 7 / 74 are not parameter changes and always pass. A mode change
//    clears the NRPN selections.
//  - The global NRPNs 1026 (MIDI Channel) and 1029 / 1030 (Param Send /
//    Receive) stay ignored on receive: a message could otherwise switch
//    receive off or move the channel away from the sender for good.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string_view>

#include "midi/ParamReceiver.h"

namespace nocturne::midi
{
/** The session state's MIDI element and its attributes (STATE_FORMAT.md). */
namespace midiState
{
inline constexpr std::string_view element = "MIDI";
inline constexpr std::string_view channel = "channel";     // all, 1-16
inline constexpr std::string_view paramRcv = "param_rcv"; // off, cc, nrpn, all
} // namespace midiState

struct MidiSettings
{
    static constexpr int kAllChannels = 0;
    using Mode = ParamReceiver::Mode;

    int channel = kAllChannels; // 0 = All, 1-16
    Mode paramRcv = Mode::all;  // CC + NRPN

    bool operator== (const MidiSettings&) const = default;

    /** True when a message on `ch` (1-16) passes the channel setting. */
    constexpr bool accepts (int ch) const noexcept { return channel == kAllChannels || ch == channel; }

    /** A channel outside 0-16 and an unknown mode fall back to the defaults. */
    MidiSettings sanitized() const noexcept
    {
        MidiSettings s = *this;
        if (channel < kAllChannels || channel > 16)
            s.channel = kAllChannels;
        if (paramRcv != Mode::off && paramRcv != Mode::cc && paramRcv != Mode::nrpn && paramRcv != Mode::all)
            s.paramRcv = Mode::all;
        return s;
    }

    /** One 32-bit word, so the audio thread reads a consistent pair. */
    std::uint32_t pack() const noexcept
    {
        const auto s = sanitized();
        return (std::uint32_t) s.channel | (std::uint32_t) s.paramRcv << 5;
    }
    static MidiSettings unpack (std::uint32_t w) noexcept
    {
        MidiSettings s;
        s.channel = (int) (w & 0x1Fu);
        s.paramRcv = static_cast<Mode> ((w >> 5) & 0x3u);
        return s.sanitized();
    }
};

/** The state text of a Param Rcv mode. */
constexpr std::string_view paramRcvName (ParamReceiver::Mode m) noexcept
{
    switch (m)
    {
        case ParamReceiver::Mode::off: return "off";
        case ParamReceiver::Mode::cc: return "cc";
        case ParamReceiver::Mode::nrpn: return "nrpn";
        case ParamReceiver::Mode::all: break;
    }
    return "all";
}

/** Reads paramRcvName's text back (case-insensitive is the caller's job);
    anything else is `fallback`. */
constexpr ParamReceiver::Mode paramRcvFromName (std::string_view s, ParamReceiver::Mode fallback) noexcept
{
    for (auto m : { ParamReceiver::Mode::off, ParamReceiver::Mode::cc, ParamReceiver::Mode::nrpn, ParamReceiver::Mode::all })
        if (s == paramRcvName (m))
            return m;
    return fallback;
}

/** Message thread writes, audio thread reads (one atomic word). */
class MidiSettingsStore
{
public:
    void store (const MidiSettings& s) noexcept { word.store (s.pack(), std::memory_order_relaxed); }
    MidiSettings load() const noexcept { return MidiSettings::unpack (word.load (std::memory_order_relaxed)); }

private:
    std::atomic<std::uint32_t> word { MidiSettings {}.pack() };
    static_assert (std::atomic<std::uint32_t>::is_always_lock_free);
};
} // namespace nocturne::midi
