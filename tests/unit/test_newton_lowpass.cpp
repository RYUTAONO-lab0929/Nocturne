// NOC-DSP-LPF-002 part 2: half-band 2x resampling and the selected NewtonLowpass.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <complex>
#include <vector>

#include "dsp/filters/LpfModels.h"
#include "dsp/voices/Voice.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kPiD = 3.141592653589793;

double magnitudeAt (const std::vector<double>& x, size_t from, double hz, double sr)
{
    std::complex<double> acc;
    for (size_t i = from; i < x.size(); ++i)
        acc += x[i] * std::polar (1.0, -2.0 * kPiD * hz * (double) i / sr);
    return 2.0 * std::abs (acc) / (double) (x.size() - from);
}

double halfBandDb (double hz)
{
    HalfBand h;
    std::vector<double> y (19200);
    for (size_t i = 0; i < y.size(); ++i)
        y[i] = h.filter (std::sin (2.0 * kPiD * hz * (double) i / 96000.0));
    return 20.0 * std::log10 (magnitudeAt (y, 4800, hz, 96000.0) + 1e-300);
}

double selfOscRatio (double sr, double fc)
{
    NewtonLowpass f;
    f.prepare (sr);
    const int n = (int) (2 * sr);
    std::vector<double> y ((size_t) n);
    for (int i = 0; i < n; ++i)
        y[(size_t) i] = f.process (i == 0 ? 0.01f : 0.0f, fc, 1.0f);
    double first = -1.0, last = -1.0;
    int count = 0;
    for (int i = (int) sr + 1; i < n; ++i)
        if (y[(size_t) i - 1] < 0.0 && y[(size_t) i] >= 0.0)
        {
            const double t = i - 1 + y[(size_t) i - 1] / (y[(size_t) i - 1] - y[(size_t) i]);
            if (first < 0.0)
                first = t;
            last = t;
            ++count;
        }
    return (count - 1) * sr / (last - first) / fc;
}
} // namespace

TEST_CASE ("Half-band: flat to 20 kHz, -6 dB at the base Nyquist, >= 80 dB down from 28 kHz (96 kHz rate)", "[lpf][halfband]")
{
    HalfBand h;
    double dc = 0.0;
    for (int n = 0; n < HalfBand::kTaps; ++n)
    {
        dc += h.tap (n);
        if (n != HalfBand::kCentre && (n - HalfBand::kCentre) % 2 == 0)
            CHECK (h.tap (n) == 0.0); // half-band structure
        CHECK (h.tap (n) == h.tap (HalfBand::kTaps - 1 - n)); // linear phase
    }
    CHECK (dc == Catch::Approx (1.0).epsilon (1e-12));
    // simulated: 0.00 dB to 21 kHz, -0.08 at 22k, -6.02 at 24k, -84.8 at 28k, -92.8 at 30k
    for (const double f : { 1000.0, 10000.0, 20000.0 })
        CHECK (std::abs (halfBandDb (f)) < 0.01);
    CHECK (halfBandDb (24000.0) == Catch::Approx (-6.02).margin (0.1));
    for (const double f : { 28000.0, 30000.0, 40000.0 })
        CHECK (halfBandDb (f) < -80.0);
}

TEST_CASE ("Oversampler2x: unity pass-band gain and exactly kCentre samples of latency", "[lpf][halfband]")
{
    Oversampler2x os;
    std::vector<double> y (400);
    for (size_t i = 0; i < y.size(); ++i)
        y[i] = os.process (i == 0 ? 1.0 : 0.0, [] (double v) { return v; });
    size_t peak = 0;
    for (size_t i = 0; i < y.size(); ++i)
        if (std::abs (y[i]) > std::abs (y[peak]))
            peak = i;
    CHECK ((int) peak == Oversampler2x::latencySamples());
    CHECK (Oversampler2x::latencySamples() == 47);
    CHECK (y[peak] > 0.95); // a whole-sample delay: the impulse is not split

    for (const double f : { 1000.0, 15000.0, 20000.0 })
    {
        Oversampler2x o;
        std::vector<double> z (24000);
        for (size_t i = 0; i < z.size(); ++i)
            z[i] = o.process (std::sin (2.0 * kPiD * f * (double) i / 48000.0), [] (double v) { return v; });
        CAPTURE (f);
        CHECK (std::abs (20.0 * std::log10 (magnitudeAt (z, 4800, f, 48000.0))) < 0.01);
    }
}

TEST_CASE ("NewtonLowpass: harmonics above the base Nyquist no longer alias", "[lpf][newton-lpf]")
{
    // 3 x 7 kHz into a wide-open filter. The tanh stages make odd harmonics;
    // 35 kHz folds to 13 kHz and 49 kHz to 1 kHz at 48 kHz.
    // Simulated, relative to the fundamental: 1x -67.0 / -83.4 dB, 2x -136.1 / -120.6 dB.
    auto aliases = [] (auto& f) {
        f.prepare (48000.0);
        std::vector<double> y (48000);
        for (size_t i = 0; i < y.size(); ++i)
            y[i] = f.process ((float) (3.0 * std::sin (2.0 * kPiD * 7000.0 * (double) i / 48000.0)), 15000.0, 0.3f);
        const double fund = magnitudeAt (y, 4800, 7000.0, 48000.0);
        return std::array<double, 2> { 20.0 * std::log10 (magnitudeAt (y, 4800, 13000.0, 48000.0) / fund),
                                        20.0 * std::log10 (magnitudeAt (y, 4800, 1000.0, 48000.0) / fund) };
    };
    lpf::Newton plain;
    NewtonLowpass over;
    const auto a1 = aliases (plain), a2 = aliases (over);
    CAPTURE (a1[0], a1[1], a2[0], a2[1]);
    CHECK (a1[0] > -75.0); // the 1x model really does alias here
    CHECK (a2[0] < -110.0);
    CHECK (a2[1] < -110.0);
}

TEST_CASE ("NewtonLowpass: self-oscillation tracks the cutoff to 15 kHz at 48 kHz", "[lpf][newton-lpf]")
{
    // The 1x model mode-locks above ~6 kHz (10 kHz -> exactly 8 kHz). At 2x,
    // simulated 0.8514 / 0.8522 / 0.8519 / 0.8429 at 1 / 6 / 10 / 15 kHz.
    for (const double fc : { 1000.0, 6000.0, 10000.0 })
    {
        const double r = selfOscRatio (48000.0, fc);
        CAPTURE (fc, r);
        CHECK (r > 0.846);
        CHECK (r < 0.856);
    }
    const double r15 = selfOscRatio (48000.0, 15000.0);
    CAPTURE (r15);
    CHECK (r15 > 0.838);
    CHECK (r15 < 0.848);
    const double r441 = selfOscRatio (44100.0, 10000.0);
    CAPTURE (r441);
    CHECK (r441 > 0.846);
    CHECK (r441 < 0.856);
}

TEST_CASE ("NewtonLowpass: small-signal response is the 4-pole low-pass, delayed by the latency", "[lpf][newton-lpf]")
{
    // fc = 1 kHz, res 0: -12.04 dB (1/4) at fc, about -48 dB two octaves up.
    auto gainDb = [] (double f) {
        NewtonLowpass lp;
        lp.prepare (48000.0);
        std::vector<double> y (24000);
        for (size_t i = 0; i < y.size(); ++i)
            y[i] = lp.process ((float) (1e-3 * std::sin (2.0 * kPiD * f * (double) i / 48000.0)), 1000.0, 0.0f);
        return 20.0 * std::log10 (magnitudeAt (y, 12000, f, 48000.0) / 1e-3);
    };
    CHECK (gainDb (100.0) > -0.5);
    CHECK (gainDb (1000.0) == Catch::Approx (-12.04).margin (0.1));
    CHECK (gainDb (4000.0) < -45.0);
}

TEST_CASE ("NewtonLowpass: cutoff is clamped to [10 Hz, 0.45 fs] of the base rate", "[lpf][newton-lpf]")
{
    auto run = [] (double fc) {
        NewtonLowpass f;
        f.prepare (48000.0);
        std::vector<float> y (2000);
        for (size_t i = 0; i < y.size(); ++i)
            y[i] = f.process ((float) std::sin ((double) i * 0.9), fc, 0.5f);
        return y;
    };
    CHECK (run (1e9) == run (0.45 * 48000.0));
    CHECK (run (0.0) == run (10.0));
    CHECK (run (NAN) == run (10.0));
}

TEST_CASE ("NewtonLowpass: extremes stay finite, reset clears, a decay reaches zero", "[lpf][newton-lpf]")
{
    NewtonLowpass f;
    f.prepare (48000.0);
    bool finite = true;
    for (const float x : { 1e6f, -1e6f, NAN, INFINITY, 0.0f })
        for (const float r : { 0.0f, 1.0f, NAN, 7.0f })
            for (int i = 0; i < 64; ++i)
                finite = finite && std::isfinite (f.process (x, 3000.0, r));
    CHECK (finite);
    CHECK (f.getFallbacks() == 0);
    for (int i = 0; i < 64; ++i) // fill the resampler buffers with signal
        f.process ((float) std::sin (i * 0.3), 3000.0, 0.5f);
    f.reset();
    bool silent = true;
    for (int i = 0; i < 256; ++i)
        silent = silent && f.process (0.0f, 1000.0, 1.0f) == 0.0f;
    CHECK (silent);

    f.process (1.0f, 1000.0, 0.5f);
    float y = 1.0f;
    for (int i = 0; i < 48000; ++i)
        y = f.process (0.0f, 1000.0, 0.5f);
    CHECK (y == 0.0f);
}

TEST_CASE ("NewtonLowpass: 96 kHz host keeps the self-oscillation ratio", "[lpf][newton-lpf]")
{
    // simulated 0.851-0.852 at 1 / 10 / 20 kHz
    for (const double fc : { 1000.0, 10000.0, 20000.0 })
    {
        const double r = selfOscRatio (96000.0, fc);
        CAPTURE (fc, r);
        CHECK (r > 0.846);
        CHECK (r < 0.856);
    }
}

TEST_CASE ("NewtonLowpass: a NaN input sample acts exactly like a zero", "[lpf][newton-lpf]")
{
    NewtonLowpass a, b;
    a.prepare (48000.0);
    b.prepare (48000.0);
    bool same = true;
    for (int i = 0; i < 2000; ++i)
    {
        const float x = (float) (0.5 * std::sin (i * 0.05));
        const float xa = i == 500 ? NAN : x;
        const float xb = i == 500 ? 0.0f : x;
        same = same && a.process (xa, 2000.0, 0.7f) == b.process (xb, 2000.0, 0.7f);
    }
    CHECK (same);
}

TEST_CASE ("NewtonLowpass: prepare clears the resampler and the core", "[lpf][newton-lpf]")
{
    NewtonLowpass f;
    f.prepare (48000.0);
    for (int i = 0; i < 64; ++i)
        f.process ((float) std::sin (i * 0.3), 3000.0, 0.5f);
    f.prepare (44100.0);
    bool silent = true;
    for (int i = 0; i < 256; ++i)
        silent = silent && f.process (0.0f, 3000.0, 0.5f) == 0.0f;
    CHECK (silent);
}

TEST_CASE ("NewtonLowpass: audio-rate cutoff modulation stays finite with no fallback", "[lpf][newton-lpf]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        NewtonLowpass f;
        f.prepare (sr);
        bool finite = true;
        for (int i = 0; i < (int) sr; ++i)
        {
            const double t = i / sr;
            const double fc = 200.0 * std::pow (100.0, 0.5 + 0.5 * std::sin (2.0 * kPiD * 3000.0 * t)); // 200 Hz - 20 kHz at 3 kHz
            const float x = std::sin (2.0 * kPiD * 110.0 * t) > 0.0 ? 5.0f : -5.0f;
            finite = finite && std::isfinite (f.process (x, fc, 1.0f));
        }
        CAPTURE (sr, f.getFallbacks());
        CHECK (finite);
        CHECK (f.getFallbacks() == 0);
    }
}

TEST_CASE ("NewtonLowpass: linear-phase pre-ringing before an onset stays below 1e-3", "[lpf][newton-lpf]")
{
    // A step (a saw starting) rings ahead of itself by up to the latency.
    // simulated: 5.6e-4 of a raw step here; 7.2e-4 absolute for a voice saw onset.
    NewtonLowpass f;
    f.prepare (48000.0);
    std::vector<float> y (200);
    for (size_t i = 0; i < y.size(); ++i)
        y[i] = f.process (i >= 100 ? 0.5f : 0.0f, 20000.0, 0.0f);
    double pre = 0.0;
    for (size_t i = 0; i < 100 + (size_t) NewtonLowpass::latencySamples() - 4; ++i)
        pre = std::max (pre, (double) std::abs (y[i]));
    CAPTURE (pre);
    CHECK (pre / 0.5 < 1e-3); // relative to the step
}

TEST_CASE ("Voice: the LPF self-oscillates at 0.851 x the cutoff (Newton model in the voice)", "[lpf][newton-lpf][voice]")
{
    // A near-silent oscillator kicks the filter; at res 1 the output is the
    // self-oscillation. The baseline LadderLowpass oscillated at fc (1.000).
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 0.001f;
    p.osc2.level = 0.0f;
    p.lpfCutoffHz = 2000.0f;
    p.lpfResonance = 1.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    voice.start (45, 1.0f, 1); // 110 Hz, far from the oscillation
    std::vector<float> y (96000, 0.0f);
    voice.render (p, y.data(), 96000);
    std::vector<double> tail (y.begin() + 48000, y.end());
    double first = -1.0, last = -1.0;
    int count = 0;
    for (size_t i = 1; i < tail.size(); ++i)
        if (tail[i - 1] < 0.0 && tail[i] >= 0.0)
        {
            const double t = (double) (i - 1) + tail[i - 1] / (tail[i - 1] - tail[i]);
            if (first < 0.0)
                first = t;
            last = t;
            ++count;
        }
    const double ratio = (count - 1) * 48000.0 / (last - first) / 2000.0;
    CAPTURE (ratio);
    CHECK (ratio > 0.84);
    CHECK (ratio < 0.86);
}

TEST_CASE ("NewtonLowpass: the core sees its input (latency - 1) / 2 + 0.5 samples late", "[lpf][newton-lpf]")
{
    // An impulse at sample 100 passes only while the cutoff is open; opening
    // it for 2 samples, the output is largest when the window sits on the
    // core's view of the impulse: 100 + 23.5. Voice delays the LPF controls by
    // exactly this (kLpfCoreDelay + a half-sample average).
    auto energyWithWindowAt = [] (int s0) {
        NewtonLowpass f;
        f.prepare (48000.0);
        double e = 0.0;
        for (int i = 0; i < 400; ++i)
        {
            const double fc = (i >= s0 && i < s0 + 2) ? 20000.0 : 10.0;
            const double y = f.process (i == 100 ? 1.0f : 0.0f, fc, 0.0f);
            e += y * y;
        }
        return e;
    };
    int best = 0;
    double bestE = -1.0;
    for (int s0 = 90; s0 < 140; ++s0)
    {
        const double e = energyWithWindowAt (s0);
        if (e > bestE)
        {
            bestE = e;
            best = s0;
        }
    }
    CAPTURE (best);
    CHECK ((best == 122 || best == 123)); // a 2-sample window covering 123.5
    CHECK ((NewtonLowpass::latencySamples() - 1) / 2 == 23);
}

TEST_CASE ("Voice: a reused idle voice does not replay the end of its previous note", "[lpf][newton-lpf][voice]")
{
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.005f };
    voice.start (93, 1.0f, 1);
    std::vector<float> y (24000, 0.0f);
    voice.render (p, y.data(), 4800);
    voice.release();
    voice.render (p, y.data(), 24000);
    REQUIRE (! voice.isActive());

    voice.start (33, 1.0f, 2);
    std::fill (y.begin(), y.end(), 0.0f);
    voice.render (p, y.data(), 256);
    double pre = 0.0;
    for (int i = 0; i < NewtonLowpass::latencySamples() - 4; ++i)
        pre = std::max (pre, (double) std::abs (y[(size_t) i]));
    CAPTURE (pre); // was 0.454 (the old note) before the reset on start
    CHECK (pre < 1e-3);
}

TEST_CASE ("Voice: the VCA gain is delayed with the LPF audio", "[lpf][newton-lpf][voice]")
{
    // The amp gain (here an LFO amp step 1 -> 0 at sample 2000) must act on the
    // audio computed at that time, which leaves the LPF 47 samples later.
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = 20000.0f;
    p.lfo.toAmp = true;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    std::vector<float> gain (4000), value (4000, 0.0f);
    for (int i = 0; i < 4000; ++i)
        gain[(size_t) i] = i < 2000 ? 1.0f : 0.0f;
    LfoBlock lfo { value.data(), gain.data() };
    voice.start (57, 1.0f, 1);
    std::vector<float> y (4000, 0.0f);
    voice.render (p, y.data(), 4000, lfo);
    const int d = NewtonLowpass::latencySamples();
    double before = 0.0, after = 0.0;
    for (int i = 2000; i < 2000 + d; ++i)
        before = std::max (before, (double) std::abs (y[(size_t) i]));
    for (int i = 2000 + d; i < 4000; ++i)
        after = std::max (after, (double) std::abs (y[(size_t) i]));
    CAPTURE (before, after);
    CHECK (before > 0.05); // the audio from before the step still plays
    CHECK (after == 0.0);  // and stops exactly when its gain does
}

namespace
{
/** Voice output when an LFO step (value -1 -> +1 or +1 -> -1) at sample 2000
    moves one filter's cutoff by 8 octaves; the gain path is left at 1. */
std::vector<float> renderFilterStep (bool lpfRoute, double baseHz,
                                     Voice::FilterOrder order = Voice::kDefaultFilterOrder, int stepAt = 2000)
{
    Voice voice;
    voice.setFilterOrder (order);
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = lpfRoute ? (float) baseHz : 20000.0f;
    p.hpfCutoffHz = lpfRoute ? 10.0f : (float) baseHz;
    p.lfo.toLpf = lpfRoute;
    p.lfo.toHpf = ! lpfRoute;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
    std::vector<float> value (4000), gain (4000, 1.0f);
    for (int i = 0; i < 4000; ++i) // LPF: closed then open; HPF: closed (high) then open (low)
        value[(size_t) i] = (i < stepAt) == lpfRoute ? -1.0f : 1.0f;
    LfoBlock lfo { value.data(), gain.data() };
    voice.start (57, 1.0f, 1);
    std::vector<float> y (4000, 0.0f);
    voice.render (p, y.data(), 4000, lfo);
    return y;
}

double maxAbs (const std::vector<float>& y, int from, int to)
{
    double m = 0.0;
    for (int i = from; i < to; ++i)
        m = std::max (m, (double) std::abs (y[(size_t) i]));
    return m;
}
} // namespace

TEST_CASE ("Voice: LPF and HPF cutoff modulation act on the audio they were computed for", "[lpf][newton-lpf][voice]")
{
    // Opening a filter at sample 2000 must change the output only when the
    // audio computed at 2000 leaves the LPF: 47 samples later. Without the
    // control delays the change shows at ~2023 (LPF) or 2000 (HPF).
    const int d = NewtonLowpass::latencySamples();
    SECTION ("LPF: 18.75 Hz -> 4.8 kHz")
    {
        const auto y = renderFilterStep (true, 300.0);
        const double closed = maxAbs (y, 2000, 2000 + d - 4), open = maxAbs (y, 2000 + d + 8, 2000 + d + 200);
        CAPTURE (closed, open);
        CHECK (closed < 0.1 * open);
        CHECK (maxAbs (y, 2000 + d - 20, 2000 + d - 4) < 0.1 * open); // still closed just before
    }
    SECTION ("HPF: 20 kHz -> 78 Hz, in both filter orders (NOC-DSP-HPF-002)")
    {
        // Before the LPF the HPF's controls are delayed 23.5 samples (to the
        // LPF core's input), after it 47: either way the output changes at 47.
        // Onsets pinned to the sample (simulated): 1 sample late moves a fast
        // HPF sweep by about -24 dB (PR #144 review).
        for (const auto order : { Voice::FilterOrder::hpfThenLpf, Voice::FilterOrder::lpfThenHpf })
        {
            const auto y = renderFilterStep (false, 1250.0, order);
            const double closed = maxAbs (y, 2000, 2000 + d - 4), open = maxAbs (y, 2000 + d + 8, 2000 + d + 200);
            // Onset: the first sample that differs from a twin whose HPF never opens.
            const auto twin = renderFilterStep (false, 1250.0, order, 4000);
            int onset = -1;
            for (int k = 0; k < 2400 && onset < 0; ++k)
                if (std::abs (y[(size_t) k] - twin[(size_t) k]) > 1.0e-3)
                    onset = k - 2000;
            CAPTURE ((int) order, closed, open, onset);
            CHECK (closed < 0.1 * open);
            // H1 shows 1 sample later at this threshold (the HPF's first effect
            // passes the LPF core before it reaches 1e-3; at 1e-5 both are 47).
            CHECK (onset == (order == Voice::FilterOrder::hpfThenLpf ? d + 1 : d));
        }
    }
}

TEST_CASE ("Voice: output level at full resonance (baseline for the headroom work)", "[lpf][newton-lpf][voice]")
{
    // Simulated single-voice peak (velocity 1, osc 1 saw only): fc 1 kHz,
    // res 0 -> 0.35, res 1 -> 0.75. Pinned so later level changes are
    // deliberate; headroom is NOC-DSP-MIX-001 / VCA-001.
    auto peakAt = [] (float res) {
        Voice voice;
        voice.prepare (48000.0, 0x1234u);
        SynthParams p;
        p.osc1.level = 1.0f;
        p.lpfCutoffHz = 1000.0f;
        p.lpfResonance = res;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
        voice.start (57, 1.0f, 1);
        std::vector<float> y (48000, 0.0f);
        voice.render (p, y.data(), 48000);
        return maxAbs (y, 4800, 48000);
    };
    const double p0 = peakAt (0.0f), p1 = peakAt (1.0f);
    CAPTURE (p0, p1);
    CHECK (p0 > 0.2);
    CHECK (p0 < 0.4);
    CHECK (p1 > 0.7);
    CHECK (p1 < 1.0);
}

TEST_CASE ("Voice: the shortest release plays out to silence (delayed VCA gain)", "[lpf][newton-lpf][voice]")
{
    // The VCA gain is delayed 47 samples with the LPF audio, so the voice must
    // keep rendering that long after the envelope ends; cutting it there left
    // a step from 0.126 to 0 (a click) at the 0.5 ms release floor.
    Voice voice;
    voice.prepare (48000.0, 0x1234u);
    SynthParams p;
    p.osc1.level = 1.0f;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.0005f };
    voice.start (57, 1.0f, 1);
    std::vector<float> y (4800, 0.0f);
    voice.render (p, y.data(), 4800);
    voice.release();
    std::vector<float> tail;
    for (int b = 0; b < 100 && voice.isActive(); ++b)
    {
        float s = 0.0f;
        voice.render (p, &s, 1);
        tail.push_back (s);
    }
    REQUIRE (! voice.isActive());
    REQUIRE (tail.size() > 8);
    const double last = std::abs (tail.back());
    double maxStep = 0.0;
    for (size_t i = tail.size() - 8; i < tail.size(); ++i)
        maxStep = std::max (maxStep, (double) std::abs (tail[i] - tail[i - 1]));
    CAPTURE (tail.size(), last, maxStep);
    CHECK (tail.size() >= (size_t) NewtonLowpass::latencySamples());
    CHECK (last < 1e-3);
    CHECK (maxStep < 1e-3);
}

// ---- NOC-DSP-OSC-006 (#24): per-rate factor, 1x from 176.4 kHz ----

TEST_CASE ("NewtonLowpass: 2x below 176.4 kHz, 1x from it (latency 47 or 0)", "[lpf][newton-lpf][osc006]")
{
    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        NewtonLowpass f;
        f.prepare (sr);
        CAPTURE (sr);
        CHECK (f.isOversampled());
        CHECK (f.latency() == 47);
        CHECK (NewtonLowpass::latencySamplesAt (sr) == 47);
    }
    for (const double sr : { 176400.0, 192000.0 })
    {
        NewtonLowpass f;
        f.prepare (sr);
        CAPTURE (sr);
        CHECK (! f.isOversampled());
        CHECK (f.latency() == 0);
        CHECK (NewtonLowpass::latencySamplesAt (sr) == 0);
    }
    CHECK (NewtonLowpass::latencySamplesAt (0.0) == 47); // unknown rate: the 2x value
    // Preparing again at another rate switches the mode.
    NewtonLowpass f;
    f.prepare (192000.0);
    f.prepare (48000.0);
    CHECK (f.latency() == 47);
}

TEST_CASE ("NewtonLowpass: at 192 kHz (1x) the response starts at once", "[lpf][newton-lpf][osc006]")
{
    // An impulse through an open filter peaks within a few samples at 1x; at
    // 2x it would peak at the half-band centre (47).
    NewtonLowpass f;
    f.prepare (192000.0);
    int peakAt = -1;
    float peak = 0.0f;
    for (int i = 0; i < 200; ++i)
    {
        const float y = std::abs (f.process (i == 0 ? 0.1f : 0.0f, 20000.0, 0.0f));
        if (y > peak)
        {
            peak = y;
            peakAt = i;
        }
    }
    CAPTURE (peakAt, peak);
    CHECK (peak > 0.0f);
    CHECK (peakAt < 10);
}

TEST_CASE ("NewtonLowpass: 192 kHz host (1x) keeps the self-oscillation ratio", "[lpf][newton-lpf][osc006]")
{
    // At 1x the core runs at 192 kHz, as fast as at 2x for a 96 kHz host.
    for (const double fc : { 1000.0, 10000.0, 20000.0 })
    {
        const double r = selfOscRatio (192000.0, fc);
        CAPTURE (fc, r);
        CHECK (r > 0.846);
        CHECK (r < 0.856);
    }
}

TEST_CASE ("Voice at 192 kHz: no control delays, the gain and cutoff act at once", "[lpf][newton-lpf][voice][osc006]")
{
    // At 1x the LPF has no latency, so the control delays must be 0: a gain
    // step at sample 2000 silences sample 2000, and a cutoff step opens there.
    SECTION ("VCA gain")
    {
        Voice voice;
        voice.prepare (192000.0, 0x1234u);
        SynthParams p;
        p.osc1.level = 1.0f;
        p.lpfCutoffHz = 20000.0f;
        p.lfo.toAmp = true;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
        std::vector<float> gain (4000), value (4000, 0.0f);
        for (int i = 0; i < 4000; ++i)
            gain[(size_t) i] = i < 2000 ? 1.0f : 0.0f;
        LfoBlock lfo { value.data(), gain.data() };
        voice.start (57, 1.0f, 1);
        std::vector<float> y (4000, 0.0f);
        voice.render (p, y.data(), 4000, lfo);
        double before = 0.0, after = 0.0;
        for (int i = 1600; i < 2000; ++i)
            before = std::max (before, (double) std::abs (y[(size_t) i]));
        for (int i = 2000; i < 4000; ++i)
            after = std::max (after, (double) std::abs (y[(size_t) i]));
        CAPTURE (before, after);
        CHECK (before > 0.05);
        CHECK (after == 0.0);
    }
    SECTION ("LPF cutoff")
    {
        Voice voice;
        voice.prepare (192000.0, 0x1234u);
        SynthParams p;
        p.osc1.level = 1.0f;
        p.lpfCutoffHz = 300.0f;
        p.lfo.toLpf = true;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.1f };
        std::vector<float> value (4000), gain (4000, 1.0f);
        for (int i = 0; i < 4000; ++i)
            value[(size_t) i] = i < 2000 ? -1.0f : 1.0f;
        LfoBlock lfo { value.data(), gain.data() };
        voice.start (57, 1.0f, 1);
        std::vector<float> y (4000, 0.0f);
        voice.render (p, y.data(), 4000, lfo);
        const double closed = maxAbs (y, 1900, 2000), open = maxAbs (y, 2008, 2200);
        CAPTURE (closed, open);
        CHECK (closed < 0.1 * open);
        const double early = maxAbs (y, 2000, 2040); // before a 47-sample control delay would end
        CAPTURE (early);
        CHECK (early > 5.0 * closed);
    }
}

TEST_CASE ("Voice at 192 kHz: the voice ends when its release does (no latency tail)", "[lpf][newton-lpf][voice][osc006]")
{
    auto tailLength = [] (double sr) {
        Voice voice;
        voice.prepare (sr, 0x1234u);
        SynthParams p;
        p.osc1.level = 1.0f;
        p.lpfCutoffHz = 20000.0f;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.0005f };
        voice.start (57, 1.0f, 1);
        std::vector<float> y (4800, 0.0f);
        voice.render (p, y.data(), 4800);
        voice.release();
        int n = 0;
        float s = 0.0f;
        for (; n < 10000 && voice.isActive(); ++n)
            voice.render (p, &s, 1);
        return n;
    };
    // At 48 kHz the voice plays its release (1 ms here, 48 samples) plus the
    // 47-sample latency tail; at 192 kHz only the release (4 x 48 samples).
    const int t192 = tailLength (192000.0), t48 = tailLength (48000.0);
    CAPTURE (t192, t48);
    const int release48 = t48 - 47;
    REQUIRE (release48 > 0);
    CHECK (std::abs (t192 - 4 * release48) <= 4); // a 47-sample tail would add 47
}

TEST_CASE ("NewtonLowpass: at 192 kHz (1x) a hot input aliases like a 96 kHz host (2x), not like 192 kHz at 2x", "[lpf][newton-lpf][osc006]")
{
    // The threshold argument: 1x at 192 kHz runs the core at the same rate as
    // 2x at 96 kHz, so its aliases are the same. A 10x-hot 7.3 kHz sine (far
    // above today's voice levels, which stay within about +-2) makes tanh
    // harmonics up to the core rate; the 25th (182.5 kHz) and 27th (197.1 kHz)
    // fold to 9.5 and 5.1 kHz at a 192 kHz core rate. Relative to the
    // fundamental, in dB. Against 2x at 192 kHz (core 384 kHz) this is a real
    // regression, inaudible at current levels (docs/architecture/LPF_MODELS.md).
    const double f0 = 7300.0;
    auto aliasDb = [&] (double sr, double aliasHz) {
        NewtonLowpass f;
        f.prepare (sr);
        const int n = (int) sr;
        std::vector<double> y ((size_t) n);
        for (int i = 0; i < n; ++i)
            y[(size_t) i] = f.process ((float) (10.0 * std::sin (2.0 * kPiD * f0 * i / sr)), 20000.0, 0.0f);
        const double fund = magnitudeAt (y, (size_t) (sr / 10), f0, sr);
        return 20.0 * std::log10 (magnitudeAt (y, (size_t) (sr / 10), aliasHz, sr) / fund + 1e-300);
    };
    for (const double aliasHz : { 192000.0 - 25.0 * f0, 27.0 * f0 - 192000.0 })
    {
        const double at192 = aliasDb (192000.0, aliasHz), at96 = aliasDb (96000.0, aliasHz);
        CAPTURE (aliasHz, at192, at96);
        CHECK (std::abs (at192 - at96) < 3.0); // same core rate, same aliases
        CHECK (at192 > -120.0);                // and they are really there (the measure works)
    }
}

TEST_CASE ("Voice: preparing again at another rate behaves like a fresh voice", "[lpf][newton-lpf][voice][osc006]")
{
    // A host that changes rate calls prepare again on the same voices. The
    // control delays, the release tail and the LPF mode must follow.
    auto render = [] (Voice& v, double sr) {
        SynthParams p;
        p.osc1.level = 1.0f;
        p.lpfCutoffHz = 2000.0f;
        p.lpfResonance = 0.5f;
        p.lfo.toAmp = true;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.0005f };
        std::vector<float> gain (4000), value (4000, 0.0f);
        for (int i = 0; i < 4000; ++i)
            gain[(size_t) i] = i < 2000 ? 1.0f : 0.25f;
        LfoBlock lfo { value.data(), gain.data() };
        v.start (57, 1.0f, 1);
        std::vector<float> y (4000, 0.0f);
        v.render (p, y.data(), 4000, lfo);
        v.release();
        for (int n = 0; n < 2000 && v.isActive(); ++n)
        {
            float s = 0.0f;
            v.render (p, &s, 1);
            y.push_back (s);
        }
        (void) sr;
        return y;
    };
    for (const auto& [first, second] : { std::pair { 192000.0, 48000.0 }, std::pair { 48000.0, 192000.0 } })
    {
        CAPTURE (first, second);
        Voice reused, fresh;
        reused.prepare (first, 0x1234u);
        render (reused, first); // leave state from the first rate behind
        reused.prepare (second, 0x1234u);
        fresh.prepare (second, 0x1234u);
        const auto a = render (reused, second), b = render (fresh, second);
        REQUIRE (a.size() == b.size()); // same release tail length
        double diff = 0.0;
        for (size_t i = 0; i < a.size(); ++i)
            diff = std::max (diff, (double) std::abs (a[i] - b[i]));
        CHECK (diff == 0.0);
    }
}
