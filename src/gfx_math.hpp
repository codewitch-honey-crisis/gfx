#ifndef GFX_MATH_HPP
#define GFX_MATH_HPP
/// @file gfx_math.hpp
/// gfx::math : the integer and fixed-point arithmetic the library shares.
///
/// Two layers:
///  * Free functions on plain integers, with the number of fraction bits as a
///    template argument: math::fx_mul<16>(a, b) multiplies two 16.16 values.
///    These are what the pixel conversions and the draw routines use. Values
///    stay ordinary integers, so there is no wrapper cost and everything is
///    constexpr.
///  * math::fixed<T, Frac>, a value type built on those functions, with
///    arithmetic operators and conversions, for code that reads better with
///    a type (the anti-aliased overloads, public geometry).
///
/// Fixed-point results round to nearest with halves rounded up (toward
/// positive infinity): one add and an arithmetic shift, with no sign branch,
/// to keep code small. Integer division (round_div, mul_div) rounds halves
/// away from zero. Division by zero is the caller's problem, as with
/// built-in integers.
///
/// Products are taken in a wider type: 64 bits for operands of 32 bits or
/// less. 64-bit operands are multiplied in 64 bits, so their product must fit.
///
/// 64-bit division is a slow library call on 32-bit MCUs (ESP32 among them),
/// so every division here checks whether 64-bit operands fit in 32 bits and
/// divides in 32 bits when they do. Where the width is known at compile time,
/// pick the type with uint_for_bits instead.
///
/// Nothing here allocates. Float conversions are compiled out by
/// GFX_NO_FLOATING_POINT.
#include "gfx_core.hpp"

namespace gfx {
namespace math {
namespace helpers {
template <typename T>
constexpr bool is_signed_v = T(-1) < T(0);
// the type products and quotients of T are computed in
template <typename T>
using wide_t = gfx::helpers::conditional_t<(sizeof(T) >= 8), T, gfx::helpers::conditional_t<is_signed_v<T>, int64_t, uint64_t>>;
// the 32-bit type of T's signedness
template <typename T>
using narrow_t = gfx::helpers::conditional_t<is_signed_v<T>, int32_t, uint32_t>;
// v fits narrow_t<T> (signed: INT32_MIN is excluded, so INT32_MIN / -1 can't occur)
template <typename T>
constexpr bool fits32(T v) {
    if constexpr (is_signed_v<T>) {
        return v > T(INT32_MIN) && v <= T(INT32_MAX);
    } else {
        return v <= T(UINT32_MAX);
    }
}
}  // namespace helpers

/// @brief The smallest unsigned type of 32 or 64 bits that holds Bits bits: for
/// intermediate math whose width is known at compile time.
template <size_t Bits>
using uint_for_bits = gfx::helpers::conditional_t<(Bits <= 32), uint32_t, uint64_t>;

// ---------------------------------------------------------------------------
// integers

/// @brief A value limited to [lo, hi].
/// @param v the value
/// @param lo the lowest value allowed
/// @param hi the highest value allowed
/// @return a value limited to [lo, hi]
template <typename T>
constexpr T clamp(T v, T lo, T hi) { return v < lo ? lo : (hi < v ? hi : v); }
/// @brief The absolute value. The most negative value of a signed type has none.
/// @param v the value
/// @return the absolute value
template <typename T>
constexpr T (abs)(T v) {
    if constexpr (helpers::is_signed_v<T>) {
        return v < T(0) ? T(-v) : v;
    } else {
        return v;
    }
}

/// @brief n / d truncated toward zero, like the / operator, but 64-bit operands
/// that fit in 32 bits are divided in 32 bits. d must not be 0.
/// @param n the count
/// @param d the fourth value
/// @return the truncated quotient
template <typename T>
constexpr T trunc_div(T n, T d) {
    if constexpr (sizeof(T) > 4) {
        if (helpers::fits32(n) && helpers::fits32(d)) return T(helpers::narrow_t<T>(n) / helpers::narrow_t<T>(d));
    }
    return T(n / d);
}
/// @brief n / d rounded toward negative infinity. d must not be 0.
/// @param n the count
/// @param d the fourth value
/// @return the floored quotient
template <typename T>
constexpr T floor_div(T n, T d) {
    const T q = trunc_div(n, d);
    if constexpr (helpers::is_signed_v<T>) {
        return (q * d != n && ((n < T(0)) != (d < T(0)))) ? T(q - 1) : q;
    } else {
        return q;
    }
}
/// @brief n / d rounded toward positive infinity. d must not be 0.
/// @param n the count
/// @param d the fourth value
/// @return the quotient rounded up
template <typename T>
constexpr T ceil_div(T n, T d) {
    const T q = trunc_div(n, d);
    if constexpr (helpers::is_signed_v<T>) {
        return (q * d != n && ((n < T(0)) == (d < T(0)))) ? T(q + 1) : q;
    } else {
        return q * d != n ? T(q + 1) : q;
    }
}
/// @brief n / d rounded to nearest, halves away from zero. d must not be 0.
/// @param n the count
/// @param d the fourth value
/// @return the rounded quotient
template <typename T>
constexpr T round_div(T n, T d) {
    if constexpr (helpers::is_signed_v<T>) {
        const bool neg = (n < T(0)) != (d < T(0));
        const T an = (abs)(n), ad = (abs)(d);
        const T q = trunc_div(T(an + ad / 2), ad);
        return neg ? T(-q) : q;
    } else {
        return trunc_div(T(n + d / 2), d);
    }
}
/// @brief a * b / c, rounded to nearest, computed in a wider type so the product
/// doesn't overflow (for operands of 32 bits or less). c must not be 0.
/// @param a the first value
/// @param b the second value
/// @param c the third value
/// @return a * b / c, rounded
template <typename T>
constexpr T mul_div(T a, T b, T c) {
    using W = helpers::wide_t<T>;
    return T(round_div(W(W(a) * W(b)), W(c)));
}
/// @brief floor(sqrt(v)). Values below 2^32 take a 32-bit loop.
/// @param v the value
/// @return the integer square root
constexpr uint32_t isqrt(uint64_t v) {
    if (v <= UINT32_MAX) {
        uint32_t v32 = uint32_t(v), res = 0, bit = uint32_t(1) << 30;
        while (bit > v32) bit >>= 2;
        while (bit != 0) {
            if (v32 >= res + bit) {
                v32 -= res + bit;
                res = (res >> 1) + bit;
            } else {
                res >>= 1;
            }
            bit >>= 2;
        }
        return res;
    }
    uint64_t res = 0, bit = uint64_t(1) << 62;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= res + bit) {
            v -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return uint32_t(res);
}

// ---------------------------------------------------------------------------
// 32-bit helpers for hot paths: nothing here multiplies or divides in 64 bits
// (both are library calls on Xtensa and Cortex-M0)

/// @brief The number of bits v needs (0 for 0).
/// @param v the value
/// @return the number of bits v needs (0 for 0)
GFX_FORCE_INLINE int bit_length(uint32_t v) {
#if defined(__GNUC__) || defined(__clang__)
    if (v == 0) return 0;
    // __builtin_clz takes an unsigned int, which is 16 bits on AVR
    if constexpr (sizeof(unsigned int) >= 4) {
        return 32 - __builtin_clz(v);
    } else {
        return 32 - __builtin_clzl(v);
    }
#else
    int n = 0;
    while (v != 0) {
        v >>= 1;
        ++n;
    }
    return n;
#endif
}
/// @brief Whether a value is a power of two.
/// @param a the value
/// @return true if a is a power of two (0 is not)
constexpr bool is_pow2(size_t a) { return a != 0 && (a & (a - 1)) == 0; }
/// @brief Rounds an address up to an alignment.
/// @param p the address
/// @param align the alignment, a power of two
/// @return p rounded up to align, or 0 if that overflows
inline uintptr_t align_up(uintptr_t p, size_t align) {
    const uintptr_t m = uintptr_t(align - 1);
    return p > ~uintptr_t(0) - m ? 0 : (p + m) & ~m;
}
/// @brief |v| as unsigned (exact for INT32_MIN too).
/// @param v the value
/// @return the absolute value
constexpr uint32_t uabs(int32_t v) { return v < 0 ? 0u - uint32_t(v) : uint32_t(v); }
/// @brief floor(sqrt(v)), 32-bit.
/// @param v the value
/// @return the integer square root
constexpr uint32_t isqrt32(uint32_t v) {
    uint32_t res = 0, bit = uint32_t(1) << 30;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= res + bit) {
            v -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}
/// @brief floor(sqrt(v)) (v below 2^31) from a guess near it, such as the root of a
/// neighboring value: one Newton step (one 32-bit divide), then exact
/// corrections, so the result never depends on the guess. Much faster than
/// isqrt32() when roots change slowly, as along a row of a radial gradient.
/// @param v the value
/// @param guess a value near the root
/// @return the integer square root
inline uint32_t isqrt32_near(uint32_t v, uint32_t guess) {
    if (v < 2u) return v;
    if (guess < 1u || guess > 46340u) return isqrt32(v);
    uint32_t r = (guess + v / guess) >> 1;
    if (r > 46340u) r = 46340u;  // floor(sqrt(2^31))
    while (r * r > v) --r;
    while ((r + 1u) * (r + 1u) <= v) ++r;
    return r;
}
/// @brief floor(a * b / 65536) for 16.16 raws (or a 16.16 raw times any fixed
/// value, keeping the other's precision), in 32-bit: both are split into
/// 16-bit halves and the sum taken mod 2^32, which is exact whenever the true
/// result fits.
/// @param a the first value
/// @param b the second value
/// @return the 16.16 product
GFX_FORCE_INLINE int32_t mul16(int32_t a, int32_t b) {
    const uint32_t al = uint32_t(a) & 0xFFFFu, bl = uint32_t(b) & 0xFFFFu;
    const uint32_t ah = uint32_t(a >> 16), bh = uint32_t(b >> 16);
    const uint32_t r = ((ah * bh) << 16) + ah * bl + al * bh + ((al * bl) >> 16);
    return int32_t(r);
}
/// @brief mul16(), saturating at +-2^30 instead of wrapping.
/// @param a the first value
/// @param b the second value
/// @return the 16.16 product, saturated
GFX_FORCE_INLINE int32_t mul16_sat(int32_t a, int32_t b) {
    if (bit_length(uabs(a)) + bit_length(uabs(b)) > 46) return ((a < 0) != (b < 0)) ? -(int32_t(1) << 30) : (int32_t(1) << 30);
    return mul16(a, b);
}
/// @brief floor(n * 2^shift / d), 32-bit (one divide, then shift and subtract),
/// saturating at cap. d must be above 0.
/// @param n the count
/// @param d the fourth value
/// @param shift the quotient's fraction bits
/// @param cap the ends
/// @return the quotient, capped at cap
inline uint32_t div_shift(uint32_t n, uint32_t d, int shift, uint32_t cap) {
    uint32_t q = n / d, r = n % d;
    if (q > cap) return cap;
    for (int i = 0; i < shift; ++i) {
        q <<= 1;
        r <<= 1;
        if (r >= d) {
            r -= d;
            ++q;
        }
        if (q > cap) return cap;
    }
    return q;
}
/// @brief An unsigned 64-bit value as two 32-bit halves, for the rare places that
/// need one without 64-bit library calls.
struct u64_parts final {
    /// @brief The high half.
    uint32_t hi;
    /// @brief The low half.
    uint32_t lo;
};
/// @brief a * b, full width, from 16-bit products.
/// @param a the first value
/// @param b the second value
/// @return the 64-bit product as two halves
GFX_FORCE_INLINE u64_parts umul_wide(uint32_t a, uint32_t b) {
    const uint32_t al = a & 0xFFFFu, ah = a >> 16, bl = b & 0xFFFFu, bh = b >> 16;
    const uint32_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    const uint32_t mid = (ll >> 16) + (lh & 0xFFFFu) + (hl & 0xFFFFu);
    u64_parts r;
    r.lo = (ll & 0xFFFFu) | (mid << 16);
    r.hi = hh + (lh >> 16) + (hl >> 16) + (mid >> 16);
    return r;
}
/// @brief a < b.
/// @param a the first value
/// @param b the second value
/// @return true if a < b
constexpr bool wide_less(u64_parts a, u64_parts b) { return a.hi < b.hi || (a.hi == b.hi && a.lo < b.lo); }
/// @brief a + b (mod 2^64).
/// @param a the first value
/// @param b the second value
/// @return the sum
constexpr u64_parts wide_add(u64_parts a, u64_parts b) {
    return u64_parts{a.hi + b.hi + ((a.lo + b.lo) < a.lo ? 1u : 0u), a.lo + b.lo};
}
/// @brief a - b (mod 2^64).
/// @param a the first value
/// @param b the second value
/// @return the difference
constexpr u64_parts wide_sub(u64_parts a, u64_parts b) { return u64_parts{a.hi - b.hi - (a.lo < b.lo ? 1u : 0u), a.lo - b.lo}; }
/// @brief sqrt(v), to the precision of its top 32 bits.
/// @param v the value
/// @return the square root
inline uint32_t isqrt_wide(u64_parts v) {
    if (v.hi == 0) return isqrt32(v.lo);
    const int k = (bit_length(v.hi) + 1) / 2;  // a shift of 2k brings v under 2^32
    const uint32_t top = (v.hi << (32 - 2 * k)) | (v.lo >> (2 * k));
    return isqrt32(top) << k;
}
/// @brief The direction of (x, y) as a fraction of a turn, Q16 (65536 is a full
/// turn), in [0, 65536): 0 is east, and it grows toward +y (clockwise on a
/// screen, as gfx's arcs). An octant polynomial with one 32-bit divide,
/// within about 0.25 degrees: for gradients and other places where speed
/// matters more than the last fraction of a degree.
/// @param y the y coordinate
/// @param x the x coordinate
/// @return the direction of (x, y) as a fraction of a turn, Q16 (65536 is a full turn), in [0, 65536): 0 is east, and it grows toward +y (clockwise on a screen, as gfx's arcs)
inline uint32_t atan2_turn(int32_t y, int32_t x) {
    uint32_t ax = uabs(x), ay = uabs(y);
    if (ax == 0 && ay == 0) return 0;
    while ((ax | ay) >= 65536u) {
        ax >>= 1;
        ay >>= 1;
    }
    const bool steep = ay > ax;
    const uint32_t lo = steep ? ax : ay, hi = steep ? ay : ax;
    const uint32_t z = (lo << 15) / hi;  // tan, Q15, 0..32768
    // atan(z) / 2 pi ~= z / 8 + 0.04345 z (1 - z)
    const uint32_t zz = (z * (32768u - z)) >> 15;
    uint32_t a = (z >> 2) + ((zz * 2848u) >> 15);  // Q16 turns, 0..8192
    if (steep) a = 16384u - a;
    if (x < 0) a = 32768u - a;
    if (y < 0) a = 65536u - a;
    return a & 0xFFFFu;
}

// ---------------------------------------------------------------------------
// fixed point on plain integers. Frac is the number of fraction bits.

/// @brief 1.0 with Frac fraction bits.
template <int Frac, typename T = int32_t>
constexpr T fx_one = T(T(1) << Frac);
/// @brief 0.5 with Frac fraction bits (Frac > 0).
template <int Frac, typename T = int32_t>
constexpr T fx_half = T(T(1) << (Frac - 1));

/// @brief An integer as a fixed-point value.
/// @param v the value
/// @return an integer as a fixed-point value
template <int Frac, typename T>
constexpr T fx_from_int(T v) { return T(v * fx_one<Frac, T>); }
/// @brief The largest integer not above v. Negative values shift arithmetically, as
/// on every target gfx supports.
/// @param v the value
/// @return the largest integer not above v
template <int Frac, typename T>
constexpr T fx_floor(T v) { return T(v >> Frac); }
/// @brief The smallest integer not below v.
/// @param v the value
/// @return the smallest integer not below v
template <int Frac, typename T>
constexpr T fx_ceil(T v) { return T((v + T(fx_one<Frac, T> - 1)) >> Frac); }
/// @brief v rounded to the nearest integer, halves up.
/// @param v the value
/// @return the rounded value
template <int Frac, typename T>
constexpr T fx_round(T v) { return T((v + fx_half<Frac, T>) >> Frac); }
/// @brief The fraction bits of v (v minus its floor).
/// @param v the value
/// @return the fraction bits of v (v minus its floor)
template <int Frac, typename T>
constexpr T fx_frac(T v) { return T(v & T(fx_one<Frac, T> - 1)); }
/// @brief a * b, both with Frac fraction bits, rounded.
/// @param a the first value
/// @param b the second value
/// @return the rounded product
template <int Frac, typename T>
constexpr T fx_mul(T a, T b) {
    using W = helpers::wide_t<T>;
    const W p = W(a) * W(b);
    return T((p + (W(1) << (Frac - 1))) >> Frac);
}
/// @brief a * b, both with Frac fraction bits, rounded, computed in T itself rather
/// than a type twice as wide. The caller guarantees a * b + 2^(Frac-1) fits
/// in T (two Q16 values of at most 1.0 and 65535/65536, say). On 32-bit MCUs
/// this is one 32-bit multiply where fx_mul<Frac, uint32_t> is a 64-bit one
/// (a library call on Cortex-M0).
/// @param a the first value
/// @param b the second value
/// @return the rounded product
template <int Frac, typename T>
constexpr T fx_mul_narrow(T a, T b) {
    return T((a * b + (T(1) << (Frac - 1))) >> Frac);
}
/// @brief a / b, both with Frac fraction bits, rounded. b must not be 0.
/// @param a the first value
/// @param b the second value
/// @return the rounded quotient
template <int Frac, typename T>
constexpr T fx_div(T a, T b) {
    using W = helpers::wide_t<T>;
    return T(round_div(W(W(a) * (W(1) << Frac)), W(b)));
}
/// @brief A value with From fraction bits converted to To fraction bits, rounded.
/// @param v the value
/// @return a value with From fraction bits converted to To fraction bits, rounded
template <int From, int To, typename T>
constexpr T fx_rescale(T v) {
    if constexpr (To >= From) {
        return T(v * T(T(1) << (To - From)));
    } else {
        constexpr int s = From - To;
        return T((v + T(T(1) << (s - 1))) >> s);
    }
}
/// @brief a + (b - a) * t, with t in [0, 1] at Frac fraction bits. a and b may be
/// plain integers or fixed point of any precision.
/// @param a the first value
/// @param b the second value
/// @param t the value
/// @return the interpolated value
template <int Frac, typename T>
constexpr T fx_lerp(T a, T b, T t) { return T(a + fx_mul<Frac>(T(b - a), t)); }
/// @brief floor(sqrt(v)) of a non-negative value with Frac fraction bits, with Frac
/// fraction bits. v << Frac must fit in 64 bits.
/// @param v the value
/// @return the square root
template <int Frac, typename T>
constexpr T fx_sqrt(T v) { return T(isqrt(uint64_t(v) << Frac)); }

#ifndef GFX_NO_FLOATING_POINT
/// @brief A float as a fixed-point value, rounded.
/// @param v the value
/// @return a float as a fixed-point value, rounded
template <int Frac, typename T = int32_t>
constexpr T fx_from_float(float v) {
    const float s = v * float(fx_one<Frac, int64_t>);
    return T(s < 0.0f ? s - 0.5f : s + 0.5f);
}
/// @brief A fixed-point value as a float.
/// @param v the value
/// @return a fixed-point value as a float
template <int Frac, typename T>
constexpr float fx_to_float(T v) { return float(v) / float(fx_one<Frac, int64_t>); }
#endif

// ---------------------------------------------------------------------------
// trigonometry in whole degrees

/// @brief The scale of sin_deg() and cos_deg(): 32767 represents 1.0.
constexpr int32_t trig_one = 32767;
/// @brief Shift right by this to divide by (about) trig_one.
constexpr int trig_shift = 15;

namespace helpers {
// sin of 0..90 degrees scaled by 32767: the 2.x (and LVGL) table.
#define GFX_SIN_TABLE_VALUES \
    0, 572, 1144, 1715, 2286, 2856, 3425, 3993, 4560, 5126, 5690, 6252, 6813, \
    7371, 7927, 8481, 9032, 9580, 10126, 10668, 11207, 11743, 12275, 12803, 13328, 13848, \
    14364, 14876, 15383, 15886, 16383, 16876, 17364, 17846, 18323, 18794, 19260, 19720, 20173, \
    20621, 21062, 21497, 21925, 22347, 22762, 23170, 23571, 23964, 24351, 24730, 25101, 25465, \
    25821, 26169, 26509, 26841, 27165, 27481, 27788, 28087, 28377, 28659, 28932, 29196, 29451, \
    29697, 29934, 30162, 30381, 30591, 30791, 30982, 31163, 31335, 31498, 31650, 31794, 31927, \
    32051, 32165, 32269, 32364, 32448, 32523, 32587, 32642, 32687, 32722, 32747, 32762, 32767
// One copy in flash: an inline variable (not a local, which could be copied
// to the stack). Where it's in PROGMEM, it's defined once in gfx_core.cpp
// instead: inline variables in a named section (PROGMEM) can lose their
// definitions at link time when source files use different tables.
#ifdef GFX_HAS_PROGMEM
extern const int16_t sin_table[91] GFX_PROGMEM;
#else
inline constexpr int16_t sin_table[91] = {GFX_SIN_TABLE_VALUES};
#endif
}  // namespace helpers
/// @brief The sine of an angle in whole degrees, scaled by trig_one. Any angle is
/// accepted. Angles quantize as in 2.x, and the result is symmetric:
/// sin_deg(a + 180) == -sin_deg(a) exactly. constexpr except where the
/// table is in PROGMEM (GFX_HAS_PROGMEM).
/// @param degrees the angle in degrees
/// @return the sine of an angle in whole degrees, scaled by trig_one
GFX_TABLE_CONSTEXPR int16_t sin_deg(int degrees) {
    int a = degrees % 360;
    if (a < 0) a += 360;
    int i = 0;
    bool negate = false;
    if (a < 90) {
        i = a;
    } else if (a < 180) {
        i = 180 - a;
    } else if (a < 270) {
        i = a - 180;
        negate = true;
    } else {
        i = 360 - a;
        negate = true;
    }
    const int16_t v = GFX_TABLE_AT(helpers::sin_table, i);
    return negate ? int16_t(-v) : v;
}
/// @brief The cosine of an angle in whole degrees, scaled by trig_one. constexpr
/// except where the table is in PROGMEM.
/// @param degrees the angle in degrees
/// @return the cosine of an angle in whole degrees, scaled by trig_one
GFX_TABLE_CONSTEXPR int16_t cos_deg(int degrees) { return sin_deg(degrees % 360 + 90); }

// ---------------------------------------------------------------------------
// fixed<T, Frac>

/// @brief A fixed-point number: an integer of type T holding the value times
/// 2^Frac. Arithmetic rounds as the fx_ functions do. Values of different
/// types or precisions convert explicitly.
/// @tparam T the underlying integer type
/// @tparam Frac the number of fraction bits
template <typename T, int Frac>
struct fixed final {
    static_assert(Frac > 0 && Frac < int(sizeof(T) * 8), "Frac must leave at least the sign or one integer bit");
    /// @brief The underlying integer type.
    using int_type = T;
    /// @brief The number of fraction bits.
    static constexpr int frac_bits = Frac;
    /// @brief The raw value of 1.0.
    static constexpr T raw_one = fx_one<Frac, T>;

    /// @brief The value times 2^Frac.
    T raw;

    /// @brief Zero.
    constexpr fixed() : raw(0) {}
    /// @brief An integer value.
    /// @param value the value
    template <typename I, typename = gfx::helpers::enable_if_t<(I(1) / I(2) == I(0))>>
    constexpr explicit fixed(I value) : raw(fx_from_int<Frac>(T(value))) {}
    /// @brief A value of another precision or type, rounded.
    /// @param value a fixed-point value of any precision
    /// @return a value of another precision or type, rounded
    template <typename T2, int Frac2>
    constexpr explicit fixed(fixed<T2, Frac2> value) : raw(0) {
        using W = helpers::wide_t<T2>;
        raw = T(fx_rescale<Frac2, Frac>(W(value.raw)));
    }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief A float value, rounded.
    /// @param value the value
    constexpr explicit fixed(float value) : raw(fx_from_float<Frac, T>(value)) {}
    /// @brief This value as a float.
    /// @return this value as a float
    constexpr float to_float() const { return fx_to_float<Frac>(raw); }
#endif
    /// @brief A value from its raw representation.
    /// @param raw_value the raw integer
    /// @return a value from its raw representation
    static constexpr fixed from_raw(T raw_value) {
        fixed f;
        f.raw = raw_value;
        return f;
    }

    /// @brief The largest integer not above this value.
    /// @return the largest integer not above this value
    constexpr T floor() const { return fx_floor<Frac>(raw); }
    /// @brief The smallest integer not below this value.
    /// @return the smallest integer not below this value
    constexpr T ceil() const { return fx_ceil<Frac>(raw); }
    /// @brief The nearest integer, halves up.
    /// @return the nearest integer, halves up
    constexpr T (round)() const { return fx_round<Frac>(raw); }
    /// @brief The fractional part, as a fixed value in [0, 1).
    /// @return the fractional part, as a fixed value in [0, 1)
    constexpr fixed frac() const { return from_raw(fx_frac<Frac>(raw)); }

    /// @brief Unary plus.
    /// @return the value
    constexpr fixed operator+() const { return *this; }
    /// @brief Negates.
    /// @return the negated value
    constexpr fixed operator-() const { return from_raw(T(-raw)); }
    /// @brief Adds.
    /// @param o the value to add
    /// @return the sum
    constexpr fixed operator+(fixed o) const { return from_raw(T(raw + o.raw)); }
    /// @brief Subtracts.
    /// @param o the value to subtract
    /// @return the difference
    constexpr fixed operator-(fixed o) const { return from_raw(T(raw - o.raw)); }
    /// @brief Multiplies, rounded.
    /// @param o the other factor
    /// @return the product
    constexpr fixed operator*(fixed o) const { return from_raw(fx_mul<Frac>(raw, o.raw)); }
    /// @brief Divides, rounded. o must not be 0.
    /// @param o the divisor
    /// @return the quotient
    constexpr fixed operator/(fixed o) const { return from_raw(fx_div<Frac>(raw, o.raw)); }
    /// @brief Multiplies by an integer exactly.
    /// @param i the integer
    /// @return the product
    constexpr fixed operator*(T i) const { return from_raw(T(raw * i)); }
    /// @brief Divides by an integer, rounded.
    /// @param i the integer
    /// @return the rounded quotient
    constexpr fixed operator/(T i) const { return from_raw(round_div(raw, i)); }
    /// @brief Adds in place.
    /// @param o the value to add
    /// @return *this
    constexpr fixed& operator+=(fixed o) { return *this = *this + o; }
    /// @brief Subtracts in place.
    /// @param o the value to subtract
    /// @return *this
    constexpr fixed& operator-=(fixed o) { return *this = *this - o; }
    /// @brief Multiplies in place, rounded.
    /// @param o the other factor
    /// @return *this
    constexpr fixed& operator*=(fixed o) { return *this = *this * o; }
    /// @brief Divides in place, rounded.
    /// @param o the divisor
    /// @return *this
    constexpr fixed& operator/=(fixed o) { return *this = *this / o; }
    /// @brief Equality.
    /// @param o the other value
    /// @return true if the raw values are equal
    constexpr bool operator==(fixed o) const { return raw == o.raw; }
    /// @brief Inequality.
    /// @param o the other value
    /// @return true if the raw values differ
    constexpr bool operator!=(fixed o) const { return raw != o.raw; }
    /// @brief Less than.
    /// @param o the other value
    /// @return true if this is less than o
    constexpr bool operator<(fixed o) const { return raw < o.raw; }
    /// @brief Less than or equal.
    /// @param o the other value
    /// @return true if this is at most o
    constexpr bool operator<=(fixed o) const { return raw <= o.raw; }
    /// @brief Greater than.
    /// @param o the other value
    /// @return true if this is greater than o
    constexpr bool operator>(fixed o) const { return raw > o.raw; }
    /// @brief Greater than or equal.
    /// @param o the other value
    /// @return true if this is at least o
    constexpr bool operator>=(fixed o) const { return raw >= o.raw; }
};
}  // namespace math

/// @brief An angle in degrees, held as 16.16: what draw::arc and
/// draw::filled_arc take. It converts implicitly from any integer, any
/// math::fixed and (unless GFX_NO_FLOATING_POINT) a float or double, so
/// arc(..., 0, 22.5f) works. Beyond +-32767 degrees it saturates.
struct angle final {
    /// @brief The value in degrees, 16.16 raw.
    int32_t raw;
    /// @brief The raw value of the largest angle; the smallest is its negative.
    static constexpr int32_t raw_limit = int32_t(32767) * 65536;

    /// @brief Whole degrees, from any integer type.
    /// @param degrees the angle in degrees
    template <typename I, typename = helpers::enable_if_t<(I(1) / I(2) == I(0))>>
    constexpr angle(I degrees) : raw(0) {
        if constexpr (sizeof(I) == 1) {
            raw = int32_t(degrees) * 65536;
        } else if (degrees >= I(32767)) {
            raw = raw_limit;
        } else if constexpr (I(-1) < I(0)) {
            raw = degrees <= I(-32767) ? -raw_limit : int32_t(degrees) * 65536;
        } else {
            raw = int32_t(degrees) * 65536;
        }
    }
    /// @brief Any fixed-point angle, rounded to 16.16.
    /// @param degrees the angle in degrees
    template <typename T, int Frac>
    constexpr angle(math::fixed<T, Frac> degrees) : raw(0) {
        // once per draw, so 64 bits is fine here
        const int64_t v = math::fx_rescale<Frac, 16>(int64_t(degrees.raw));
        raw = v > raw_limit ? raw_limit : v < -raw_limit ? -raw_limit : int32_t(v);
    }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief A float angle, rounded to 16.16.
    /// @param degrees the angle in degrees
    constexpr angle(float degrees) : raw(0) {
        // (written so that a NaN lands in the first case)
        if (!(degrees > -32767.0f)) {
            raw = -raw_limit;
        } else if (degrees >= 32767.0f) {
            raw = raw_limit;
        } else {
            const float v = degrees * 65536.0f;
            raw = int32_t(v < 0 ? v - 0.5f : v + 0.5f);
        }
    }
    /// @brief A double angle, rounded to 16.16.
    /// @param degrees the angle in degrees
    constexpr angle(double degrees) : angle(float(degrees)) {}
#endif
};
namespace math {
/// @brief The sine of any angle, scaled by trig_one: sin_deg()'s value at whole
/// degrees, interpolated between them (within about 1/25000).
/// @param a the angle
/// @return the sine, scaled by trig_one
inline int32_t sin_angle(angle a) {
    constexpr int32_t quarter = int32_t(90) * 65536;
    int32_t v = a.raw % (4 * quarter);
    if (v < 0) v += 4 * quarter;
    const bool neg = v >= 2 * quarter;
    if (neg) v -= 2 * quarter;
    if (v > quarter) v = 2 * quarter - v;
    const int i = int(v >> 16);
    const int32_t f = v & 0xFFFF, s0 = GFX_TABLE_AT(helpers::sin_table, i);
    // i < 90 when f isn't 0
    const int32_t s = f == 0 ? s0 : s0 + (((GFX_TABLE_AT(helpers::sin_table, i + 1) - s0) * f + 0x8000) >> 16);
    return neg ? -s : s;
}
/// @brief The cosine of any angle, scaled by trig_one (see sin_angle()).
/// @param a the angle
/// @return the cosine, scaled by trig_one
inline int32_t cos_angle(angle a) {
    a.raw = a.raw % (int32_t(360) * 65536) + int32_t(90) * 65536;
    return sin_angle(a);
}
}  // namespace math

// The fixed-point types used as values throughout the API (coordinates,
// widths, matrix terms, gradient offsets), so they live in gfx itself.
/// @brief 16.16 fixed point, signed: matrix terms and font sizes.
using fixed16_16 = math::fixed<int32_t, 16>;
/// @brief 24.8 fixed point, signed: the precision of subpixel geometry.
using fixed24_8 = math::fixed<int32_t, 8>;
/// @brief 16.16 fixed point, unsigned: 0..65536 is 0..1 (gradient offsets,
/// the intermediate of color conversion).
using ufixed16_16 = math::fixed<uint32_t, 16>;

namespace helpers {
#ifndef GFX_NO_FLOATING_POINT
// a float as a raw value with Frac fraction bits, saturated at +-limit (a NaN
// is the negative limit)
template <int Frac>
constexpr int32_t implicit_raw(float v, int32_t limit) {
    const float s = v * float(int32_t(1) << Frac);
    if (!(s > float(-limit))) return -limit;
    if (s >= float(limit)) return limit;
    return int32_t(s < 0 ? s - 0.5f : s + 0.5f);
}
#endif
// an integer (whole units), the same way
template <int Frac, typename I>
constexpr int32_t implicit_raw_int(I v, int32_t limit) {
    if constexpr (sizeof(I) == 1 || (sizeof(I) == 2 && I(-1) < I(0))) {
        return int32_t(v) * (int32_t(1) << Frac);
    } else {
        if (v > I(32767)) return limit;
        if constexpr (I(-1) < I(0)) {
            if (v < I(-32767)) return -limit;
        }
        return int32_t(v) * (int32_t(1) << Frac);
    }
}
// a fixed-point value, the same way (rounded halves up; 32-bit math when the
// source is a signed type of at most 32 bits)
template <int Frac, typename T, int From>
constexpr int32_t implicit_raw_fixed(math::fixed<T, From> v, int32_t limit) {
    if constexpr (sizeof(T) <= 4 && T(-1) < T(0)) {
        int32_t r = int32_t(v.raw);
        if constexpr (From > Frac) {
            r = ((r >> (From - Frac - 1)) + 1) >> 1;
        } else if constexpr (From < Frac) {
            constexpr int up = Frac - From;
            if (r > (limit >> up)) return limit;
            if (r < -(limit >> up)) return -limit;
            r *= int32_t(1) << up;
        }
        return r > limit ? limit : r < -limit ? -limit : r;
    } else {
        const int64_t r = math::fx_rescale<From, Frac>(int64_t(v.raw));
        return r > limit ? limit : r < -limit ? -limit : int32_t(r);
    }
}
}  // namespace helpers

/// @brief A coordinate or a length in pixels, held as 24.8, the precision the
/// anti-aliased draws work in: what they take for widths, radii and (through
/// coord_rect, coord_point and coord_path) positions. It converts implicitly
/// from any integer, any math::fixed and (unless GFX_NO_FLOATING_POINT) a
/// float or double, so line(..., 3) and line(..., 2.5f) both work. Beyond
/// +-32768 pixels it saturates.
struct coord final {
    /// @brief The value in pixels, 24.8 raw.
    int32_t raw;
    /// @brief The raw value of the largest coordinate; the smallest is its negative.
    static constexpr int32_t raw_limit = int32_t(32768) * 256;

    /// @brief Zero.
    constexpr coord() : raw(0) {}
    /// @brief Whole pixels, from any integer type.
    /// @param value the value in pixels
    template <typename I, typename = helpers::enable_if_t<(I(1) / I(2) == I(0))>>
    constexpr coord(I value) : raw(helpers::implicit_raw_int<8>(value, raw_limit)) {}
    /// @brief Any fixed-point value, rounded to 24.8.
    /// @param value the value in pixels
    template <typename T, int Frac>
    constexpr coord(math::fixed<T, Frac> value) : raw(helpers::implicit_raw_fixed<8>(value, raw_limit)) {}
#ifndef GFX_NO_FLOATING_POINT
    /// @brief A float, rounded to 24.8.
    /// @param value the value in pixels
    constexpr coord(float value) : raw(helpers::implicit_raw<8>(value, raw_limit)) {}
    /// @brief A double, rounded to 24.8.
    /// @param value the value in pixels
    constexpr coord(double value) : coord(float(value)) {}
#endif
    /// @brief The value as fixed24_8.
    constexpr operator math::fixed<int32_t, 8>() const { return math::fixed<int32_t, 8>::from_raw(raw); }
};

/// @brief A number held as 16.16: what gradients and matrix factories take for
/// positions and scales. It converts implicitly from any integer, any
/// math::fixed and (unless GFX_NO_FLOATING_POINT) a float or double. Beyond
/// +-32768 it saturates.
struct scalar final {
    /// @brief The value, 16.16 raw.
    int32_t raw;
    /// @brief The raw value of the largest scalar; the smallest is its negative.
    static constexpr int32_t raw_limit = 0x7FFFFFFF;

    /// @brief Zero.
    constexpr scalar() : raw(0) {}
    /// @brief A whole number, from any integer type.
    /// @param value the value
    template <typename I, typename = helpers::enable_if_t<(I(1) / I(2) == I(0))>>
    constexpr scalar(I value) : raw(helpers::implicit_raw_int<16>(value, raw_limit)) {}
    /// @brief Any fixed-point value, rounded to 16.16.
    /// @param value the value
    template <typename T, int Frac>
    constexpr scalar(math::fixed<T, Frac> value) : raw(helpers::implicit_raw_fixed<16>(value, raw_limit)) {}
    /// @brief A 16.16 value, exactly.
    /// @param value the value
    constexpr scalar(math::fixed<int32_t, 16> value) : raw(value.raw) {}
    /// @brief A coordinate, exactly (32768 itself saturates).
    /// @param value the value
    constexpr scalar(coord value) : raw(value.raw >= coord::raw_limit ? raw_limit : value.raw * 256) {}
#ifndef GFX_NO_FLOATING_POINT
    /// @brief A float, rounded to 16.16.
    /// @param value the value
    constexpr scalar(float value) : raw(helpers::implicit_raw<16>(value, raw_limit)) {}
    /// @brief A double, rounded to 16.16.
    /// @param value the value
    constexpr scalar(double value) : scalar(float(value)) {}
#endif
    /// @brief The value as fixed16_16.
    constexpr operator math::fixed<int32_t, 16>() const { return math::fixed<int32_t, 16>::from_raw(raw); }
};
}  // namespace gfx
#endif
