// Tests for the effects framework (NOC-FX-001).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <vector>

#include "dsp/effects/EffectsChain.h"

using namespace nocturne::dsp::fx;

namespace
{
constexpr double kSr = 48000.0;

// Test processors (stand-ins for real effects).
struct Gain final : Processor
{
    explicit Gain (float g, float offset = 0.0f) : gain (g), add (offset) {}
    void prepare (double, int mb) override { preparedBlock = mb; }
    void reset() noexcept override {}
    void process (float* l, float* r, int n, const SlotParams&, const Clock&) noexcept override
    {
        for (int i = 0; i < n; ++i)
        {
            l[i] = l[i] * gain + add;
            r[i] = r[i] * gain + add;
        }
    }
    float gain, add;
    int preparedBlock = 0;
};
// Broken effect: emits NaN (bypass must still isolate it).
struct NanFx final : Processor
{
    void prepare (double, int) override {}
    void reset() noexcept override {}
    void process (float* l, float* r, int n, const SlotParams&, const Clock&) noexcept override
    {
        for (int i = 0; i < n; ++i)
            l[i] = r[i] = NAN;
    }
};
// Stateful: outputs a counter of processed samples since reset (detects resets/tails).
struct Counter final : Processor
{
    void prepare (double, int) override {}
    void reset() noexcept override { count = 0; }
    void process (float* l, float* r, int n, const SlotParams&, const Clock&) noexcept override
    {
        for (int i = 0; i < n; ++i)
            l[i] = r[i] = static_cast<float> (++count);
    }
    long count = 0;
};

std::vector<float> noise (int n, unsigned seed)
{
    std::vector<float> v ((size_t) n);
    for (auto& x : v)
    {
        seed = seed * 1664525u + 1013904223u;
        x = static_cast<float> (seed >> 8) / 16777216.0f * 2.0f - 1.0f;
    }
    return v;
}

Factory factory (Type invertType = Type::chorus)
{
    return [invertType] (Type t) -> std::unique_ptr<Processor> {
        if (t == invertType)
            return std::make_unique<Gain> (-1.0f);
        if (t == Type::bbd)
            return std::make_unique<Gain> (1.0f, 0.5f); // x + 0.5
        if (t == Type::ddl)
            return std::make_unique<Gain> (2.0f);      // 2x
        if (t == Type::phaser1 || t == Type::hall)
            return std::make_unique<Counter>();
        return nullptr;
    };
}

SlotParams slot (Type t, float mix) { SlotParams p; p.type = t; p.mix = mix; return p; }

/** Run until every ramp is settled (well past 10 ms). */
void settle (EffectsChain& c)
{
    std::vector<float> l (4096, 0.0f), r (4096, 0.0f);
    c.process (l.data(), r.data(), 4096);
}
} // namespace

TEST_CASE ("Slots: A has Off + 9 types, B adds the 4 reverbs (B only)", "[fx]")
{
    CHECK (kSlotATypeCount == 10);
    CHECK (kSlotBTypeCount == 14);
    EffectsChain c;
    c.prepare (kSr, 256);
    for (int t = 0; t < kTypeCount; ++t)
    {
        const auto type = static_cast<Type> (t);
        INFO ("type " << t);
        CHECK (c.setSlot (1, slot (type, 0.5f)));
        CHECK (c.getSlot (1).type == type);
        CHECK (c.setSlot (0, slot (type, 0.5f)) == ! isReverb (type));
        CHECK (c.getSlot (0).type == (isReverb (type) ? Type::off : type));
    }
    CHECK_FALSE (c.setSlot (0, slot (static_cast<Type> (99), 0.5f)));
    CHECK (c.getSlot (0).type == Type::off);
    CHECK_FALSE (c.setSlot (2, slot (Type::chorus, 0.5f)));
}

TEST_CASE ("True bypass: chain Off leaves the buffers bit-identical", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 256, factory());
    c.setSlot (0, slot (Type::chorus, 1.0f));
    c.setSlot (1, slot (Type::ddl, 1.0f));
    const auto dry = noise (1000, 1);
    auto l = dry, r = noise (1000, 2);
    const auto rDry = r;
    c.process (l.data(), r.data(), 1000); // default: Off
    CHECK (std::memcmp (l.data(), dry.data(), dry.size() * sizeof (float)) == 0);
    CHECK (std::memcmp (r.data(), rDry.data(), rDry.size() * sizeof (float)) == 0);
    CHECK (c.isBypassed());

    // On, then Off again: after the fade the path is bit-identical once more.
    c.setEnabled (true);
    settle (c);
    l = dry;
    c.process (l.data(), r.data(), 1000);
    CHECK (std::memcmp (l.data(), dry.data(), dry.size() * sizeof (float)) != 0); // effects audible
    c.setEnabled (false);
    l = dry;
    c.process (l.data(), r.data(), 100); // fading: not yet bypassed
    CHECK_FALSE (c.isBypassed());
    CHECK (std::memcmp (l.data(), dry.data(), 100 * sizeof (float)) != 0);
    settle (c);
    CHECK (c.isBypassed());
    l = dry;
    c.process (l.data(), r.data(), 1000);
    CHECK (std::memcmp (l.data(), dry.data(), dry.size() * sizeof (float)) == 0);
}

TEST_CASE ("Off and unimplemented types pass the signal through exactly while On", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 256); // no factory: nothing implemented
    c.setSlot (0, slot (Type::chorus, 1.0f));
    c.setSlot (1, slot (Type::plate, 0.7f));
    c.setEnabled (true);
    CHECK_FALSE (c.isImplemented (Type::chorus));
    const auto dry = noise (3000, 3);
    auto l = dry, r = dry;
    c.process (l.data(), r.data(), 3000);
    CHECK (std::memcmp (l.data(), dry.data(), dry.size() * sizeof (float)) == 0);
}

TEST_CASE ("Mix is a linear dry/wet crossfade per slot", "[fx]")
{
    for (float m : { 0.0f, 0.25f, 0.5f, 1.0f })
    {
        INFO ("mix " << m);
        EffectsChain c;
        c.setSlot (0, slot (Type::chorus, m)); // inverter: wet = -dry
        c.setEnabled (true);
        c.prepare (kSr, 256, factory());
        settle (c);
        const auto dry = noise (500, 4);
        auto l = dry, r = dry;
        c.process (l.data(), r.data(), 500);
        bool ok = true;
        for (size_t i = 0; i < dry.size(); ++i)
            ok = ok && std::abs (l[i] - dry[i] * (1.0f - 2.0f * m)) < 1e-6f;
        CHECK (ok);
    }
}

TEST_CASE ("Slots run in series, A then B", "[fx]")
{
    EffectsChain c;
    c.setSlot (0, slot (Type::bbd, 1.0f)); // x + 0.5
    c.setSlot (1, slot (Type::ddl, 1.0f)); // 2x
    c.setEnabled (true);
    c.prepare (kSr, 256, factory());
    settle (c);
    std::vector<float> l { 0.1f, -0.3f }, r { 0.0f, 0.0f };
    c.process (l.data(), r.data(), 2);
    CHECK (l[0] == Catch::Approx ((0.1 + 0.5) * 2.0)); // B after A
    CHECK (l[1] == Catch::Approx ((-0.3 + 0.5) * 2.0));
}

TEST_CASE ("Mix, On/Off and type changes are ramped, not stepped", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 256, factory());
    c.setSlot (0, slot (Type::chorus, 0.0f));
    c.setEnabled (true);
    settle (c);
    std::vector<float> l (2000, 1.0f), r (2000, 1.0f);
    c.setSlot (0, slot (Type::chorus, 1.0f)); // mix 0 -> 1: output goes 1 -> -1
    c.process (l.data(), r.data(), 2000);
    float maxStep = 0.0f;
    for (size_t i = 1; i < l.size(); ++i)
        maxStep = std::max (maxStep, std::abs (l[i] - l[i - 1]));
    CHECK (l.front() > 0.99f);
    CHECK (l.back() == -1.0f);
    CHECK (maxStep < 2.0f / 400.0f); // spread over ~480 samples (10 ms)

    // Type change chorus (-x) -> ddl (2x) at mix 1: dips through dry, never jumps.
    std::fill (l.begin(), l.end(), 1.0f);
    c.setSlot (0, slot (Type::ddl, 1.0f));
    c.process (l.data(), r.data(), 2000);
    maxStep = 0.0f;
    for (size_t i = 1; i < l.size(); ++i)
        maxStep = std::max (maxStep, std::abs (l[i] - l[i - 1]));
    CHECK (maxStep < 2.0f / 400.0f);
    CHECK (l.back() == 2.0f);
    CHECK (c.activeType (0) == Type::ddl);
}

TEST_CASE ("Turning on and changing type start effects from silence", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 64, factory());
    c.setSlot (1, slot (Type::hall, 1.0f)); // counter
    c.setEnabled (true);
    std::vector<float> l (64), r (64);
    auto run = [&] { std::fill (l.begin(), l.end(), 0.0f); std::fill (r.begin(), r.end(), 0.0f); c.process (l.data(), r.data(), 64); };
    for (int b = 0; b < 100; ++b)
        run();
    CHECK (l.back() == 6400.0f);
    c.setEnabled (false);
    settle (c);
    c.setEnabled (true); // from fully off: reset, no stale state
    run();
    CHECK (l.back() < 64.0f);    // counter restarted (output still fading in)
    CHECK (l.back() > 0.0f);

    // Switch to another stateful type and back: each starts at 0 again.
    settle (c);
    c.setSlot (1, slot (Type::phaser1, 1.0f));
    settle (c);
    c.setSlot (1, slot (Type::hall, 1.0f));
    for (int b = 0; b < 40; ++b) // past the 2 x 10 ms duck
        run();
    CHECK (l.back() < 2560.0f); // restarted after the switch, not 6400 + ...
}

TEST_CASE ("Long blocks are split; processors are prepared with the block size", "[fx]")
{
    auto made = std::make_shared<Gain*> (nullptr);
    EffectsChain c;
    c.prepare (kSr, 128, [made] (Type t) -> std::unique_ptr<Processor> {
        if (t != Type::ddl)
            return nullptr;
        auto g = std::make_unique<Gain> (2.0f);
        if (*made == nullptr)
            *made = g.get();
        return g;
    });
    REQUIRE (*made != nullptr);
    CHECK ((*made)->preparedBlock == 128);
    c.setSlot (0, slot (Type::ddl, 1.0f));
    c.setEnabled (true);
    settle (c);
    std::vector<float> l (1000, 0.25f), r (1000, 0.25f);
    c.process (l.data(), r.data(), 1000);
    CHECK (l.front() == 0.5f);
    CHECK (l.back() == 0.5f);
}

TEST_CASE ("Bad panel values are sanitised", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 64);
    SlotParams p = slot (Type::chorus, NAN);
    p.param1 = 7.0f;
    p.param2 = -INFINITY;
    c.setSlot (0, p);
    CHECK (c.getSlot (0).mix == 0.0f);
    CHECK (c.getSlot (0).param1 == 1.0f);
    CHECK (c.getSlot (0).param2 == 0.0f);
}

TEST_CASE ("Delay sync: manual divisions, 1 s maximum by halving", "[fx][sync]")
{
    CHECK (kDelaySyncCount == 11);
    CHECK (delaySyncSeconds (5, 120.0) == Catch::Approx (0.5));      // quarter at 120
    CHECK (delaySyncSeconds (10, 120.0) == Catch::Approx (0.125));   // sixteenth
    CHECK (delaySyncSeconds (2, 60.0) == Catch::Approx (1.0));       // half note at 60 BPM: 2 s -> 1 s (OM p.31)
    CHECK (delaySyncSeconds (0, 30.0) == Catch::Approx (1.0));       // 8 s -> 1 s
    CHECK (delaySyncSeconds (1, 100.0) == Catch::Approx (0.9));      // 1.8 s -> 0.9 s
    CHECK (delaySyncSeconds (3, 120.0) == Catch::Approx (1.0 / 3.0)); // quarter triplet (INFERRED typo fix)
    CHECK (delaySyncSeconds (8, 120.0) == Catch::Approx (1.0 / 6.0)); // eighth triplet (INFERRED typo fix)
    for (int i = 0; i < kDelaySyncCount; ++i)
        for (double bpm : { 30.0, 61.0, 120.0, 250.0 })
        {
            const double t = delaySyncSeconds (i, bpm);
            CHECK (t <= 1.0);
            CHECK (t > 0.5 * std::min (1.0, kDelaySyncBeats[i] * 60.0 / bpm) - 1e-12); // halved only as needed
        }
    int previous = -1, changes = 0;
    for (int v = 0; v <= 255; ++v)
    {
        const int idx = delaySyncIndex (v / 255.0f);
        CHECK (idx >= previous);
        changes += idx != previous ? 1 : 0;
        previous = idx;
    }
    CHECK (changes == kDelaySyncCount);
    CHECK (delaySyncIndex (NAN) == 0);
}

TEST_CASE ("Bypass never touches the signal: negative zero and a NaN-producing effect", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 64, [] (Type t) -> std::unique_ptr<Processor> {
        return t == Type::chorus ? std::make_unique<NanFx>() : nullptr;
    });
    c.setSlot (0, slot (Type::chorus, 1.0f));
    std::vector<float> l { -0.0f, 0.5f, -0.0f, -1.0f }, r = l;
    const auto dry = l;
    c.process (l.data(), r.data(), 4);
    CHECK (std::memcmp (l.data(), dry.data(), dry.size() * sizeof (float)) == 0); // -0.0 stays -0.0, no NaN
    CHECK (std::signbit (l[0]));
}

TEST_CASE ("Ramp reaches its target exactly after the set number of samples", "[fx]")
{
    Ramp ramp;
    ramp.prepare (1000.0, 0.010, 0.0f); // 10 steps
    ramp.setTarget (1.0f);
    for (int i = 1; i < 10; ++i)
    {
        const float v = ramp.next();
        CHECK (v == Catch::Approx (i / 10.0f));
        CHECK_FALSE (ramp.isSteady());
    }
    CHECK (ramp.next() == 1.0f);
    CHECK (ramp.isSteady());
    CHECK (ramp.next() == 1.0f);
    ramp.setTarget (0.0f);
    for (int i = 0; i < 10; ++i)
        ramp.next();
    CHECK (ramp.value() == 0.0f); // exact, not 1e-8
}

TEST_CASE ("A type chosen while Off is what plays when turned On", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 256, factory());
    c.setSlot (0, slot (Type::bbd, 1.0f)); // x + 0.5
    c.setEnabled (true);
    settle (c);
    c.setEnabled (false);
    settle (c);
    c.setSlot (0, slot (Type::ddl, 1.0f)); // 2x, chosen while off
    c.setEnabled (true);
    std::vector<float> l (960, 0.0f), r (960, 0.0f);
    c.process (l.data(), r.data(), 960);
    bool noOldType = true;
    for (float x : l)
        noOldType = noOldType && x == 0.0f; // 2 * 0 = 0; the old +0.5 never appears
    CHECK (noOldType);
    CHECK (c.activeType (0) == Type::ddl);
}

TEST_CASE ("Off then On again during the fade-out keeps the effect running", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 64, factory());
    c.setSlot (1, slot (Type::hall, 1.0f)); // counter
    c.setEnabled (true);
    std::vector<float> l (64), r (64);
    auto run = [&] { std::fill (l.begin(), l.end(), 0.0f); std::fill (r.begin(), r.end(), 0.0f); c.process (l.data(), r.data(), 64); };
    for (int b = 0; b < 20; ++b)
        run();
    c.setEnabled (false);
    run(); // mid fade-out
    c.setEnabled (true);
    run();
    CHECK (l.front() > 1000.0f); // ~1350 x fade gain 0.87: not reset (a reset restarts near 1)
    float maxStep = 0.0f;
    for (size_t i = 1; i < l.size(); ++i)
        maxStep = std::max (maxStep, std::abs (l[i] - l[i - 1]));
    CHECK (maxStep < 10.0f); // no click
}

TEST_CASE ("Mix keeps moving while a slot is Off", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 256, factory());
    c.setSlot (0, slot (Type::off, 0.0f));
    c.setEnabled (true);
    settle (c);
    c.setSlot (0, slot (Type::off, 1.0f)); // mix moves while Off
    settle (c);
    c.setSlot (0, slot (Type::chorus, 1.0f)); // inverter
    std::vector<float> l (960, 1.0f), r (960, 1.0f);
    c.process (l.data(), r.data(), 960);
    // only the 10 ms type fade-in remains: halfway through it, w = 1 * 0.5 -> 0
    CHECK (std::abs (l[239]) < 0.01f);
}

TEST_CASE ("Delay sync: Param 1 range split into 11 equal parts", "[fx][sync]")
{
    std::vector<int> width (kDelaySyncCount, 0);
    for (int v = 0; v <= 255; ++v)
        ++width[(size_t) delaySyncIndex (v / 255.0f)];
    for (int w : width)
        CHECK ((w == 23 || w == 24));
}

TEST_CASE ("prepare() again without a factory keeps the effects", "[fx]")
{
    EffectsChain c;
    c.prepare (kSr, 256, factory());
    REQUIRE (c.isImplemented (Type::ddl));
    c.prepare (96000.0, 512); // host changed sample rate / block size
    CHECK (c.isImplemented (Type::ddl));
    c.setSlot (0, slot (Type::ddl, 1.0f));
    c.setEnabled (true);
    settle (c);
    std::vector<float> l (10, 0.25f), r (10, 0.25f);
    c.process (l.data(), r.data(), 10);
    CHECK (l.back() == 0.5f);
}

TEST_CASE ("Before prepare() the chain leaves the buffers alone, even when On", "[fx]")
{
    EffectsChain c;
    c.setEnabled (true);
    c.setSlot (0, slot (Type::chorus, 1.0f));
    std::vector<float> l (256, 0.25f), r (256, -0.5f);
    c.process (l.data(), r.data(), 256);
    CHECK (l.back() == 0.25f);
    CHECK (r.back() == -0.5f);
}
