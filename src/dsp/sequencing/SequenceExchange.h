// Nocturne — lock-free hand-over of the sequence between the message thread
// and the audio thread (NOC-SEQ-002, #49). JUCE-free, allocation-free.
//
// The sequence (64 steps x 6 notes) is program data, not automatable
// parameters, so it cannot ride on the parameter atomics. Two single-producer
// single-consumer triple buffers carry whole copies:
//   toAudio    state / preset loads (message side writes, audio thread reads
//              at the start of a block);
//   fromAudio  sequences changed by recording (audio thread writes after a
//              block, message side reads for saving).
// Neither side ever waits for the other or allocates. Each copy carries the
// epoch of the load it is based on, so a recording made before a load cannot
// overwrite the loaded sequence on the message side.
//
// Writers of toAudio must be serialised by the caller (the processor holds a
// mutex on the message side; the audio thread never takes it).
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

#include "Sequencer.h"

namespace nocturne::dsp
{
/** Classic triple buffer: the writer fills its own slot and swaps it into the
    middle; the reader swaps the middle out when it holds something new. One
    writer thread and one reader thread at a time. */
template <typename T>
class TripleBuffer
{
public:
    /** Writer: fill writeSlot(), then publish(). */
    T& writeSlot() noexcept { return slots[(size_t) writeIndex]; }
    void publish() noexcept
    {
        writeIndex = static_cast<std::uint8_t> (middle.exchange (static_cast<std::uint8_t> (writeIndex | kFresh),
                                                                 std::memory_order_acq_rel)
                                                & kIndexMask);
    }

    /** Reader: true when a newer value was published; it is then in readSlot(). */
    bool acquire() noexcept
    {
        if ((middle.load (std::memory_order_relaxed) & kFresh) == 0)
            return false;
        readIndex = static_cast<std::uint8_t> (middle.exchange (readIndex, std::memory_order_acq_rel) & kIndexMask);
        return true;
    }
    const T& readSlot() const noexcept { return slots[(size_t) readIndex]; }

private:
    static constexpr std::uint8_t kFresh = 0x4, kIndexMask = 0x3;
    std::array<T, 3> slots {};
    std::atomic<std::uint8_t> middle { 1 };
    std::uint8_t writeIndex = 0; // writer only
    std::uint8_t readIndex = 2;  // reader only
    static_assert (std::atomic<std::uint8_t>::is_always_lock_free);
};

struct SeqSlot
{
    SeqPattern pattern;
    std::uint32_t epoch = 0;
};

class SequenceExchange
{
public:
    // Message side (serialised by the caller).
    void post (const SeqPattern& p, std::uint32_t epoch) noexcept
    {
        auto& s = toAudio.writeSlot();
        s.pattern = p;
        s.epoch = epoch;
        toAudio.publish();
    }
    /** Newest recorded sequence, if any since the last call. */
    const SeqSlot* collect() noexcept { return fromAudio.acquire() ? &fromAudio.readSlot() : nullptr; }

    // Audio thread.
    /** Newest loaded sequence, if any since the last call. */
    const SeqSlot* receive() noexcept { return toAudio.acquire() ? &toAudio.readSlot() : nullptr; }
    void publish (const SeqPattern& p, std::uint32_t epoch) noexcept
    {
        auto& s = fromAudio.writeSlot();
        s.pattern = p;
        s.epoch = epoch;
        fromAudio.publish();
    }

private:
    TripleBuffer<SeqSlot> toAudio, fromAudio;
};

/** The sequence as saved, with its hand-over (NocturneProcessor and the soak
    rig both use it). Message-side calls (set, get, collect) must be serialised
    by the caller; the audio thread uses receive() and publish() only. */
class SequenceStore
{
public:
    /** A load (state, preset, setSequence): the saved sequence, handed to the
        audio thread at its next block start under a new epoch. */
    void set (const SeqPattern& p) noexcept
    {
        // A recording still in flight carries an older epoch: collect() drops it.
        saved = p;
        saved.sanitize();
        exchange.post (saved, ++epoch);
        unreported = false; // a recording taken before the load is gone with it
    }
    /** The saved sequence, after taking any recording on the current epoch. */
    const SeqPattern& get() noexcept
    {
        collect();
        return saved;
    }
    /** Takes what recording published. Only a recording made on the sequence
        last loaded counts: one tagged with an older epoch (made before the
        audio thread took the newest load) is dropped. True when the saved
        sequence changed. */
    bool collect() noexcept
    {
        const auto* rec = exchange.collect();
        if (rec == nullptr || rec->epoch != epoch || rec->pattern == saved)
            return false;
        saved = rec->pattern;
        unreported = true;
        return true;
    }
    /** An edit from the panel's step editor (#205; message side, like set()):
        `change` is applied to the saved sequence (after taking any recording
        on the current epoch), and a sequence that differs is handed to the
        audio thread as a load is, under a new epoch, and counts as a change
        to report (takeUnreportedChange), as a recording does. A recording or
        NRPN edit still in flight is dropped, as by a load. True when the
        saved sequence changed. */
    template <typename Change>
    bool edit (Change&& change)
    {
        collect();
        SeqPattern next = saved;
        change (next);
        next.sanitize();
        if (next == saved)
            return false;
        saved = next;
        exchange.post (saved, ++epoch);
        unreported = true;
        return true;
    }
    /** True once after recording (or an edit) changed the saved sequence, whichever call
        took the change (collect(), or get() for a save), until it is reported
        or a load replaces the sequence (#205). */
    bool takeUnreportedChange() noexcept
    {
        const bool c = unreported;
        unreported = false;
        return c;
    }

    // Audio thread.
    /** A newer load, if any: play it from now on (its epoch tags recordings). */
    const SeqSlot* receive() noexcept
    {
        const auto* s = exchange.receive();
        if (s != nullptr)
            audioEpoch = s->epoch;
        return s;
    }
    /** A sequence changed by recording, tagged with the epoch it was made on. */
    void publish (const SeqPattern& p) noexcept { exchange.publish (p, audioEpoch); }

private:
    SequenceExchange exchange;
    SeqPattern saved;            // message side
    std::uint32_t epoch = 0;     // message side: the newest load
    bool unreported = false;     // message side: changed by recording, not yet reported
    std::uint32_t audioEpoch = 0; // audio thread: the load it plays
};
} // namespace nocturne::dsp
