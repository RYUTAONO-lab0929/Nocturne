// Nocturne digital delay (NOC-FX-DDL). Original clean-room model.
//
// DOCUMENTED (OM p.29, p.31-32): Param 1 = delay time, Param 2 = feedback;
// Clock Sync picks a note length (EffectsChain.h table) and longer synced times
// are halved until they fit in 1 s; maximum delay 1 s.
// INFERRED (no hardware measurement): full bandwidth (no filter in the loop,
// unlike the BBD); free time 5 ms .. 1 s on an exponential knob curve; feedback
// 0 .. 0.95 linear, kept below 1 so the repeats always die away (and are
// flushed to 0 below -300 dB); stereo in, independent left/right lines with the
// same time; time changes glide over ~50 ms (pitch bends like a tape delay, no
// clicks; a large jump reads the line fast, even backwards, and may alias —
// accepted, like sweeping a delay knob). The hardware's ranges are UNVERIFIED
// (EFFECTS_MODEL.md §4); these values are Nocturne's choice.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
class DigitalDelay final : public Processor
{
public:
    static constexpr double kMinSeconds = 0.005;
    static constexpr double kMaxSeconds = 1.0;
    static constexpr float kMaxFeedback = 0.95f;
    static constexpr double kGlideSeconds = 0.050;

    /** Free-running delay time for Param 1 (0..1): 5 ms * 200^p. */
    static double freeSeconds (float param1) noexcept
    {
        const double p = std::clamp (std::isfinite (param1) ? (double) param1 : 0.0, 0.0, 1.0);
        return kMinSeconds * std::pow (kMaxSeconds / kMinSeconds, p);
    }
    /** Delay time for the slot settings (sync uses the clock tempo). */
    static double timeSeconds (const SlotParams& p, const Clock& c) noexcept
    {
        return p.sync ? delaySyncSeconds (delaySyncIndex (p.param1), c.bpm) : freeSeconds (p.param1);
    }
    static float feedback (float param2) noexcept
    {
        return std::clamp (std::isfinite (param2) ? param2 : 0.0f, 0.0f, 1.0f) * kMaxFeedback;
    }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        size_t need = static_cast<size_t> (std::ceil (kMaxSeconds * sr)) + 4;
        size_t n = 1;
        while (n < need)
            n <<= 1;
        lineL.assign (n, 0.0f);
        lineR.assign (n, 0.0f);
        mask = n - 1;
        glideCoeff = 1.0 - std::exp (-1.0 / (kGlideSeconds * sr));
        reset();
    }

    void reset() noexcept override
    {
        std::fill (lineL.begin(), lineL.end(), 0.0f);
        std::fill (lineR.begin(), lineR.end(), 0.0f);
        write = 0;
        primed = false; // next process() starts at the target time, no glide
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock& c) noexcept override
    {
        if (lineL.empty())
            return;
        const double target = std::clamp (timeSeconds (p, c), kMinSeconds, kMaxSeconds) * sr;
        if (! primed)
            current = target;
        primed = true;
        const float fb = feedback (p.param2);
        for (int i = 0; i < n; ++i)
        {
            current += glideCoeff * (target - current);
            const float dl = read (lineL, current), dr = read (lineR, current);
            lineL[write] = flushTiny (l[i] + fb * dl);
            lineR[write] = flushTiny (r[i] + fb * dr);
            write = (write + 1) & mask;
            l[i] = dl;
            r[i] = dr;
        }
    }

    double currentDelaySamples() const noexcept { return current; }

private:
    /** Values below -300 dB become exactly 0: the repeats really end, and no
        denormals linger in the lines (src/dsp must not rely on the host's FTZ). */
    static float flushTiny (float x) noexcept { return std::abs (x) < 1.0e-15f ? 0.0f : x; }

    /** Linear interpolation `delay` samples behind the next write position. */
    float read (const std::vector<float>& line, double delay) const noexcept
    {
        const double pos = static_cast<double> (write) - delay;
        const double fl = std::floor (pos);
        const auto i0 = static_cast<size_t> (static_cast<long long> (fl)) & mask;
        const auto i1 = (i0 + 1) & mask;
        const float frac = static_cast<float> (pos - fl);
        return line[i0] + (line[i1] - line[i0]) * frac;
    }

    std::vector<float> lineL, lineR;
    size_t mask = 0, write = 0;
    double sr = 48000.0, current = 0.0, glideCoeff = 1.0;
    bool primed = false;
};

/** The effect algorithms Nocturne ships; types not implemented yet return nullptr (pass-through). */
inline std::unique_ptr<Processor> makeEffect (Type t)
{
    switch (t)
    {
        case Type::ddl: return std::make_unique<DigitalDelay>();
        default: return nullptr;
    }
}
} // namespace nocturne::dsp::fx
