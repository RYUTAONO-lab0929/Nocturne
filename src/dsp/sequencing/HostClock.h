// Nocturne — sample-accurate musical clock following the host transport (NOC-CLOCK-001).
//
// The Prophet-6 clock runs at 30-250 BPM and follows MIDI clock (OM p.40,
// DOCUMENTED). In a plug-in the host transport replaces MIDI clock: tempo and
// musical position (PPQ = quarter notes) come from the host each block.
//
// Block-size independence: every musical position is derived from the PPQ at
// the start of the block plus samples * (bpm / 60 / sampleRate), and step
// boundaries are found as "first sample whose PPQ >= k * step" for integer k.
// Nothing accumulates per block, so a host that splits the same timeline into
// 32- or 2048-sample blocks gets identical boundaries.
//
// Within a block the clock extrapolates at the block's tempo. A host that ramps
// tempo reports a start PPQ for the next block that differs slightly from that
// extrapolation, so each consumer keeps a StepTracker: while playback is
// continuous (no seek or loop), a step is never reported twice and a step the
// host position moved past is reported late, at the start of the block.
//
// When the host is stopped or gives no position, the clock free-runs from the
// last position at the last known tempo (internal clock), so LFO sync and
// arpeggiator keep running like the hardware without external clock. The
// free-running position is anchor + samples since the anchor * tempo, from an
// integer sample counter (#202): nothing accumulates per block there either,
// so block sizes do not matter. The anchor moves only when free-running
// starts or the tempo changes.
//
// Tempo precedence (#202 item 2, INFERRED): a tempo the host reports wins,
// playing or stopped; for a block whose transport has none, the internal
// tempo (setInternalBpm, the BPM parameter: the hardware's BPM knob, which has
// no effect under external clock, OM p.39-40) is used. A change of either
// re-anchors the free-running position like any tempo change. With no
// internal tempo set (0) the last known tempo stays, as before #202.
#pragma once

#include <cmath>
#include <cstdint>

#include "../core/DspMath.h"

namespace nocturne::dsp
{
class HostClock
{
public:
    static constexpr double kMinBpm = 30.0, kMaxBpm = 250.0; // OM p.40 (DOCUMENTED)
    static constexpr double kDefaultBpm = 120.0;

    struct Transport
    {
        bool hasTempo = false;
        double bpm = kDefaultBpm;
        bool hasPosition = false; // PPQ position valid
        double ppq = 0.0;         // quarter notes at the first sample of the block
        bool playing = false;
    };

    void prepare (double newSampleRate) noexcept
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        reset();
    }

    void reset() noexcept
    {
        bpm = kDefaultBpm;
        blockPpq = 0.0;
        nextFreePpq = 0.0;
        freeAnchorPpq = 0.0;
        freeSamples = 0;
        freeAnchored = false;
        blockLength = 0;
        following = false;
        continuous = false;
        serial = 0;
    }

    /** The tempo for blocks whose transport reports none (the BPM parameter,
        #202); clamped to 30-250 when used. 0 (the default) or a non-finite
        value keeps the last known tempo instead. Takes effect at the next
        beginBlock(); reset() keeps it (it is a setting, not clock state). */
    void setInternalBpm (double b) noexcept { internalBpm = b; }
    double getInternalBpm() const noexcept { return internalBpm; }

    /** Per-consumer step state (one per step size, e.g. one for the LFO, one for the arp). */
    struct StepTracker
    {
        double stepPpq = 1.0;
        /** Grid origin: boundaries are originPpq + k * stepPpq (0 = the host's
            bar grid). A consumer that anchors its grid elsewhere (the free-running
            arpeggiator starts on the key press) sets it; a change restarts the
            tracker from the position rule, like a step size change. */
        double originPpq = 0.0;
        std::int64_t lastK = 0;     // last step index reported or passed
        double lastStepPpq = 0.0;   // step size lastK refers to
        double lastOriginPpq = 0.0; // origin lastK refers to
        std::uint64_t lastSerial = 0;
        bool valid = false;
    };

    /** Call once per block before querying. Hosts give tempo/position for the block start. */
    void beginBlock (const Transport& t, int numSamples) noexcept
    {
        if (t.hasTempo && std::isfinite (t.bpm) && t.bpm > 0.0)
            bpm = clamp (t.bpm, kMinBpm, kMaxBpm);
        else if (std::isfinite (internalBpm) && internalBpm > 0.0)
            bpm = clamp (internalBpm, kMinBpm, kMaxBpm);
        following = t.playing && t.hasPosition && std::isfinite (t.ppq);
        const double predicted = nextFreePpq;
        const double previousStart = blockPpq;
        const double previousSpan = predicted - previousStart;
        blockLength = numSamples > 0 ? numSamples : 0;
        if (following)
        {
            freeAnchored = false;
            blockPpq = t.ppq;
            nextFreePpq = blockPpq + blockLength * ppqPerSample();
        }
        else
        {
            // Free-running: re-anchor where the previous block was heading when
            // free-running starts or the tempo changes; otherwise count samples.
            if (! freeAnchored || bpm != freeAnchorBpm)
            {
                freeAnchorPpq = predicted;
                freeAnchorBpm = bpm;
                freeSamples = 0;
                freeAnchored = true;
            }
            blockPpq = freeAnchorPpq + static_cast<double> (freeSamples) * ppqPerSample();
            freeSamples += blockLength;
            nextFreePpq = freeAnchorPpq + static_cast<double> (freeSamples) * ppqPerSample();
        }
        // Continuous playback: the new start is where the previous block was heading,
        // within half that block's span (tempo ramps). Seeks and loops jump further.
        continuous = serial > 0 && std::fabs (blockPpq - predicted) <= 0.5 * previousSpan + 2.0 * ppqPerSample();
        ++serial;
    }

    /** True when this block continues the previous one without a seek or loop. */
    bool isContinuous() const noexcept { return continuous; }

    double getBpm() const noexcept { return bpm; }
    bool isFollowingHost() const noexcept { return following; }
    double ppqPerSample() const noexcept { return bpm / (60.0 * sampleRate); }
    double samplesPerQuarter() const noexcept { return 60.0 * sampleRate / bpm; }

    /** Musical position (quarter notes) at a sample offset within the current block. */
    double ppqAt (int sampleOffset) const noexcept { return blockPpq + sampleOffset * ppqPerSample(); }

    /** Smallest step: 1/64 sample, so a block reports at most 64 steps per sample. */
    double minStepPpq() const noexcept { return ppqPerSample() / 64.0; }

    /** Calls f(sampleOffset, stepIndex) for every step boundary
        tracker.originPpq + k * tracker.stepPpq in this block: offset is the first sample whose position is >= the
        boundary (stepIndex can be negative in pre-roll). With continuous
        playback each k is reported once, in order; a k the host position
        skipped over (tempo ramp) is reported at offset 0. Steps smaller than
        minStepPpq() or positions too large to index report nothing. */
    template <typename F>
    void forEachStep (StepTracker& tracker, F&& f) const
    {
        const double step = tracker.stepPpq;
        const double origin = tracker.originPpq;
        const double rel = blockPpq - origin; // == blockPpq exactly for origin 0
        if (! (step >= minStepPpq()) || ! std::isfinite (step) || blockLength == 0 || ! std::isfinite (origin)
            || ! (std::fabs (rel / step) < kMaxStepIndex))
        {
            tracker.valid = false;
            return;
        }
        const double spq = samplesPerQuarter();
        // Resume only if lastK counts in the same step size (an arp rate change
        // restarts from the position rule instead of bursting or stalling).
        const bool resume = tracker.valid && continuous && tracker.lastSerial + 1 == serial
                            && tracker.lastStepPpq == step && tracker.lastOriginPpq == origin;
        // A boundary belongs to the block containing sample ceil(position): it
        // can lie up to one sample before the block start (between the previous
        // block's last sample and this block's first), so start one sample early.
        auto k = static_cast<std::int64_t> (std::floor ((rel - ppqPerSample()) / step));
        if (resume)
            k = tracker.lastK + 1; // never repeat; catch up anything skipped
        for (;; ++k)
        {
            const double offsetExact = (static_cast<double> (k) * step - rel) * spq;
            auto offset = std::ceil (offsetExact - kSlackSamples);
            if (offset < 0.0)
            {
                if (! resume)
                    continue; // fired in the previous block
                offset = 0.0;  // skipped by a tempo ramp: report late, once
            }
            if (offset >= blockLength)
                break;
            f (static_cast<int> (offset), k);
        }
        tracker.lastK = k - 1;
        tracker.lastStepPpq = step;
        tracker.lastOriginPpq = origin;
        tracker.lastSerial = serial;
        tracker.valid = true;
    }

    /** Phase 0..1 of a cycle of `periodPpq` quarter notes at a sample offset. */
    double phaseAt (int sampleOffset, double periodPpq) const noexcept
    {
        if (! (periodPpq > 0.0))
            return 0.0;
        const double cycles = ppqAt (sampleOffset) / periodPpq;
        return cycles - std::floor (cycles);
    }

private:
    // Tolerance for floating-point error when a boundary falls exactly on a
    // sample: hosts compute PPQ as samples / samplesPerQuarter, so an exact
    // boundary may come out 1e-9 samples late or early. 1e-6 samples is far
    // below one sample and far above double rounding over hours of audio.
    static constexpr double kSlackSamples = 1e-6;
    static constexpr double kMaxStepIndex = 1e15; // well inside int64 and double integer precision

    double sampleRate = 48000.0;
    double bpm = kDefaultBpm;
    double internalBpm = 0.0; // setInternalBpm; 0 = none
    double blockPpq = 0.0, nextFreePpq = 0.0;
    // Free-running position = freeAnchorPpq + freeSamples * ppqPerSample() (#202).
    double freeAnchorPpq = 0.0, freeAnchorBpm = kDefaultBpm;
    std::int64_t freeSamples = 0;
    bool freeAnchored = false;
    int blockLength = 0;
    bool following = false, continuous = false;
    std::uint64_t serial = 0;
};
} // namespace nocturne::dsp
