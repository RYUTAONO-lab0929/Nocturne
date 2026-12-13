// Nocturne — Unison chord memory (NOC-VOICE-002 part 2, #32), JUCE-free.
//
// The chord is up to six MIDI notes, stored with the program as plain
// parameters (unison_chord_size, unison_chord_note1..6) in the order they
// were captured. In Chord unison mode each key plays the chord moved so that
// its lowest note lands on the key (reference note INFERRED, U-UNI-2).
//
// Capture (Chord Learn): the audio thread sees the notes, but only the
// message thread may write parameters safely. ChordCapture collects the keys
// pressed while learning on the audio thread and, when learning ends,
// publishes them through one lock-free 64-bit atomic; the message thread
// takes them and writes the parameters.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

namespace nocturne::dsp
{
struct Chord
{
    static constexpr int kMaxNotes = 6;
    int size = 0;                          // 0 = no chord stored
    std::array<int, kMaxNotes> notes {};   // MIDI notes 0..127, capture order

    /** Lowest stored note: the note that lands on the key played. */
    int reference() const noexcept
    {
        int lo = 127;
        for (int i = 0; i < std::clamp (size, 0, kMaxNotes); ++i)
            lo = std::min (lo, notes[(size_t) i]);
        return lo;
    }

    /** Note voice i plays for `key`: the chord moved by key - reference().
        Notes past the MIDI range fold back by octaves (INFERRED, U-UNI-2). */
    int noteFor (int i, int key) const noexcept
    {
        int n = key + notes[(size_t) i] - reference();
        while (n > 127)
            n -= 12;
        while (n < 0)
            n += 12;
        return n;
    }

    bool operator== (const Chord& o) const noexcept
    {
        if (size != o.size)
            return false;
        for (int i = 0; i < size; ++i)
            if (notes[(size_t) i] != o.notes[(size_t) i])
                return false;
        return true;
    }
};

class ChordCapture
{
public:
    /** Audio thread, once per block before its MIDI. Turning learning on
        starts an empty capture; turning it off publishes what was captured
        (nothing when no key was pressed: the stored chord is kept). The
        switch is read once per block: off and on again inside one block is
        not seen (the capture simply continues). A discard() since the last
        block drops the capture first, so it is never published. */
    void setLearning (bool on) noexcept
    {
        const auto e = epoch.load (std::memory_order_acquire);
        if (e != seenEpoch)
        {
            seenEpoch = e; // a state was restored: forget what was collected
            count = 0;
        }
        if (on && ! learning)
            count = 0;
        if (! on && learning && count > 0)
            publish();
        learning = on;
    }
    bool isLearning() const noexcept { return learning; }

    /** Audio thread: a key pressed (velocity > 0). While learning, the first
        six different keys are kept, in the order pressed; a key released
        stays in the chord (keys can be entered one at a time). Capture rules
        INFERRED (U-UNI-3). */
    void noteOn (int note) noexcept
    {
        if (! learning || note < 0 || note > 127 || count >= Chord::kMaxNotes)
            return;
        for (int i = 0; i < count; ++i)
            if (captured[(size_t) i] == note)
                return;
        captured[(size_t) count++] = note;
    }

    /** Message thread (state restore, undo): drops the capture in progress
        and any capture published but not yet taken, so it cannot overwrite
        the chord just loaded. A capture the audio thread publishes later
        still carries the old epoch, so take() refuses it too. */
    void discard() noexcept { epoch.fetch_add (1, std::memory_order_acq_rel); }

    /** Message thread: true (and the chord) when a capture was published
        since the last call and since the last discard(). */
    bool take (Chord& out) noexcept
    {
        const auto word = published.load (std::memory_order_acquire);
        const auto gen = static_cast<uint32_t> ((word >> kGenShift) & kGenMask);
        const auto wordEpoch = static_cast<uint32_t> (word >> kEpochShift);
        if (gen == 0 || gen == taken)
            return false;
        taken = gen;
        if (wordEpoch != (epoch.load (std::memory_order_acquire) & kEpochMask))
            return false; // collected before a restore
        out.size = static_cast<int> ((word >> 42) & 0x7u);
        for (int i = 0; i < Chord::kMaxNotes; ++i)
            out.notes[(size_t) i] = static_cast<int> ((word >> (7 * i)) & 0x7Fu);
        return true;
    }

private:
    // Word layout: 6 x 7 bits of notes, 3 bits of size, an 11-bit generation
    // (0 = nothing published) and the 8-bit discard epoch it was collected in.
    static constexpr int kGenShift = 45, kEpochShift = 56;
    static constexpr uint32_t kGenMask = 0x7FFu, kEpochMask = 0xFFu;
    void publish() noexcept
    {
        generation = (generation + 1) & kGenMask;
        if (generation == 0)
            generation = 1;
        uint64_t word = static_cast<uint64_t> (seenEpoch & kEpochMask) << kEpochShift;
        word |= static_cast<uint64_t> (generation) << kGenShift;
        word |= static_cast<uint64_t> (count) << 42;
        for (int i = 0; i < count; ++i)
            word |= static_cast<uint64_t> (captured[(size_t) i] & 0x7F) << (7 * i);
        published.store (word, std::memory_order_release);
    }

    // Audio thread only.
    bool learning = false;
    int count = 0;
    std::array<int, Chord::kMaxNotes> captured {};
    uint32_t generation = 0;
    uint32_t seenEpoch = 0;
    // Message thread only.
    uint32_t taken = 0;
    // Shared.
    std::atomic<uint64_t> published { 0 };
    std::atomic<uint32_t> epoch { 0 };
    static_assert (std::atomic<uint64_t>::is_always_lock_free);
};
} // namespace nocturne::dsp
