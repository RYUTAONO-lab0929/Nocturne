// Nocturne — tap tempo (#202 item 2, #205 item 6).
//
// On the hardware, tapping sets the arpeggiator / sequencer tempo within the
// 30-250 BPM range, and a tempo needs 4 taps or more (OM p.39, p.45,
// DOCUMENTED). How the taps become a
// tempo is not documented; Nocturne's rule (INFERRED, U-CLK-1):
//  - the tempo is 60000 / the mean of the intervals between the last 4 taps
//    (3 intervals), rounded to a whole BPM (the BPM parameter's step) and
//    clamped to 30-250. Each further tap of the series updates it from its own
//    last 4 taps;
//  - a gap longer than kTimeoutMs (one beat at 30 BPM, the slowest tempo)
//    starts a new series with that tap as its first, and so does a time that
//    does not move forward (a clock that jumped back);
//  - fewer than 4 taps in a series set nothing.
//
// JUCE-free, allocation-free and clock-free: the caller passes each tap's
// time in milliseconds from any monotonic clock, so tests inject the times.
// The GUI (gui::TapTempoButton::clicked) reads the message thread's
// millisecond counter when it handles the press, not the input event's own
// time: mouse taps are timed at the mouse-down callback, and keyboard or
// accessibility taps carry the message loop's jitter too.
#pragma once

#include <array>
#include <cmath>

namespace nocturne::dsp
{
class TapTempo
{
public:
    static constexpr int kTapsNeeded = 4;
    static constexpr int kIntervals = kTapsNeeded - 1;
    static constexpr double kMinBpm = 30.0, kMaxBpm = 250.0; // OM p.39 (DOCUMENTED)
    static constexpr double kTimeoutMs = 60000.0 / kMinBpm;   // 2000 ms

    /** A tap at `ms`. Returns the tempo (a whole number, 30-250) once the
        series has at least kTapsNeeded taps, else 0 (nothing to set). */
    double tap (double ms) noexcept
    {
        if (! std::isfinite (ms))
        {
            reset();
            return 0.0;
        }
        const double gap = ms - lastMs;
        if (taps == 0 || ! (gap > 0.0) || gap > kTimeoutMs)
        {
            taps = 1; // this tap starts a new series
            next = 0;
            lastMs = ms;
            return 0.0;
        }
        intervals[(size_t) next] = gap;
        next = (next + 1) % kIntervals;
        lastMs = ms;
        if (taps < kTapsNeeded)
            ++taps;
        if (taps < kTapsNeeded)
            return 0.0;
        double sum = 0.0;
        for (double d : intervals)
            sum += d;
        const double bpm = std::round (60000.0 * kIntervals / sum);
        return bpm < kMinBpm ? kMinBpm : bpm > kMaxBpm ? kMaxBpm : bpm;
    }

    /** Forgets the series: the next tap is a first tap. */
    void reset() noexcept
    {
        taps = 0;
        next = 0;
        lastMs = 0.0;
    }

    /** Taps in the current series, up to kTapsNeeded. */
    int tapsInSeries() const noexcept { return taps; }

private:
    std::array<double, kIntervals> intervals {};
    int taps = 0, next = 0;
    double lastMs = 0.0;
};
} // namespace nocturne::dsp
