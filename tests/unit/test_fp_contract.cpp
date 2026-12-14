// Floating-point contraction is pinned to -ffp-contract=on (CMakeLists.txt, #192):
// a * b + c written as one expression may become one fused multiply-add, two
// statements never do. The soak equivalence test's bit-exact compare between the
// plug-in and the soak rig rests on this. ctest build.fp_contract_pinned checks
// the flag itself; this checks what this compiler does with it.
//
// With a = b = 1 + 2^-12 and c = -(1 + 2^-11), a * b = 1 + 2^-11 + 2^-24 exactly,
// which rounds to 1 + 2^-11 as a float (a tie, to even): unfused a * b + c is 0,
// fused it is 2^-24.
#include <catch2/catch_test_macros.hpp>

#include <cmath>

namespace
{
// volatile: the compiler cannot fold the arithmetic at compile time.
volatile float va = 1.0f + 0x1p-12f, vb = 1.0f + 0x1p-12f, vc = -(1.0f + 0x1p-11f);

[[gnu::noinline]] float twoStatements (float a, float b, float c)
{
    const float product = a * b;
    return product + c;
}

[[gnu::noinline]] float oneExpression (float a, float b, float c)
{
    return a * b + c;
}
} // namespace

TEST_CASE ("Floating-point contraction: within one expression, never across statements", "[fp]")
{
    const float a = va, b = vb, c = vc;
    REQUIRE (std::fma (a, b, c) == 0x1p-24f); // the values tell fused from unfused
    // -ffp-contract=fast (GCC's default) or -ffast-math fuse these too.
    CHECK (twoStatements (a, b, c) == 0.0f);
#if defined(__clang__) && (defined(__aarch64__) || defined(__FMA__))
    // With FMA hardware clang fuses one expression under "on" (and not under "off").
    CHECK (oneExpression (a, b, c) == 0x1p-24f);
#else
    // GCC, or x86 without FMA: both results are accepted, so here only
    // build.fp_contract_pinned catches -ffp-contract=off.
    const float r = oneExpression (a, b, c);
    CHECK ((r == 0.0f || r == 0x1p-24f));
#endif
}
