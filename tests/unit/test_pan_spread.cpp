// NOC-STEREO-001 (#35): per-voice Pan Spread (OM p.59).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <initializer_list>
#include <limits>
#include <vector>

#include "dsp/params/HardwareMapping.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

namespace
{
constexpr double kSr = 48000.0;

SynthParams base (float spread)
{
    SynthParams p;
    p.lpfCutoffHz = 20000.0f;
    p.ampEnv = { 0.0005f, 0.001f, 1.0f, 0.05f };
    p.masterVolume = 1.0f;
    p.osc1.shape = 0.0f;
    p.osc2.level = 0.0f;
    p.panSpread = spread;
    return p;
}

struct Stereo
{
    std::vector<float> l, r;
};

// Notes started together; renders `seconds`. mono = true renders with right aliasing left.
Stereo play (const SynthParams& p, std::initializer_list<int> notes, double seconds = 0.3, bool mono = false)
{
    SynthEngine e;
    e.prepare (kSr, 512);
    e.setParams (p);
    for (int note : notes)
        e.noteOn (note, 1.0f);
    const int n = (int) std::lround (seconds * kSr);
    Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    for (int pos = 0; pos < n; pos += 480)
    {
        const int len = std::min (480, n - pos);
        e.render (s.l.data() + pos, mono ? s.l.data() + pos : s.r.data() + pos, len);
    }
    if (mono)
        s.r = s.l;
    return s;
}

double rms (const std::vector<float>& x, size_t from = 4800)
{
    double s = 0.0;
    for (size_t i = from; i < x.size(); ++i)
        s += (double) x[i] * x[i];
    return std::sqrt (s / (double) (x.size() - from));
}

double maxAbsDiff (const std::vector<float>& a, const std::vector<float>& b)
{
    double m = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
        m = std::max (m, (double) std::abs (a[i] - b[i]));
    return m;
}

double estimateFrequency (const std::vector<float>& x)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (size_t i = 4801; i < x.size(); ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
        {
            const double t = (double) (i - 1) + x[i - 1] / (double) (x[i - 1] - x[i]);
            if (first < 0.0)
                first = t;
            else
                ++count;
            last = t;
        }
    return count > 0 ? kSr * count / (last - first) : 0.0;
}
} // namespace

TEST_CASE ("Pan Spread 0, or one output channel, keeps the mono path exactly", "[pan]")
{
    const auto chord = { 45, 52, 57, 61, 64, 69 };
    const auto mono = play (base (0.0f), chord, 0.3, true);
    const auto stereo0 = play (base (0.0f), chord);
    CHECK (stereo0.l == mono.l); // stereo output at spread 0: the old mono sum on both sides
    CHECK (stereo0.r == mono.l);
    const auto oneChannel = play (base (1.0f), chord, 0.3, true);
    CHECK (oneChannel.l == mono.l); // one channel: spread ignored
}

TEST_CASE ("Full spread: notes alternate left and right", "[pan]")
{
    // The first note (57, 220 Hz) goes left, the second (64, ~329.6 Hz) right.
    const auto s = play (base (1.0f), { 57, 64 });
    const auto only57 = play (base (0.0f), { 57 }, 0.3, true);
    CHECK (std::abs (estimateFrequency (s.l) - 220.0) < 0.5);
    CHECK (std::abs (estimateFrequency (s.r) - 329.63) < 0.5);
    // The left channel is voice 0 alone, at the mono level (the near channel
    // stays at unity): same samples as voice 0 played on its own.
    CHECK (maxAbsDiff (s.l, only57.l) < 1.0e-6);
    // One note at full spread: nothing on the far side.
    const auto single = play (base (1.0f), { 57 });
    CHECK (rms (single.r, 0) == 0.0);
    CHECK (rms (single.l) == Catch::Approx (rms (only57.l)).epsilon (1e-6));
}

TEST_CASE ("Balance law: the far channel is 1 - spread, the near channel stays at unity", "[pan]")
{
    const auto ref = play (base (0.0f), { 57 }, 0.3, true);
    for (const float w : { 0.25f, 0.5f, 0.75f })
    {
        CAPTURE (w);
        const auto s = play (base (w), { 57 });
        CHECK (rms (s.l) / rms (ref.l) == Catch::Approx (1.0).epsilon (1e-5));
        CHECK (rms (s.r) / rms (ref.l) == Catch::Approx (1.0 - w).epsilon (1e-4));
    }
    // Voice 1 mirrors it: near = right.
    const auto two = play (base (0.5f), { 57, 64 });
    const auto twoRef = play (base (0.0f), { 57, 64 }, 0.3, true);
    // L = v0 + 0.5 v1, R = 0.5 v0 + v1: L + R = 1.5 x mono, L - R = 0.5 (v0 - v1).
    double sum = 0.0, ref2 = 0.0;
    for (size_t i = 4800; i < two.l.size(); ++i)
    {
        sum += std::pow ((double) two.l[i] + two.r[i] - 1.5 * twoRef.l[i], 2.0);
        ref2 += std::pow ((double) twoRef.l[i], 2.0);
    }
    CHECK (std::sqrt (sum / ref2) < 1.0e-5);
}

TEST_CASE ("Pan Spread changes glide, and returning to 0 restores the exact mono path", "[pan]")
{
    auto p = base (0.0f);
    SynthEngine e, ref;
    for (auto* x : { &e, &ref })
    {
        x->prepare (kSr, 512);
        x->setParams (p);
        x->noteOn (57, 1.0f);
    }
    std::vector<float> l (480), r (480), rl (480);
    auto step = [&] {
        e.render (l.data(), r.data(), 480);
        ref.render (rl.data(), rl.data(), 480);
    };
    for (int k = 0; k < 20; ++k)
        step();
    float peak = 0.0f;
    for (float v : l)
        peak = std::max (peak, std::abs (v));
    // 0 -> 1: right / left goes 1 -> 0 over ~5 ms; a step would move it all at once.
    p.panSpread = 1.0f;
    e.setParams (p);
    double prev = 1.0;
    // Largest change of right / left per sample over the next 10 blocks.
    auto watch = [&] {
        double worst = 0.0;
        int gap = 0;
        for (int k = 0; k < 10; ++k)
        {
            step();
            for (int i = 0; i < 480; ++i)
            {
                ++gap;
                if (std::abs (l[(size_t) i]) > 0.3f * peak)
                {
                    const double g = (double) r[(size_t) i] / l[(size_t) i];
                    worst = std::max (worst, std::abs (g - prev) / gap);
                    prev = g;
                    gap = 0;
                }
            }
        }
        return worst;
    };
    CHECK (watch() < 0.05);
    CHECK (prev < 1.0e-4);
    // Back to 0: right / left returns 0 -> 1 gradually too, then both channels
    // equal the mono engine exactly.
    p.panSpread = 0.0f;
    e.setParams (p);
    CHECK (watch() < 0.05);
    CHECK (prev == 1.0);
    step();
    CHECK (l == rl);
    CHECK (r == rl);
}

TEST_CASE ("Hardware mapping: Pan Spread 0-127 -> 0..1", "[pan][mapping]")
{
    hw::HardwareValues h;
    CHECK (hw::toSynthParams (h).panSpread == 0.0f);
    h.panSpread = 127.0f;
    CHECK (hw::toSynthParams (h).panSpread == 1.0f);
    h.panSpread = 63.5f;
    CHECK (hw::toSynthParams (h).panSpread == Catch::Approx (0.5f));
    h.panSpread = 300.0f;
    CHECK (hw::toSynthParams (h).panSpread == 1.0f);
    h.panSpread = std::numeric_limits<float>::quiet_NaN();
    CHECK (hw::toSynthParams (h).panSpread == 0.0f);
}

TEST_CASE ("A single-note line alternates sides; a sounding voice keeps its side", "[pan]")
{
    SynthEngine e;
    e.prepare (kSr, 512);
    e.setParams (base (1.0f));
    std::vector<float> l (480), r (480);
    auto energy = [&] (double& el, double& er) {
        el = er = 0.0;
        for (int k = 0; k < 10; ++k)
        {
            e.render (l.data(), r.data(), 480);
            for (int i = 0; i < 480; ++i) { el += (double) l[(size_t) i] * l[(size_t) i]; er += (double) r[(size_t) i] * r[(size_t) i]; }
        }
    };
    double el = 0.0, er = 0.0;
    for (int k = 0; k < 4; ++k) // each note ends before the next: always voice 0
    {
        CAPTURE (k);
        e.noteOn (57 + k, 1.0f);
        energy (el, er);
        CHECK ((k % 2 == 0 ? er : el) == 0.0); // left, right, left, right
        CHECK ((k % 2 == 0 ? el : er) > 0.0);
        e.noteOff (57 + k);
        for (int j = 0; j < 20; ++j)
            e.render (l.data(), r.data(), 480);
        REQUIRE (e.activeVoiceCount() == 0);
    }
    // Retrigger of a sounding note: same voice, same side (no jump).
    e.noteOn (70, 1.0f); // fifth note: left
    energy (el, er);
    REQUIRE (er == 0.0);
    e.noteOn (70, 1.0f);
    energy (el, er);
    CHECK (er == 0.0);
}

TEST_CASE ("Pan Spread carries the LFO and aftertouch to every voice", "[pan][lfo][aftertouch]")
{
    // At full spread with two notes, L + R is the mono sum (each voice on one
    // side at unity). With the LFO on Freq 1 and aftertouch on the Amp, that
    // must still hold: the panned path passes the same modulation to the voices.
    auto p = base (0.0f);
    p.lfo.shape = 0;
    p.lfo.rateHz = 5.0f;
    p.lfo.initialAmount = 0.3f;
    p.lfo.toFreq1 = true;
    p.ampEnvAmount = 0.5f;
    p.aftertouch.amount = 0.5f;
    p.aftertouch.toAmp = true;
    auto render = [] (const SynthParams& q, bool mono) {
        SynthEngine e;
        e.prepare (kSr, 512);
        e.setParams (q);
        e.setPressure (1.0f);
        e.noteOn (57, 1.0f);
        e.noteOn (64, 1.0f);
        Stereo s { std::vector<float> (19200), std::vector<float> (19200) };
        for (int pos = 0; pos < 19200; pos += 480)
            e.render (s.l.data() + pos, mono ? s.l.data() + pos : s.r.data() + pos, 480);
        return s;
    };
    const auto mono = render (p, true);
    auto wide = p;
    wide.panSpread = 1.0f;
    const auto s = render (wide, false);
    double err = 0.0, ref = 0.0;
    for (size_t i = 0; i < mono.l.size(); ++i)
    {
        err += std::pow ((double) s.l[i] + s.r[i] - mono.l[i], 2.0);
        ref += std::pow ((double) mono.l[i], 2.0);
    }
    CHECK (std::sqrt (err / ref) < 1.0e-5);
    // The modulation is really there: without it the sum differs.
    const auto plain = render (base (0.0f), true);
    double diff = 0.0;
    for (size_t i = 0; i < mono.l.size(); ++i)
        diff += std::pow ((double) plain.l[i] - mono.l[i], 2.0);
    CHECK (std::sqrt (diff / ref) > 0.1);
}

TEST_CASE ("Global Mono defeats Pan Spread: both channels carry the centred mono sum, bit for bit", "[pan][stereomono]")
{
    // NOC-STEREO-001 part 2 (OM p.17): in global Mono the voices are centred
    // regardless of Pan Spread.
    auto mono = base (1.0f);
    mono.monoOutput = true;
    const auto m = play (mono, { 48, 52, 55, 60 });
    const auto centred = play (base (0.0f), { 48, 52, 55, 60 });
    const auto spread = play (base (1.0f), { 48, 52, 55, 60 });
    REQUIRE (rms (centred.l) > 0.01);
    bool same = true, differs = false;
    for (size_t i = 0; i < m.l.size(); ++i)
    {
        same = same && m.l[i] == centred.l[i] && m.r[i] == centred.r[i];
        differs = differs || spread.l[i] != centred.l[i];
    }
    CHECK (same);
    CHECK (differs); // the spread really would have placed them
}

TEST_CASE ("Global Mono switched while notes sound glides the width, then is the mono sum", "[pan][stereomono]")
{
    auto p = base (1.0f);
    SynthEngine e, ref;
    e.prepare (kSr, 512);
    ref.prepare (kSr, 512);
    e.setParams (p);
    ref.setParams (base (0.0f));
    e.noteOn (57, 1.0f); // voice 0: left only at full spread
    ref.noteOn (57, 1.0f);
    std::vector<float> l (4800), r (4800), rl (4800), rr (4800);
    e.render (l.data(), r.data(), 4800);
    ref.render (rl.data(), rr.data(), 4800);
    REQUIRE (rms (l, 2400) > 0.01);
    CHECK (rms (r, 2400) == 0.0); // stereo, full spread: right silent
    p.monoOutput = true;
    e.setParams (p);
    std::fill (l.begin(), l.end(), 0.0f);
    std::fill (r.begin(), r.end(), 0.0f);
    std::fill (rl.begin(), rl.end(), 0.0f);
    std::fill (rr.begin(), rr.end(), 0.0f);
    e.render (l.data(), r.data(), 4800);
    ref.render (rl.data(), rr.data(), 4800);
    // A glide, not a step: the right channel comes in over a few ms.
    double early = 0.0, late = 0.0;
    // Over the first 0.5 ms (about half the 1.09 ms time constant) the right
    // channel stays below half the centred level; a step would give 1.
    for (int i = 0; i < 24; ++i)
        if (std::abs (rl[(size_t) i]) > 0.01f)
            early = std::max (early, (double) std::abs (r[(size_t) i]) / std::abs (rl[(size_t) i]));
    CHECK (early > 0.0);
    CHECK (early < 0.5);
    for (int i = 2400; i < 4800; ++i)
        late = std::max (late, (double) std::abs (r[(size_t) i] - l[(size_t) i]));
    CHECK (late == 0.0); // 50 ms in: the width has glided to ~0, and 1 - w rounds to exactly 1
    // The next block, after the glide: bit for bit the centred engine on both
    // channels. (The kDepthOff gate then also puts the engine back on its mono
    // path; that only saves CPU and is not observable in the output.)
    std::fill (l.begin(), l.end(), 0.0f);
    std::fill (r.begin(), r.end(), 0.0f);
    std::fill (rl.begin(), rl.end(), 0.0f);
    std::fill (rr.begin(), rr.end(), 0.0f);
    e.render (l.data(), r.data(), 4800);
    ref.render (rl.data(), rr.data(), 4800);
    bool same = true;
    for (size_t i = 0; i < l.size(); ++i)
        same = same && l[i] == rl[i] && r[i] == rr[i];
    CHECK (same);
}

TEST_CASE ("Stereo/Mono hardware value maps to the engine flag", "[pan][stereomono]")
{
    hw::HardwareValues h;
    CHECK_FALSE (hw::toSynthParams (h).monoOutput); // default Stereo
    h.stereoMono = 1.0f;
    CHECK (hw::toSynthParams (h).monoOutput);
    h.stereoMono = 0.4f;
    CHECK_FALSE (hw::toSynthParams (h).monoOutput);
    h.stereoMono = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE (hw::toSynthParams (h).monoOutput);
}
