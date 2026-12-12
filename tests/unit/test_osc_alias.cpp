// NOC-DSP-OSC-006 (#24): oscillator aliasing measurement and the moving-edge
// PolyBLEP for pulse-width modulation (docs/validation/OSC_ALIASING.md).
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "../../tools/analysis/OscAlias.h"

using namespace nocturne::analysis;
using nocturne::dsp::VcoOscillator;

namespace
{
constexpr double kSr = 48000.0;

double aliasDb (Case c, double hz, int factor)
{
    const int m = fundamentalBins (kSr, hz);
    return measure (render (c, kSr, m, factor), kSr, m).ratioDb;
}
} // namespace

TEST_CASE ("Alias measurement: a pure tone reads clean, a naive saw does not", "[osc006][alias]")
{
    const int m = fundamentalBins (kSr, 440.0);
    std::vector<double> sine ((size_t) kFftSize);
    for (int i = 0; i < kFftSize; ++i)
        sine[(size_t) i] = std::sin (kTwoPi * m * i / kFftSize);
    const auto clean = measure (sine, kSr, m);
    const double naive = aliasDb (Case::naiveSaw, 440.0, 1), blep = aliasDb (Case::saw, 440.0, 1);
    CAPTURE (clean.ratioDb, naive, blep);
    CHECK (clean.ratioDb < -150.0);              // the method's own floor
    CHECK (std::abs (clean.fundamental - 1.0) < 1e-6); // amplitude is window-normalised
    CHECK (naive > -30.0);                       // a step with no BLEP aliases a lot (about -21 dB)
    CHECK (blep < naive - 15.0);                 // PolyBLEP removes most of it
}

TEST_CASE ("Oversampling the oscillators lowers sync and audio-rate FM aliasing", "[osc006][alias]")
{
    // The table's main claim at a high note (1760 Hz, 48 kHz): 2x and 4x
    // (oscillators at 96 / 192 kHz, then the project's half-band decimators).
    for (const Case c : { Case::sync, Case::fmAudio })
    {
        const double x1 = aliasDb (c, 1760.0, 1), x2 = aliasDb (c, 1760.0, 2), x4 = aliasDb (c, 1760.0, 4);
        CAPTURE (caseName (c), x1, x2, x4);
        CHECK (x2 < x1 - 15.0);
        CHECK (x4 < x1 - 30.0);
        CHECK (x1 > -40.0); // at 1x it really is audible-level aliasing
    }
}

TEST_CASE ("Audio-rate PWM: the moving falling edge is corrected where it really crosses", "[osc006][alias]")
{
    // Poly Mod -> PW 1 from an osc 2 triangle. With the edge corrected at the
    // phase speed dt only, this read -31 dB at 1x and -49 dB at 4x (oversampling
    // barely helped); with explicit crossings, about -37 and -78 dB.
    const double x1 = aliasDb (Case::pwmAudio, 440.0, 1), x4 = aliasDb (Case::pwmAudio, 440.0, 4);
    const double slow = aliasDb (Case::pwmAudio, 110.0, 4);
    CAPTURE (x1, x4, slow);
    CHECK (x1 < -35.0);
    CHECK (x4 < -70.0);
    CHECK (slow < -75.0); // 110 Hz: the edge nearly stops (was -55 dB)
}

TEST_CASE ("Hard-synced pulse: a reset does not fake an edge crossing", "[osc006][alias]")
{
    // A sync reset moves the phase, not the edge: the edge check is skipped for
    // that sample. Counting the reset as crossings read -67 dB at 4x, -80 at 8x.
    const double x4 = aliasDb (Case::syncPulse, 440.0, 4), x8 = aliasDb (Case::syncPulse, 440.0, 8);
    CAPTURE (x4, x8);
    CHECK (x4 < -74.0);
    CHECK (x8 < -90.0);
}

TEST_CASE ("PWM: edges that move backwards or jump are corrected too", "[osc006][alias]")
{
    // Full Poly Mod -> PW 1 depth (+-0.45). With osc 2 five times faster, the
    // width rises faster than the phase, so the edge also crosses backwards;
    // from a square it jumps across the phase. Uncorrected crossings alias
    // like a naive step: about 6 dB per octave of oversampling instead of ~20.
    {
        const double x1 = aliasDb (Case::pwmDeep, 440.0, 1), x2 = aliasDb (Case::pwmDeep, 440.0, 2),
                     x8 = aliasDb (Case::pwmDeep, 440.0, 8);
        CAPTURE (x1, x2, x8); // before this fix: -15.6 / -22.4 / -34.5
        CHECK (x1 < -24.0);
        CHECK (x2 < x1 - 15.0);
        CHECK (x8 < -75.0);
    }
    {
        // A width that jumps: the crossing is placed by linear interpolation of
        // the sampled width, so its time is only known to within a sample and
        // oversampling gains ~6 dB per octave; still well below the old rule.
        const double x1 = aliasDb (Case::pwmJump, 440.0, 1), x8 = aliasDb (Case::pwmJump, 440.0, 8);
        CAPTURE (x1, x8); // before this fix: -12.2 / -30.0
        CHECK (x1 < -20.0);
        CHECK (x8 < x1 - 12.0);
    }
}

TEST_CASE ("Pulse with a constant width: the edge rule is unchanged, from the first sample", "[osc006][osc]")
{
    // With a constant width the edge speed is dt, exactly as before. The
    // reference below is the plain two-sided PolyBLEP pulse, delayed one sample:
    // low, then high for the last `pw` of the cycle (NOC-DSP-OSC-005), i.e. the
    // high-first pulse at width 1 - pw, negated.
    auto blep = [] (double t, double dt) {
        if (t < dt) { t /= dt; return t + t - t * t - 1.0; }
        if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
        return 0.0;
    };
    const double sr = 48000.0, hz = 1234.5, pwIn = (double) 0.3f, dt = hz / sr; // the width arrives as a float
    const double pw = 1.0 - pwIn;
    VcoOscillator osc;
    osc.prepare (sr);
    osc.setPhase (0.25); // start clear of both edges (internal frame: 0 and 0.7)
    double phase = 0.25, delayed = 0.0;
    double maxDiff = 0.0;
    for (int n = 0; n < 2000; ++n)
    {
        double v = phase < pw ? 1.0 : -1.0;
        v += blep (phase, dt);
        double t2 = phase - pw;
        if (t2 < 0.0) t2 += 1.0;
        v -= blep (t2, dt);
        v -= 2.0 * pw - 1.0;
        v = -v;
        const double expected = delayed;
        delayed = v;
        phase += dt;
        if (phase >= 1.0) phase -= 1.0;
        const double got = osc.process (hz, 1.0f, (float) pwIn);
        maxDiff = std::max (maxDiff, std::abs (got - (double) (float) expected));
    }
    CHECK (maxDiff == 0.0);
}

TEST_CASE ("Alias measurement: the test pitches keep folded aliases away from the harmonics", "[osc006][alias]")
{
    // Otherwise aliases are counted as signal (151 bins at 48 kHz: 65536 mod 151 = 2).
    CHECK (foldClearance (151) <= kGuard);
    for (const double sr : { 44100.0, 48000.0 })
        for (const double hz : { 110.0, 440.0, 1760.0, 3520.0 })
        {
            const int m = fundamentalBins (sr, hz);
            // Checked directly (not through kFolds): the first four folds at the
            // oscillator rate and at every decimator stage, for 1x to 8x.
            int clear = m;
            for (const int n : { 1, 2, 4, 8 })
                for (int j = 1; j <= 4; ++j)
                {
                    const int r = (int) (((long long) j * n * kFftSize) % m);
                    clear = std::min (clear, std::min (r, m - r));
                }
            CAPTURE (sr, hz, m, clear);
            CHECK (clear > 2 * kGuard);
            CHECK (std::abs (m * sr / kFftSize - hz) < 0.05 * hz);
        }
}

TEST_CASE ("Pulse edge corrections scale with the pulse share of the shape", "[osc006][osc]")
{
    // Shape 0.75 is half saw, half pulse: its output must be the average of a
    // pure saw (0.5) and a pure pulse (1.0) under the same moving width.
    VcoOscillator mix, saw, pulse;
    for (auto* o : { &mix, &saw, &pulse })
    {
        o->prepare (48000.0);
        o->setPhase (0.1);
    }
    double maxDiff = 0.0;
    for (int n = 0; n < 4000; ++n)
    {
        const float pw = (float) (0.5 + 0.45 * std::sin (kTwoPi * 3100.0 * n / 48000.0));
        const double m = mix.process (700.0, 0.75f, pw), s = saw.process (700.0, 0.5f, pw), p = pulse.process (700.0, 1.0f, pw);
        maxDiff = std::max (maxDiff, std::abs (m - 0.5 * (s + p)));
    }
    CHECK (maxDiff < 1e-6);
}

TEST_CASE ("setPhase() does not turn the jump into a fake edge crossing", "[osc006][osc]")
{
    // From phase 0.05 (below the width) to 0.9 (above it): a reused oscillator
    // must continue exactly like a fresh one placed there (after the one
    // sample of output that was already computed before the jump).
    VcoOscillator reused, fresh;
    reused.prepare (48000.0);
    fresh.prepare (48000.0);
    reused.setPhase (0.0);
    for (int n = 0; n < 2; ++n)
        reused.process (440.0, 1.0f, 0.3f);
    reused.setPhase (0.9);
    fresh.setPhase (0.9);
    reused.process (440.0, 1.0f, 0.3f);
    fresh.process (440.0, 1.0f, 0.3f);
    double maxDiff = 0.0;
    for (int n = 0; n < 200; ++n)
        maxDiff = std::max (maxDiff, (double) std::abs (reused.process (440.0, 1.0f, 0.3f) - fresh.process (440.0, 1.0f, 0.3f)));
    CHECK (maxDiff == 0.0);
}
