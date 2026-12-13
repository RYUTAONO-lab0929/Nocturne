// NOC-DSP-VOL-001 (#150): Master Volume at the outputs.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <vector>

#include "dsp/output/MasterVolume.h"
#include "dsp/voices/SynthEngine.h"

using namespace nocturne::dsp;

TEST_CASE ("MasterVolume: engine volume off + MasterVolume = engine volume on, bit for bit", "[volume]")
{
    // The plug-in moves the volume out of the engine; with nothing in
    // between (distortion 0, effects off) the output must not change at all,
    // including the 20 ms glide when the knob moves.
    for (const int channels : { 2, 1 })
      for (const float pan : { 0.0f, 1.0f }) // the mono sum and the Pan Spread path
      {
        CAPTURE (channels, pan);
        SynthParams p;
        p.masterVolume = 0.7f;
        p.panSpread = channels > 1 ? pan : 0.0f;
        SynthEngine inside, outside;
        MasterVolume vol;
        for (auto* e : { &inside, &outside })
        {
            e->prepare (48000.0, 512);
            e->setParams (p);
        }
        outside.setApplyMasterVolume (false);
        vol.prepare (48000.0, p.masterVolume);
        for (const int n : { 48, 52, 55, 60 })
        {
            inside.noteOn (n, 0.9f);
            outside.noteOn (n, 0.9f);
        }
        std::vector<float> l1 (512), r1 (512), l2 (512), r2 (512);
        for (int b = 0; b < 40; ++b)
        {
            if (b == 10 || b == 25) // the knob moves: a glide
            {
                p.masterVolume = b == 10 ? 0.2f : 0.95f;
                inside.setParams (p);
                outside.setParams (p);
            }
            vol.setTarget (outside.getParams().masterVolume);
            float* rr1 = channels > 1 ? r1.data() : l1.data();
            float* rr2 = channels > 1 ? r2.data() : l2.data();
            std::fill (l1.begin(), l1.end(), 0.0f);
            std::fill (r1.begin(), r1.end(), 0.0f);
            std::fill (l2.begin(), l2.end(), 0.0f);
            std::fill (r2.begin(), r2.end(), 0.0f);
            inside.render (l1.data(), rr1, 512);
            outside.render (l2.data(), rr2, 512);
            vol.process (l2.data(), rr2, 512);
            CHECK (std::memcmp (l1.data(), l2.data(), 512 * sizeof (float)) == 0);
            CHECK (std::memcmp (r1.data(), r2.data(), 512 * sizeof (float)) == 0);
        }
      }
}

TEST_CASE ("MasterVolume: engine default keeps the volume; off leaves it out", "[volume]")
{
    SynthParams p;
    p.masterVolume = 0.25f;
    auto peak = [&p] (bool apply) {
        SynthEngine e;
        e.prepare (48000.0, 512);
        e.setApplyMasterVolume (apply);
        e.setParams (p);
        e.noteOn (60, 1.0f);
        std::vector<float> l (512), r (512);
        float pk = 0.0f;
        for (int b = 0; b < 30; ++b)
        {
            std::fill (l.begin(), l.end(), 0.0f);
            e.render (l.data(), r.data(), 512);
            if (b >= 20) // after the engine's volume has glided from its prepare() value (10 time constants)
                for (float s : l)
                    pk = std::max (pk, std::abs (s));
        }
        return pk;
    };
    const float on = peak (true), off = peak (false);
    REQUIRE (off > 0.01f);
    CHECK (on == Catch::Approx (0.25f * off).epsilon (1e-3));
}

TEST_CASE ("MasterVolume: glides over 20 ms, starts at its initial value, scales a mono bus once", "[volume]")
{
    MasterVolume v;
    v.prepare (48000.0, 0.5f);
    std::vector<float> l (4800, 1.0f), r (4800, 1.0f);
    v.process (l.data(), r.data(), 1);
    CHECK (l[0] == 0.5f); // no fade-in
    CHECK (r[0] == 0.5f);
    v.setTarget (1.0f);
    std::fill (l.begin(), l.end(), 1.0f);
    v.process (l.data(), l.data(), 4800); // mono: right aliases left
    CHECK (l[0] > 0.5f);
    CHECK (l[0] < 0.51f);                                       // a glide, not a step
    CHECK (l[959] == Catch::Approx (1.0 - 0.5 * std::exp (-1.0)).epsilon (0.01)); // one time constant (20 ms)
    CHECK (l[4799] == Catch::Approx (1.0 - 0.5 * std::exp (-5.0)).epsilon (1e-3)); // 5 time constants; scaled once, not squared
}
