// Nocturne — MIDI learn: user-assigned CC -> parameter mappings (NOC-GUI-007, #56).
//
// JUCE-free, allocation-free and lock-free. The editor (message thread) arms
// learning for one parameter, forgets mappings or cancels; the audio thread
// assigns the next learnable CC it receives to the armed parameter and plays
// learned CCs. Every shared value is a lock-free atomic, so neither side ever
// blocks the other:
//   - table: one std::atomic<int16_t> per CC (128): the parameter index into
//     state::kParams, or -1 (not learned);
//   - target: the parameter armed for learning, or -1;
//   - revision / mappingRevision: bumped on every change (of anything / of a
//     mapping), so the message thread can see what changed (repaint, tell the
//     host the saved state changed) by polling, without a callback.
//
// Policy (documented in docs/USER_MANUAL.md and GUI_DESIGN_SYSTEM.md):
//   - One CC per parameter: learning a parameter replaces its earlier CC, and
//     a CC learned for another parameter moves (the old parameter loses it).
//   - A learned CC overrides the fixed CC map (MidiParamMap.h kCcMap) for that
//     CC only: e.g. learning CC 102 for Resonance makes CC 102 drive
//     Resonance instead of LPF Cutoff. The fixed rows of other CCs stay live,
//     so a parameter may be reached by both its fixed CC and a learned one.
//     NRPNs are not affected.
//   - Not learnable: the CCs the processor or the NRPN parser own (1 mod wheel,
//     6/38 data entry, 64 sustain, 96-101 increment/decrement and (N)RPN
//     select, 120-127 mode messages); learning ignores them and waits for the
//     next one. Only automatable parameters can be learned (no actions or
//     stored program data, like the fixed map).
//   - A learned CC is received on every channel (like the fixed map, Param
//     Rcv All) and scaled like a fixed CC (ParamReceiver::ccToValue).
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "midi/MidiParamMap.h"
#include "midi/ParamReceiver.h"

namespace nocturne::midi
{
class MidiLearn
{
public:
    static constexpr int numCcs = 128;

    MidiLearn() noexcept { clear(); }

    /** A CC a user may learn (the processor and the NRPN parser own the rest). */
    static constexpr bool learnableCc (int cc) noexcept
    {
        return cc >= 0 && cc < numCcs && ! detail::reservedCc (cc);
    }

    /** A parameter a CC may be learned for: automatable (no actions, no program data). */
    static bool learnableParam (int param) noexcept
    {
        return param >= 0 && param < (int) state::kParamCount && state::kParams[(std::size_t) param].automatable;
    }

    // ------------------------------------------------------------ message thread

    /** Arms learning for `param` (replaces any armed one). False if it cannot be learned. */
    bool startLearn (int param) noexcept
    {
        if (! learnableParam (param))
            return false;
        target.store (param, std::memory_order_release);
        changed (false);
        return true;
    }

    /** Disarms learning; nothing is assigned. */
    void cancelLearn() noexcept
    {
        if (target.exchange (-1, std::memory_order_acq_rel) >= 0)
            changed (false);
    }

    /** The parameter armed for learning, or -1. */
    int learnTarget() const noexcept { return target.load (std::memory_order_acquire); }

    /** Removes every CC learned for `param`; true if there was one. */
    bool forget (int param) noexcept
    {
        bool removed = false;
        for (auto& slot : table)
        {
            int16_t expected = static_cast<int16_t> (param);
            if (param >= 0 && slot.compare_exchange_strong (expected, int16_t (-1), std::memory_order_acq_rel))
                removed = true;
        }
        if (removed)
            changed (true);
        return removed;
    }

    /** Sets a mapping directly (state restore, tests). False if either side is not learnable. */
    bool assign (int cc, int param) noexcept
    {
        if (! learnableCc (cc) || ! learnableParam (param))
            return false;
        bind (cc, param);
        return true;
    }

    /** Removes every mapping and disarms learning. */
    void clear() noexcept
    {
        for (auto& slot : table)
            slot.store (-1, std::memory_order_release);
        target.store (-1, std::memory_order_release);
        changed (true);
    }

    /** The CC learned for `param`, or -1. */
    int ccFor (int param) const noexcept
    {
        if (param < 0)
            return -1;
        for (int cc = 0; cc < numCcs; ++cc)
            if (table[(std::size_t) cc].load (std::memory_order_acquire) == param)
                return cc;
        return -1;
    }

    /** The parameter learned for `cc`, or -1. */
    int paramFor (int cc) const noexcept
    {
        return cc >= 0 && cc < numCcs ? table[(std::size_t) cc].load (std::memory_order_acquire) : -1;
    }

    /** Changes whenever a mapping or the armed target changes (repaint the editor). */
    std::uint32_t getRevision() const noexcept { return revision.load (std::memory_order_acquire); }
    /** Changes only when a mapping changes (the saved state changed: tell the host). */
    std::uint32_t getMappingRevision() const noexcept { return mappingRevision.load (std::memory_order_acquire); }

    // ------------------------------------------------------------ audio thread

    /** One received controller message (any channel). While learning, a
        learnable CC is first assigned to the armed parameter. Returns true and
        fills `out` when the CC is learned (it then overrides the fixed map);
        false leaves the message to ParamReceiver. Wait-free: no lock, no
        allocation, at most 2 x 128 atomic operations when a CC is learned. */
    bool controller (int cc, int value, ParamChange& out) noexcept
    {
        if (! learnableCc (cc))
            return false;
        int armed = target.load (std::memory_order_acquire);
        if (armed >= 0 && target.compare_exchange_strong (armed, -1, std::memory_order_acq_rel))
            bind (cc, armed);
        const int param = table[(std::size_t) cc].load (std::memory_order_acquire);
        if (param < 0)
            return false;
        out = { param, ParamReceiver::ccToValue (param, value) };
        return true;
    }

private:
    void bind (int cc, int param) noexcept
    {
        // One CC per parameter: drop the parameter's earlier CC first.
        for (int other = 0; other < numCcs; ++other)
        {
            int16_t expected = static_cast<int16_t> (param);
            if (other != cc)
                table[(std::size_t) other].compare_exchange_strong (expected, int16_t (-1), std::memory_order_acq_rel);
        }
        table[(std::size_t) cc].store (static_cast<int16_t> (param), std::memory_order_release);
        changed (true);
    }

    void changed (bool mapping) noexcept
    {
        if (mapping)
            mappingRevision.fetch_add (1, std::memory_order_acq_rel);
        revision.fetch_add (1, std::memory_order_acq_rel);
    }

    std::array<std::atomic<int16_t>, numCcs> table;
    std::atomic<int> target { -1 };
    std::atomic<std::uint32_t> revision { 0 };
    std::atomic<std::uint32_t> mappingRevision { 0 };

    static_assert (std::atomic<int16_t>::is_always_lock_free, "the CC table must be lock-free");
    static_assert (std::atomic<int>::is_always_lock_free, "the learn target must be lock-free");
    static_assert (std::atomic<std::uint32_t>::is_always_lock_free, "the revision must be lock-free");
    static_assert (state::kParamCount < 32767, "parameter indices fit int16_t");
};
} // namespace nocturne::midi
