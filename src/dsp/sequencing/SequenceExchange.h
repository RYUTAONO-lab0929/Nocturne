// Nocturne — lock-free hand-over of the sequence between the message thread
// and the audio thread (NOC-SEQ-002, #49; panel edits #205). JUCE-free,
// allocation-free.
//
// The sequence (64 steps x 6 notes) is program data, not automatable
// parameters, so it cannot ride on the parameter atomics. Three single-producer
// single-consumer triple buffers carry whole copies:
//   toAudio    state / preset loads (message side writes, audio thread reads
//              at the start of a block);
//   edits      the panel's step edits (message side writes, audio thread reads
//              at the start of a block, just before toAudio);
//   fromAudio  sequences changed by recording or the sequence NRPNs (audio
//              thread writes after a block, message side reads for saving).
// Neither side ever waits for the other or allocates. Each copy carries the
// epoch of the load it is based on, so a recording made before a load cannot
// overwrite the loaded sequence on the message side.
//
// Edits are merged, not loaded (#205 review S1): each edit has a sequence
// number, each step (and the length) remembers the number of the last edit
// that changed it, and the audio thread acknowledges the last edit it applied
// in everything it publishes. The audio thread applies only the steps edited
// after its acknowledgement; the message side, collecting a recording or NRPN
// change, keeps its own value only for the steps edited after the change's
// acknowledgement. Both sides apply the same rule, so a concurrent NRPN change
// to another step (or to the same step after the edit was applied) is never
// lost, and both end with the same sequence.
//
// Writers of toAudio and edits must be serialised by the caller (the
// processor holds a mutex on the message side; the audio thread never takes it).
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
    std::uint32_t editAck = 0; // fromAudio: the last edit applied to the sequence published
};

/** One panel edit as the audio thread receives it: the message side's whole
    sequence, and per step (and for the length) the number of the last edit
    that changed it (0: no edit since the load). */
struct SeqEditSlot
{
    SeqPattern pattern;
    std::array<std::uint32_t, kSeqMaxSteps> stepEdit {};
    SeqLengthEdit lengthEdit;
    std::uint32_t epoch = 0;
    std::uint32_t seq = 0; // this edit's number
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
    SeqEditSlot& editSlot() noexcept { return edits.writeSlot(); }
    void postEdit() noexcept { edits.publish(); }
    /** Newest recorded sequence, if any since the last call. */
    const SeqSlot* collect() noexcept { return fromAudio.acquire() ? &fromAudio.readSlot() : nullptr; }

    // Audio thread.
    /** Newest loaded sequence, if any since the last call. */
    const SeqSlot* receive() noexcept { return toAudio.acquire() ? &toAudio.readSlot() : nullptr; }
    /** Newest edit, if any since the last call. Read it before receive(): an
        edit published after a load is then always seen with that load (read
        after it, a load and its edit posted between the two reads would show
        the edit without its load, and the edit would be dropped for good). */
    const SeqEditSlot* receiveEdit() noexcept { return edits.acquire() ? &edits.readSlot() : nullptr; }
    void publish (const SeqPattern& p, std::uint32_t epoch, std::uint32_t editAck = 0) noexcept
    {
        auto& s = fromAudio.writeSlot();
        s.pattern = p;
        s.epoch = epoch;
        s.editAck = editAck;
        fromAudio.publish();
    }

private:
    TripleBuffer<SeqSlot> toAudio, fromAudio;
    TripleBuffer<SeqEditSlot> edits;
};

/** The sequence as saved, with its hand-over (NocturneProcessor and the soak
    rig both use it). Message-side calls (set, get, collect, edit) must be
    serialised by the caller; the audio thread uses deliver() and
    publish() only. */
class SequenceStore
{
public:
    /** A load (state, preset, setSequence): the saved sequence, handed to the
        audio thread at its next block start under a new epoch. */
    void set (const SeqPattern& p) noexcept
    {
        // A recording or edit still in flight carries an older epoch: both sides drop it.
        saved = p;
        saved.sanitize();
        exchange.post (saved, ++epoch);
        unreported = false; // a recording taken before the load is gone with it
        stepEdit.fill (0);  // the edits before the load are gone too
        lengthEdit = {};
    }
    /** The saved sequence, after taking any recording on the current epoch. */
    const SeqPattern& get() noexcept
    {
        collect();
        return saved;
    }
    /** Takes what recording or an NRPN change published. Only a change made
        on the sequence last loaded counts: one tagged with an older epoch
        (made before the audio thread took the newest load) is dropped. The
        steps (and the length) edited after the change's acknowledgement keep
        the edit, which the audio thread applies after it. True when the saved
        sequence changed. */
    bool collect() noexcept
    {
        const auto* rec = exchange.collect();
        if (rec == nullptr || rec->epoch != epoch)
            return false;
        SeqPattern merged = rec->pattern;
        for (int i = 0; i < kSeqMaxSteps; ++i)
            if (stepEdit[(size_t) i] > rec->editAck)
                merged.steps[(size_t) i] = saved.steps[(size_t) i];
        merged.length = lengthEdit.apply (rec->pattern.length, rec->editAck);
        merged.sanitize();
        if (merged == saved)
            return false;
        saved = merged;
        unreported = true;
        return true;
    }
    /** An edit from the panel's step editor (#205; message side, like set()):
        `change` is applied to the saved sequence (after taking any recording
        or NRPN change), and the steps and length it changed are handed to the
        audio thread to be merged into the sequence it plays (no load: the
        notes sounding, the step position and the transposition go on). A
        longer length counts as "at least" unless `rule` is exact (an
        explicit length, End Sequence Here); a shorter one is always exact
        (SeqLengthEdit). A change counts as one to report
        (takeUnreportedChange), as a recording does. True when the saved
        sequence changed. */
    template <typename Change>
    bool edit (Change&& change, SeqLengthRule rule = SeqLengthRule::atLeast)
    {
        collect();
        SeqPattern next = saved;
        change (next);
        next.sanitize();
        if (next == saved)
            return false;
        ++editSeq;
        for (int i = 0; i < kSeqMaxSteps; ++i)
            if (! (next.steps[(size_t) i] == saved.steps[(size_t) i]))
                stepEdit[(size_t) i] = editSeq;
        if (next.length > saved.length && rule == SeqLengthRule::atLeast)
        {
            lengthEdit.minEdit = editSeq;
            lengthEdit.atLeast = next.length;
        }
        else if (next.length != saved.length)
        {
            lengthEdit.setEdit = editSeq;
            lengthEdit.setTo = next.length;
            lengthEdit.atLeast = 0; // a minimum asked before is replaced
        }
        saved = next;
        auto& slot = exchange.editSlot();
        slot.pattern = saved;
        slot.stepEdit = stepEdit;
        slot.lengthEdit = lengthEdit;
        slot.epoch = epoch;
        slot.seq = editSeq;
        exchange.postEdit();
        unreported = true;
        return true;
    }
    /** True once after recording, an NRPN change or an edit changed the saved
        sequence, whichever call took the change (collect(), or get() for a
        save), until it is reported or a load replaces the sequence (#205). */
    bool takeUnreportedChange() noexcept
    {
        const bool c = unreported;
        unreported = false;
        return c;
    }

    // Audio thread.
    /** The start of an audio block: a newer load replaces the sequence (its
        epoch tags what is published from now on), then a newer edit made on
        that load is merged into it (an edit made before a newer load is
        dropped). The edit slot is read first (see
        SequenceExchange::receiveEdit). `between` runs between the two reads:
        a test seam, so a test can post from the message side there. */
    template <typename Sink, typename Between>
    void deliver (Sequencer& seq, Sink& sink, Between&& between) noexcept
    {
        const auto* e = exchange.receiveEdit();
        between();
        if (const auto* loaded = exchange.receive())
        {
            audioEpoch = loaded->epoch;
            seq.setPattern (loaded->pattern, sink);
        }
        if (e != nullptr && e->epoch == audioEpoch)
        {
            seq.applyEdit (e->pattern, e->stepEdit, e->lengthEdit, audioAck);
            audioAck = e->seq;
        }
    }
    template <typename Sink>
    void deliver (Sequencer& seq, Sink& sink) noexcept
    {
        deliver (seq, sink, [] {});
    }
    /** A sequence changed by recording or NRPN, tagged with the epoch it was
        made on and the last edit applied to it. */
    void publish (const SeqPattern& p) noexcept { exchange.publish (p, audioEpoch, audioAck); }

private:
    SequenceExchange exchange;
    SeqPattern saved;            // message side
    std::uint32_t epoch = 0;     // message side: the newest load
    bool unreported = false;     // message side: changed, not yet reported
    std::uint32_t editSeq = 0;   // message side: the newest edit's number
    std::array<std::uint32_t, kSeqMaxSteps> stepEdit {}; // message side: last edit per step
    SeqLengthEdit lengthEdit;                           // message side: the length edits
    std::uint32_t audioEpoch = 0; // audio thread: the load it plays
    std::uint32_t audioAck = 0;   // audio thread: the last edit applied
};
} // namespace nocturne::dsp
