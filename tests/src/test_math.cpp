// gfx_math: integer and fixed-point arithmetic
#include <gfx.hpp>

#include "test_harness.hpp"

using namespace gfx;

// compile-time: everything is constexpr
static_assert(math::isqrt(144) == 12);
static_assert(math::fx_mul<16>(int32_t(3 << 16), int32_t(1 << 15)) == int32_t(3 << 15));
#ifndef GFX_HAS_PROGMEM  // the table is in PROGMEM there, so sin_deg isn't constexpr
static_assert(math::sin_deg(90) == math::trig_one);
#endif
static_assert(fixed16_16(3) * fixed16_16(2) == fixed16_16(6));
static_assert(sizeof(math::uint_for_bits<24>) == 4 && sizeof(math::uint_for_bits<33>) == 8);

TEST(math_division) {
    // floor, ceil and round against every sign combination
    const struct {
        int n, d, fl, ce, ro, tr;
    } c[] = {{7, 2, 3, 4, 4, 3},   {-7, 2, -4, -3, -4, -3}, {7, -2, -4, -3, -4, -3}, {-7, -2, 3, 4, 4, 3},
             {6, 3, 2, 2, 2, 2},   {-6, 3, -2, -2, -2, -2}, {1, 3, 0, 1, 0, 0},      {-1, 3, -1, 0, 0, 0},
             {5, 10, 0, 1, 1, 0}, {-5, 10, -1, 0, -1, 0}};
    for (const auto& k : c) {
        CHECK_EQ(math::floor_div(k.n, k.d), k.fl);
        CHECK_EQ(math::ceil_div(k.n, k.d), k.ce);
        CHECK_EQ(math::round_div(k.n, k.d), k.ro);
        CHECK_EQ(math::trunc_div(k.n, k.d), k.tr);
        // the 64-bit forms give the same answers through the 32-bit path
        CHECK_EQ(math::floor_div<int64_t>(k.n, k.d), k.fl);
        CHECK_EQ(math::ceil_div<int64_t>(k.n, k.d), k.ce);
        CHECK_EQ(math::round_div<int64_t>(k.n, k.d), k.ro);
    }
    // and through the 64-bit path when the operands don't fit
    const int64_t big = int64_t(1) << 40;
    CHECK_EQ(math::trunc_div<int64_t>(big * 3 + 1, 3), big);
    CHECK_EQ(math::floor_div<int64_t>(-(big * 3 + 1), 3), -big - 1);
    CHECK_EQ(math::ceil_div<int64_t>(big * 3 + 1, 3), big + 1);
    CHECK_EQ(math::trunc_div<uint64_t>(uint64_t(big) * 5, 5), uint64_t(big));
    CHECK_EQ(math::trunc_div<int64_t>(INT32_MIN, -1), int64_t(2147483648LL));  // stays out of the 32-bit path
    CHECK_EQ(math::trunc_div<uint64_t>(UINT32_MAX, 1), uint64_t(UINT32_MAX));
    // mul_div rounds and doesn't overflow the operand type
    CHECK_EQ(math::mul_div<uint32_t>(4000000000u, 3u, 4u), 3000000000u);
    CHECK_EQ(math::mul_div<int32_t>(-7, 1, 2), -4);
}

TEST(math_isqrt) {
    // exact around every perfect square, in both the 32- and 64-bit loops
    const uint64_t roots[] = {0, 1, 2, 3, 255, 256, 65535, 65536, 65537, 1u << 20, 4294967295u};
    for (uint64_t r : roots) {
        const uint64_t sq = r * r;
        CHECK_EQ(math::isqrt(sq), uint32_t(r));
        if (sq > 0) CHECK_EQ(math::isqrt(sq - 1), uint32_t(r - 1));
        CHECK_EQ(math::isqrt(sq + 2 * r), uint32_t(r));  // the last value below (r+1)^2
    }
    CHECK_EQ(math::isqrt(UINT32_MAX), 65535u);
    CHECK_EQ(math::isqrt(uint64_t(UINT32_MAX) + 1), 65536u);
    CHECK_EQ(math::isqrt(UINT64_MAX), 4294967295u);
}

TEST(math_fixed_functions) {
    using math::fx_one;
    CHECK_EQ((fx_one<16>), 65536);
    CHECK_EQ((math::fx_half<8>), 128);
    CHECK_EQ(math::fx_from_int<8>(-3), -768);
    // floor/ceil/round of 2.25, 2.5, -2.25, -2.5 in 24.8
    CHECK_EQ(math::fx_floor<8>(576), 2);
    CHECK_EQ(math::fx_ceil<8>(576), 3);
    CHECK_EQ(math::fx_round<8>(576), 2);
    CHECK_EQ(math::fx_round<8>(640), 3);
    CHECK_EQ(math::fx_floor<8>(-576), -3);
    CHECK_EQ(math::fx_ceil<8>(-576), -2);
    CHECK_EQ(math::fx_round<8>(-576), -2);
    CHECK_EQ(math::fx_round<8>(-640), -2);  // halves round up
    CHECK_EQ(math::fx_frac<8>(-576), 192);  // -2.25 = -3 + 0.75
    // multiply and divide, signed and unsigned, rounded
    CHECK_EQ(math::fx_mul<16>(int32_t(-(3 << 16)), int32_t(1 << 15)), int32_t(-(3 << 15)));
    CHECK_EQ((math::fx_mul<16, uint32_t>(65536u, 21845u)), 21845u);
    CHECK_EQ(math::fx_mul<8>(int32_t(1), int32_t(128)), 1);  // 1/256 * 0.5 rounds up
    CHECK_EQ(math::fx_div<16>(int32_t(1 << 16), int32_t(3 << 16)), 21845);
    CHECK_EQ(math::fx_div<16>(int32_t(-(1 << 16)), int32_t(3 << 16)), -21845);
    // rescale up exactly, down rounded
    CHECK_EQ((math::fx_rescale<8, 16>(int32_t(-300))), -76800);
    CHECK_EQ((math::fx_rescale<16, 8>(int32_t(0x18080))), 0x181);
    CHECK_EQ((math::fx_rescale<16, 8>(int32_t(0x1807F))), 0x180);
    // lerp, sqrt
    CHECK_EQ(math::fx_lerp<16>(int32_t(10), int32_t(20), int32_t(1 << 15)), 15);
    CHECK_EQ(math::fx_sqrt<16>(int32_t(2 << 16)), 92681);  // sqrt(2) = 1.41421 -> 92681.9
#ifndef GFX_NO_FLOATING_POINT
    CHECK_EQ(math::fx_from_float<16>(-1.5f), -98304);
    CHECK(math::fx_to_float<8>(int32_t(-640)) == -2.5f);
#endif
}

TEST(math_fixed_type) {
    using f16 = fixed16_16;
    using f8 = fixed24_8;
    const f16 a(3), b = f16::from_raw(1 << 15);  // 3 and 0.5
    CHECK((a * b).raw == 3 << 15);
    CHECK((a / b) == f16(6));
    CHECK((a + b).raw == (7 << 15) && (a - b).raw == (5 << 15) && (-a).raw == -(3 << 16));
    CHECK((a * 4) == f16(12) && (a / 2).raw == (3 << 15));
    CHECK(b < a && a > b && a >= a && b <= b && a != b);
    f16 c = a;
    c += b;
    c *= f16(2);
    CHECK(c == f16(7));
    CHECK(f16::from_raw(-(5 << 15)).floor() == -3 && f16::from_raw(-(5 << 15)).ceil() == -2 && f16::from_raw(-(5 << 15)).round() == -2);
    CHECK(f16::from_raw(0x28000).frac().raw == 0x8000);
    // between precisions and types
    const f8 d(f16::from_raw(0x18080));
    CHECK(d.raw == 0x181);
    CHECK(f16(d).raw == 0x18100);
    CHECK(ufixed16_16(math::fixed<int64_t, 20>(1)).raw == 65536u);
#ifndef GFX_NO_FLOATING_POINT
    CHECK(f16(1.25f).raw == 0x14000 && f16(-0.5f).to_float() == -0.5f);
#endif
}

TEST(math_trig) {
    CHECK_EQ(math::sin_deg(0), 0);
    CHECK_EQ(math::sin_deg(30), 16383);
    CHECK_EQ(math::cos_deg(0), 32767);
    CHECK_EQ(math::cos_deg(90), 0);
    CHECK_EQ(math::cos_deg(180), -32767);
    // any angle, and exact symmetry, so opposite rays are exact negations
    bool ok = true;
    for (int a = -1080; a <= 1080; ++a) {
        ok &= math::sin_deg(a) == math::sin_deg(a + 360);
        ok &= math::sin_deg(a + 180) == -math::sin_deg(a);
        ok &= math::cos_deg(a + 180) == -math::cos_deg(a);
        ok &= math::sin_deg(-a) == -math::sin_deg(a);
        ok &= math::cos_deg(a) == math::sin_deg(a + 90);
    }
    CHECK(ok);
}

TEST(math_fx_mul_narrow) {
    // same as fx_mul wherever the product fits the narrow type
    for (uint32_t a = 0; a <= 65536u; a += 257) {
        for (uint32_t b = 0; b < 65536u; b += 4099) {
            CHECK_EQ((math::fx_mul_narrow<16, uint32_t>(a, b)), (math::fx_mul<16, uint32_t>(a, b)));
        }
    }
    CHECK_EQ((math::fx_mul_narrow<16, uint32_t>(65536u, 65535u)), 65535u);  // the largest Q16 case that fits
    static_assert(math::fx_mul_narrow<8, int32_t>(3 * 256, 128) == 3 * 128);
}
