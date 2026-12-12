// LFO hidden noise: Random shape with Freq fully clockwise = white noise
// (NOC-MOD-LFO-001, OM p.34-35). Threshold and level are INFERRED.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
SynthParams mapped (float freq, float shape, bool sync = false)
{
    hw::HardwareValues h;
    h.lfoFreq = freq;
    h.lfoShape = shape;
    h.lfoSync = sync;
    return hw::toSynthParams (h);
}

std::vector<float> lfoValues (const SynthParams& p, int n, int block = 1)
{
    SynthEngine e;
    e.prepare (48000.0, 1);
    e.setParams (p);
    std::vector<float> out, l ((size_t) block), r ((size_t) block);
    for (int i = 0; i < n; i += block)
    {
        e.render (l.data(), r.data(), block);
        out.push_back (e.getLfoValue());
    }
    return out;
}

struct Stats { double mean = 0, var = 0, lag1 = 0, minV = 1e9, maxV = -1e9; int changes = 0; };
Stats stats (const std::vector<float>& v)
{
    Stats s;
    for (float x : v)
        s.mean += x;
    s.mean /= (double) v.size();
    for (size_t i = 0; i < v.size(); ++i)
    {
        const double d = v[i] - s.mean;
        s.var += d * d;
        s.minV = std::min (s.minV, (double) v[i]);
        s.maxV = std::max (s.maxV, (double) v[i]);
        if (i > 0)
        {
            s.lag1 += d * (v[i - 1] - s.mean);
            s.changes += v[i] != v[i - 1] ? 1 : 0;
        }
    }
    s.lag1 /= s.var;
    s.var /= (double) v.size();
    return s;
}
} // namespace

TEST_CASE ("Hidden noise only for Random at the top of the Freq knob, not synced", "[lfo][noise]")
{
    CHECK (mapped (254, 4).lfo.noise);
    CHECK (mapped (254, 4.2f).lfo.noise); // shape rounds to Random
    CHECK (mapped (253.999f, 4).lfo.noise); // continuous host value at the top
    CHECK (mapped (253.5f, 4).lfo.noise);
    CHECK_FALSE (mapped (253.49f, 4).lfo.noise);
    CHECK_FALSE (mapped (253, 4).lfo.noise);
    CHECK_FALSE (mapped (254, 3).lfo.noise);
    CHECK_FALSE (mapped (254, 3.4f).lfo.noise);
    CHECK_FALSE (mapped (254, 4, true).lfo.noise); // synced: fastest division instead
}

TEST_CASE ("Hidden noise is white: new uniform value every sample", "[lfo][noise]")
{
    const auto s = stats (lfoValues (mapped (254, 4), 48000));
    CHECK (s.changes > 47990);               // a new value (almost) every sample
    CHECK (std::abs (s.mean) < 0.02);        // zero mean
    CHECK (std::abs (s.var - 1.0 / 3.0) < 0.01); // uniform -1..1 has variance 1/3
    CHECK (std::abs (s.lag1) < 0.02);        // uncorrelated sample to sample (flat spectrum)
    CHECK (s.minV >= -1.0);
    CHECK (s.maxV < 1.0);
    CHECK (s.minV < -0.99);
    CHECK (s.maxV > 0.99);
}

TEST_CASE ("Just below the top, Random is still sample & hold", "[lfo][noise]")
{
    const auto v = lfoValues (mapped (253, 4), 4800);
    const auto s = stats (v);
    const double hz = hw::lfoHz (253);
    // one new value per cycle: about 4800 * hz / 48000 changes in 0.1 s
    CHECK (s.changes <= (int) std::ceil (4800 * hz / 48000.0) + 1);
    CHECK (s.changes >= (int) std::floor (4800 * hz / 48000.0) - 1);
    CHECK (s.lag1 > 0.9); // held values: strongly correlated
}

TEST_CASE ("Synced Random at the top of the knob is the 1/64 division, not noise", "[lfo][noise]")
{
    const auto v = lfoValues (mapped (254, 4, true), 4800);
    // 1/64 note at 120 BPM = 375 samples per value
    CHECK (stats (v).changes <= 4800 / 375 + 1);
}

TEST_CASE ("Hidden noise with LFO depth: per-sample noise on the amp, gain stays 0..1", "[lfo][noise]")
{
    // Same note rendered with and without the LFO on the amp; the ratio is the LFO
    // gain per sample (amp destination uses the unipolar form of a bipolar shape).
    auto base = [] {
        SynthParams p = mapped (254, 4);
        p.slop = 0.0f;
        p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.5f };
        return p;
    };
    auto render = [] (SynthParams p, std::vector<float>& out) {
        SynthEngine e;
        e.prepare (48000.0, 512);
        e.setParams (p);
        e.noteOn (60, 1.0f);
        std::vector<float> l (512), r (512);
        for (int b = 0; b < 40; ++b)
        {
            e.render (l.data(), r.data(), 512);
            out.insert (out.end(), l.begin(), l.end());
        }
    };
    SynthParams mod = base();
    mod.lfo.initialAmount = 1.0f;
    mod.lfo.toAmp = true;
    REQUIRE (mod.lfo.noise);
    std::vector<float> dry, wet;
    render (base(), dry);
    render (mod, wet);
    std::vector<float> gains;
    for (size_t i = 4800; i < dry.size(); ++i) // after the 5 ms depth ramp and the attack
        if (std::abs (dry[i]) > 0.05f * SynthEngine::kVoiceBusGain) // gate relative to the voice level
            gains.push_back (wet[i] / dry[i]);
    REQUIRE (gains.size() > 5000);
    float lo = 1e9f, hi = -1e9f;
    double mean = 0;
    int changes = 0;
    for (size_t i = 0; i < gains.size(); ++i)
    {
        lo = std::min (lo, gains[i]);
        hi = std::max (hi, gains[i]);
        mean += gains[i];
        changes += i > 0 && std::abs (gains[i] - gains[i - 1]) > 1e-3f ? 1 : 0;
    }
    mean /= (double) gains.size();
    CHECK (lo >= -1e-3f);                     // unipolar: never inverts the signal
    CHECK (hi <= 1.0f + 1e-3f);
    CHECK (lo < 0.05f);                       // full depth reaches near silence
    CHECK (std::abs (mean - 0.5) < 0.03);     // uniform 0..1 gain
    CHECK (changes > (int) gains.size() * 9 / 10); // new gain (almost) every sample: noise, not S&H

    // The depth > 0 path reports noise values too (64-sample chunks).
    const auto s = stats (lfoValues (mod, 48000, 1));
    CHECK (s.changes > 47990);
    CHECK (std::abs (s.var - 1.0 / 3.0) < 0.01);
}
