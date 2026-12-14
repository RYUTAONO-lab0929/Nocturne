// Nocturne — MPE settings and zone (NOC-MIDI-002, #58).
//
// JUCE-free, allocation-free and lock-free: MpeZone runs on the audio thread,
// MpeSettingsStore crosses from the message thread to the audio thread.
//
// Hardware behaviour (Prophet-6 OS 1.6.7 addendum, "ADD"; summaries only):
//  - MPE is switched on with the global MIDI Channel setting's last value,
//    "mpe" (ADD p.2). DOCUMENTED.
//  - The six voices then follow MIDI channels 2-7, driven by a controller's
//    Lower Zone (ADD p.2), so the master channel is 1. DOCUMENTED.
//  - Globals page 3: a master bend range 1-96 semitones, default 2, which
//    replaces the program's bend range while MPE is on; a per-voice bend
//    range 1-96, default 48, for the bend on channels 2-7 (ADD p.3); the
//    Y axis (CC 74) destination LPF cutoff / PW 1 / PW 2 / PW all, and its
//    mode, uni (adds 0..127) or bi (adds -63..+63 around 64) (ADD p.4).
//    DOCUMENTED.
//  - Receive only; the keyboard does not send MPE (ADD p.2). DOCUMENTED.
//  - Not described: pressure (Z), the MPE Configuration Message (RPN 6), RPN 0
//    on member channels, notes on the master channel or outside the zone,
//    how the voices are shared when a controller uses more channels.
//    UNVERIFIED; Nocturne's choices are below and in the user manual.
//
// Nocturne (INFERRED choices):
//  - The voices are not tied to channels: any free voice takes a member
//    channel's note, and remembers the channel. The hardware's fixed voice =
//    channel mapping only differs in which voice's Vintage spread a note gets.
//  - The zone defaults to channels 2-16 (15 member channels), not the
//    hardware's 2-7: many senders use 15 note channels (LinnStrument and
//    Seaboard defaults, Logic's MIDI Mono Mode, often DAWs), and since the
//    voices are not tied to channels a wider zone loses no notes. A plug-in
//    adaptation, INFERRED; the hardware's 2-7 stays DOCUMENTED (ADD p.2).
//  - An MPE Configuration Message (RPN 6, value N = 1-15) on channel 1 sets
//    the member channels to 2..N+1, so a sender can narrow (or restore) the
//    zone. It is taken whether MPE is on or off and kept when MPE is switched
//    on; N = 0 (zone off) and a message on channel 16 (upper zone) are
//    ignored, so a stray message never silences the synth. The zone is not
//    saved with the session (it is the sender's to announce).
//  - Notes outside the master channel and the zone are ignored.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string_view>

namespace nocturne::midi
{
/** The session state's MPE element and its attributes (STATE_FORMAT.md). */
namespace mpeState
{
inline constexpr std::string_view element = "MPE";
inline constexpr std::string_view on = "on";                               // 0 / 1
inline constexpr std::string_view masterBendRange = "master_bend_range";   // 1-96
inline constexpr std::string_view noteBendRange = "note_bend_range";       // 1-96
inline constexpr std::string_view yAxis = "y_axis";                        // lpf, pw1, pw2, pwa
inline constexpr std::string_view yMode = "y_mode";                        // uni, bi
} // namespace mpeState

/** The MPE settings: the hardware's global MIDI Channel = mpe and Globals
    page 3 (ADD p.2-4). A plug-in setting saved with the session, not a
    parameter: global on the hardware, so presets leave it alone. */
struct MpeConfig
{
    static constexpr int kMinRange = 1, kMaxRange = 96;
    static constexpr int kDefaultMasterRange = 2, kDefaultNoteRange = 48; // ADD p.3
    enum YDest : int { yLpf = 0, yPw1 = 1, yPw2 = 2, yPwAll = 3 };      // ADD p.4

    bool on = false;
    int masterBendRange = kDefaultMasterRange; // semitones, master channel
    int noteBendRange = kDefaultNoteRange;     // semitones, member channels
    int yDest = yLpf;
    bool yBipolar = false; // uni (false) / bi (true)

    bool operator== (const MpeConfig&) const = default;

    /** Out-of-range values clamped (ranges) or reset to the default (choices). */
    MpeConfig sanitized() const noexcept
    {
        MpeConfig c = *this;
        c.masterBendRange = std::clamp (masterBendRange, kMinRange, kMaxRange);
        c.noteBendRange = std::clamp (noteBendRange, kMinRange, kMaxRange);
        if (yDest < yLpf || yDest > yPwAll)
            c.yDest = yLpf;
        return c;
    }

    /** One 32-bit word, so the audio thread reads a consistent set. */
    std::uint32_t pack() const noexcept
    {
        const auto c = sanitized();
        return (c.on ? 1u : 0u) | (std::uint32_t) c.masterBendRange << 1 | (std::uint32_t) c.noteBendRange << 8
               | (std::uint32_t) c.yDest << 15 | (c.yBipolar ? 1u : 0u) << 17;
    }
    static MpeConfig unpack (std::uint32_t w) noexcept
    {
        MpeConfig c;
        c.on = (w & 1u) != 0;
        c.masterBendRange = (int) ((w >> 1) & 0x7Fu);
        c.noteBendRange = (int) ((w >> 8) & 0x7Fu);
        c.yDest = (int) ((w >> 15) & 0x3u);
        c.yBipolar = ((w >> 17) & 1u) != 0;
        return c.sanitized();
    }
};

/** Message thread writes, audio thread reads (one atomic word). */
class MpeSettingsStore
{
public:
    void store (const MpeConfig& c) noexcept { word.store (c.pack(), std::memory_order_relaxed); }
    MpeConfig load() const noexcept { return MpeConfig::unpack (word.load (std::memory_order_relaxed)); }

private:
    std::atomic<std::uint32_t> word { MpeConfig {}.pack() };
    static_assert (std::atomic<std::uint32_t>::is_always_lock_free);
};

/** The lower zone on the audio thread: which channel is the master and which
    are members, and the MPE Configuration Message (RPN 6) on the master. */
class MpeZone
{
public:
    static constexpr int kMasterChannel = 1;    // lower zone (ADD p.2)
    static constexpr int kHardwareMembers = 6;  // channels 2-7 on the hardware (ADD p.2), DOCUMENTED
    static constexpr int kMaxMembers = 15;
    static constexpr int kDefaultMembers = kMaxMembers; // channels 2-16: plug-in adaptation, INFERRED

    /** Number of member channels (any thread: the editor shows it). */
    int members() const noexcept { return memberCount.load (std::memory_order_relaxed); }
    bool isMaster (int ch) const noexcept { return ch == kMasterChannel; }
    bool isMember (int ch) const noexcept { return ch > kMasterChannel && ch <= kMasterChannel + members(); }

    /** Back to the default zone, no RPN selected. The plug-in's audio thread
        calls it at the block after a state restore (#222). */
    void reset() noexcept
    {
        memberCount.store (kDefaultMembers, std::memory_order_relaxed);
        rpnMsb = rpnLsb = 127;
    }

    /** Every controller on the master channel. Returns true when an MPE
        Configuration Message changed the member channels. RPN selection:
        CC 101 (MSB) and 100 (LSB); an NRPN selection (CC 99 / 98) or the RPN
        null 127/127 deselects; CC 6 is the data (the MCM uses the MSB only). */
    bool controller (int ch, int cc, int value) noexcept
    {
        if (! isMaster (ch))
            return false;
        value = std::clamp (value, 0, 127);
        switch (cc)
        {
            case 101: rpnMsb = value; return false;
            case 100: rpnLsb = value; return false;
            case 99:
            case 98: rpnMsb = rpnLsb = 127; return false;
            case 6:
                if (rpnMsb == 0 && rpnLsb == 6 && value >= 1 && value <= kMaxMembers && value != members())
                {
                    memberCount.store (value, std::memory_order_relaxed);
                    return true;
                }
                return false;
            default: return false;
        }
    }

private:
    std::atomic<int> memberCount { kDefaultMembers };
    static_assert (std::atomic<int>::is_always_lock_free);
    int rpnMsb = 127, rpnLsb = 127;
};
} // namespace nocturne::midi
