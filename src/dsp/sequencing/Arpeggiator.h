// Nocturne — arpeggiator (NOC-SEQ-001, #48). JUCE-free, allocation-free.
//
// DOCUMENTED (OM p.38-41, NRPN 160-163 on p.80): on/off, five modes (Up, Down,
// Up+Down, Random, Assign = the order the keys were played), a range of 1-3
// octaves, ten clock values (Half … 32nd, including dotted, swing and triplet
// values), Hold latches the arpeggio, and the arpeggiator follows the clock
// (internal BPM or external clock; in a plug-in the host transport,
// docs/specs/CLOCK.md). Arp Beat Sync (OM p.39, a global on/off setting)
// makes notes played during the arpeggio start only on the clock value's
// beat instead of retriggering wherever the key falls.
//
// Everything below about *how* the pattern is built and played is INFERRED
// (U-ARP-1 … U-ARP-4 in docs/research/UNKNOWN_PARAMETERS.md); the details and
// the reasons are in docs/specs/ARPEGGIATOR.md.
//
// The arpeggiator sits in front of the engine: every key event goes through
// it, and it sends note events to a "sink" — the same note path played notes
// use (SynthEngine::noteOn / noteOff / setSustain in the plug-in). With the
// arpeggiator off, key events pass straight through.
//
// Sink concept (any object with):
//     void noteOn (int note, float velocity);
//     void noteOff (int note);
//     void sustain (bool down);   // the engine's sustain (pedal or Hold while the arp is off)
//
// Timing: notes start and end on a tick grid from HostClock::forEachStep, so
// they are sample-accurate and independent of the block size. Per block:
// beginBlock(), then, between MIDI events, nextTickOffset() / processTick();
// key and settings events at a sample are handled before the tick at that
// sample (a key played on the grid sounds at once).
#pragma once

#include <array>
#include <climits>
#include <cstdint>
#include <utility>

#include "HostClock.h"

namespace nocturne::dsp
{
enum class ArpMode
{
    up,
    down,
    upDown,
    random,
    assign
};

/** One clock value (OM p.40): step length in quarter notes; swing values
    play pairs of steps long-short. Index order INFERRED (manual listing order,
    MIDI_IMPLEMENTATION §6). */
struct ArpClockValue
{
    double stepPpq;
    bool swing;
};

inline constexpr ArpClockValue kArpClockValues[] = {
    { 2.0, false },       // Half
    { 1.0, false },       // Quarter
    { 0.5, false },       // 8th
    { 0.75, false },      // dotted 8th
    { 0.5, true },        // 8th swing
    { 1.0 / 3.0, false }, // 8th triplet
    { 0.25, false },      // 16th
    { 0.25, true },       // 16th swing
    { 1.0 / 6.0, false }, // 16th triplet
    { 0.125, false },     // 32nd
};
inline constexpr int kArpClockValueCount = static_cast<int> (sizeof (kArpClockValues) / sizeof (kArpClockValues[0]));

struct ArpSettings
{
    bool on = false;
    ArpMode mode = ArpMode::up;
    int octaves = 1;   // 1-3
    int clockValue = 6; // index into kArpClockValues (16th)
    bool hold = false;
    /** Arp Beat Sync (OM p.39, a global setting): new keys wait for the
        clock's own grid instead of starting the free-running grid on the key
        (docs/specs/ARPEGGIATOR.md). Off = the behaviour before it existed. */
    bool beatSync = false;

    bool operator== (const ArpSettings&) const = default;
};

class Arpeggiator
{
public:
    /** Keys the arpeggiator remembers (held, kept by the pedal or latched by
        Hold), as many as the engine's unison stack (INFERRED). A full list
        drops its oldest key that is not held down. */
    static constexpr int kMaxKeys = 16;
    /** Ticks reported per block. The smallest tick is 1/16 quarter note (32nd
        gate), so 1024 ticks need a block of more than 600 000 samples at
        44.1 kHz and 250 BPM; any beyond are dropped, never overrun. */
    static constexpr int kMaxTicks = 1024;
    /** Seed of the Random mode's xorshift, restored with the pattern. */
    static constexpr std::uint32_t kRandomSeed = 0x2545F491u;

    /** Forgets keys, the sounding note and the clock grid; sends nothing. */
    void reset() noexcept
    {
        count = 0;
        pedalDown = false;
        engineSustain = false;
        sounding = -1;
        patternPos = 0;
        rng = kRandomSeed;
        tracker = {};
        origin = 0.0;
        following = false;
        clock = nullptr;
        tickCount = tickIndex = 0;
    }

    Arpeggiator() noexcept { reset(); }

    const ArpSettings& getSettings() const noexcept { return settings; }
    int keyCount() const noexcept { return count; }
    int keyNote (int i) const noexcept { return keys[(size_t) i].note; }
    /** The arpeggiated note sounding now, -1 when none. */
    int soundingNote() const noexcept { return sounding; }

    /** Start of every block: settings as they stand, then the transport. A
        transport start, stop, seek or loop ends the sounding note at once and
        restarts the pattern (and the random sequence) from its first note. */
    template <typename Sink>
    void beginBlock (const HostClock& c, const ArpSettings& s, Sink& sink) noexcept
    {
        clock = &c;
        const bool nowFollowing = c.isFollowingHost();
        const bool jump = nowFollowing != following || (nowFollowing && ! c.isContinuous());
        following = nowFollowing;
        if (jump)
        {
            releaseSounding (sink);
            patternPos = 0;
            rng = kRandomSeed;
            // Following: the host's bar grid. Stopped: the internal clock runs
            // on from here (CLOCK.md), the grid anchored at the stop, or with
            // Beat Sync on the clock's own grid, which runs on unbroken.
            origin = following || s.beatSync ? 0.0 : c.ppqAt (0);
        }
        tickCount = tickIndex = 0;
        applySettings (s, 0, sink, false);
        regenerateTicks (0);
    }

    /** Settings changed inside a block (a CC / NRPN at `offset`). */
    template <typename Sink>
    void setSettings (const ArpSettings& s, int offset, Sink& sink) noexcept
    {
        applySettings (s, offset, sink, true);
    }

    template <typename Sink>
    void keyOn (int note, float velocity, int offset, Sink& sink) noexcept
    {
        if (note < 0 || note > 127)
            return;
        if (! (velocity > 0.0f))
        {
            keyOff (note, sink);
            return;
        }
        // Relatch (Hold with the arp on): the first key after all keys are up
        // replaces the latched notes; keys still kept by the pedal stay.
        if (settings.on && settings.hold && ! anyDown())
            removeIf ([] (const Key& k) { return ! k.pedal; });
        const bool wasEmpty = count == 0;
        if (Key* k = find (note))
        {
            k->down = true; // keeps its place in the played order
            k->pedal = false;
            k->velocity = velocity;
        }
        else
        {
            if (count == kMaxKeys)
                dropOldest (sink);
            keys[(size_t) count++] = { note, velocity, true, false };
        }
        if (! settings.on)
        {
            sink.noteOn (note, velocity);
            return;
        }
        if (wasEmpty)
            startPattern (offset);
    }

    template <typename Sink>
    void keyOff (int note, Sink& sink) noexcept
    {
        if (Key* k = find (note); k != nullptr && k->down)
        {
            k->down = false;
            if (pedalDown)
                k->pedal = true;
            else if (! settings.hold)
                removeIf ([note] (const Key& x) { return x.note == note; });
        }
        if (! settings.on)
            sink.noteOff (note); // the engine handles its own sustain
    }

    template <typename Sink>
    void setPedal (bool down, Sink& sink) noexcept
    {
        pedalDown = down;
        if (! down)
        {
            for (int i = 0; i < count; ++i)
                keys[(size_t) i].pedal = false;
            if (! settings.hold)
                removeIf ([] (const Key& k) { return ! k.down; });
        }
        updateSustain (sink);
    }

    /** All Notes Off / All Sound Off: forgets every key, latched ones too, and
        ends the sounding note (the caller then resets the engine). */
    template <typename Sink>
    void clearKeys (Sink& sink) noexcept
    {
        count = 0;
        releaseSounding (sink);
    }

    /** Sample offset of the next tick in this block, INT_MAX when none. */
    int nextTickOffset() const noexcept { return tickIndex < tickCount ? ticks[(size_t) tickIndex].offset : INT_MAX; }

    /** Plays the tick at nextTickOffset(): ends the sounding note at the gate
        end, and at a step starts the next note of the pattern. */
    template <typename Sink>
    void processTick (Sink& sink) noexcept
    {
        if (tickIndex >= tickCount)
            return;
        const auto k = ticks[(size_t) tickIndex++].k;
        const bool swing = clockValue().swing;
        const auto cycle = swing ? 6 : 2;
        // Gate length: half the step (INFERRED, U-ARP-1). Swing: the first step
        // of a pair takes 2/3 of the pair, the second 1/3 (INFERRED, U-ARP-1).
        // A tick is half a step (straight) or a third of one (swing).
        const auto phase = static_cast<int> (((k % cycle) + cycle) % cycle);
        const bool step = swing ? (phase == 0 || phase == 4) : phase == 0;
        const bool gateEnd = swing ? (phase == 2 || phase == 5) : phase == 1;
        if (step || gateEnd)
            releaseSounding (sink);
        if (! step || ! settings.on || count == 0)
            return;
        const int len = buildSequence();
        if (len == 0)
            return;
        int i = 0;
        switch (settings.mode)
        {
            case ArpMode::up:
            case ArpMode::assign: i = static_cast<int> (patternPos % len); break;
            case ArpMode::down: i = len - 1 - static_cast<int> (patternPos % len); break;
            case ArpMode::upDown:
            {
                // Up, then down without repeating the top and bottom notes.
                const int period = len > 1 ? 2 * len - 2 : 1;
                const int p = static_cast<int> (patternPos % period);
                i = p < len ? p : period - p;
                break;
            }
            case ArpMode::random: i = static_cast<int> (nextRandom() % static_cast<std::uint32_t> (len)); break;
        }
        ++patternPos;
        sounding = seq[(size_t) i].note;
        sink.noteOn (sounding, seq[(size_t) i].velocity);
    }

private:
    struct Key
    {
        int note = 0;
        float velocity = 0.0f;
        bool down = false;  // key physically held
        bool pedal = false; // released while the sustain pedal was down
    };
    struct Step
    {
        int note;
        float velocity;
    };
    struct Tick
    {
        int offset;
        std::int64_t k;
    };
    static constexpr int kMaxOctaves = 3;

    const ArpClockValue& clockValue() const noexcept { return kArpClockValues[(size_t) settings.clockValue]; }

    static ArpSettings sanitized (ArpSettings s) noexcept
    {
        s.octaves = s.octaves < 1 ? 1 : (s.octaves > kMaxOctaves ? kMaxOctaves : s.octaves);
        s.clockValue = s.clockValue < 0 ? 0 : (s.clockValue >= kArpClockValueCount ? kArpClockValueCount - 1 : s.clockValue);
        const int m = static_cast<int> (s.mode);
        if (m < 0 || m > static_cast<int> (ArpMode::assign))
            s.mode = ArpMode::up;
        return s;
    }

    template <typename Sink>
    void applySettings (ArpSettings s, int offset, Sink& sink, bool midBlock) noexcept
    {
        s = sanitized (s);
        const ArpSettings old = settings;
        if (s == old)
        {
            updateSustain (sink);
            return;
        }
        settings = s;
        const double oldOrigin = origin;
        if (s.beatSync && ! old.beatSync)
            origin = 0.0; // Beat Sync: back on the clock's own grid
        if (old.hold && ! s.hold)
            removeIf ([] (const Key& k) { return ! k.down && ! k.pedal; });
        if (! old.on && s.on)
        {
            // Enable: the keys played straight to the engine stop sounding
            // there (sustain first, so the note-offs really release), and the
            // arpeggio takes them over.
            updateSustain (sink);
            for (int i = 0; i < count; ++i)
                sink.noteOff (keys[(size_t) i].note);
            if (count > 0)
                startPattern (offset, midBlock);
        }
        else if (old.on && ! s.on)
        {
            // Disable: the arpeggio stops at once. Keys still held do not start
            // as played notes (INFERRED, U-ARP-3): a preset or state change
            // switching the arpeggiator off must not start a burst of notes;
            // the next key pressed plays normally.
            releaseSounding (sink);
        }
        else if (s.on && (s.mode != old.mode || s.octaves != old.octaves))
        {
            patternPos = 0; // a new pattern starts from its first note
        }
        updateSustain (sink);
        if (midBlock && s.on && (! old.on || s.clockValue != old.clockValue || origin != oldOrigin))
            regenerateTicks (offset);
        if (midBlock && ! s.on)
            tickCount = tickIndex = 0;
    }

    /** The first key of an arpeggio (or the arp switched on with keys held).
        Following the host, the pattern waits for the next step of the bar grid;
        free-running, the grid starts on this key, so its note sounds at once,
        unless Beat Sync is on: then it waits for the next step of the clock's
        own grid, as when following the host. */
    void startPattern (int offset, bool regenerate = true) noexcept
    {
        patternPos = 0;
        if (! following && ! settings.beatSync && clock != nullptr)
        {
            origin = clock->ppqAt (offset);
            if (regenerate)
                regenerateTicks (offset);
        }
    }

    void regenerateTicks (int from) noexcept
    {
        tickCount = tickIndex = 0;
        if (clock == nullptr || ! settings.on)
            return;
        const auto& v = clockValue();
        tracker.stepPpq = v.stepPpq / (v.swing ? 3.0 : 2.0);
        tracker.originPpq = origin;
        clock->forEachStep (tracker, [this, from] (int offset, std::int64_t k) {
            if (offset >= from && tickCount < kMaxTicks)
                ticks[(size_t) tickCount++] = { offset, k };
        });
    }

    template <typename Sink>
    void releaseSounding (Sink& sink) noexcept
    {
        if (sounding >= 0)
        {
            sink.noteOff (sounding);
            sounding = -1;
        }
    }

    template <typename Sink>
    void updateSustain (Sink& sink) noexcept
    {
        // The engine's sustain: the pedal, or Hold acting as a held pedal, but
        // only while the arpeggiator is off — with it on, both keep keys in
        // the arpeggio instead and every arpeggiated note keeps its gate.
        const bool want = ! settings.on && (pedalDown || settings.hold);
        if (want != engineSustain)
        {
            engineSustain = want;
            sink.sustain (want);
        }
    }

    /** Fills `seq` with one pass of the pattern before ordering by mode:
        ascending (Up, Down, Up+Down, Random) or played order (Assign), one
        octave after another; notes moved above 127 are left out. */
    int buildSequence() noexcept
    {
        std::array<Step, kMaxKeys> base {};
        for (int i = 0; i < count; ++i)
            base[(size_t) i] = { keys[(size_t) i].note, keys[(size_t) i].velocity };
        if (settings.mode != ArpMode::assign)
            for (int i = 1; i < count; ++i) // insertion sort, ascending
                for (int j = i; j > 0 && base[(size_t) j - 1].note > base[(size_t) j].note; --j)
                    std::swap (base[(size_t) j - 1], base[(size_t) j]);
        int len = 0;
        for (int o = 0; o < settings.octaves; ++o)
            for (int i = 0; i < count; ++i)
            {
                const int n = base[(size_t) i].note + 12 * o;
                if (n <= 127)
                    seq[(size_t) len++] = { n, base[(size_t) i].velocity };
            }
        return len;
    }

    std::uint32_t nextRandom() noexcept
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    }

    bool anyDown() const noexcept
    {
        for (int i = 0; i < count; ++i)
            if (keys[(size_t) i].down)
                return true;
        return false;
    }

    Key* find (int note) noexcept
    {
        for (int i = 0; i < count; ++i)
            if (keys[(size_t) i].note == note)
                return &keys[(size_t) i];
        return nullptr;
    }

    template <typename Pred>
    void removeIf (Pred pred) noexcept
    {
        int out = 0;
        for (int i = 0; i < count; ++i)
            if (! pred (keys[(size_t) i]))
                keys[(size_t) out++] = keys[(size_t) i];
        count = out;
    }

    /** A full list drops its oldest key not held down (else the oldest). With
        the arpeggiator off that key was played to the engine: its note is
        released there too, or it could not be released later. */
    template <typename Sink>
    void dropOldest (Sink& sink) noexcept
    {
        int drop = 0;
        while (drop < count - 1 && keys[(size_t) drop].down)
            ++drop;
        if (drop == count - 1 && keys[(size_t) drop].down)
            drop = 0; // every key is held down: the oldest goes
        if (! settings.on)
            sink.noteOff (keys[(size_t) drop].note);
        for (int i = drop + 1; i < count; ++i)
            keys[(size_t) i - 1] = keys[(size_t) i];
        --count;
    }

    ArpSettings settings;
    std::array<Key, kMaxKeys> keys {};
    int count = 0;
    bool pedalDown = false;
    bool engineSustain = false;
    int sounding = -1;
    std::int64_t patternPos = 0; // notes played since the pattern started
    std::uint32_t rng = kRandomSeed;
    std::array<Step, kMaxKeys * kMaxOctaves> seq {}; // audio thread only

    const HostClock* clock = nullptr;
    HostClock::StepTracker tracker;
    double origin = 0.0;
    bool following = false;
    std::array<Tick, kMaxTicks> ticks {};
    int tickCount = 0, tickIndex = 0;
};
} // namespace nocturne::dsp
