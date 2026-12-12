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
// When the host is stopped or gives no position, the clock free-runs from the
// last position at the last known tempo (internal clock), so LFO sync and
// arpeggiator keep running like the hardware without external clock.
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
        blockLength = 0;
        following = false;
    }

    /** Call once per block before querying. Hosts give tempo/position for the block start. */
    void beginBlock (const Transport& t, int numSamples) noexcept
    {
        if (t.hasTempo && std::isfinite (t.bpm) && t.bpm > 0.0)
            bpm = clamp (t.bpm, kMinBpm, kMaxBpm);
        following = t.playing && t.hasPosition && std::isfinite (t.ppq);
        blockPpq = following ? t.ppq : nextFreePpq;
        blockLength = numSamples > 0 ? numSamples : 0;
        nextFreePpq = blockPpq + blockLength * ppqPerSample();
    }

    double getBpm() const noexcept { return bpm; }
    bool isFollowingHost() const noexcept { return following; }
    double ppqPerSample() const noexcept { return bpm / (60.0 * sampleRate); }
    double samplesPerQuarter() const noexcept { return 60.0 * sampleRate / bpm; }

    /** Musical position (quarter notes) at a sample offset within the current block. */
    double ppqAt (int sampleOffset) const noexcept { return blockPpq + sampleOffset * ppqPerSample(); }

    /** Calls f(sampleOffset, stepIndex) for every step boundary k * stepPpq that
        falls on a sample of this block: offset is the first sample whose
        position is >= the boundary. stepIndex can be negative (pre-roll). */
    template <typename F>
    void forEachStep (double stepPpq, F&& f) const
    {
        if (! (stepPpq > 0.0) || blockLength == 0)
            return;
        const double spq = samplesPerQuarter();
        // A boundary belongs to the block containing sample ceil(position): it
        // can lie up to one sample before the block start (between the previous
        // block's last sample and this block's first), so start one sample early.
        auto k = static_cast<std::int64_t> (std::floor ((blockPpq - ppqPerSample()) / stepPpq));
        for (;; ++k)
        {
            const double offsetExact = (static_cast<double> (k) * stepPpq - blockPpq) * spq;
            const auto offset = std::ceil (offsetExact - kSlackSamples);
            if (offset < 0.0)
                continue; // fired in the previous block
            if (offset >= blockLength)
                break;
            f (static_cast<int> (offset), k);
        }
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

    double sampleRate = 48000.0;
    double bpm = kDefaultBpm;
    double blockPpq = 0.0, nextFreePpq = 0.0;
    int blockLength = 0;
    bool following = false;
};
} // namespace nocturne::dsp
