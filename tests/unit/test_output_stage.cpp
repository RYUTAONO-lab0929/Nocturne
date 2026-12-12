// NOC-DSP-VCA-001 part 2: the output stage (docs/architecture/HEADROOM.md).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

#include "dsp/output/OutputStage.h"

using nocturne::dsp::OutputStage;

TEST_CASE ("Output stage: bit-exact identity up to the knee (-1 dBFS)", "[output]")
{
    // A sweep from 0 to the knee in steps of 1e-5 (about 170 ulps near the
    // knee), both signs, then the 1000 floats just below the knee.
    int checked = 0;
    for (float x = 0.0f; x <= OutputStage::kKnee; x += 1.0e-5f, ++checked)
    {
        REQUIRE (OutputStage::process (x) == x);
        REQUIRE (OutputStage::process (-x) == -x);
    }
    float x = OutputStage::kKnee;
    for (int i = 0; i < 1000; ++i, x = std::nextafter (x, 0.0f))
        REQUIRE (OutputStage::process (x) == x);
    CHECK (OutputStage::process (OutputStage::kKnee) == OutputStage::kKnee);
    CHECK (checked > 80000);
    CHECK (OutputStage::kKnee == Catch::Approx (std::pow (10.0, -1.0 / 20.0)).margin (1e-6));
}

TEST_CASE ("Output stage: above the knee it bends smoothly and stays below full scale", "[output]")
{
    const float k = OutputStage::kKnee;
    // No corner at the knee: slope just above is ~1.
    const float h = 1.0e-3f;
    CHECK ((OutputStage::process (k + h) - OutputStage::process (k)) / h == Catch::Approx (1.0).margin (0.01));
    // It really bends: at +6 dBFS the output is far below the input.
    CHECK (OutputStage::process (2.0f) < 1.0f);
    CHECK (OutputStage::process (1.0f) < 1.0f);
    // The curve itself: 0 dBFS in gives knee + (1 - knee) tanh(1) = 0.974.
    const double w = 1.0 - k;
    CHECK (OutputStage::process (1.0f) == Catch::Approx (k + w * std::tanh ((1.0 - k) / w)).epsilon (1e-6));
    CHECK (OutputStage::process (1.5f) == Catch::Approx (k + w * std::tanh ((1.5 - k) / w)).epsilon (1e-6));
    // Monotonic, odd, bounded, over a wide range (+30 dBFS) and at infinity.
    float prev = OutputStage::process (k);
    for (float x = k; x < 32.0f; x += 1.0e-3f)
    {
        const float y = OutputStage::process (x);
        REQUIRE (y >= prev);
        REQUIRE (y < 1.0f);
        REQUIRE (OutputStage::process (-x) == -y);
        prev = y;
    }
    CHECK (OutputStage::process (std::numeric_limits<float>::infinity()) < 1.0f);
    CHECK (OutputStage::process (-std::numeric_limits<float>::infinity()) > -1.0f);
    CHECK (OutputStage::process (std::numeric_limits<float>::quiet_NaN()) == 0.0f);
}

TEST_CASE ("Output stage: the buffer form matches the sample form", "[output]")
{
    float buf[5] = { 0.1f, -0.95f, 3.0f, -10.0f, 0.89f };
    float ref[5];
    for (int i = 0; i < 5; ++i)
        ref[i] = OutputStage::process (buf[i]);
    OutputStage::process (buf, 5);
    for (int i = 0; i < 5; ++i)
        CHECK (buf[i] == ref[i]);
}
