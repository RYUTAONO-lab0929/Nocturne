// Nocturne — 64-step polyphonic step sequencer (NOC-SEQ-002, #49). JUCE-free,
// allocation-free.
//
// DOCUMENTED (OM p.41-46, NRPN table p.80): one sequence of up to 64 steps,
// up to 6 notes per step, rests and ties; recorded step by step from the keys
// (a chord grows while at least one key stays down; the tens/increment button
// enters a rest, or ties the held notes one more step per press; the
// bank/decrement button steps back and erases the step); played with the
// Play switch at the clock's BPM and Value (shared with the arpeggiator);
// transposed from middle C while playing (hold Record and press a key, or any
// key with Unison on); saved with the program; the arpeggiator and the
// sequencer exclude each other. The NRPN table gives each step six notes
// (12-108) and six velocities (0-127).
//
// Everything about *how* steps are timed, tied and entered beyond that is
// INFERRED (U-SEQ-1 … U-SEQ-5 in docs/research/UNKNOWN_PARAMETERS.md); the
// rules and the reasons are in docs/specs/SEQUENCER.md.
//
// Sink concept (the engine's own note path, as for the arpeggiator):
//     void noteOn (int note, float velocity);
//     void noteOff (int note);
//
// Per block: beginBlock(), then, between MIDI events, nextTickOffset() /
// processTick(); key and settings events at a sample are handled before the
// tick at that sample. Ticks come from HostClock::forEachStep exactly as the
// arpeggiator's, so the sequence is sample-accurate and block-size independent.
#pragma once

#include <array>
#include <climits>
#include <cstdint>

#include "Arpeggiator.h"
#include "HostClock.h"

namespace nocturne::dsp
{
inline constexpr int kSeqMaxSteps = 64; // OM p.41 (DOCUMENTED)
inline constexpr int kSeqMaxNotes = 6;  // OM p.41 (DOCUMENTED)

enum class SeqStepKind : std::uint8_t
{
    rest, // nothing plays; ends a tie
    note, // 1-6 notes start on the step
    tie   // the notes sounding from the previous step go on through this step
};

struct SeqStep
{
    SeqStepKind kind = SeqStepKind::rest;
    std::uint8_t count = 0;                          // notes in use (note steps only)
    std::array<std::uint8_t, kSeqMaxNotes> notes {}; // MIDI note numbers, in played order
    std::array<std::uint8_t, kSeqMaxNotes> velocities {}; // 1-127

    bool operator== (const SeqStep&) const = default;

    static SeqStep makeRest() noexcept { return {}; }
    static SeqStep makeTie() noexcept
    {
        SeqStep s;
        s.kind = SeqStepKind::tie;
        return s;
    }
    /** Adds a note (velocity 1-127) to a note step; false when full or already in it. */
    bool addNote (int note, int velocity) noexcept
    {
        if (note < 0 || note > 127 || count >= kSeqMaxNotes)
            return false;
        for (int i = 0; i < count; ++i)
            if (notes[(size_t) i] == note)
                return false;
        kind = SeqStepKind::note;
        notes[(size_t) count] = static_cast<std::uint8_t> (note);
        velocities[(size_t) count] = static_cast<std::uint8_t> (velocity < 1 ? 1 : (velocity > 127 ? 127 : velocity));
        ++count;
        return true;
    }
};

/** One sequence: `length` steps (0 = empty, nothing plays). Canonical form
    (sanitize()): every step past the length is a default rest, so two equal
    sequences compare equal. */
struct SeqPattern
{
    int length = 0;
    std::array<SeqStep, kSeqMaxSteps> steps {};

    bool operator== (const SeqPattern&) const = default;

    /** Repairs anything a state file could carry: length into 0..64, unknown
        kinds and note steps without notes become rests, counts into 0..6,
        notes into 0..127, velocities into 1..127, a repeated note dropped,
        unused note slots and every step past the length cleared. */
    void sanitize() noexcept
    {
        length = length < 0 ? 0 : (length > kSeqMaxSteps ? kSeqMaxSteps : length);
        for (int i = 0; i < kSeqMaxSteps; ++i)
        {
            const SeqStep in = steps[(size_t) i];
            SeqStep out;
            if (i < length)
            {
                if (in.kind == SeqStepKind::tie)
                    out = SeqStep::makeTie();
                else if (in.kind == SeqStepKind::note)
                {
                    const int n = in.count > kSeqMaxNotes ? kSeqMaxNotes : in.count;
                    for (int k = 0; k < n; ++k)
                        out.addNote (in.notes[(size_t) k] > 127 ? 127 : in.notes[(size_t) k], in.velocities[(size_t) k]);
                }
            }
            steps[(size_t) i] = out;
        }
    }
};

struct SeqSettings
{
    bool play = false;     // Play switch (seq_on)
    bool record = false;   // Record switch (seq_record)
    bool restTie = false;  // each change = one press of the rest / tie button (seq_rest_tie)
    bool stepBack = false; // each change = one press of step back (seq_step_back)
    bool unison = false;   // Unison on: keys transpose a playing sequence without Record (OM p.43)
    int clockValue = 6;    // index into kArpClockValues, shared with the arpeggiator (OM p.46)

    bool operator== (const SeqSettings&) const = default;
};

/** The arpeggiator and the sequencer exclude each other (OM p.38, p.41). In
    Nocturne the sequencer wins while it plays or records (INFERRED, U-SEQ-4):
    the arpeggiator then acts as if it were off, so keys play along. Hold acts
    as off too: with the arpeggiator off it would be the engine's sustain and
    hold every sequencer note into a wash (the manual's Hold, OM p.49, says
    nothing about the sequencer). The sustain pedal still sustains. */
inline ArpSettings arpWithSequencer (ArpSettings a, const SeqSettings& s) noexcept
{
    if (s.play || s.record)
    {
        a.on = false;
        a.hold = false;
    }
    return a;
}

/** How an edit that lengthens the sequence counts (SequenceStore::edit). */
enum class SeqLengthRule
{
    atLeast, // the sequence must reach the edited step (an edit past the end)
    exact    // the length was set (End Sequence Here)
};

/** How panel edits changed the sequence length (#205 review SF-A), as both
    sides of SequenceStore apply it: an explicit length (End Sequence Here)
    sets it; an edit past the end only needs the sequence to reach that step,
    so it asks for a length of at least n and never shortens a length an NRPN
    raised meanwhile. Each rule counts from the number of the edit that last
    used it; an explicit length drops the minimum asked before it. */
struct SeqLengthEdit
{
    std::uint32_t setEdit = 0; // the last edit that set the length
    int setTo = 0;
    std::uint32_t minEdit = 0; // the last edit that needed a longer sequence
    int atLeast = 0;

    /** `len` after the length edits newer than `applied` (the last edit already applied). */
    int apply (int len, std::uint32_t applied) const noexcept
    {
        if (setEdit > applied)
            len = setTo;
        if (minEdit > applied && len < atLeast)
            len = atLeast;
        return len;
    }
};


class Sequencer
{
public:
    /** Ticks reported per block, as the arpeggiator (any beyond are dropped, never overrun). */
    static constexpr int kMaxTicks = 1024;
    /** Transposition reference: "middle C" (OM p.43) taken as MIDI note 60 (INFERRED). */
    static constexpr int kMiddleC = 60;
    /** Note range of the step-data NRPNs (OM p.80, DOCUMENTED). */
    static constexpr int kNrpnNoteMin = 12, kNrpnNoteMax = 108;

    Sequencer() noexcept { reset(); }

    /** Forgets sounding notes (sends nothing: the caller resets the engine),
        keys, transposition, recording and the clock grid, and the settings,
        so the next block sees every switch as newly set. Keeps the sequence. */
    void reset() noexcept
    {
        settings = {};
        soundingCount = 0;
        currentPos = -1;
        transposeBy = 0;
        consumed.fill (false);
        recordingActive = false;
        endRecordingState();
        recordedChange = false;
        tracker = {};
        origin = 0.0;
        following = false;
        clock = nullptr;
        tickCount = tickIndex = 0;
    }

    const SeqPattern& pattern() const noexcept { return seq; }
    const SeqSettings& getSettings() const noexcept { return settings; }
    bool isPlaying() const noexcept { return settings.play; }
    bool isRecording() const noexcept { return recordingActive; }
    /** Next step recording will write (0-based). */
    int recordCursor() const noexcept { return cursor; }
    int transposition() const noexcept { return transposeBy; }
    int soundingNoteCount() const noexcept { return soundingCount; }
    int soundingNote (int i) const noexcept { return sounding[(size_t) i]; }
    /** Step of the sequence playing now (0-based), -1 before the first step. */
    int currentStep() const noexcept { return currentPos; }

    /** Replaces the sequence (a state or preset load, handed over by the
        message thread). The notes sounding end at once; a recording in
        progress starts over on the loaded sequence; transposition returns to 0. */
    template <typename Sink>
    void setPattern (const SeqPattern& p, Sink& sink) noexcept
    {
        releaseSounding (sink);
        seq = p;
        seq.sanitize();
        currentPos = -1;
        transposeBy = 0;
        recordedChange = false;
        stagingStale = true;
        if (recordingActive)
            beginRecordingState();
    }

    /** Merges a panel edit (#205, handed over by SequenceStore::deliver): the
        steps whose last edit is newer than `applied` (the last edit already
        merged) take the edit's value, and the length follows the length edits
        made since (SeqLengthEdit: set, or at least); the other steps keep what the sequence holds (an NRPN
        change made meanwhile survives). Unlike a load, nothing else changes:
        the notes sounding go on to their gate end, the step position and the
        transposition stay (the position shows none until the next step when
        the sequence was cut short before it), and an edited step plays from
        its next turn. The
        NRPN slots of the edited steps, and of the steps the edit brought
        within the length, start again from them. A recording in
        progress starts over on the edited sequence, as on a load (the panel
        refuses edits during step entry; this closes the gap of an edit made
        just before Record went on). INFERRED (U-SEQ-7). */
    void applyEdit (const SeqPattern& edited,
                    const std::array<std::uint32_t, kSeqMaxSteps>& stepEdit,
                    const SeqLengthEdit& lengthEdit,
                    std::uint32_t applied) noexcept
    {
        const int lengthBefore = seq.length;
        for (int i = 0; i < kSeqMaxSteps; ++i)
            if (stepEdit[(size_t) i] > applied)
                seq.steps[(size_t) i] = edited.steps[(size_t) i];
        seq.length = lengthEdit.apply (seq.length, applied);
        seq.sanitize();
        if (currentPos >= seq.length)
            currentPos = -1; // cut short: no step is playing until the next one
        if (! stagingStale)
            for (int i = 0; i < kSeqMaxSteps; ++i)
                if (stepEdit[(size_t) i] > applied || (i >= lengthBefore && i < seq.length))
                    syncStagedStep (i);
        if (recordingActive)
            beginRecordingState();
    }

    // ------------------------------------------- sequence data over NRPN (#205)
    // The NRPN numbering and printed ranges are DOCUMENTED (OM p.80,
    // midi::applySequenceNrpn decodes them); what the values mean is INFERRED
    // (U-SEQ-6). A change takes effect from the next tick and is published like
    // a recording (takeRecordedChange), so it is saved and the host is told.
    // Ignored while recording, which owns the sequence until it ends.

    /** NRPN 169 Seq Length: 0-63 is a length of 1-64 steps (larger values
        clamp to 64). A longer length brings in the steps received for those
        positions (rests where none were), a shorter one clears the steps past it. */
    void receiveLength (int value) noexcept
    {
        if (recordingActive)
            return;
        syncStaging();
        const int len = (value < 0 ? 0 : (value > kSeqMaxSteps - 1 ? kSeqMaxSteps - 1 : value)) + 1;
        if (len == seq.length)
            return;
        for (int i = seq.length; i < len; ++i)
            seq.steps[(size_t) i] = stagedStep (i, SeqStepKind::rest);
        for (int i = len; i < seq.length; ++i)
            seq.steps[(size_t) i] = {};
        seq.length = len;
        recordedChange = true;
    }

    /** NRPN 256-1023: note (12-108, clamped) or velocity (0-127, clamped) of
        one of a step's six slots. The step plays the slots with velocity 1-127,
        in slot order; velocity 0 leaves a slot out. A step with no slot playing
        is a rest, except that a tie no slot write has made sound stays a tie
        (ties have no NRPN encoding). Ties are not kept otherwise (INFERRED): a
        tie that got a velocity and then lost it is a rest, and a tie past a
        shortened length comes back as a rest. A step past the length is kept
        and enters with a longer length. */
    void receiveStepData (int step, int slot, bool velocity, int value) noexcept
    {
        if (recordingActive || step < 0 || step >= kSeqMaxSteps || slot < 0 || slot >= kSeqMaxNotes)
            return;
        syncStaging();
        auto& st = staging[(size_t) step];
        if (velocity)
            st.velocities[(size_t) slot] = static_cast<std::uint8_t> (value < 0 ? 0 : (value > 127 ? 127 : value));
        else
            st.notes[(size_t) slot] = static_cast<std::uint8_t> (value < kNrpnNoteMin ? kNrpnNoteMin
                                                                 : (value > kNrpnNoteMax ? kNrpnNoteMax : value));
        if (step >= seq.length)
            return;
        const SeqStep s = stagedStep (step, seq.steps[(size_t) step].kind);
        if (s == seq.steps[(size_t) step])
            return;
        seq.steps[(size_t) step] = s;
        recordedChange = true;
    }

    /** True once after recording changed the sequence (the caller publishes it). */
    bool takeRecordedChange() noexcept
    {
        const bool c = recordedChange;
        recordedChange = false;
        return c;
    }

    /** Start of every block: the transport, then the settings as they stand.
        A transport start, stop, seek or loop ends the sounding notes at once;
        following the host the steps then sit on its bar grid, stopped the
        sequence runs on free from its first step (CLOCK.md). */
    template <typename Sink>
    void beginBlock (const HostClock& c, const SeqSettings& s, Sink& sink) noexcept
    {
        clock = &c;
        const bool nowFollowing = c.isFollowingHost();
        const bool jump = nowFollowing != following || (nowFollowing && ! c.isContinuous());
        following = nowFollowing;
        if (jump)
        {
            releaseSounding (sink);
            currentPos = -1;
            origin = following ? 0.0 : c.ppqAt (0);
        }
        tickCount = tickIndex = 0;
        applySettings (s, 0, sink, false);
        regenerateTicks (0);
    }

    /** MIDI Start while the sequence plays (#205, INFERRED): free-running, a
        new run from step 1 at `offset`, as Play off and on at that sample (the
        notes end, the transposition returns to 0, the grid starts here).
        Following the host it does nothing: the host transport wins, and the
        steps stay on its bar grid. Not playing: nothing (Play on starts it). */
    template <typename Sink>
    void restart (int offset, Sink& sink) noexcept
    {
        if (! settings.play || following)
            return;
        releaseSounding (sink);
        transposeBy = 0;
        currentPos = -1;
        startPlayback (offset, true);
    }

    /** Settings changed inside a block (a CC / NRPN at `offset`). */
    template <typename Sink>
    void setSettings (const SeqSettings& s, int offset, Sink& sink) noexcept
    {
        applySettings (s, offset, sink, true);
    }

    /** A key. Returns true when the sequencer takes it (it transposes the
        playing sequence and must not sound); otherwise the caller plays it on
        (to the arpeggiator / engine) — while recording, too, so the key is heard. */
    bool keyOn (int note, float velocity) noexcept
    {
        if (note < 0 || note > 127)
            return false;
        if (! (velocity > 0.0f))
            return keyOff (note);
        if (transposeMode())
        {
            transposeBy = note - kMiddleC; // from the next step on (INFERRED, U-SEQ-3)
            consumed[(size_t) note] = true;
            return true;
        }
        consumed[(size_t) note] = false;
        if (recordingActive)
            recordKey (note, velocity);
        return false;
    }

    /** A key released. Returns true when its key-on was taken (do not pass it on). */
    bool keyOff (int note) noexcept
    {
        if (note < 0 || note > 127)
            return false;
        if (consumed[(size_t) note])
        {
            consumed[(size_t) note] = false;
            return true;
        }
        if (recordingActive && recDown[(size_t) note])
        {
            recDown[(size_t) note] = false;
            if (--downCount == 0)
                commitPending(); // all keys up: the chord is a step (INFERRED from OM p.42)
        }
        return false;
    }

    /** All Notes Off / All Sound Off: the sequencer's notes end at once; while
        recording, the keys count as released. Playback goes on. */
    template <typename Sink>
    void allNotesOff (Sink& sink) noexcept
    {
        releaseSounding (sink);
        if (recordingActive)
        {
            commitPending();
            recDown.fill (false);
            downCount = 0;
        }
    }

    /** Sample offset of the next tick in this block, INT_MAX when none. */
    int nextTickOffset() const noexcept { return tickIndex < tickCount ? ticks[(size_t) tickIndex].offset : INT_MAX; }

    /** Plays the tick at nextTickOffset(): a step starts its notes (after
        ending the previous ones), a tie lets them go on, a rest ends them; at
        half the step the notes end unless the next step is a tie. */
    template <typename Sink>
    void processTick (Sink& sink) noexcept
    {
        if (tickIndex >= tickCount)
            return;
        const auto k = ticks[(size_t) tickIndex++].k;
        if (! settings.play || seq.length == 0)
        {
            releaseSounding (sink);
            return;
        }
        const bool swing = clockValue().swing;
        const std::int64_t cycle = swing ? 6 : 2;
        // As the arpeggiator: a tick is half a step (straight) or a third of
        // one (swing, the pair long-short 2:1); gate 50 % (INFERRED, U-SEQ-1).
        const auto phase = static_cast<int> (((k % cycle) + cycle) % cycle);
        const bool step = swing ? (phase == 0 || phase == 4) : phase == 0;
        const bool gateEnd = swing ? (phase == 2 || phase == 5) : phase == 1;
        if (gateEnd)
        {
            if (! nextIsTie())
                releaseSounding (sink);
            return;
        }
        if (! step)
            return;
        const std::int64_t pair = floorDiv (k, cycle);
        const std::int64_t stepIndex = swing ? 2 * pair + (phase == 4 ? 1 : 0) : pair;
        const auto len = static_cast<std::int64_t> (seq.length);
        currentPos = static_cast<int> (((stepIndex % len) + len) % len);
        const SeqStep& st = seq.steps[(size_t) currentPos];
        if (st.kind == SeqStepKind::tie && soundingCount > 0)
            return; // the notes go on
        releaseSounding (sink);
        if (st.kind != SeqStepKind::note)
            return;
        for (int i = 0; i < st.count; ++i)
        {
            const int n = st.notes[(size_t) i] + transposeBy;
            if (n < 0 || n > 127)
                continue; // transposed off the MIDI range: left out (INFERRED)
            sounding[(size_t) soundingCount++] = n;
            // The same float the plug-in gets for a played MIDI velocity byte.
            sink.noteOn (n, static_cast<float> (st.velocities[(size_t) i]) * (1.0f / 127.0f));
        }
    }

private:
    struct Tick
    {
        int offset;
        std::int64_t k;
    };

    static std::int64_t floorDiv (std::int64_t a, std::int64_t b) noexcept
    {
        const std::int64_t q = a / b;
        return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
    }

    const ArpClockValue& clockValue() const noexcept { return kArpClockValues[(size_t) settings.clockValue]; }

    bool transposeMode() const noexcept { return settings.play && (settings.record || settings.unison); }
    static bool recordMode (const SeqSettings& s) noexcept { return s.record && ! s.play; }

    bool nextIsTie() const noexcept
    {
        if (currentPos < 0 || seq.length == 0 || soundingCount == 0)
            return false;
        return seq.steps[(size_t) ((currentPos + 1) % seq.length)].kind == SeqStepKind::tie;
    }

    template <typename Sink>
    void applySettings (SeqSettings s, int offset, Sink& sink, bool midBlock) noexcept
    {
        s.clockValue = s.clockValue < 0 ? 0 : (s.clockValue >= kArpClockValueCount ? kArpClockValueCount - 1 : s.clockValue);
        const SeqSettings old = settings;
        if (s == old)
            return;
        settings = s;
        const bool wasRec = recordMode (old), nowRec = recordMode (s);
        // A press counts only while recording before and after it, so a load
        // or the first block (record switching too) never enters a step.
        if (wasRec && nowRec)
        {
            if (s.stepBack != old.stepBack)
                stepBack();
            if (s.restTie != old.restTie)
                restOrTie();
        }
        if (wasRec && ! nowRec)
        {
            commitPending(); // a chord still held when recording ends is kept (INFERRED)
            recordingActive = false;
            endRecordingState();
        }
        else if (! wasRec && nowRec)
        {
            recordingActive = true;
            beginRecordingState();
        }
        if (! old.play && s.play)
        {
            transposeBy = 0; // a new run starts untransposed (INFERRED, U-SEQ-3)
            currentPos = -1;
            startPlayback (offset, midBlock);
        }
        else if (old.play && ! s.play)
        {
            releaseSounding (sink);
            currentPos = -1;
            if (midBlock)
                tickCount = tickIndex = 0;
        }
        else if (midBlock && s.play && s.clockValue != old.clockValue)
            regenerateTicks (offset); // the new rate starts on its own grid
    }

    /** Following the host, the steps sit on its bar grid (step = grid index
        modulo the length); free-running, the grid starts here, so step 1
        sounds at once. */
    void startPlayback (int offset, bool regenerate) noexcept
    {
        if (clock == nullptr)
            return;
        if (! following)
            origin = clock->ppqAt (offset);
        if (regenerate)
            regenerateTicks (offset);
    }

    void regenerateTicks (int from) noexcept
    {
        tickCount = tickIndex = 0;
        if (clock == nullptr || ! settings.play || seq.length == 0)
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
        for (int i = 0; i < soundingCount; ++i)
            sink.noteOff (sounding[(size_t) i]);
        soundingCount = 0;
    }

    // ------------------------------------------------------------ recording

    void beginRecordingState() noexcept
    {
        cursor = 0;
        fresh = true; // the old sequence goes when the first step is entered
        pending = {};
        pendingOpen = false;
        recDown.fill (false);
        downCount = 0;
    }

    void endRecordingState() noexcept
    {
        cursor = 0;
        fresh = false;
        pending = {};
        pendingOpen = false;
        recDown.fill (false);
        downCount = 0;
    }

    void recordKey (int note, float velocity) noexcept
    {
        if (! recDown[(size_t) note])
        {
            recDown[(size_t) note] = true;
            ++downCount;
        }
        // Velocity byte as MIDI carries it (1-127).
        auto v = static_cast<int> (velocity * 127.0f + 0.5f);
        v = v < 1 ? 1 : (v > 127 ? 127 : v);
        if (pending.addNote (note, v)) // a 7th key or a repeated one adds nothing (INFERRED)
            pendingOpen = true;
    }

    void commitPending() noexcept
    {
        if (pendingOpen)
            appendStep (pending);
        pending = {};
        pendingOpen = false;
    }

    /** Rest / tie button (OM p.42): with no key down a rest; with keys down
        the chord held is entered (if not yet) and one tie step follows. */
    void restOrTie() noexcept
    {
        if (downCount == 0)
        {
            commitPending();
            appendStep (SeqStep::makeRest());
            return;
        }
        commitPending();
        appendStep (SeqStep::makeTie());
    }

    /** Step back (OM p.44): erases the last step entered (and the chord being
        held, if any); the steps after it were already gone. */
    void stepBack() noexcept
    {
        pending = {};
        pendingOpen = false;
        if (fresh || cursor == 0)
            return;
        --cursor;
        seq.steps[(size_t) cursor] = {};
        seq.length = cursor;
        recordedChange = true;
        stagingStale = true;
    }

    // ------------------------------------------------------------ NRPN data

    /** The six slots of a step as the NRPNs address them: each slot keeps its
        note while its velocity is 0, so a note and its velocity may arrive in
        either order (a dump sends every step's note 1, then every velocity 1). */
    struct StagedStep
    {
        std::array<std::uint8_t, kSeqMaxNotes> notes {};
        std::array<std::uint8_t, kSeqMaxNotes> velocities {};
    };

    /** After a load or a recording the slots of every step start again from
        the sequence: a note step's notes in slots 1..count, the other slots
        empty (middle C, velocity 0, INFERRED); steps past the length (rests in
        the canonical form) get empty slots, so what was received for them
        before is gone. Between loads and recordings, steps past the length
        keep what was received. */
    void syncStaging() noexcept
    {
        if (! stagingStale)
            return;
        stagingStale = false;
        for (int i = 0; i < kSeqMaxSteps; ++i)
            syncStagedStep (i);
    }

    /** One step's slots from the sequence (syncStaging; a panel edit of the step). */
    void syncStagedStep (int i) noexcept
    {
        const SeqStep& st = seq.steps[(size_t) i];
        auto& sl = staging[(size_t) i];
        sl.notes.fill (static_cast<std::uint8_t> (kMiddleC));
        sl.velocities.fill (0);
        if (i < seq.length && st.kind == SeqStepKind::note)
            for (int k = 0; k < st.count; ++k)
            {
                sl.notes[(size_t) k] = st.notes[(size_t) k];
                sl.velocities[(size_t) k] = st.velocities[(size_t) k];
            }
    }

    /** The step the slots make: their notes with velocity 1-127 (a repeated
        note once); none: a tie stays a tie, anything else is a rest. */
    SeqStep stagedStep (int i, SeqStepKind was) const noexcept
    {
        const auto& sl = staging[(size_t) i];
        SeqStep s;
        for (int k = 0; k < kSeqMaxNotes; ++k)
            if (sl.velocities[(size_t) k] > 0)
                s.addNote (sl.notes[(size_t) k], sl.velocities[(size_t) k]);
        if (s.count == 0 && was == SeqStepKind::tie)
            return SeqStep::makeTie();
        return s;
    }

    void appendStep (const SeqStep& s) noexcept
    {
        if (fresh)
        {
            seq = {};
            fresh = false;
            recordedChange = true;
        }
        if (cursor >= kSeqMaxSteps)
            return; // full: further entries are ignored (INFERRED)
        seq.steps[(size_t) cursor++] = s;
        seq.length = cursor;
        recordedChange = true;
        stagingStale = true;
    }

    SeqPattern seq;
    SeqSettings settings;
    std::array<int, kSeqMaxNotes> sounding {};
    int soundingCount = 0;
    int currentPos = -1;
    int transposeBy = 0;
    std::array<bool, 128> consumed {}; // keys taken for transposition, whose note-off is taken too

    bool recordingActive = false;
    bool fresh = false;
    int cursor = 0;
    SeqStep pending;
    bool pendingOpen = false;
    std::array<bool, 128> recDown {};
    int downCount = 0;
    bool recordedChange = false;

    std::array<StagedStep, kSeqMaxSteps> staging {};
    bool stagingStale = true;

    const HostClock* clock = nullptr;
    HostClock::StepTracker tracker;
    double origin = 0.0;
    bool following = false;
    std::array<Tick, kMaxTicks> ticks {};
    int tickCount = 0, tickIndex = 0;
};
} // namespace nocturne::dsp
