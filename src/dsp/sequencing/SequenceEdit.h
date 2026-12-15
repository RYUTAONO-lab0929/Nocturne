// Nocturne — editing the step sequence from the panel's step editor (#205).
// JUCE-free; message thread only (the result is handed to the audio thread
// through SequenceStore::edit, the same triple buffer as a load).
//
// The hardware has no on-screen editor: its sequence is entered step by step
// from the keys (OM p.42-44, DOCUMENTED). Every rule below is a Nocturne
// decision (INFERRED, U-SEQ-7 in docs/research/UNKNOWN_PARAMETERS.md):
//   - editing a step past the end lengthens the sequence to that step, the
//     steps in between becoming rests;
//   - a note entered from the panel gets velocity 100 (kEditVelocity), or the
//     velocity of the step's first note when the step already plays notes;
//   - a step that loses its last note becomes a rest;
//   - transposing moves every note of a step, or nothing when a note would
//     leave 0..127.
#pragma once

#include "Sequencer.h"

namespace nocturne::dsp::seqedit
{
/** Velocity of a note entered from the panel, which has no key velocity (INFERRED). */
inline constexpr int kEditVelocity = 100;
/** Note a new note step starts on when no earlier step has a note (middle C, as kMiddleC). */
inline constexpr int kDefaultNote = Sequencer::kMiddleC;

inline bool validStep (int i) noexcept { return i >= 0 && i < kSeqMaxSteps; }

/** Makes step `i` part of the sequence: past the end, the length grows to
    i + 1 and the new steps before it are rests. */
inline void reach (SeqPattern& p, int i) noexcept
{
    if (! validStep (i) || i < p.length)
        return;
    for (int k = p.length; k <= i; ++k)
        p.steps[(size_t) k] = SeqStep::makeRest();
    p.length = i + 1;
}

inline void setRest (SeqPattern& p, int i) noexcept
{
    if (! validStep (i))
        return;
    reach (p, i);
    p.steps[(size_t) i] = SeqStep::makeRest();
}

inline void setTie (SeqPattern& p, int i) noexcept
{
    if (! validStep (i))
        return;
    reach (p, i);
    p.steps[(size_t) i] = SeqStep::makeTie();
}

/** Velocity for a note added to step `i`: its first note's, else kEditVelocity. */
inline int velocityFor (const SeqPattern& p, int i) noexcept
{
    const auto& s = p.steps[(size_t) i];
    return i < p.length && s.kind == SeqStepKind::note && s.count > 0 ? (int) s.velocities[0] : kEditVelocity;
}

/** Step `i` plays `note` alone. */
inline void setNote (SeqPattern& p, int i, int note) noexcept
{
    if (! validStep (i) || note < 0 || note > 127)
        return;
    const int vel = velocityFor (p, i);
    reach (p, i);
    SeqStep s;
    s.addNote (note, vel);
    p.steps[(size_t) i] = s;
}

/** Adds `note` to step `i` (a rest or a tie becomes a note step), or removes it
    when the step plays it already; a step left without notes is a rest. False
    when nothing changed (a seventh note). */
inline bool toggleNote (SeqPattern& p, int i, int note) noexcept
{
    if (! validStep (i) || note < 0 || note > 127)
        return false;
    const int vel = velocityFor (p, i);
    reach (p, i);
    auto& s = p.steps[(size_t) i];
    if (s.kind != SeqStepKind::note)
        s = SeqStep::makeRest();
    for (int k = 0; k < s.count; ++k)
        if (s.notes[(size_t) k] == note)
        {
            SeqStep out;
            for (int j = 0; j < s.count; ++j)
                if (j != k)
                    out.addNote (s.notes[(size_t) j], s.velocities[(size_t) j]);
            s = out; // no notes left: a rest
            return true;
        }
    return s.addNote (note, vel);
}

/** Moves every note of step `i` by `semitones`. False (and nothing changes)
    for a step without notes, or when a note would leave 0..127. */
inline bool transpose (SeqPattern& p, int i, int semitones) noexcept
{
    if (! validStep (i) || i >= p.length)
        return false;
    auto& s = p.steps[(size_t) i];
    if (s.kind != SeqStepKind::note || s.count == 0)
        return false;
    for (int k = 0; k < s.count; ++k)
    {
        const int n = (int) s.notes[(size_t) k] + semitones;
        if (n < 0 || n > 127)
            return false;
    }
    for (int k = 0; k < s.count; ++k)
        s.notes[(size_t) k] = static_cast<std::uint8_t> ((int) s.notes[(size_t) k] + semitones);
    return true;
}

/** The sequence ends after `length` steps (clamped to 1..64): new steps are
    rests, the steps past the end are cleared. */
inline void setLength (SeqPattern& p, int length) noexcept
{
    length = length < 1 ? 1 : (length > kSeqMaxSteps ? kSeqMaxSteps : length);
    if (length > p.length)
        reach (p, length - 1);
    for (int k = length; k < kSeqMaxSteps; ++k)
        p.steps[(size_t) k] = SeqStep::makeRest();
    p.length = length;
}

/** The note a new note step at `i` starts on: the first note of the nearest
    note step before it, else kDefaultNote. */
inline int suggestedNote (const SeqPattern& p, int i) noexcept
{
    const int last = (i < p.length ? i : p.length) - 1;
    for (int k = last; k >= 0; --k)
    {
        const auto& s = p.steps[(size_t) k];
        if (s.kind == SeqStepKind::note && s.count > 0)
            return s.notes[0];
    }
    return kDefaultNote;
}
} // namespace nocturne::dsp::seqedit
