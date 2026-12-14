// Nocturne — MIDI Start / Continue / Stop and the sequencer's Play switch (#205).
//
// JUCE-free, allocation-free: runs on the audio thread. The processor and the
// soak rig both call applyRealtime, so they cannot drift apart.
//
// DOCUMENTED: MIDI Start / Stop messages can start and stop sequencer playback
// [OM p.43]; one MIDI clock mode (In, No Start/Stop) receives clock and ignores
// Start / Stop [OM p.14]. The manual does not say what Continue does.
//
// INFERRED (Nocturne decisions, docs/specs/SEQUENCER.md "MIDI Start / Stop"):
//  - The message presses Nocturne's Play switch, `seq_on`: Start and Continue
//    set it on, Stop sets it off. Nocturne has no MIDI clock setting (NRPN 1027
//    is ignored, REFERENCES #6), so it always responds, as in the In modes.
//  - The host transport wins: a realtime message never moves the clock. While
//    the clock follows the host, the steps stay on the host's bar grid. While
//    it free-runs (host stopped, no position, no play head), Play on starts
//    step 1 at the message's sample, as the panel switch does.
//  - Start while the sequence already plays, free-running: a new run from step
//    1 at that sample (MIDI Start means "from the beginning"); following the
//    host it changes nothing. Continue never restarts. Nocturne keeps no
//    stopped position, so a Continue after a Stop starts as Play on does.
//  - The arpeggiator is not affected (the manual names the sequencer only).
//  - MIDI clock (F8) and Song Position Pointer stay ignored: the host
//    transport replaces MIDI clock (docs/specs/CLOCK.md).
#pragma once

#include "midi/ParamReceiver.h"

namespace nocturne::midi
{
enum class Realtime
{
    start,
    continuePlay,
    stop
};

/** Index of `seq_on` (the Play switch) in state::kParams. */
inline constexpr int kSeqOnParam = paramIndex (pid::seqOn);
static_assert (kSeqOnParam >= 0);

/** A MIDI Start / Continue / Stop at `offset`. `playOn` is the Play value the
    audio thread plays now. Returns true and fills `out` when Play changes
    (the caller applies it as a received parameter value). Start while the
    sequencer plays restarts it (Sequencer::restart, free-running only). */
template <typename Seq, typename Sink>
bool applyRealtime (Realtime r, bool playOn, Seq& seq, int offset, Sink& sink, ParamChange& out) noexcept
{
    const bool on = r != Realtime::stop;
    if (r == Realtime::start && playOn)
        seq.restart (offset, sink);
    if (on == playOn)
        return false;
    out = { kSeqOnParam, on ? 1.0f : 0.0f };
    return true;
}
} // namespace nocturne::midi
