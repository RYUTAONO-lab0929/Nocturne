// Nocturne hall, room and plate reverbs (NOC-FX-HALL, NOC-FX-ROOM,
// NOC-FX-PLATE). Original clean-room models.
//
// DOCUMENTED (OM p.30, p.32-33): reverbs sit in slot B only; HAL is the
// largest space, rOO the second largest, PLA a plate reverb; Param 1 =
// reverb time, Param 2 = early reflections amount.
//
// INFERRED (ranges and structure UNVERIFIED: EFFECTS_MODEL.md §4-5,
// UNKNOWN_PARAMETERS.md U-FX-3):
//   * late reverb: 8-line feedback delay network with a Hadamard matrix
//     (orthogonal, so the loop alone loses no energy). Each line has a gain
//     10^(-3 D / (RT60 sr)), so low frequencies fall 60 dB in RT60 seconds,
//     and a one-pole low-pass with DC gain 1 (Hall 6 kHz, Room 4 kHz) so the
//     treble dies sooner. The input (L+R)/2 goes through a pre-delay (Hall
//     20 ms, Room 4 ms) and four all-pass diffusers before entering the
//     lines; left and right outputs read the lines with different sign
//     patterns, so the tails are decorrelated.
//   * early reflections: a fixed pattern of eight taps on the un-delayed
//     input (Hall 19-80 ms, sparse; Room 3-27 ms, dense), scaled by Param 2
//     and added to the late reverb.
//   * plate: no room, so almost no pre-delay (1 ms), short lines (4-15 ms),
//     stronger diffusion (0.75) for an immediately dense onset, a bright
//     tail (damping 18 kHz: the short lines pass the filter ~5x as often per
//     second as the hall's, so it ends up about as bright as the hall and far
//     brighter than the room; nominal: below 36 kHz sample rate it is at or
//     above Nyquist and barely filters) and a tight cluster of reflections
//     (1.3-9.7 ms).
//   * reverb time: Hall 1-8 s, Room 0.3-2.5 s, Plate 0.5-5 s, exponential in Param 1;
//     reverb time and reflection level glide per sample (~50 ms).
//   * Clock Sync does not apply.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DelayLine.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
enum class ReverbModel
{
    hall,
    room,
    plate
};

struct ReverbTap
{
    double ms, gainL, gainR;
};

struct ReverbVoicing
{
    double minRt, maxRt;          ///< seconds, Param 1 = 0 .. 1
    double preDelayMs;
    double dampHz;
    std::array<double, 8> lineMs; ///< late-reverb delay lines
    std::array<double, 4> diffuserMs;
    std::array<ReverbTap, 8> taps; ///< early reflections
    double diffusion = 0.6;        ///< all-pass diffuser coefficient
};

inline const ReverbVoicing& reverbVoicing (ReverbModel m) noexcept
{
    static const ReverbVoicing hall { 1.0, 8.0, 20.0, 6000.0,
                                      { 29.7, 37.1, 41.1, 43.7, 53.3, 59.9, 67.7, 79.3 },
                                      { 4.7, 3.6, 12.7, 9.3 },
                                      { { { 19.0, 0.60, 0.40 }, { 27.0, 0.35, 0.55 }, { 36.0, 0.45, 0.30 }, { 44.0, 0.30, 0.40 },
                                          { 53.0, 0.25, 0.30 }, { 61.0, 0.30, 0.20 }, { 72.0, 0.20, 0.25 }, { 80.0, 0.15, 0.18 } } } };
    static const ReverbVoicing room { 0.3, 2.5, 4.0, 4000.0,
                                      { 7.3, 9.1, 11.3, 13.7, 15.1, 17.9, 19.7, 23.3 },
                                      { 2.3, 1.7, 6.1, 4.3 },
                                      { { { 3.1, 0.70, 0.50 }, { 5.3, 0.45, 0.60 }, { 7.9, 0.50, 0.35 }, { 10.3, 0.35, 0.45 },
                                          { 13.1, 0.30, 0.30 }, { 16.7, 0.25, 0.30 }, { 21.1, 0.20, 0.18 }, { 26.9, 0.15, 0.17 } } } };
    static const ReverbVoicing plate { 0.5, 5.0, 1.0, 18000.0,
                                       { 4.1, 5.3, 6.7, 7.9, 9.7, 11.3, 13.1, 14.9 },
                                       { 1.1, 0.8, 3.1, 2.3 },
                                       { { { 1.3, 0.50, 0.45 }, { 2.1, 0.40, 0.50 }, { 2.9, 0.45, 0.35 }, { 3.7, 0.35, 0.40 },
                                           { 4.9, 0.30, 0.35 }, { 6.1, 0.30, 0.25 }, { 7.7, 0.25, 0.25 }, { 9.7, 0.20, 0.22 } } },
                                       0.75 };
    switch (m)
    {
        case ReverbModel::hall: return hall;
        case ReverbModel::room: return room;
        case ReverbModel::plate: break;
    }
    return plate;
}

class FdnReverb final : public Processor
{
public:
    static constexpr int kLines = 8;
    static constexpr double kGlideSeconds = 0.050;
    static constexpr double kInputGain = 0.5;
    static constexpr double kOutputGain = 0.35;

    /** Feedback matrix: 8x8 Hadamard / sqrt(8), as a fast Walsh-Hadamard
        transform. Orthogonal (moves energy between the lines without adding or
        losing any) and every line feeds every other with equal weight. (A
        Householder matrix would leave the alternating-sign input unmixed.) */
    static void mixLines (std::array<double, kLines>& y) noexcept
    {
        for (int len = 1; len < kLines; len *= 2)
            for (int i = 0; i < kLines; i += 2 * len)
                for (int j = i; j < i + len; ++j)
                {
                    const double a = y[(size_t) j], b = y[(size_t) (j + len)];
                    y[(size_t) j] = a + b;
                    y[(size_t) (j + len)] = a - b;
                }
        constexpr double norm = 0.35355339059327373; // 1 / sqrt(8)
        for (auto& v : y)
            v *= norm;
    }

    explicit FdnReverb (ReverbModel m) noexcept : model (m), voicing (reverbVoicing (m)) {}

    static double unit (float v) noexcept { return std::clamp (std::isfinite (v) ? (double) v : 0.0, 0.0, 1.0); }
    double rt60 (float param1) const noexcept { return voicing.minRt * std::pow (voicing.maxRt / voicing.minRt, unit (param1)); }
    ReverbModel getModel() const noexcept { return model; }
    const ReverbVoicing& getVoicing() const noexcept { return voicing; }
    /** Reverb time the lines currently decay at (after the glide). */
    double currentRt60() const noexcept { return -3.0 * std::log (10.0) / (decayPerSample * sr); }
    double currentEarlyLevel() const noexcept { return erLevel; }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        auto samples = [this] (double ms) { return std::max (1.0, std::round (ms * 0.001 * sr)); };
        for (int i = 0; i < kLines; ++i)
        {
            lineDelay[(size_t) i] = samples (voicing.lineMs[(size_t) i]);
            lines[(size_t) i].prepare (lineDelay[(size_t) i] + 1.0);
        }
        for (int i = 0; i < 4; ++i)
        {
            diffDelay[(size_t) i] = samples (voicing.diffuserMs[(size_t) i]);
            diffusers[(size_t) i].prepare (diffDelay[(size_t) i] + 1.0);
        }
        preDelay = samples (voicing.preDelayMs);
        double maxTap = 0.0;
        for (int i = 0; i < 8; ++i)
        {
            tapDelay[(size_t) i] = samples (voicing.taps[(size_t) i].ms);
            maxTap = std::max (maxTap, tapDelay[(size_t) i]);
        }
        input.prepare (std::max (maxTap, preDelay) + 1.0);
        dampCoeff = 1.0 - std::exp (-2.0 * 3.141592653589793 * voicing.dampHz / sr);
        glideCoeff = 1.0 - std::exp (-1.0 / (kGlideSeconds * sr));
        prepared = true;
        reset();
    }

    void reset() noexcept override
    {
        for (auto& l : lines)
            l.reset();
        for (auto& d : diffusers)
            d.reset();
        input.reset();
        damp.fill (0.0);
        primed = false;
    }

    void process (float* l, float* r, int n, const SlotParams& p, const Clock&) noexcept override
    {
        if (! prepared)
            return;
        const double targetDecay = -3.0 * std::log (10.0) / (rt60 (p.param1) * sr); // ln gain per sample
        const double targetEr = unit (p.param2);
        if (! primed)
        {
            decayPerSample = targetDecay;
            erLevel = targetEr;
        }
        primed = true;
        for (int i = 0; i < n; ++i)
        {
            decayPerSample += glideCoeff * (targetDecay - decayPerSample);
            erLevel += glideCoeff * (targetEr - erLevel);

            // Early reflections and the pre-delayed input, from one input line.
            const double x = 0.5 * ((double) l[i] + (double) r[i]);
            input.push (static_cast<float> (x));
            double erL = 0.0, erR = 0.0;
            for (int t = 0; t < 8; ++t)
            {
                const double s = input.read (tapDelay[(size_t) t] + 1.0); // +1: just pushed
                erL += voicing.taps[(size_t) t].gainL * s;
                erR += voicing.taps[(size_t) t].gainR * s;
            }
            double v = input.read (preDelay + 1.0);

            // Four series all-pass diffusers.
            for (int k = 0; k < 4; ++k)
            {
                const double delayed = diffusers[(size_t) k].read (diffDelay[(size_t) k]);
                const double w = v + voicing.diffusion * delayed;
                diffusers[(size_t) k].push (static_cast<float> (w));
                v = delayed - voicing.diffusion * w;
            }

            // Late reverb: read, damp, attenuate, mix (Hadamard), inject, write.
            std::array<double, kLines> y {};
            double outL = 0.0, outR = 0.0;
            for (int k = 0; k < kLines; ++k)
            {
                const double o = lines[(size_t) k].read (lineDelay[(size_t) k]);
                outL += kOutSignL[(size_t) k] * o;
                outR += kOutSignR[(size_t) k] * o;
                damp[(size_t) k] = flushTiny (damp[(size_t) k] + dampCoeff * (o - damp[(size_t) k]));
                y[(size_t) k] = std::exp (decayPerSample * lineDelay[(size_t) k]) * damp[(size_t) k];
            }
            mixLines (y);
            for (int k = 0; k < kLines; ++k)
                lines[(size_t) k].push (static_cast<float> (y[(size_t) k] + kInputGain * kInSign[(size_t) k] * v));

            l[i] = static_cast<float> (kOutputGain * outL + erLevel * erL);
            r[i] = static_cast<float> (kOutputGain * outR + erLevel * erR);
        }
    }

private:
    static constexpr std::array<double, kLines> kInSign { 1, -1, 1, -1, 1, -1, 1, -1 };
    static constexpr std::array<double, kLines> kOutSignL { 1, 1, 1, 1, -1, -1, -1, -1 };
    static constexpr std::array<double, kLines> kOutSignR { 1, -1, -1, 1, 1, -1, -1, 1 };

    ReverbModel model;
    const ReverbVoicing& voicing;
    std::array<DelayLine, kLines> lines;
    std::array<double, kLines> lineDelay {}, damp {};
    std::array<DelayLine, 4> diffusers;
    std::array<double, 4> diffDelay {};
    DelayLine input;
    std::array<double, 8> tapDelay {};
    double preDelay = 1.0;
    double sr = 48000.0, dampCoeff = 1.0, glideCoeff = 1.0;
    double decayPerSample = -1e-4, erLevel = 0.0;
    bool primed = false, prepared = false;
};
} // namespace nocturne::dsp::fx
