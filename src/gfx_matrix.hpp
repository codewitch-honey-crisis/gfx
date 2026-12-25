#ifndef GFX_MATRIX_HPP
#define GFX_MATRIX_HPP
/// @file gfx_matrix.hpp
/// 2D affine transforms: matrix (16.16 fixed point, whole-degree angles) and
/// matrixr (float, angles in radians; compiled out under GFX_NO_FLOATING_POINT).
///
/// Both follow gfx 2.x's matrix: six values a, b, c, d, e, f map a point as
///   x' = a*x + c*y + e
///   y' = b*x + d*y + f
/// and A * B is A first, then B. The operations (translate, scale, skew,
/// rotate) return a copy with the step applied *before* this transform, as
/// 2.x does; the _in_place variants change this one. Angles grow clockwise on
/// screen (y down): matrix takes whole degrees (through gfx's sine table, as
/// fast_arc does), matrixr takes radians, as 2.x's matrix does.
///
/// matrix::identity and matrixr::identity are identity_matrix, a type of its
/// own: a draw passed one compiles to the untransformed draw, with nothing
/// multiplied. It converts to either matrix type where one is needed.
///
/// matrix does no 64-bit arithmetic: products are split into 16-bit halves,
/// and inverting takes one 32-bit divide.
#include "gfx_core.hpp"
#include "gfx_math.hpp"
#include "gfx_positioning.hpp"
#ifndef GFX_NO_FLOATING_POINT
#include <math.h>
#endif

namespace gfx {
/// @brief The identity transform as a type of its own (see matrix::identity). Draws
/// passed one compile to their untransformed form.
struct identity_matrix final {};

namespace helpers {
// floor(a * b / 65536) for 16.16 raws (or a 16.16 raw times a 24.8 value, for
// a 24.8 result), in 32-bit: both are split into 16-bit halves, and the sum
// is taken mod 2^32, which is exact whenever the true result fits
GFX_FORCE_INLINE int32_t fx16_mul(int32_t a, int32_t b) { return math::mul16(a, b); }
// a Q15 trig value (32767 = 1.0) as a 16.16 raw, with 32767 exactly 1.0
GFX_FORCE_INLINE int32_t q15_to_fx16(int32_t q) {
    const bool neg = q < 0;
    const uint32_t u = uint32_t(neg ? -q : q);
    const uint32_t r = (u * 65536u + 16383u) / 32767u;
    return neg ? -int32_t(r) : int32_t(r);
}
}  // namespace helpers

/// @brief A 2D affine transform in 16.16 fixed point. See gfx_matrix.hpp.
struct matrix final {
    /// @brief The x scale (and rotation) term.
    fixed16_16 a;
    /// @brief The y shear (and rotation) term.
    fixed16_16 b;
    /// @brief The x shear (and rotation) term.
    fixed16_16 c;
    /// @brief The y scale (and rotation) term.
    fixed16_16 d;
    /// @brief The x translation, in pixels.
    fixed16_16 e;
    /// @brief The y translation, in pixels.
    fixed16_16 f;

    /// @brief The identity transform, as identity_matrix: draws passed it skip the
    /// transform at compile time. Converts to a matrix where one is needed.
    static constexpr identity_matrix identity{};

    /// @brief Constructs the identity transform.
    constexpr matrix()
        : a(fixed16_16::from_raw(65536)), b(), c(), d(fixed16_16::from_raw(65536)), e(), f() {}
    /// @brief Constructs the identity transform.
    constexpr matrix(identity_matrix) : matrix() {}
    /// @brief Constructs a transform from its six values.
    /// @param a_ the a term
    /// @param b_ the b term
    /// @param c_ the c term
    /// @param d_ the d term
    /// @param e_ the e term
    /// @param f_ the f term
    constexpr matrix(scalar a_, scalar b_, scalar c_, scalar d_, scalar e_, scalar f_)
        : a(a_), b(b_), c(c_), d(d_), e(e_), f(f_) {}
    /// @brief Constructs a transform from the raw 16.16 values of its six terms.
    /// @param a_ the a term
    /// @param b_ the b term
    /// @param c_ the c term
    /// @param d_ the d term
    /// @param e_ the e term
    /// @param f_ the f term
    /// @return the matrix
    static constexpr matrix from_raw(int32_t a_, int32_t b_, int32_t c_, int32_t d_, int32_t e_, int32_t f_) {
        return matrix(fixed16_16::from_raw(a_), fixed16_16::from_raw(b_), fixed16_16::from_raw(c_), fixed16_16::from_raw(d_),
                      fixed16_16::from_raw(e_), fixed16_16::from_raw(f_));
    }

    /// @brief True if this is exactly the identity.
    /// @return true if this is exactly the identity
    constexpr bool is_identity() const {
        return a.raw == 65536 && b.raw == 0 && c.raw == 0 && d.raw == 65536 && e.raw == 0 && f.raw == 0;
    }
    /// @brief True if this keeps axis-aligned rectangles axis-aligned (no rotation
    /// other than multiples of 180 degrees, no shear).
    /// @return true if this keeps axis-aligned rectangles axis-aligned (no rotation other than multiples of 180 degrees, no shear)
    constexpr bool is_axis_aligned() const { return b.raw == 0 && c.raw == 0; }

    /// @brief This transform, then rhs.
    /// @param rhs the other operand
    /// @return this transform, then rhs
    matrix operator*(const matrix& rhs) const {
        using helpers::fx16_mul;
        return from_raw(fx16_mul(a.raw, rhs.a.raw) + fx16_mul(b.raw, rhs.c.raw), fx16_mul(a.raw, rhs.b.raw) + fx16_mul(b.raw, rhs.d.raw),
                        fx16_mul(c.raw, rhs.a.raw) + fx16_mul(d.raw, rhs.c.raw), fx16_mul(c.raw, rhs.b.raw) + fx16_mul(d.raw, rhs.d.raw),
                        fx16_mul(e.raw, rhs.a.raw) + fx16_mul(f.raw, rhs.c.raw) + rhs.e.raw,
                        fx16_mul(e.raw, rhs.b.raw) + fx16_mul(f.raw, rhs.d.raw) + rhs.f.raw);
    }
    /// @brief Applies rhs after this transform.
    /// @param rhs the other operand
    /// @return *this
    matrix& operator*=(const matrix& rhs) { return *this = *this * rhs; }
    /// @brief True if every term is the same.
    /// @param rhs the other operand
    /// @return true if every term is the same
    constexpr bool operator==(const matrix& rhs) const {
        return a == rhs.a && b == rhs.b && c == rhs.c && d == rhs.d && e == rhs.e && f == rhs.f;
    }
    /// @brief True if any term differs.
    /// @param rhs the other operand
    /// @return true if any term differs
    constexpr bool operator!=(const matrix& rhs) const { return !(*this == rhs); }

    /// @brief Inverts a transform.
    /// @param m the transform
    /// @param out_inverted receives the inverse (may be null to only test)
    /// @return false if m can't be inverted (it squashes to a line or point,
    ///   or its determinant is too small for 16.16)
    static bool invert(const matrix& m, matrix* out_inverted) {
        using helpers::fx16_mul;
        const int32_t det = fx16_mul(m.a.raw, m.d.raw) - fx16_mul(m.b.raw, m.c.raw);
        const uint32_t ad = uint32_t(det < 0 ? -det : det);
        if (ad < 2u) return false;
        // 1 / det in 16.16 is 2^32 / det: one 32-bit divide of 2^32 - 1, then
        // the remainder says whether det divides 2^32 itself (a translation,
        // a power-of-two scale), so the result is floor(2^32 / det) exactly.
        // Under 2^31 so it stays a positive int32.
        uint32_t inv = 0xFFFFFFFFu / ad;
        if (0xFFFFFFFFu - inv * ad == ad - 1u) ++inv;
        if (inv > 0x7FFFFFFFu) return false;
        if (out_inverted == nullptr) return true;
        const int32_t s = det < 0 ? -int32_t(inv) : int32_t(inv);
        const int32_t ia = fx16_mul(m.d.raw, s), ib = -fx16_mul(m.b.raw, s), ic = -fx16_mul(m.c.raw, s), id = fx16_mul(m.a.raw, s);
        const int32_t ie = -(fx16_mul(m.e.raw, ia) + fx16_mul(m.f.raw, ic));
        const int32_t iff = -(fx16_mul(m.e.raw, ib) + fx16_mul(m.f.raw, id));
        *out_inverted = from_raw(ia, ib, ic, id, ie, iff);
        return true;
    }

    /// @brief Maps a point.
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param out_x receives the x coordinate
    /// @param out_y receives the y coordinate
    void map(fixed16_16 x, fixed16_16 y, fixed16_16* out_x, fixed16_16* out_y) const {
        using helpers::fx16_mul;
        const int32_t xx = fx16_mul(a.raw, x.raw) + fx16_mul(c.raw, y.raw) + e.raw;
        const int32_t yy = fx16_mul(b.raw, x.raw) + fx16_mul(d.raw, y.raw) + f.raw;
        *out_x = fixed16_16::from_raw(xx);
        *out_y = fixed16_16::from_raw(yy);
    }
    /// @brief Maps a point, rounding to whole pixels.
    /// @param src the source
    /// @param out_dst receives the mapped point
    void map_point(spoint16 src, spoint16* out_dst) const {
        fixed16_16 x, y;
        map(fixed16_16(src.x), fixed16_16(src.y), &x, &y);
        *out_dst = spoint16(int16_t((x.round)()), int16_t((y.round)()));
    }
    /// @brief Maps size points from src to out_dst (which may be src).
    /// @param src the source
    /// @param out_dst receives the mapped points
    /// @param size the number of points
    void map_points(const spoint16* src, spoint16* out_dst, size_t size) const {
        for (size_t i = 0; i < size; ++i) map_point(src[i], out_dst + i);
    }
    /// @brief The pixels the transformed rectangle covers: the bounding box of its
    /// four corners, where src's pixels run from corner (x1, y1) to (x2 + 1, y2 + 1).
    /// @param src the source
    /// @param out_dst receives the bounding box of the mapped corners
    void map_rect(const srect16& src, srect16* out_dst) const {
        const srect16 r = src.normalize();
        const int16_t xs[2] = {r.x1, int16_t(r.x2 + 1)}, ys[2] = {r.y1, int16_t(r.y2 + 1)};
        int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        for (int i = 0; i < 4; ++i) {
            fixed16_16 x, y;
            map(fixed16_16(xs[i & 1]), fixed16_16(ys[i >> 1]), &x, &y);
            if (i == 0 || x.raw < x1) x1 = x.raw;
            if (i == 0 || x.raw > x2) x2 = x.raw;
            if (i == 0 || y.raw < y1) y1 = y.raw;
            if (i == 0 || y.raw > y2) y2 = y.raw;
        }
        *out_dst = srect16(int16_t(math::fx_floor<16>(x1)), int16_t(math::fx_floor<16>(y1)), int16_t(math::fx_ceil<16>(x2) - 1),
                           int16_t(math::fx_ceil<16>(y2) - 1));
    }

    /// @brief A translation, in pixels.
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @return a translation, in pixels
    static matrix create_translate(scalar x, scalar y) { return matrix(fixed16_16::from_raw(65536), {}, {}, fixed16_16::from_raw(65536), x, y); }
    /// @brief A translation, in pixels.
    /// @param offset how far, each way
    /// @return a translation, in pixels
    static matrix create_translate(scalar_point offset) { return create_translate(offset.x, offset.y); }
    /// @brief A scale about the origin.
    /// @param xs the horizontal scale
    /// @param ys the vertical scale
    /// @return a scale about the origin
    static matrix create_scale(scalar xs, scalar ys) { return matrix(xs, {}, {}, ys, {}, {}); }
    /// @brief A shear: x by the tangent of xa degrees, y by the tangent of ya degrees.
    /// @param xa the horizontal skew angle
    /// @param ya the vertical skew angle
    /// @return a shear: x by the tangent of xa degrees, y by the tangent of ya degrees
    static matrix create_skew(gfx::angle xa, gfx::angle ya) {
        return matrix(fixed16_16::from_raw(65536), fixed16_16::from_raw(tan_deg(ya)), fixed16_16::from_raw(tan_deg(xa)), fixed16_16::from_raw(65536), {}, {});
    }
    /// @brief A horizontal shear by the tangent of angle degrees.
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @return a horizontal shear by the tangent of angle degrees
    static matrix create_skew_x(gfx::angle degrees) { return create_skew(degrees, 0); }
    /// @brief A vertical shear by the tangent of angle degrees.
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @return a vertical shear by the tangent of angle degrees
    static matrix create_skew_y(gfx::angle degrees) { return create_skew(0, degrees); }
    /// @brief A rotation about the origin, in degrees, clockwise on screen.
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @return a rotation about the origin, in degrees, clockwise on screen
    static matrix create_rotate(gfx::angle degrees) {
        const int32_t co = helpers::q15_to_fx16(math::cos_angle(degrees)), si = helpers::q15_to_fx16(math::sin_angle(degrees));
        return from_raw(co, si, -si, co, 0, 0);
    }
    /// @brief A rotation about center, in degrees, clockwise on screen.
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @param center the point to rotate about
    /// @return a rotation about center, in degrees, clockwise on screen
    static matrix create_rotate(gfx::angle degrees, scalar_point center) {
        return create_translate(-fixed16_16(center.x), -fixed16_16(center.y)) * create_rotate(degrees) * create_translate(center.x, center.y);
    }
    /// @brief Scales and moves content of the given size to fill bounds (stretching).
    /// @param dimensions the width and height
    /// @param bounds the bounding rectangle
    /// @return the matrix
    static matrix create_fit_to(ssize16 dimensions, const coord_rect& bounds) {
        const coord_rect b = bounds.normalize();
        const fixed16_16 sx = ratio(b.x2.raw - b.x1.raw + 256, dimensions.width), sy = ratio(b.y2.raw - b.y1.raw + 256, dimensions.height);
        return create_scale(sx, sy) * create_translate(b.x1, b.y1);
    }
    /// @brief Scales content of the given size to fit bounds, keeping its aspect
    /// ratio, and centers it on the other axis.
    /// @param dimensions the width and height
    /// @param bounds the bounding rectangle
    /// @return the matrix
    static matrix create_fit_preserve(ssize16 dimensions, const coord_rect& bounds) {
        const coord_rect b = bounds.normalize();
        const int32_t dw = b.x2.raw - b.x1.raw + 256, dh = b.y2.raw - b.y1.raw + 256;  // 24.8
        const int32_t w = dimensions.width > 0 ? dimensions.width : 1, h = dimensions.height > 0 ? dimensions.height : 1;
        const fixed16_16 sx = ratio(dw, int16_t(w)), sy = ratio(dh, int16_t(h));
        const fixed16_16 s = sx < sy ? sx : sy;
        const fixed16_16 ox = fixed16_16(scalar(b.x1)) + (fixed16_16::from_raw(dw * 256) - s * w) / 2;
        const fixed16_16 oy = fixed16_16(scalar(b.y1)) + (fixed16_16::from_raw(dh * 256) - s * h) / 2;
        return create_scale(s, s) * create_translate(ox, oy);
    }

    /// @brief This with a translation applied first.
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @return this with a translation applied first
    matrix translate(scalar x, scalar y) const { return create_translate(x, y) * *this; }
    /// @brief This with a translation applied first.
    /// @param offset how far, each way
    /// @return this with a translation applied first
    matrix translate(scalar_point offset) const { return translate(offset.x, offset.y); }
    /// @brief This with a scale applied first.
    /// @param xs the horizontal scale
    /// @param ys the vertical scale
    /// @return this with a scale applied first
    matrix scale(scalar xs, scalar ys) const { return create_scale(xs, ys) * *this; }
    /// @brief This with a shear applied first.
    /// @param xa the horizontal skew angle
    /// @param ya the vertical skew angle
    /// @return this with a shear applied first
    matrix skew(gfx::angle xa, gfx::angle ya) const { return create_skew(xa, ya) * *this; }
    /// @brief This with a horizontal shear applied first.
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @return this with a horizontal shear applied first
    matrix skew_x(gfx::angle degrees) const { return create_skew_x(degrees) * *this; }
    /// @brief This with a vertical shear applied first.
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @return this with a vertical shear applied first
    matrix skew_y(gfx::angle degrees) const { return create_skew_y(degrees) * *this; }
    /// @brief This with a rotation about the origin applied first.
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @return this with a rotation about the origin applied first
    matrix rotate(gfx::angle degrees) const { return create_rotate(degrees) * *this; }
    /// @brief This with a rotation about center applied first.
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @param center the point to rotate about
    /// @return this with a rotation about center applied first
    matrix rotate(gfx::angle degrees, scalar_point center) const { return create_rotate(degrees, center) * *this; }

    /// @brief Applies a translation first. @return *this
    /// @param x the x coordinate
    /// @param y the y coordinate
    matrix& translate_in_place(scalar x, scalar y) { return *this = translate(x, y); }
    /// @brief Applies a translation first. @return *this
    /// @param offset how far, each way
    matrix& translate_in_place(scalar_point offset) { return translate_in_place(offset.x, offset.y); }
    /// @brief Applies a scale first. @return *this
    /// @param xs the horizontal scale
    /// @param ys the vertical scale
    matrix& scale_in_place(scalar xs, scalar ys) { return *this = scale(xs, ys); }
    /// @brief Applies a shear first. @return *this
    /// @param xa the horizontal skew angle
    /// @param ya the vertical skew angle
    matrix& skew_in_place(gfx::angle xa, gfx::angle ya) { return *this = skew(xa, ya); }
    /// @brief Applies a horizontal shear first. @return *this
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    matrix& skew_x_in_place(gfx::angle degrees) { return *this = skew_x(degrees); }
    /// @brief Applies a vertical shear first. @return *this
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    matrix& skew_y_in_place(gfx::angle degrees) { return *this = skew_y(degrees); }
    /// @brief Applies a rotation about the origin first. @return *this
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    matrix& rotate_in_place(gfx::angle degrees) { return *this = rotate(degrees); }
    /// @brief Applies a rotation about center first. @return *this
    /// @param degrees the angle (an integer, a math::fixed or a float; see angle), clockwise on screen
    /// @param center the point to rotate about
    matrix& rotate_in_place(gfx::angle degrees, scalar_point center) { return *this = rotate(degrees, center); }

   private:
    // num / den as 16.16 (num in 24.8, den taken as at least 1), with one
    // 32-bit divide; saturates at the 16.16 maximum
    static fixed16_16 ratio(int32_t num, int16_t den) {
        const uint32_t d = uint32_t(den > 0 ? den : 1), n = uint32_t(num > 0 ? num : 0);
        const uint32_t whole = n / d, rem = n - whole * d;  // rem < d < 2^15, so rem << 8 fits
        if (whole > 0x7FFFFFu) return fixed16_16::from_raw(0x7FFFFFFF);
        return fixed16_16::from_raw(int32_t((whole << 8) + (rem << 8) / d));
    }
    // tan of an angle as a 16.16 raw, from the sine table; saturates
    // near 90 degrees
    static int32_t tan_deg(gfx::angle degrees) {
        const int32_t s = math::sin_angle(degrees), co = math::cos_angle(degrees);
        if (co == 0) return s < 0 ? -0x7FFFFFFF : 0x7FFFFFFF;
        const uint32_t us = uint32_t(s < 0 ? -s : s), uc = uint32_t(co < 0 ? -co : co);
        if (us >= uc * 32767u) return (s < 0) != (co < 0) ? -0x7FFFFFFF : 0x7FFFFFFF;
        const int32_t r = int32_t((us * 65536u + uc / 2u) / uc);  // us < 2^15: fits
        return (s < 0) != (co < 0) ? -r : r;
    }
};

#ifndef GFX_NO_FLOATING_POINT
/// @brief A 2D affine transform in float, with any angle. The same operations as
/// matrix (see gfx_matrix.hpp), with float values and angles in radians. Draws
/// take it as it is; it is converted to 16.16 once per draw, so the per-point
/// work stays integer.
struct matrixr final {
    /// @brief The x scale (and rotation) term.
    float a;
    /// @brief The y shear (and rotation) term.
    float b;
    /// @brief The x shear (and rotation) term.
    float c;
    /// @brief The y scale (and rotation) term.
    float d;
    /// @brief The x translation, in pixels.
    float e;
    /// @brief The y translation, in pixels.
    float f;

    /// @brief The identity transform, as identity_matrix (see matrix::identity).
    static constexpr identity_matrix identity{};

    /// @brief Constructs the identity transform.
    constexpr matrixr() : a(1), b(0), c(0), d(1), e(0), f(0) {}
    /// @brief Constructs the identity transform.
    constexpr matrixr(identity_matrix) : matrixr() {}
    /// @brief Constructs a transform from its six values.
    /// @param a_ the a term
    /// @param b_ the b term
    /// @param c_ the c term
    /// @param d_ the d term
    /// @param e_ the e term
    /// @param f_ the f term
    constexpr matrixr(float a_, float b_, float c_, float d_, float e_, float f_) : a(a_), b(b_), c(c_), d(d_), e(e_), f(f_) {}
    /// @brief Constructs the float form of a fixed-point transform (exact).
    /// @param m the transform
    constexpr matrixr(const matrix& m)
        : a(m.a.to_float()), b(m.b.to_float()), c(m.c.to_float()), d(m.d.to_float()), e(m.e.to_float()), f(m.f.to_float()) {}
    /// @brief The nearest fixed-point transform (16.16, rounded).
    explicit operator matrix() const {
        return matrix(fixed16_16(a), fixed16_16(b), fixed16_16(c), fixed16_16(d), fixed16_16(e), fixed16_16(f));
    }

    /// @brief True if this is exactly the identity.
    /// @return true if this is exactly the identity
    constexpr bool is_identity() const { return a == 1 && b == 0 && c == 0 && d == 1 && e == 0 && f == 0; }
    /// @brief True if this keeps axis-aligned rectangles axis-aligned.
    /// @return true if this keeps axis-aligned rectangles axis-aligned
    constexpr bool is_axis_aligned() const { return b == 0 && c == 0; }

    /// @brief This transform, then rhs.
    /// @param rhs the other operand
    /// @return this transform, then rhs
    matrixr operator*(const matrixr& rhs) const {
        return matrixr(a * rhs.a + b * rhs.c, a * rhs.b + b * rhs.d, c * rhs.a + d * rhs.c, c * rhs.b + d * rhs.d, e * rhs.a + f * rhs.c + rhs.e,
                       e * rhs.b + f * rhs.d + rhs.f);
    }
    /// @brief Applies rhs after this transform. @return *this
    /// @param rhs the other operand
    matrixr& operator*=(const matrixr& rhs) { return *this = *this * rhs; }
    /// @brief True if every term is the same.
    /// @param rhs the other operand
    /// @return true if every term is the same
    constexpr bool operator==(const matrixr& rhs) const { return a == rhs.a && b == rhs.b && c == rhs.c && d == rhs.d && e == rhs.e && f == rhs.f; }
    /// @brief True if any term differs.
    /// @param rhs the other operand
    /// @return true if any term differs
    constexpr bool operator!=(const matrixr& rhs) const { return !(*this == rhs); }

    /// @brief Inverts a transform.
    /// @param m the transform
    /// @param out_inverted receives the inverse (may be null to only test)
    /// @return false if m can't be inverted
    static bool invert(const matrixr& m, matrixr* out_inverted) {
        const float det = m.a * m.d - m.b * m.c;
        if (det == 0.f) return false;
        if (out_inverted == nullptr) return true;
        const float id = 1.f / det;
        const float ia = m.d * id, ib = -m.b * id, ic = -m.c * id, idd = m.a * id;
        *out_inverted = matrixr(ia, ib, ic, idd, -(m.e * ia + m.f * ic), -(m.e * ib + m.f * idd));
        return true;
    }
    /// @brief Maps a point.
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param out_x receives the x coordinate
    /// @param out_y receives the y coordinate
    void map(float x, float y, float* out_x, float* out_y) const {
        *out_x = a * x + c * y + e;
        *out_y = b * x + d * y + f;
    }
    /// @brief Maps a point.
    /// @param src the source
    /// @param out_dst receives the mapped point
    void map_point(const pointr& src, pointr* out_dst) const { map(src.x, src.y, &out_dst->x, &out_dst->y); }
    /// @brief Maps size points from src to out_dst (which may be src).
    /// @param src the source
    /// @param out_dst receives the mapped points
    /// @param size the number of points
    void map_points(const pointr* src, pointr* out_dst, size_t size) const {
        for (size_t i = 0; i < size; ++i) map_point(src[i], out_dst + i);
    }
    /// @brief The bounding box of the transformed rectangle's four corners.
    /// @param src the source
    /// @param out_dst receives the bounding box of the mapped corners
    void map_rect(const rectr& src, rectr* out_dst) const {
        const float xs[2] = {src.x1, src.x2}, ys[2] = {src.y1, src.y2};
        float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        for (int i = 0; i < 4; ++i) {
            float x, y;
            map(xs[i & 1], ys[i >> 1], &x, &y);
            if (i == 0 || x < x1) x1 = x;
            if (i == 0 || x > x2) x2 = x;
            if (i == 0 || y < y1) y1 = y;
            if (i == 0 || y > y2) y2 = y;
        }
        *out_dst = rectr(x1, y1, x2, y2);
    }

    /// @brief A translation, in pixels.
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @return a translation, in pixels
    static matrixr create_translate(float x, float y) { return matrixr(1, 0, 0, 1, x, y); }
    /// @brief A translation, in pixels.
    /// @param offset how far, each way
    /// @return a translation, in pixels
    static matrixr create_translate(pointr offset) { return create_translate(offset.x, offset.y); }
    /// @brief A scale about the origin.
    /// @param xs the horizontal scale
    /// @param ys the vertical scale
    /// @return a scale about the origin
    static matrixr create_scale(float xs, float ys) { return matrixr(xs, 0, 0, ys, 0, 0); }
    /// @brief A shear: x by the tangent of xa, y by the tangent of ya (radians).
    /// @param xa the horizontal skew angle
    /// @param ya the vertical skew angle
    /// @return a shear: x by the tangent of xa, y by the tangent of ya (radians)
    static matrixr create_skew(float xa, float ya) { return matrixr(1, tanf(ya), tanf(xa), 1, 0, 0); }
    /// @brief A horizontal shear by the tangent of angle radians.
    /// @param angle the angle in radians, clockwise on screen
    /// @return a horizontal shear by the tangent of angle radians
    static matrixr create_skew_x(float angle) { return create_skew(angle, 0); }
    /// @brief A vertical shear by the tangent of angle radians.
    /// @param angle the angle in radians, clockwise on screen
    /// @return a vertical shear by the tangent of angle radians
    static matrixr create_skew_y(float angle) { return create_skew(0, angle); }
    /// @brief A rotation about the origin, in radians, clockwise on screen.
    /// @param angle the angle in radians, clockwise on screen
    /// @return a rotation about the origin, in radians, clockwise on screen
    static matrixr create_rotate(float angle) {
        const float co = cosf(angle), si = sinf(angle);
        return matrixr(co, si, -si, co, 0, 0);
    }
    /// @brief A rotation about center, in radians, clockwise on screen.
    /// @param angle the angle in radians, clockwise on screen
    /// @param center the point to rotate about
    /// @return a rotation about center, in radians, clockwise on screen
    static matrixr create_rotate(float angle, pointr center) {
        return create_translate(-center.x, -center.y) * create_rotate(angle) * create_translate(center.x, center.y);
    }
    /// @brief Scales and moves content of the given size to fill bounds (stretching).
    /// @param dimensions the width and height
    /// @param bounds the bounding rectangle
    /// @return the matrix
    static matrixr create_fit_to(sizer dimensions, const rectr& bounds) {
        const float sx = bounds.width() / dimensions.width, sy = bounds.height() / dimensions.height;
        return create_scale(sx, sy) * create_translate(bounds.x1, bounds.y1);
    }
    /// @brief Scales content of the given size to fit bounds, keeping its aspect
    /// ratio, and centers it on the other axis.
    /// @param dimensions the width and height
    /// @param bounds the bounding rectangle
    /// @return the matrix
    static matrixr create_fit_preserve(sizer dimensions, const rectr& bounds) {
        const float dw = bounds.width(), dh = bounds.height();
        const float sx = dw / dimensions.width, sy = dh / dimensions.height;
        const float s = sx < sy ? sx : sy;
        return create_scale(s, s) * create_translate(bounds.x1 + (dw - dimensions.width * s) * 0.5f, bounds.y1 + (dh - dimensions.height * s) * 0.5f);
    }

    /// @brief This with a translation applied first.
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @return this with a translation applied first
    matrixr translate(float x, float y) const { return create_translate(x, y) * *this; }
    /// @brief This with a translation applied first.
    /// @param offset how far, each way
    /// @return this with a translation applied first
    matrixr translate(pointr offset) const { return translate(offset.x, offset.y); }
    /// @brief This with a scale applied first.
    /// @param xs the horizontal scale
    /// @param ys the vertical scale
    /// @return this with a scale applied first
    matrixr scale(float xs, float ys) const { return create_scale(xs, ys) * *this; }
    /// @brief This with a shear applied first.
    /// @param xa the horizontal skew angle
    /// @param ya the vertical skew angle
    /// @return this with a shear applied first
    matrixr skew(float xa, float ya) const { return create_skew(xa, ya) * *this; }
    /// @brief This with a horizontal shear applied first.
    /// @param angle the angle in radians, clockwise on screen
    /// @return this with a horizontal shear applied first
    matrixr skew_x(float angle) const { return create_skew_x(angle) * *this; }
    /// @brief This with a vertical shear applied first.
    /// @param angle the angle in radians, clockwise on screen
    /// @return this with a vertical shear applied first
    matrixr skew_y(float angle) const { return create_skew_y(angle) * *this; }
    /// @brief This with a rotation about the origin applied first.
    /// @param angle the angle in radians, clockwise on screen
    /// @return this with a rotation about the origin applied first
    matrixr rotate(float angle) const { return create_rotate(angle) * *this; }
    /// @brief This with a rotation about center applied first.
    /// @param angle the angle in radians, clockwise on screen
    /// @param center the point to rotate about
    /// @return this with a rotation about center applied first
    matrixr rotate(float angle, pointr center) const { return create_rotate(angle, center) * *this; }

    /// @brief Applies a translation first. @return *this
    /// @param x the x coordinate
    /// @param y the y coordinate
    matrixr& translate_in_place(float x, float y) { return *this = translate(x, y); }
    /// @brief Applies a translation first. @return *this
    /// @param offset how far, each way
    matrixr& translate_in_place(pointr offset) { return translate_in_place(offset.x, offset.y); }
    /// @brief Applies a scale first. @return *this
    /// @param xs the horizontal scale
    /// @param ys the vertical scale
    matrixr& scale_in_place(float xs, float ys) { return *this = scale(xs, ys); }
    /// @brief Applies a shear first. @return *this
    /// @param xa the horizontal skew angle
    /// @param ya the vertical skew angle
    matrixr& skew_in_place(float xa, float ya) { return *this = skew(xa, ya); }
    /// @brief Applies a horizontal shear first. @return *this
    /// @param angle the angle in radians, clockwise on screen
    matrixr& skew_x_in_place(float angle) { return *this = skew_x(angle); }
    /// @brief Applies a vertical shear first. @return *this
    /// @param angle the angle in radians, clockwise on screen
    matrixr& skew_y_in_place(float angle) { return *this = skew_y(angle); }
    /// @brief Applies a rotation about the origin first. @return *this
    /// @param angle the angle in radians, clockwise on screen
    matrixr& rotate_in_place(float angle) { return *this = rotate(angle); }
    /// @brief Applies a rotation about center first. @return *this
    /// @param angle the angle in radians, clockwise on screen
    /// @param center the point to rotate about
    matrixr& rotate_in_place(float angle, pointr center) { return *this = rotate(angle, center); }
};
#endif

/// @brief True for the types draws accept as a transform: identity_matrix, matrix
/// and (with floating point) matrixr.
template <typename T>
struct is_transform {
    /// @brief The result.
    static constexpr bool value = false;
};
/// @brief identity_matrix is a transform.
template <>
struct is_transform<identity_matrix> {
    /// @brief True.
    static constexpr bool value = true;
};
/// @brief matrix is a transform.
template <>
struct is_transform<matrix> {
    /// @brief True.
    static constexpr bool value = true;
};
#ifndef GFX_NO_FLOATING_POINT
/// @brief matrixr is a transform.
template <>
struct is_transform<matrixr> {
    /// @brief True.
    static constexpr bool value = true;
};
#endif
/// @brief True for the types draws accept as a transform (see is_transform).
template <typename T>
inline constexpr bool is_transform_v = is_transform<helpers::remove_const_t<helpers::remove_reference_t<T>>>::value;
}  // namespace gfx
#endif
