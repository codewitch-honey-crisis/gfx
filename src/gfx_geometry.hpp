#ifndef GFX_GEOMETRY_HPP
#define GFX_GEOMETRY_HPP
/// @file gfx_geometry.hpp
/// Geometry: a shape recorded as drawing commands, which is itself an edge
/// source for draw::rasterize(), clip_to() and transform().
///
/// A geometry takes SVG's path commands (move, line, horizontal and vertical
/// lines, quadratic and cubic Béziers with their smooth forms, elliptical
/// arcs and close), each absolute or relative, and SVG's basic shapes (rect
/// with rounded corners, circle, ellipse, line, polyline, polygon). An SVG
/// parser can hand it what it reads, command by command, with no conversion.
///
/// Only the commands are stored. Curves are cut into lines each time the
/// rasterizer walks the shape (once per band), so no point array is ever
/// built. Arcs are turned into cubics when they are recorded.
/// Circles, ellipses and rounded rectangles are stored as themselves and
/// drawn with the same chords as draw::filled_ellipse() and
/// draw::filled_rounded_rectangle().
///
/// Coordinates are pixel corners, as everywhere in the rasterizer: the
/// rectangle from (0, 0) to (4, 4) covers pixels 0 to 3 exactly. They must
/// lie within +-32767 pixels; anything beyond is clamped.
///
/// Types (like matrix and matrixr):
/// - geometry: 24.8 fixed point (int32_t per value), no floating point.
/// - geometry16: 12.4 fixed point (int16_t per value): half the memory, for
///   shapes within +-2047 pixels, 1/16 pixel steps.
/// - geometryr: float. Arcs are converted in float; edges are still drawn
///   in 24.8. Compiled out by GFX_NO_FLOATING_POINT.
/// - basic_geometry<Coord> for others: Coord is a gfx::math::fixed type
///   (signed) or float.
///
/// Memory: a geometry records into a caller buffer, an allocator, or a
/// buffer first and then an allocator (like draw_cache). A command that
/// doesn't fit fails with gfx_result::out_of_memory and leaves the geometry
/// as it was. Each value takes one store_type; a command takes one more for
/// its tag: move and line 3, quadratic 5, cubic 7, close 1, circle and
/// ellipse 5, rectangle 7, an arc up to 28 (56 past 448 pixels of radius).
#include <string.h>

#include "gfx_draw_shapes.hpp"
#include "gfx_memory.hpp"
#ifndef GFX_NO_FLOATING_POINT
#include <math.h>
#endif

namespace gfx {
namespace helpers {
template <typename T>
struct geometry_is_int {
    static constexpr bool value = false;
};
#define GFX_GEOMETRY_INT(T)                  \
    template <>                              \
    struct geometry_is_int<T> {              \
        static constexpr bool value = true;  \
    };
GFX_GEOMETRY_INT(char)
GFX_GEOMETRY_INT(signed char)
GFX_GEOMETRY_INT(unsigned char)
GFX_GEOMETRY_INT(short)
GFX_GEOMETRY_INT(unsigned short)
GFX_GEOMETRY_INT(int)
GFX_GEOMETRY_INT(unsigned int)
GFX_GEOMETRY_INT(long)
GFX_GEOMETRY_INT(unsigned long)
GFX_GEOMETRY_INT(long long)
GFX_GEOMETRY_INT(unsigned long long)
#undef GFX_GEOMETRY_INT
template <typename T>
inline constexpr bool geometry_is_int_v = geometry_is_int<T>::value;

// the largest coordinate a geometry holds, 24.8: the rasterizer's range
constexpr int32_t geometry_limit = (int32_t(1) << 23) - 1;
GFX_FORCE_INLINE int32_t geometry_clamp(int32_t v, int32_t lim) { return v > lim ? lim : (v < -lim ? -lim : v); }
GFX_FORCE_INLINE uint32_t geometry_abs(int32_t v) { return v < 0 ? 0u - uint32_t(v) : uint32_t(v); }

// command tags, and how many values follow each
enum : uint8_t { geometry_move = 0, geometry_line, geometry_quad, geometry_cubic, geometry_close, geometry_ellipse, geometry_rrect };

// floor(sqrt(v)), 32-bit
inline uint32_t geometry_isqrt(uint32_t v) { return math::isqrt32(v); }
// v (>= 0) stretched by s (16.16), at least v, saturating at 2^30
inline uint32_t geometry_scale(uint32_t v, uint32_t s) {
    if (s <= 65536u) return v;
    const uint32_t whole = s >> 16, frac = s & 0xFFFFu;
    if (v >= (uint32_t(1) << 30) / (whole + 1u)) return uint32_t(1) << 30;
    return v * whole + (v >> 16) * frac + (((v & 0xFFFFu) * frac) >> 16);
}
// how many lines a curve needs, given its second difference (Manhattan, 24.8)
// times a factor over 4: n with dd * factor / (4 * n^2) <= tolerance, 1 to 256
inline int geometry_steps(uint32_t dd, uint32_t factor, int32_t tolerance, uint32_t scale) {
    dd = geometry_scale(dd, scale);
    if (dd == 0) return 1;
    const uint32_t q = (dd / 4u) * factor / uint32_t(tolerance);  // dd < 2^30: no overflow for factor <= 3
    const uint32_t n = geometry_isqrt(q) + 1u;
    return n > 256u ? 256 : int(n);
}
GFX_FORCE_INLINE uint32_t geometry_dd(int32_t a, int32_t b, int32_t c) { return geometry_abs(a - 2 * b + c); }
// the Manhattan length of a line, in whole pixels, plus the 2 cells any edge may add
GFX_FORCE_INLINE uint32_t geometry_cells(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    return ((geometry_abs(x1 - x0) + geometry_abs(y1 - y0)) >> raster_shift) + 2u;
}
// Curves cut into lines for a pen with the current point in x and y, and
//   bool to(int32_t x, int32_t y);           // a line to there; false to stop
//   bool skip(int32_t x, int32_t y);         // moves there, drawing nothing
//   bool outside(int32_t y1, int32_t y2);    // no row it wants is in y1..y2
// Geometries and glyph outlines share them. tolerance is 24.8, scale 16.16.
template <typename P>
bool curve_quad(P& p, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t tolerance, uint32_t scale) {
    const int32_t x0 = p.x, y0 = p.y;
    // wholly above or below the band (the controls bound the curve): no lines
    const int32_t lo01 = y0 < y1 ? y0 : y1, hi01 = y0 < y1 ? y1 : y0;
    if (p.outside(lo01 < y2 ? lo01 : y2, hi01 > y2 ? hi01 : y2)) return p.skip(x2, y2);
    const int n = geometry_steps(geometry_dd(x0, x1, x2) + geometry_dd(y0, y1, y2), 1u, tolerance, scale);
    // the polynomial, for Horner's rule: (a t + b) t + p0
    const int32_t ax = x0 - 2 * x1 + x2, ay = y0 - 2 * y1 + y2, bx = 2 * (x1 - x0), by = 2 * (y1 - y0);
    // t steps by 65536 / n exactly: a quotient and a remainder
    const int32_t tq = 65536 / n, tr = 65536 % n;
    int32_t t = 0, acc = 0;
    for (int i = 1; i < n; ++i) {
        t += tq;
        acc += tr;
        if (acc >= n) {
            acc -= n;
            ++t;
        }
        if (!p.to(fx16_mul(fx16_mul(ax, t) + bx, t) + x0, fx16_mul(fx16_mul(ay, t) + by, t) + y0)) return false;
    }
    return p.to(x2, y2);
}
template <typename P>
bool curve_cubic(P& p, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3, int32_t tolerance, uint32_t scale) {
    const int32_t x0 = p.x, y0 = p.y;
    {
        // wholly above or below the band (the controls bound the curve): no lines
        int32_t lo = y0, hi = y0;
        const int32_t ys[3] = {y1, y2, y3};
        for (int i = 0; i < 3; ++i) {
            if (ys[i] < lo) lo = ys[i];
            if (ys[i] > hi) hi = ys[i];
        }
        if (p.outside(lo, hi)) return p.skip(x3, y3);
    }
    const uint32_t d1 = geometry_dd(x0, x1, x2) + geometry_dd(y0, y1, y2);
    const uint32_t d2 = geometry_dd(x1, x2, x3) + geometry_dd(y1, y2, y3);
    const int n = geometry_steps(d1 > d2 ? d1 : d2, 3u, tolerance, scale);
    // the polynomial, for Horner's rule: ((a t + b) t + c) t + p0 (each
    // term under 2^27, so every product is exact in 32 bits)
    const int32_t ax = x3 - x0 + 3 * (x1 - x2), ay = y3 - y0 + 3 * (y1 - y2);
    const int32_t bx = 3 * (x0 - 2 * x1 + x2), by = 3 * (y0 - 2 * y1 + y2);
    const int32_t cx = 3 * (x1 - x0), cy = 3 * (y1 - y0);
    const int32_t tq = 65536 / n, tr = 65536 % n;
    int32_t t = 0, acc = 0;
    for (int i = 1; i < n; ++i) {
        t += tq;
        acc += tr;
        if (acc >= n) {
            acc -= n;
            ++t;
        }
        if (!p.to(fx16_mul(fx16_mul(fx16_mul(ax, t) + bx, t) + cx, t) + x0, fx16_mul(fx16_mul(fx16_mul(ay, t) + by, t) + cy, t) + y0)) return false;
    }
    return p.to(x3, y3);
}

// ---- arcs, fixed point ----

// a * q / 32768, rounded, in 32-bit, for |a| < 2^27 and |q| < 2^17
inline int32_t geometry_m15(int32_t a, int32_t q) {
    const bool neg = (a < 0) != (q < 0);
    const uint32_t ua = geometry_abs(a), uq = geometry_abs(q);
    const uint32_t lo = ua & 0x7FFFu;
    const uint32_t r = (ua >> 15) * uq + ((lo * (uq >> 2) + ((lo * (uq & 3u)) >> 2) + 0x1000u) >> 13);
    return neg ? -int32_t(r) : int32_t(r);
}
// floor(n * 2^shift / d), saturating at cap (d > 0, n and cap below 2^31)
inline uint32_t geometry_div_shift(uint32_t n, uint32_t d, int shift, uint32_t cap) { return math::div_shift(n, d, shift, cap); }
// cosine and sine of an angle in Q16 degrees (any value), 32768 = 1.0
inline void geometry_sincos(int32_t a, int32_t* c, int32_t* s) {
    constexpr int32_t turn = 4 * raster_q90;
    a %= turn;
    if (a < 0) a += turn;
    const int q = int(a / raster_q90);
    const int32_t l = a - q * raster_q90;
    // the table's 32767 becomes exactly 32768
    const int32_t sv = (sin_q16deg_q1(l) * 32769 + 16384) >> 15, cv = (sin_q16deg_q1(raster_q90 - l) * 32769 + 16384) >> 15;
    switch (q) {
        case 0: *c = cv; *s = sv; break;
        case 1: *c = -sv; *s = cv; break;
        case 2: *c = -cv; *s = -sv; break;
        default: *c = sv; *s = -cv; break;
    }
}
// the angle of (x, y) in Q16 degrees, [0, 360), clockwise on screen from
// east (|x| and |y| below 2^16): a binary search of the sine table
inline int32_t geometry_atan2(int32_t y, int32_t x) {
    const uint32_t ax = geometry_abs(x), ay = geometry_abs(y);
    if (ax == 0 && ay == 0) return 0;
    const bool steep = ay > ax;
    const uint32_t num = steep ? ax : ay, den = steep ? ay : ax;  // tan(l) = num / den <= 1
    int32_t lo = 0, hi = raster_q90 / 2;
    while (lo < hi) {
        const int32_t mid = (lo + hi) >> 1;
        if (uint32_t(sin_q16deg_q1(mid)) * den < uint32_t(sin_q16deg_q1(raster_q90 - mid)) * num) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    int32_t a = steep ? raster_q90 - lo : lo;
    if (x < 0) a = 2 * raster_q90 - a;
    if (y < 0) a = 4 * raster_q90 - a;
    if (a >= 4 * raster_q90) a -= 4 * raster_q90;
    return a;
}
// An SVG endpoint arc (from (x0, y0) to (x1, y1), radii rx and ry, the
// ellipse's x axis turned phi Q16 degrees) as at most eight cubics (four
// below 448 pixels of radius), in 32-bit 24.8. out (48 values) gets 6 per cubic (two controls, then the end; the last
// end is (x1, y1) exactly). Returns the number of cubics, 0 for nothing (the
// endpoints are the same) or -1 for a straight line (a radius is 0), as SVG
// says. Radii too small to reach are scaled up, as SVG says.
inline int geometry_arc(int32_t x0, int32_t y0, int32_t rx, int32_t ry, int32_t phi, bool large, bool sweep, int32_t x1, int32_t y1, int32_t* out_values) {
    if (x0 == x1 && y0 == y1) return 0;
    if (rx < 0) rx = -rx;
    if (ry < 0) ry = -ry;
    if (rx == 0 || ry == 0) return -1;
    int32_t cs, sn;
    geometry_sincos(phi, &cs, &sn);
    const int32_t dx2 = (x0 - x1) / 2, dy2 = (y0 - y1) / 2;
    const int32_t x1p = geometry_m15(dx2, cs) + geometry_m15(dy2, sn);
    const int32_t y1p = geometry_m15(dy2, cs) - geometry_m15(dx2, sn);
    // the whole chord turned, at 2^e times the scale (as many bits as fit
    // under 2^29), over twice the radii below: a chord close to a diameter
    // decides where the center is, so it keeps its precision
    const int32_t cdx = x0 - x1, cdy = y0 - y1;
    const uint32_t cm = geometry_abs(cdx) > geometry_abs(cdy) ? geometry_abs(cdx) : geometry_abs(cdy);
    int e = 15;
    while (e > 0 && cm >= ((uint32_t(1) << 29) >> e)) --e;
    // a * q * 2^e / 2^15, rounded, for |a| * 2^e < 2^29 and |q| <= 2^15
    auto rot = [e](int32_t a, int32_t q) {
        const bool neg = (a < 0) != (q < 0);
        const uint32_t ua = geometry_abs(a), uq = geometry_abs(q);
        const uint32_t r = (((ua >> 15) * uq) << e) + ((((ua & 0x7FFFu) * uq) + ((uint32_t(1) << (15 - e)) >> 1)) >> (15 - e));
        return neg ? -int32_t(r) : int32_t(r);
    };
    const int32_t xq = rot(cdx, cs) + rot(cdy, sn), yq = rot(cdy, cs) - rot(cdx, sn);
    const uint32_t rx2 = uint32_t(rx) * 2u, ry2 = uint32_t(ry) * 2u;
    // in the space where the ellipse is the unit circle: the chord's half,
    // Q30 (saturating), and its squared length, Q30, from 15-bit halves
    const uint32_t ua30 = geometry_div_shift(geometry_abs(xq), rx2, 30 - e, 0x7FFFFFFFu);
    const uint32_t ub30 = geometry_div_shift(geometry_abs(yq), ry2, 30 - e, 0x7FFFFFFFu);
    constexpr uint32_t one30 = uint32_t(1) << 30;
    auto sq30 = [](uint32_t v) {  // v * v / 2^30 for v < 2^30
        const uint32_t h = v >> 15, l = v & 0x7FFFu;
        return h * h + ((2u * h * l + ((l * l) >> 15) + 0x4000u) >> 15);
    };
    uint32_t d2 = (ua30 < one30 && ub30 < one30) ? sq30(ua30) + sq30(ub30) : one30;
    if (d2 < one30) {
        // the table's cosine and sine aren't exactly unit length: take that
        // out_values, or a chord close to a diameter lands on the wrong side of it
        const uint32_t n2 = uint32_t(cs * cs) + uint32_t(sn * sn);  // ~2^30
        d2 = geometry_div_shift(d2, n2, 30, one30);
    }
    int32_t u1x, u1y, u2x, u2y, cxu = 0, cyu = 0, rxp = rx, ryp = ry;
    if (d2 < one30) {
        // the radii reach: the center is off the chord's midpoint. 1 - d^2
        // is taken at Q30, so a chord close to a diameter keeps its center.
        const uint32_t ua = (ua30 + 0x4000u) >> 15, ub = (ub30 + 0x4000u) >> 15;
        const int32_t a = xq < 0 ? -int32_t(ua) : int32_t(ua), b = yq < 0 ? -int32_t(ub) : int32_t(ub);
        const int32_t sq = int32_t(geometry_isqrt(one30 - d2));
        // the center lies along (b, -a): its direction from a and b again,
        // with more fraction bits when the chord is short next to the radii
        int sh = 0;
        uint32_t mx = ua > ub ? ua : ub;
        while (mx < 16384u && sh < 16) {
            mx <<= 1;
            ++sh;
        }
        uint32_t uas = ua, ubs = ub;
        if (sh != 0) {
            uas = geometry_div_shift(geometry_abs(xq), rx2, 15 - e + sh, 32767u);
            ubs = geometry_div_shift(geometry_abs(yq), ry2, 15 - e + sh, 32767u);
        }
        const int32_t ds = int32_t(geometry_isqrt(uas * uas + ubs * ubs));
        if (ds == 0) return -1;
        const int32_t as = xq < 0 ? -int32_t(uas) : int32_t(uas), bs = yq < 0 ? -int32_t(ubs) : int32_t(ubs);
        const int32_t sg = large != sweep ? 1 : -1;
        cxu = sg * (sq * bs / ds);
        cyu = -sg * (sq * as / ds);
        u1x = a - cxu;
        u1y = b - cyu;
        u2x = -a - cxu;
        u2y = -b - cyu;
    } else {
        // too small: scaled up until the chord is a diameter, so the center is
        // the midpoint and the arc is half the ellipse. The direction is
        // (x1p * ry, y1p * rx), taken in steps that keep every product 32-bit.
        // Each factor is brought under 2^15 on its own, so a tiny radius next
        // to a big one keeps its bits.
        int32_t xs = x1p, ys = y1p, rxs = rx, rys = ry;
        int kx = 0, krx = 0, kry = 0;
        while (geometry_abs(xs) >= 32768u || geometry_abs(ys) >= 32768u) {
            xs /= 2;
            ys /= 2;
            ++kx;
        }
        while (rxs >= 32768) {
            rxs /= 2;
            ++krx;
        }
        while (rys >= 32768) {
            rys /= 2;
            ++kry;
        }
        // p = x1p * ry and q = y1p * rx, both at 2^k
        int32_t p = xs * rys, q = ys * rxs;
        int k = kx + (krx > kry ? krx : kry);
        if (krx > kry) {
            p /= int32_t(1) << (krx - kry);
        } else if (kry > krx) {
            q /= int32_t(1) << (kry - krx);
        }
        while (geometry_abs(p) >= 32768u || geometry_abs(q) >= 32768u) {
            p /= 2;
            q /= 2;
            ++k;
        }
        const uint32_t len = geometry_isqrt(uint32_t(p * p + q * q));
        if (len == 0) return -1;
        u1x = p * 32768 / int32_t(len);
        u1y = q * 32768 / int32_t(len);
        u2x = -u1x;
        u2y = -u1y;
        // the scaled radii: |(x1p * ry, y1p * rx)| / ry and / rx
        rxp = int32_t(geometry_div_shift(len, uint32_t(ry), k, uint32_t(geometry_limit)));
        ryp = int32_t(geometry_div_shift(len, uint32_t(rx), k, uint32_t(geometry_limit)));
        if (rxp == 0 || ryp == 0) return -1;
    }
    constexpr int32_t turn = 4 * raster_q90;
    const int32_t t1 = geometry_atan2(u1y, u1x);
    int32_t dt = geometry_atan2(u2y, u2x) - t1;
    if (dt == 0) {
        // the ends are too close to tell apart: nothing, or all the way round
        if (!large) return -1;
        dt = sweep ? turn : -turn;
    }
    if (sweep && dt < 0) dt += turn;
    if (!sweep && dt > 0) dt -= turn;
    // pieces of up to 90 degrees stray at most 2.7e-4 of the radius: past
    // 448 pixels that's more than the 1/8 pixel tolerance, so use 45
    const uint32_t piece = uint32_t((rxp > ryp ? rxp : ryp) > (int32_t(448) << 8) ? raster_q90 / 2 : raster_q90);
    const int k = int((geometry_abs(dt) + piece - 1u) / piece);
    const int32_t step = dt / k;
    // the control arm for a piece: 4/3 tan(step / 4), Q15 (signed with the step)
    int32_t hc, hs;
    geometry_sincos(step / 4, &hc, &hs);
    const int32_t h = hs * 131072 / (3 * hc);
    const int32_t mx = x1 + dx2, my = y1 + dy2;
    auto arm = [](int32_t hh, int32_t v) { return (hh * v + 16384) >> 15; };
    auto map = [&](int32_t ux, int32_t uy, int32_t* o) {
        const int32_t px = geometry_m15(rxp, ux + cxu), py = geometry_m15(ryp, uy + cyu);
        o[0] = mx + geometry_m15(px, cs) - geometry_m15(py, sn);
        o[1] = my + geometry_m15(px, sn) + geometry_m15(py, cs);
    };
    int32_t c0, s0;
    geometry_sincos(t1, &c0, &s0);
    for (int j = 0; j < k; ++j) {
        const int32_t ta = j == k - 1 ? t1 + dt : t1 + step * (j + 1);
        int32_t c1, s1;
        geometry_sincos(ta, &c1, &s1);
        int32_t* o = out_values + 6 * j;
        map(c0 - arm(h, s0), s0 + arm(h, c0), o);
        map(c1 + arm(h, s1), s1 - arm(h, c1), o + 2);
        if (j == k - 1) {
            o[4] = x1;
            o[5] = y1;
        } else {
            map(c1, s1, o + 4);
        }
        c0 = c1;
        s0 = s1;
    }
    return k;
}

#ifndef GFX_NO_FLOATING_POINT
// geometry_arc() in float: the same contract, angles in degrees
inline int geometry_arcr(float x0, float y0, float rx, float ry, float phi, bool large, bool sweep, float x1, float y1, float* out_values) {
    if (x0 == x1 && y0 == y1) return 0;
    rx = fabsf(rx);
    ry = fabsf(ry);
    if (!(rx > 0) || !(ry > 0)) return -1;
    const float pi = 3.14159265358979f, rad = phi * (pi / 180.f);
    const float cs = cosf(rad), sn = sinf(rad);
    const float dx2 = (x0 - x1) * .5f, dy2 = (y0 - y1) * .5f;
    const float x1p = cs * dx2 + sn * dy2, y1p = -sn * dx2 + cs * dy2;
    const float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    float cxp = 0, cyp = 0;
    if (lambda > 1.f) {
        const float s = sqrtf(lambda);
        rx *= s;
        ry *= s;
    } else {
        const float rx2 = rx * rx, ry2 = ry * ry, num = rx2 * ry2 - rx2 * y1p * y1p - ry2 * x1p * x1p, den = rx2 * y1p * y1p + ry2 * x1p * x1p;
        float coef = (den > 0 && num > 0) ? sqrtf(num / den) : 0.f;
        if (large == sweep) coef = -coef;
        cxp = coef * rx * y1p / ry;
        cyp = -coef * ry * x1p / rx;
    }
    const float mx = (x0 + x1) * .5f, my = (y0 + y1) * .5f;
    const float t1 = atan2f((y1p - cyp) / ry, (x1p - cxp) / rx);
    float dt = atan2f((-y1p - cyp) / ry, (-x1p - cxp) / rx) - t1;
    if (sweep && dt < 0) dt += 2 * pi;
    if (!sweep && dt > 0) dt -= 2 * pi;
    if (dt == 0) return -1;
    const float piece = (rx > ry ? rx : ry) > 448.f ? pi / 4 : pi / 2;  // as geometry_arc()
    int k = int(ceilf(fabsf(dt) / piece - 1e-4f));
    if (k < 1) k = 1;
    if (k > 8) k = 8;
    const float step = dt / float(k), h = 4.f / 3.f * tanf(step / 4);
    auto map = [&](float ux, float uy, float* o) {
        const float px = rx * ux + cxp, py = ry * uy + cyp;
        o[0] = mx + cs * px - sn * py;
        o[1] = my + sn * px + cs * py;
    };
    float c0 = cosf(t1), s0 = sinf(t1);
    for (int j = 0; j < k; ++j) {
        const float ta = j == k - 1 ? t1 + dt : t1 + step * float(j + 1);
        const float c1 = cosf(ta), s1 = sinf(ta);
        float* o = out_values + 6 * j;
        map(c0 - h * s0, s0 + h * c0, o);
        map(c1 + h * s1, s1 - h * c1, o + 2);
        if (j == k - 1) {
            o[4] = x1;
            o[5] = y1;
        } else {
            map(c1, s1, o + 4);
        }
        c0 = c1;
        s0 = s1;
    }
    return k;
}
#endif

// ---- coordinate types ----

template <typename Coord>
struct geometry_traits;

constexpr int64_t geometry_work_max(int64_t tmax, int frac) { return frac >= 8 ? (tmax >> (frac - 8)) : (tmax << (8 - frac)); }

// fixed point: values are stored as the type's raw integers, and worked in
// 24.8 (int32_t)
template <typename T, int Frac>
struct geometry_traits<math::fixed<T, Frac>> {
    static_assert(math::helpers::is_signed_v<T>, "a geometry's fixed-point type must be signed");
    using store_type = T;
    using work_type = int32_t;
    // the largest |value| the storage holds, in 24.8
    static constexpr int32_t limit = int32_t(geometry_work_max((int64_t(1) << (sizeof(T) * 8 - 1)) - 1, Frac) < geometry_limit
                                                 ? geometry_work_max((int64_t(1) << (sizeof(T) * 8 - 1)) - 1, Frac)
                                                 : geometry_limit);
    static GFX_FORCE_INLINE int32_t clamp(int32_t w) { return geometry_clamp(w, limit); }
    // a clamped 24.8 value as stored
    static GFX_FORCE_INLINE T store(int32_t w) {
        if constexpr (Frac == 8) {
            return T(w);
        } else if constexpr (Frac < 8) {
            return T((w + (int32_t(1) << (7 - Frac))) >> (8 - Frac));
        } else {
            return T(w * (int32_t(1) << (Frac - 8)));
        }
    }
    // a stored value in 24.8
    static GFX_FORCE_INLINE int32_t raster(T s) {
        if constexpr (Frac == 8) {
            return int32_t(s);
        } else if constexpr (Frac < 8) {
            return int32_t(s) * (int32_t(1) << (8 - Frac));
        } else {
            return (int32_t(s) + (int32_t(1) << (Frac - 9))) >> (Frac - 8);
        }
    }
    static GFX_FORCE_INLINE int32_t to_raster(int32_t w) { return w; }
    static GFX_FORCE_INLINE int32_t twice(int32_t a, int32_t b) { return clamp(2 * a - b); }  // a reflected: 2a - b
    // an argument: an integer, any gfx::math::fixed, or a float, as 24.8
    struct value final {
        int32_t w;
        template <typename I, enable_if_t<geometry_is_int_v<I>, int> = 0>
        constexpr value(I i) : w(0) {
            if constexpr (I(-1) < I(0)) {
                w = i > I(32767) ? geometry_limit : (i < I(-32767) ? -geometry_limit : int32_t(i) * raster_one);
            } else {
                w = i > I(32767) ? geometry_limit : int32_t(i) * raster_one;
            }
        }
        template <typename T2, int F2>
        constexpr value(math::fixed<T2, F2> f) : w(0) {
            const T2 r = f.raw;
            if constexpr (F2 >= 8) {
                const T2 v = T2(r >> (F2 - 8));
                if constexpr (T2(-1) < T2(0)) {
                    w = v > T2(geometry_limit) ? geometry_limit : (v < T2(-geometry_limit) ? -geometry_limit : int32_t(v));
                } else {
                    w = v > T2(geometry_limit) ? geometry_limit : int32_t(v);
                }
            } else {
                constexpr int32_t lim = geometry_limit >> (8 - F2);
                if constexpr (T2(-1) < T2(0)) {
                    w = r > lim ? geometry_limit : (r < -lim ? -geometry_limit : int32_t(r) * (int32_t(1) << (8 - F2)));
                } else {
                    w = r > T2(lim) ? geometry_limit : int32_t(r) * (int32_t(1) << (8 - F2));
                }
            }
        }
#ifndef GFX_NO_FLOATING_POINT
        value(float f) : w(from_float(f)) {}
        value(double d) : w(from_float(float(d))) {}

       private:
        static int32_t from_float(float f) {
            f *= float(raster_one);
            if (!(f == f)) return 0;  // NaN
            if (f >= float(geometry_limit)) return geometry_limit;
            if (f <= -float(geometry_limit)) return -geometry_limit;
            return int32_t(f < 0 ? f - .5f : f + .5f);
        }
#endif
    };
    // an angle argument (degrees) in Q16 degrees, within one turn
    static int32_t angle_q16(int32_t w) { return (w % (360 * raster_one)) * raster_one; }
    static int arc(int32_t x0, int32_t y0, int32_t rx, int32_t ry, int32_t angle, bool large, bool sweep, int32_t x1, int32_t y1, int32_t* out_values) {
        return geometry_arc(x0, y0, rx, ry, angle_q16(angle), large, sweep, x1, y1, out_values);
    }
};

#ifndef GFX_NO_FLOATING_POINT
// float: values are stored and worked as floats, and drawn in 24.8
template <>
struct geometry_traits<float> {
    using store_type = float;
    using work_type = float;
    static constexpr float limit = float(geometry_limit) / float(raster_one);
    static GFX_FORCE_INLINE float clamp(float w) {
        if (!(w == w)) return 0;  // NaN
        return w > limit ? limit : (w < -limit ? -limit : w);
    }
    static GFX_FORCE_INLINE float store(float w) { return w; }
    static GFX_FORCE_INLINE int32_t raster(float s) {
        const float f = s * float(raster_one);
        return int32_t(f < 0 ? f - .5f : f + .5f);
    }
    static GFX_FORCE_INLINE int32_t to_raster(float w) { return raster(clamp(w)); }
    static GFX_FORCE_INLINE float twice(float a, float b) { return clamp(2 * a - b); }
    // an argument: an integer, a float or any gfx::math::fixed
    struct value final {
        float w;
        template <typename I, enable_if_t<geometry_is_int_v<I>, int> = 0>
        constexpr value(I i) : w(float(i)) {}
        template <typename T2, int F2>
        constexpr value(math::fixed<T2, F2> f) : w(f.to_float()) {}
        constexpr value(float f) : w(f) {}
        constexpr value(double d) : w(float(d)) {}
    };
    static int arc(float x0, float y0, float rx, float ry, float angle, bool large, bool sweep, float x1, float y1, float* out_values) {
        return geometry_arcr(x0, y0, rx, ry, angle, large, sweep, x1, y1, out_values);
    }
};
#endif
}  // namespace helpers

/// @brief A geometry as an edge source: a view of a basic_geometry's commands, for
/// draw::rasterize(), clip_to() and transform(). Cheap to copy;
/// the geometry must outlive it and not change while it is in use. Get one
/// with basic_geometry::view(). (The draws take a geometry directly and make
/// the view themselves.)
template <typename Coord>
class basic_geometry_view final {
    using traits_type = helpers::geometry_traits<Coord>;
    using store_type = typename traits_type::store_type;
    const store_type* m_data;
    size_t m_count;
    srect16 m_bounds;
    bool m_empty;
    int32_t m_rx1, m_ry1, m_rx2, m_ry2;  // every point's extent, 24.8 (strokes)
    bool m_any;
    int32_t m_tolerance;  // 24.8
    uint32_t m_scale;     // 16.16, at least 1

    static GFX_FORCE_INLINE int32_t r(store_type s) { return traits_type::raster(s); }
    static int corner_steps(int32_t rx, int32_t ry, uint32_t scale) {
        const int32_t rr = (rx > ry ? rx : ry) >> helpers::raster_shift;
        return helpers::raster_quarter_steps(helpers::raster_scaled_radius(rr, scale));
    }
    // a sink wrapper that tracks the current point and drops empty lines
    template <typename Sink>
    struct pen final {
        Sink& sink;
        int32_t x, y;
        int32_t top, bottom;  // the sink's band, 24.8 (everything when it has none)
        // true if nothing between y0 and y1 reaches the band
        GFX_FORCE_INLINE bool outside(int32_t y0, int32_t y1) const { return (y0 <= top && y1 <= top) || (y0 >= bottom && y1 >= bottom); }
        GFX_FORCE_INLINE bool to(int32_t nx, int32_t ny) {
            const bool ok = (nx == x && ny == y) ? true : sink.line(x, y, nx, ny);
            x = nx;
            y = ny;
            return ok;
        }
        // a curve wholly outside the band: a fill needs nothing of it
        GFX_FORCE_INLINE bool skip(int32_t nx, int32_t ny) {
            x = nx;
            y = ny;
            return true;
        }
    };
    // a contour pen's wrapper for the curve flatteners (strokes): points go to
    // pen.to(), the first of each command as a corner, the rest as smooth
    // points inside a curve; a curve outside the band becomes its chord
    template <typename Pen>
    struct stroke_pen final {
        const Pen& pen;
        int32_t x, y;
        int32_t top, bottom;
        bool smooth;
        GFX_FORCE_INLINE bool outside(int32_t y0, int32_t y1) const { return (y0 <= top && y1 <= top) || (y0 >= bottom && y1 >= bottom); }
        GFX_FORCE_INLINE bool to(int32_t nx, int32_t ny) {
            if (nx == x && ny == y) return true;
            x = nx;
            y = ny;
            const bool s = smooth;
            smooth = true;
            return pen.to(nx, ny, s);
        }
        GFX_FORCE_INLINE bool skip(int32_t nx, int32_t ny) {
            smooth = false;
            return to(nx, ny);
        }
    };
    template <typename P>
    bool quad(P& p, int32_t x1, int32_t y1, int32_t x2, int32_t y2) const {
        return helpers::curve_quad(p, x1, y1, x2, y2, m_tolerance, m_scale);
    }
    template <typename P>
    bool cubic(P& p, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3) const {
        return helpers::curve_cubic(p, x1, y1, x2, y2, x3, y3, m_tolerance, m_scale);
    }

   public:
    /// @brief A view of nothing.
    basic_geometry_view()
        : m_data(nullptr), m_count(0), m_bounds(0, 0, 0, 0), m_empty(true), m_rx1(0), m_ry1(0), m_rx2(0), m_ry2(0), m_any(false), m_tolerance(32), m_scale(65536) {}
    /// @brief A view over a geometry's commands (see basic_geometry::view()).
    /// @param data the data
    /// @param count the number of elements
    /// @param bounds the bounding rectangle
    /// @param empty what an empty value gives
    /// @param tolerance the flattening tolerance, in pixels
    basic_geometry_view(const store_type* data, size_t count, const srect16& bounds, bool empty, int32_t tolerance)
        : m_data(data),
          m_count(count),
          m_bounds(bounds),
          m_empty(empty),
          m_rx1(int32_t(bounds.x1) * helpers::raster_one),
          m_ry1(int32_t(bounds.y1) * helpers::raster_one),
          m_rx2((int32_t(bounds.x2) + 1) * helpers::raster_one),
          m_ry2((int32_t(bounds.y2) + 1) * helpers::raster_one),
          m_any(!empty),
          m_tolerance(tolerance < 1 ? 1 : tolerance),
          m_scale(65536) {}
    /// @brief A view over a geometry's commands with the extent of its points (24.8),
    /// which strokes use: a straight line has no area, but its stroke does.
    /// @param data the data
    /// @param count the number of elements
    /// @param bounds the bounding rectangle
    /// @param empty what an empty value gives
    /// @param tolerance the flattening tolerance, in pixels
    /// @param x1 the first x coordinate
    /// @param y1 the first y coordinate
    /// @param x2 the second x coordinate
    /// @param y2 the second y coordinate
    /// @param any the any
    basic_geometry_view(const store_type* data, size_t count, const srect16& bounds, bool empty, int32_t tolerance, int32_t x1, int32_t y1, int32_t x2,
                        int32_t y2, bool any)
        : m_data(data),
          m_count(count),
          m_bounds(bounds),
          m_empty(empty),
          m_rx1(x1),
          m_ry1(y1),
          m_rx2(x2),
          m_ry2(y2),
          m_any(any),
          m_tolerance(tolerance < 1 ? 1 : tolerance),
          m_scale(65536) {}
    /// @brief The extent of every point (curve controls and shapes' boxes included),
    /// 24.8; false when nothing is recorded. Strokes grow it by their width.
    /// @param out_x1 receives the first x coordinate
    /// @param out_y1 receives the first y coordinate
    /// @param out_x2 receives the second x coordinate
    /// @param out_y2 receives the second y coordinate
    /// @return false when the geometry is empty
    bool raw_bounds(int32_t* out_x1, int32_t* out_y1, int32_t* out_x2, int32_t* out_y2) const {
        *out_x1 = m_rx1;
        *out_y1 = m_ry1;
        *out_x2 = m_rx2;
        *out_y2 = m_ry2;
        return m_any;
    }
    /// @brief The pixels the shape can touch; false when it has no area.
    /// @param out_bounds receives the result
    /// @return false when the shape has no area
    bool bounds(srect16* out_bounds) const {
        *out_bounds = m_bounds;
        return !m_empty;
    }
    /// @brief Cuts curves finer for a transform that stretches the shape by up to
    /// scale (16.16), so they stay within the tolerance after it.
    /// @param scale how far the transform stretches the shape, 16.16 (65536: not at all)
    void scale_steps(uint32_t scale) { m_scale = scale > 65536u ? scale : 65536u; }
    /// @brief Changes how far a curve's lines may stray from it, for this view alone: a
    /// transform that shrinks the shape can do with fewer.
    /// @param value the tolerance, 24.8
    void tolerance_raw(int32_t value) { m_tolerance = value < 1 ? 1 : value; }
    /// @brief An upper bound on the cells the edges touch: each line's Manhattan
    /// length, and each curve's control polygon's, plus 2 per edge.
    /// @return an upper bound on the cells the edges touch: each line's Manhattan length, and each curve's control polygon's, plus 2 per edge
    uint32_t cells_estimate() const {
        uint32_t est = 0;
        const store_type* p = m_data;
        const store_type* const end = m_data + m_count;
        int32_t cx = 0, cy = 0, sx = 0, sy = 0;
        bool open = false;
        auto add = [&est](uint32_t v) { est = est > 0xFFFFFFFFu - v ? 0xFFFFFFFFu : est + v; };
        while (p < end) {
            switch (int(p[0])) {
                case helpers::geometry_move:
                    if (open) add(helpers::geometry_cells(cx, cy, sx, sy));
                    cx = sx = r(p[1]);
                    cy = sy = r(p[2]);
                    open = true;
                    p += 3;
                    break;
                case helpers::geometry_line:
                    add(helpers::geometry_cells(cx, cy, r(p[1]), r(p[2])));
                    cx = r(p[1]);
                    cy = r(p[2]);
                    p += 3;
                    break;
                case helpers::geometry_quad: {
                    const int32_t x1 = r(p[1]), y1 = r(p[2]), x2 = r(p[3]), y2 = r(p[4]);
                    const int n = helpers::geometry_steps(helpers::geometry_dd(cx, x1, x2) + helpers::geometry_dd(cy, y1, y2), 1u, m_tolerance, m_scale);
                    add(helpers::geometry_cells(cx, cy, x1, y1) + helpers::geometry_cells(x1, y1, x2, y2) + 2u * uint32_t(n));
                    cx = x2;
                    cy = y2;
                    p += 5;
                    break;
                }
                case helpers::geometry_cubic: {
                    const int32_t x1 = r(p[1]), y1 = r(p[2]), x2 = r(p[3]), y2 = r(p[4]), x3 = r(p[5]), y3 = r(p[6]);
                    const uint32_t d1 = helpers::geometry_dd(cx, x1, x2) + helpers::geometry_dd(cy, y1, y2);
                    const uint32_t d2 = helpers::geometry_dd(x1, x2, x3) + helpers::geometry_dd(y1, y2, y3);
                    const int n = helpers::geometry_steps(d1 > d2 ? d1 : d2, 3u, m_tolerance, m_scale);
                    add(helpers::geometry_cells(cx, cy, x1, y1) + helpers::geometry_cells(x1, y1, x2, y2) + helpers::geometry_cells(x2, y2, x3, y3) +
                        2u * uint32_t(n));
                    cx = x3;
                    cy = y3;
                    p += 7;
                    break;
                }
                case helpers::geometry_close:
                    if (open) add(helpers::geometry_cells(cx, cy, sx, sy));
                    cx = sx;
                    cy = sy;
                    open = false;
                    p += 1;
                    break;
                case helpers::geometry_ellipse: {
                    if (open) add(helpers::geometry_cells(cx, cy, sx, sy));
                    open = false;
                    const int32_t rx = r(p[3]), ry = r(p[4]);
                    add(((uint32_t(rx) + uint32_t(ry)) * 4u >> helpers::raster_shift) + 8u * uint32_t(corner_steps(rx, ry, m_scale)) + 4u);
                    p += 5;
                    break;
                }
                default: {  // rounded rectangle
                    if (open) add(helpers::geometry_cells(cx, cy, sx, sy));
                    open = false;
                    const int32_t w = r(p[3]) - r(p[1]), h = r(p[4]) - r(p[2]);
                    add(((uint32_t(w) + uint32_t(h)) * 2u >> helpers::raster_shift) + 8u * uint32_t(corner_steps(r(p[5]), r(p[6]), m_scale)) + 12u);
                    p += 7;
                    break;
                }
            }
        }
        if (open) add(helpers::geometry_cells(cx, cy, sx, sy));
        return est;
    }
    /// @brief Walks the subpaths for a stroke (see gfx_draw_stroke.hpp): pen.begin(x,
    /// y), pen.to(x, y, smooth) for each point (smooth inside a curve), and
    /// pen.end(closed) for each subpath; ellipses and rounded rectangles go to
    /// pen.ellipse(cx, cy, rx, ry) and pen.rrect(x1, y1, x2, y2, rx, ry). A
    /// curve whose controls lie wholly above top or below bottom (24.8) is
    /// passed as its chord. Stops when a pen call returns false.
    /// @param pen receives the contours
    /// @param top the band's first row (24.8): contours wholly outside the band may be skipped
    /// @param bottom the band's last row (24.8)
    template <typename Pen>
    void contours(const Pen& pen, int32_t top, int32_t bottom) const {
        const store_type* p = m_data;
        const store_type* const end = m_data + m_count;
        stroke_pen<Pen> pn{pen, 0, 0, top, bottom, false};
        bool open = false;
        while (p < end) {
            switch (int(p[0])) {
                case helpers::geometry_move:
                    if (open && !pen.end(false)) return;
                    pn.x = r(p[1]);
                    pn.y = r(p[2]);
                    if (!pen.begin(pn.x, pn.y)) return;
                    open = true;
                    p += 3;
                    break;
                case helpers::geometry_line:
                    pn.smooth = false;
                    if (!pn.to(r(p[1]), r(p[2]))) return;
                    p += 3;
                    break;
                case helpers::geometry_quad:
                    pn.smooth = false;
                    if (!quad(pn, r(p[1]), r(p[2]), r(p[3]), r(p[4]))) return;
                    p += 5;
                    break;
                case helpers::geometry_cubic:
                    pn.smooth = false;
                    if (!cubic(pn, r(p[1]), r(p[2]), r(p[3]), r(p[4]), r(p[5]), r(p[6]))) return;
                    p += 7;
                    break;
                case helpers::geometry_close:
                    if (open && !pen.end(true)) return;
                    open = false;
                    p += 1;
                    break;
                case helpers::geometry_ellipse: {
                    if (open && !pen.end(false)) return;
                    open = false;
                    const int32_t cx = r(p[1]), cy = r(p[2]), rx = r(p[3]), ry = r(p[4]);
                    if (!pn.outside(cy - ry, cy + ry) && !pen.ellipse(cx, cy, rx, ry)) return;
                    p += 5;
                    break;
                }
                default: {  // rounded rectangle
                    if (open && !pen.end(false)) return;
                    open = false;
                    const int32_t x1 = r(p[1]), y1 = r(p[2]), x2 = r(p[3]), y2 = r(p[4]);
                    int32_t rx = r(p[5]), ry = r(p[6]);
                    if (rx > (x2 - x1) / 2) rx = (x2 - x1) / 2;
                    if (ry > (y2 - y1) / 2) ry = (y2 - y1) / 2;
                    if (rx <= 0 || ry <= 0) rx = ry = 0;
                    if (!pn.outside(y1, y2) && !pen.rrect(x1, y1, x2, y2, rx, ry)) return;
                    p += 7;
                    break;
                }
            }
        }
        if (open) (void)pen.end(false);
    }
    /// @brief Calls sink.line(x0, y0, x1, y1) (24.8) for each edge, in order. Open
    /// subpaths are closed with a straight edge, as a fill closes them.
    /// @param sink receives the edges
    template <typename Sink>
    void edges(Sink& sink) const {
        const store_type* p = m_data;
        const store_type* const end = m_data + m_count;
        pen<Sink> pn{sink, 0, 0, -0x7FFFFFFF, 0x7FFFFFFF};
        if constexpr (helpers::has_band_v<Sink>) sink.band(&pn.top, &pn.bottom);
        int32_t sx = 0, sy = 0;
        bool open = false;
        while (p < end) {
            switch (int(p[0])) {
                case helpers::geometry_move:
                    if (open && !pn.to(sx, sy)) return;
                    pn.x = sx = r(p[1]);
                    pn.y = sy = r(p[2]);
                    open = true;
                    p += 3;
                    break;
                case helpers::geometry_line:
                    if (!pn.to(r(p[1]), r(p[2]))) return;
                    p += 3;
                    break;
                case helpers::geometry_quad:
                    if (!quad(pn, r(p[1]), r(p[2]), r(p[3]), r(p[4]))) return;
                    p += 5;
                    break;
                case helpers::geometry_cubic:
                    if (!cubic(pn, r(p[1]), r(p[2]), r(p[3]), r(p[4]), r(p[5]), r(p[6]))) return;
                    p += 7;
                    break;
                case helpers::geometry_close:
                    if (open && !pn.to(sx, sy)) return;
                    open = false;
                    p += 1;
                    break;
                case helpers::geometry_ellipse: {
                    if (open && !pn.to(sx, sy)) return;
                    open = false;
                    const int32_t cx = r(p[1]), cy = r(p[2]), rx = r(p[3]), ry = r(p[4]);
                    if (!pn.outside(cy - ry, cy + ry) && !helpers::raster_emit_ellipse(sink, cx, cy, rx, ry, corner_steps(rx, ry, m_scale))) return;
                    p += 5;
                    break;
                }
                default: {  // rounded rectangle
                    if (open && !pn.to(sx, sy)) return;
                    open = false;
                    const int32_t x1 = r(p[1]), y1 = r(p[2]), x2 = r(p[3]), y2 = r(p[4]);
                    int32_t rx = r(p[5]), ry = r(p[6]);
                    // the stored radii may round past half the size
                    if (rx > (x2 - x1) / 2) rx = (x2 - x1) / 2;
                    if (ry > (y2 - y1) / 2) ry = (y2 - y1) / 2;
                    if (rx <= 0 || ry <= 0) rx = ry = 0;
                    if (!pn.outside(y1, y2) && !helpers::raster_emit_rounded_rectangle(sink, x1, y1, x2, y2, rx, ry, corner_steps(rx, ry, m_scale))) return;
                    p += 7;
                    break;
                }
            }
        }
        if (open) (void)pn.to(sx, sy);
    }
};

/// @brief A shape recorded as drawing commands, and an edge source for the
/// anti-aliased draws (see the file comment). Use geometry, geometry16 or
/// geometryr.
///
/// Path commands take an absolute flag last (default true); false makes
/// every point of the command relative to the current point, as SVG's
/// lowercase commands are. Basic shapes are always absolute and stand
/// alone: each ends the open subpath, and doesn't move the current point.
///
/// A geometry is not copyable; it can be moved.
/// @tparam Coord a signed gfx::math::fixed type, or float
template <typename Coord>
class basic_geometry final {
    using traits_type = helpers::geometry_traits<Coord>;
    using work_type = typename traits_type::work_type;

   public:
    /// @brief The coordinate type: a gfx::math::fixed type, or float.
    using coord_type = Coord;
    /// @brief What each stored value is.
    using store_type = typename traits_type::store_type;
    /// @brief What coordinates are passed as: an integer, a float or any
    /// gfx::math::fixed converts to it.
    using value_type = typename traits_type::value;
    /// @brief A point, for the commands that take one instead of x and y. It converts from
    /// a point of any coordinate type.
    struct point_type final {
        /// @brief The x coordinate.
        value_type x;
        /// @brief The y coordinate.
        value_type y;
        /// @brief A point from its coordinates.
        /// @param x_ the x coordinate
        /// @param y_ the y coordinate
        constexpr point_type(value_type x_, value_type y_) : x(x_), y(y_) {}
        /// @brief A point of any coordinate type.
        /// @param point the point
        template <typename T>
        constexpr point_type(const pointx<T>& point) : x(point.x), y(point.y) {}
    };
    /// @brief A rectangle whose corners are two points, for line(). It converts from a rectangle
    /// of any coordinate type.
    struct rect_type final {
        /// @brief The first x coordinate.
        value_type x1;
        /// @brief The first y coordinate.
        value_type y1;
        /// @brief The second x coordinate.
        value_type x2;
        /// @brief The second y coordinate.
        value_type y2;
        /// @brief A rectangle from its corners.
        /// @param x1_ the first x coordinate
        /// @param y1_ the first y coordinate
        /// @param x2_ the second x coordinate
        /// @param y2_ the second y coordinate
        constexpr rect_type(value_type x1_, value_type y1_, value_type x2_, value_type y2_) : x1(x1_), y1(y1_), x2(x2_), y2(y2_) {}
        /// @brief A rectangle of any coordinate type.
        /// @param rect the rectangle
        template <typename T>
        constexpr rect_type(const rectx<T>& rect) : x1(rect.x1), y1(rect.y1), x2(rect.x2), y2(rect.y2) {}
    };
    /// @brief The geometry as an edge source.
    using view_type = basic_geometry_view<Coord>;

   private:
    static constexpr size_t npos = ~size_t(0);
    allocator* m_alloc;
    store_type* m_first;  // the caller's buffer, if any (never freed)
    size_t m_first_cap;
    store_type* m_data;
    size_t m_cap, m_count, m_max;  // in store_type values (m_max 0: no limit)
    work_type m_cx, m_cy, m_sx, m_sy, m_kx, m_ky;  // current point, subpath start, last control
    uint8_t m_last;                           // the last command, for the smooth forms
    bool m_open;                              // a subpath is open
    size_t m_move_at;                         // where a trailing move starts, or npos
    int32_t m_x1, m_y1, m_x2, m_y2;           // bounds, 24.8
    bool m_any;
    int32_t m_tolerance;  // 24.8

    enum : uint8_t { last_none = 0, last_quad, last_cubic };

    static store_type* aligned(void* p, size_t* bytes) {
        if (p == nullptr) {
            *bytes = 0;
            return nullptr;
        }
        const uintptr_t a = math::align_up(uintptr_t(p), alignof(store_type));
        const size_t pad = size_t(a - uintptr_t(p));
        *bytes = (a == 0 || pad > *bytes) ? 0 : *bytes - pad;
        return *bytes ? (store_type*)a : nullptr;
    }
    bool owns() const { return m_data != nullptr && m_data != m_first; }
    void init_state() {
        m_count = 0;
        m_cx = m_cy = m_sx = m_sy = m_kx = m_ky = work_type(0);
        m_last = last_none;
        m_open = false;
        m_move_at = npos;
        m_x1 = m_y1 = m_x2 = m_y2 = 0;
        m_any = false;
    }
    // room for extra more values
    bool reserve(size_t extra) {
        const size_t need = m_count + extra;
        if (need <= m_cap) return true;
        if (m_alloc == nullptr) return false;
        if (m_max != 0 && need > m_max) return false;
        size_t cap = m_cap * 2;
        if (cap < 32) cap = 32;
        if (cap < need) cap = need;
        if (m_max != 0 && cap > m_max) cap = m_max;
        store_type* nd;
        if (owns()) {
            nd = (store_type*)reallocate_or_copy(*m_alloc, m_data, m_cap * sizeof(store_type), cap * sizeof(store_type), alignof(store_type));
        } else {
            nd = (store_type*)m_alloc->allocate(m_alloc->state, cap * sizeof(store_type), alignof(store_type));
            if (nd != nullptr && m_count != 0) memcpy(nd, m_data, m_count * sizeof(store_type));
        }
        if (nd == nullptr) return false;
        m_data = nd;
        m_cap = cap;
        return true;
    }
    void grow_bounds(int32_t x, int32_t y) {
        if (!m_any) {
            m_x1 = m_x2 = x;
            m_y1 = m_y2 = y;
            m_any = true;
            return;
        }
        if (x < m_x1) m_x1 = x;
        if (x > m_x2) m_x2 = x;
        if (y < m_y1) m_y1 = y;
        if (y > m_y2) m_y2 = y;
    }
    // appends a value (already clamped); returns it as stored, worked back
    work_type put(work_type w) {
        const store_type s = traits_type::store(w);
        m_data[m_count++] = s;
        if constexpr (helpers::is_same_v<work_type, int32_t>) {
            return traits_type::raster(s);
        } else {
            return w;
        }
    }
    void put_tag(uint8_t tag) { m_data[m_count++] = store_type(tag); }
    // appends a point; returns it as stored
    void put_point(work_type* x, work_type* y) {
        *x = put(traits_type::clamp(*x));
        *y = put(traits_type::clamp(*y));
        grow_bounds(traits_type::to_raster(*x), traits_type::to_raster(*y));
    }
    // starts a segment of n values: an implicit move to the current point
    // first when no subpath is open. Reserves everything up front.
    bool begin(size_t n) {
        if (m_open) {
            if (!reserve(1 + n)) return false;
        } else {
            if (!reserve(4 + n)) return false;
            m_move_at = m_count;
            put_tag(helpers::geometry_move);
            work_type x = m_cx, y = m_cy;
            put_point(&x, &y);
            m_sx = m_cx = x;
            m_sy = m_cy = y;
            m_open = true;
        }
        m_move_at = npos;
        return true;
    }
    work_type ax(const value_type& v, bool absolute) const { return absolute ? v.w : m_cx + v.w; }
    work_type ay(const value_type& v, bool absolute) const { return absolute ? v.w : m_cy + v.w; }
    void end_shape() {
        m_open = false;
        m_move_at = npos;
        m_last = last_none;
    }
    gfx_result line_abs(work_type x, work_type y) {
        if (!begin(2)) return gfx_result::out_of_memory;
        put_tag(helpers::geometry_line);
        put_point(&x, &y);
        m_cx = x;
        m_cy = y;
        m_last = last_none;
        return gfx_result::success;
    }
    gfx_result quad_abs(work_type x1, work_type y1, work_type x, work_type y) {
        if (!begin(4)) return gfx_result::out_of_memory;
        put_tag(helpers::geometry_quad);
        put_point(&x1, &y1);
        put_point(&x, &y);
        m_kx = x1;
        m_ky = y1;
        m_cx = x;
        m_cy = y;
        m_last = last_quad;
        return gfx_result::success;
    }
    gfx_result cubic_abs(work_type x1, work_type y1, work_type x2, work_type y2, work_type x, work_type y) {
        if (!begin(6)) return gfx_result::out_of_memory;
        put_tag(helpers::geometry_cubic);
        put_point(&x1, &y1);
        put_point(&x2, &y2);
        put_point(&x, &y);
        m_kx = x2;
        m_ky = y2;
        m_cx = x;
        m_cy = y;
        m_last = last_cubic;
        return gfx_result::success;
    }
    template <typename Path>
    gfx_result points(const Path& path, bool close_it) {
        const size_t n = path.size();
        if (n == 0) return gfx_result::success;
        if (!reserve(3 * n + 1)) return gfx_result::out_of_memory;
        gfx_result r = move_to(path[0].x, path[0].y);
        for (size_t i = 1; i < n && r == gfx_result::success; ++i) r = line_to(path[i].x, path[i].y);
        if (r == gfx_result::success && close_it) r = close();
        end_shape();
        return r;
    }

   public:
    /// @brief A geometry with no memory: every command fails with out_of_memory.
    basic_geometry() : m_alloc(nullptr), m_first(nullptr), m_first_cap(0), m_data(nullptr), m_cap(0), m_max(0), m_tolerance(32) { init_state(); }
    /// @brief A geometry over a fixed buffer. It never grows.
    /// @param buffer the memory (any alignment)
    /// @param size its size in bytes
    basic_geometry(void* buffer, size_t size) : m_alloc(nullptr), m_first(nullptr), m_first_cap(0), m_data(nullptr), m_cap(0), m_max(0), m_tolerance(32) {
        m_first = aligned(buffer, &size);
        m_first_cap = size / sizeof(store_type);
        m_data = m_first;
        m_cap = m_first_cap;
        init_state();
    }
    /// @brief A geometry that takes its memory from an allocator, which must outlive
    /// it. It grows as commands are added, up to max_size.
    /// @param alloc the allocator
    /// @param max_size the most bytes it may take (0: no limit)
    explicit basic_geometry(allocator& alloc, size_t max_size = 0)
        : m_alloc(&alloc), m_first(nullptr), m_first_cap(0), m_data(nullptr), m_cap(0), m_max(max_size / sizeof(store_type)), m_tolerance(32) {
        init_state();
    }
    /// @brief A geometry that uses a caller buffer first, and an allocator when the
    /// buffer is full.
    /// @param buffer the first memory to use (never freed by the geometry)
    /// @param size its size in bytes
    /// @param alloc the allocator for more
    /// @param max_size the most bytes it may take in all (0: no limit)
    basic_geometry(void* buffer, size_t size, allocator& alloc, size_t max_size = 0)
        : m_alloc(&alloc), m_first(nullptr), m_first_cap(0), m_data(nullptr), m_cap(0), m_max(max_size / sizeof(store_type)), m_tolerance(32) {
        m_first = aligned(buffer, &size);
        m_first_cap = size / sizeof(store_type);
        m_data = m_first;
        m_cap = m_first_cap;
        init_state();
    }
    /// @brief Not copyable.
    basic_geometry(const basic_geometry&) = delete;
    /// @brief Not copyable.
    /// @return *this
    basic_geometry& operator=(const basic_geometry&) = delete;
    /// @brief Takes over another geometry's commands and memory.
    /// @param rhs the other operand
    basic_geometry(basic_geometry&& rhs) noexcept { take(rhs); }
    /// @brief Takes over another geometry's commands and memory, freeing this one's.
    /// @param rhs the other operand
    /// @return *this
    basic_geometry& operator=(basic_geometry&& rhs) noexcept {
        if (this != &rhs) {
            clear(true);
            take(rhs);
        }
        return *this;
    }
    /// @brief Returns any memory taken from the allocator.
    ~basic_geometry() { clear(true); }

    /// @brief Removes every command. The memory is kept, for the next ones, unless you say.
    /// @param release true to give back the memory taken from the allocator too
    void clear(bool release = false) {
        if (release) {
            if (owns()) m_alloc->deallocate(m_alloc->state, m_data, m_cap * sizeof(store_type));
            m_data = m_first;
            m_cap = m_first ? m_first_cap : 0;
        }
        init_state();
    }
    /// @brief True when nothing has been recorded.
    /// @return true when nothing has been recorded
    bool empty() const { return m_count == 0; }
    /// @brief The bytes the commands take.
    /// @return the bytes the commands take
    size_t size() const { return m_count * sizeof(store_type); }
    /// @brief The bytes available without growing.
    /// @return the bytes available without growing
    size_t capacity() const { return m_cap * sizeof(store_type); }

    /// @brief How far, in pixels, a curve's lines may stray from the curve (default
    /// 1/8). Smaller is smoother and costs more edges.
    /// @param pixels the tolerance, in pixels
    /// @return gfx_result::success, or an error
    gfx_result tolerance(value_type pixels) {
        const int32_t t = traits_type::to_raster(pixels.w);
        if (t < 1) return gfx_result::invalid_argument;
        m_tolerance = t;
        return gfx_result::success;
    }
    /// @brief The tolerance, in 24.8 (256 is one pixel).
    /// @return the tolerance, in 24.8 (256 is one pixel)
    int32_t tolerance_raw() const { return m_tolerance; }

    /// @brief Starts a subpath at (x, y) (SVG M/m). A move right after another
    /// replaces it.
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result move_to(value_type x, value_type y, bool absolute = true) {
        work_type px = ax(x, absolute), py = ay(y, absolute);
        if (m_move_at != npos && m_move_at + 3 == m_count) {
            m_count = m_move_at;
        } else if (!reserve(3)) {
            return gfx_result::out_of_memory;
        }
        m_move_at = m_count;
        put_tag(helpers::geometry_move);
        put_point(&px, &py);
        m_sx = m_cx = px;
        m_sy = m_cy = py;
        m_open = true;
        m_last = last_none;
        return gfx_result::success;
    }
    /// @brief A line to (x, y) (SVG L/l).
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result line_to(value_type x, value_type y, bool absolute = true) { return line_abs(ax(x, absolute), ay(y, absolute)); }
    /// @brief move_to() with a point.
    /// @param to the new current point
    /// @param absolute true for absolute coordinates, false for relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result move_to(const point_type& to, bool absolute = true) { return move_to(to.x, to.y, absolute); }
    /// @brief line_to() with a point.
    /// @param to the line's end
    /// @param absolute true for absolute coordinates, false for relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result line_to(const point_type& to, bool absolute = true) { return line_to(to.x, to.y, absolute); }
    /// @brief A horizontal line to x (SVG H/h).
    /// @param x the x coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result horizontal_line_to(value_type x, bool absolute = true) { return line_abs(ax(x, absolute), m_cy); }
    /// @brief A vertical line to y (SVG V/v).
    /// @param y the y coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result vertical_line_to(value_type y, bool absolute = true) { return line_abs(m_cx, ay(y, absolute)); }
    /// @brief A quadratic Bézier through control (x1, y1) to (x, y) (SVG Q/q).
    /// @param x1 the first x coordinate
    /// @param y1 the first y coordinate
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result quad_to(value_type x1, value_type y1, value_type x, value_type y, bool absolute = true) {
        return quad_abs(ax(x1, absolute), ay(y1, absolute), ax(x, absolute), ay(y, absolute));
    }
    /// @brief A quadratic Bézier to (x, y) whose control is the last one reflected
    /// through the current point, or the current point when the last command
    /// wasn't a quadratic (SVG T/t).
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result smooth_quad_to(value_type x, value_type y, bool absolute = true) {
        const bool refl = m_last == last_quad;
        return quad_abs(refl ? traits_type::twice(m_cx, m_kx) : m_cx, refl ? traits_type::twice(m_cy, m_ky) : m_cy, ax(x, absolute), ay(y, absolute));
    }
    /// @brief A cubic Bézier through controls (x1, y1) and (x2, y2) to (x, y) (SVG C/c).
    /// @param x1 the first x coordinate
    /// @param y1 the first y coordinate
    /// @param x2 the second x coordinate
    /// @param y2 the second y coordinate
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result cubic_to(value_type x1, value_type y1, value_type x2, value_type y2, value_type x, value_type y, bool absolute = true) {
        return cubic_abs(ax(x1, absolute), ay(y1, absolute), ax(x2, absolute), ay(y2, absolute), ax(x, absolute), ay(y, absolute));
    }
    /// @brief A cubic Bézier through (x2, y2) to (x, y) whose first control is the
    /// last command's second reflected through the current point, or the
    /// current point when the last command wasn't a cubic (SVG S/s).
    /// @param x2 the second x coordinate
    /// @param y2 the second y coordinate
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result smooth_cubic_to(value_type x2, value_type y2, value_type x, value_type y, bool absolute = true) {
        const bool refl = m_last == last_cubic;
        return cubic_abs(refl ? traits_type::twice(m_cx, m_kx) : m_cx, refl ? traits_type::twice(m_cy, m_ky) : m_cy, ax(x2, absolute), ay(y2, absolute), ax(x, absolute),
                         ay(y, absolute));
    }
    /// @brief quad_to() with points.
    /// @param control the control point
    /// @param to the curve's end
    /// @param absolute true for absolute coordinates, false for relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result quad_to(const point_type& control, const point_type& to, bool absolute = true) { return quad_to(control.x, control.y, to.x, to.y, absolute); }
    /// @brief smooth_quad_to() with a point.
    /// @param to the curve's end
    /// @param absolute true for absolute coordinates, false for relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result smooth_quad_to(const point_type& to, bool absolute = true) { return smooth_quad_to(to.x, to.y, absolute); }
    /// @brief cubic_to() with points.
    /// @param control1 the first control point
    /// @param control2 the second control point
    /// @param to the curve's end
    /// @param absolute true for absolute coordinates, false for relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result cubic_to(const point_type& control1, const point_type& control2, const point_type& to, bool absolute = true) {
        return cubic_to(control1.x, control1.y, control2.x, control2.y, to.x, to.y, absolute);
    }
    /// @brief smooth_cubic_to() with points.
    /// @param control2 the second control point
    /// @param to the curve's end
    /// @param absolute true for absolute coordinates, false for relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result smooth_cubic_to(const point_type& control2, const point_type& to, bool absolute = true) {
        return smooth_cubic_to(control2.x, control2.y, to.x, to.y, absolute);
    }
    /// @brief An elliptical arc to (x, y) (SVG A/a), recorded as at most four
    /// cubics (eight past 448 pixels of radius). Radii too small to reach are scaled up; a radius of 0 makes a
    /// straight line; an end equal to the current point adds nothing (all as
    /// SVG says).
    /// @param rx the horizontal radius (its sign is ignored)
    /// @param ry the vertical radius
    /// @param x_axis_rotation the ellipse's rotation, in degrees, clockwise
    /// @param large_arc true for the longer of the two arcs
    /// @param sweep true for the arc that runs clockwise on screen
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param absolute true for absolute coordinates, false for coordinates relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result arc_to(value_type rx, value_type ry, value_type x_axis_rotation, bool large_arc, bool sweep, value_type x, value_type y,
                      bool absolute = true) {
        const work_type ex = traits_type::clamp(ax(x, absolute)), ey = traits_type::clamp(ay(y, absolute));
        work_type out[48];
        const int k = traits_type::arc(m_cx, m_cy, traits_type::clamp(rx.w), traits_type::clamp(ry.w), x_axis_rotation.w, large_arc, sweep, ex, ey, out);
        if (k == 0) return gfx_result::success;
        if (k < 0) return line_abs(ex, ey);
        if (!begin(size_t(7 * k - 1))) return gfx_result::out_of_memory;
        for (int i = 0; i < k; ++i) {
            const work_type* o = out + 6 * i;
            // begin() reserved for all of them; each cubic_abs reserves nothing new
            const gfx_result r = cubic_abs(o[0], o[1], o[2], o[3], o[4], o[5]);
            if (r != gfx_result::success) return r;
        }
        m_last = last_none;
        return gfx_result::success;
    }
    /// @brief arc_to() with a point.
    /// @param rx the x radius
    /// @param ry the y radius
    /// @param x_axis_rotation the ellipse's rotation in degrees
    /// @param large_arc true for the longer way around
    /// @param sweep true for clockwise on screen
    /// @param to the arc's end
    /// @param absolute true for absolute coordinates, false for relative to the current point
    /// @return gfx_result::success, or an error
    gfx_result arc_to(value_type rx, value_type ry, value_type x_axis_rotation, bool large_arc, bool sweep, const point_type& to, bool absolute = true) {
        return arc_to(rx, ry, x_axis_rotation, large_arc, sweep, to.x, to.y, absolute);
    }
    /// @brief Closes the subpath with a line back to its start (SVG Z/z). The
    /// current point becomes the start.
    /// @return gfx_result::success, or an error
    gfx_result close() {
        if (!m_open) return gfx_result::success;
        if (m_move_at != npos && m_move_at + 3 == m_count) {
            m_count = m_move_at;  // an empty subpath
        } else {
            if (!reserve(1)) return gfx_result::out_of_memory;
            put_tag(helpers::geometry_close);
        }
        m_cx = m_sx;
        m_cy = m_sy;
        end_shape();
        return gfx_result::success;
    }

    /// @brief A rectangle (SVG rect), with corners of radii rx and ry, each clamped
    /// to half the size; either radius 0 gives square corners. A width or
    /// height of 0 or less adds nothing. (SVG's "auto" radius, one radius
    /// standing for both, is the caller's to resolve.)
    /// @param x the x coordinate
    /// @param y the y coordinate
    /// @param width the width
    /// @param height the height
    /// @param rx the horizontal radius
    /// @param ry the vertical radius
    /// @return gfx_result::success, or an error
    gfx_result rectangle(value_type x, value_type y, value_type width, value_type height, value_type rx = 0, value_type ry = 0) {
        if (!(width.w > 0) || !(height.w > 0)) return gfx_result::success;
        if (!reserve(7)) return gfx_result::out_of_memory;
        work_type x1 = x.w, y1 = y.w, x2 = traits_type::clamp(x.w + width.w), y2 = traits_type::clamp(y.w + height.w);
        work_type wx = rx.w > 0 ? rx.w : work_type(0), wy = ry.w > 0 ? ry.w : work_type(0);
        put_tag(helpers::geometry_rrect);
        put_point(&x1, &y1);
        put_point(&x2, &y2);
        const work_type hw = (x2 - x1) / 2, hh = (y2 - y1) / 2;
        if (wx > hw) wx = hw;
        if (wy > hh) wy = hh;
        if (!(wx > 0) || !(wy > 0)) wx = wy = work_type(0);
        (void)put(wx);
        (void)put(wy);
        end_shape();
        return gfx_result::success;
    }
    /// @brief An ellipse (SVG ellipse) with center (cx, cy) and radii rx and ry. A
    /// radius of 0 or less adds nothing.
    /// @param cx the center's x coordinate
    /// @param cy the center's y coordinate
    /// @param rx the horizontal radius
    /// @param ry the vertical radius
    /// @return gfx_result::success, or an error
    gfx_result ellipse(value_type cx, value_type cy, value_type rx, value_type ry) {
        if (!(rx.w > 0) || !(ry.w > 0)) return gfx_result::success;
        if (!reserve(5)) return gfx_result::out_of_memory;
        work_type x = cx.w, y = cy.w;
        const work_type wx = traits_type::clamp(rx.w), wy = traits_type::clamp(ry.w);
        put_tag(helpers::geometry_ellipse);
        put_point(&x, &y);
        const int32_t rrx = traits_type::to_raster(put(wx)), rry = traits_type::to_raster(put(wy));
        const int32_t px = traits_type::to_raster(x), py = traits_type::to_raster(y);
        grow_bounds(px - rrx, py - rry);
        grow_bounds(px + rrx, py + rry);
        end_shape();
        return gfx_result::success;
    }
    /// @brief A circle (SVG circle) with center (cx, cy) and radius r.
    /// @param cx the center's x coordinate
    /// @param cy the center's y coordinate
    /// @param r the radius
    /// @return gfx_result::success, or an error
    gfx_result circle(value_type cx, value_type cy, value_type r) { return ellipse(cx, cy, r, r); }
    /// @brief A line from (x1, y1) to (x2, y2) (SVG line): an open subpath, which a
    /// fill draws nothing for (strokes will).
    /// @param x1 the first x coordinate
    /// @param y1 the first y coordinate
    /// @param x2 the second x coordinate
    /// @param y2 the second y coordinate
    /// @return gfx_result::success, or an error
    gfx_result line(value_type x1, value_type y1, value_type x2, value_type y2) {
        if (!reserve(6)) return gfx_result::out_of_memory;
        gfx_result r = move_to(x1, y1);
        if (r == gfx_result::success) r = line_to(x2, y2);
        end_shape();
        return r;
    }
    /// @brief ellipse() with its center as a point.
    /// @param center the center
    /// @param rx the x radius
    /// @param ry the y radius
    /// @return gfx_result::success, or an error
    gfx_result ellipse(const point_type& center, value_type rx, value_type ry) { return ellipse(center.x, center.y, rx, ry); }
    /// @brief circle() with its center as a point.
    /// @param center the center
    /// @param r the radius
    /// @return gfx_result::success, or an error
    gfx_result circle(const point_type& center, value_type r) { return circle(center.x, center.y, r); }
    /// @brief A line between a rectangle's corners, (x1, y1) and (x2, y2), of any coordinate
    /// type, used exactly as given.
    /// @param ends the two ends
    /// @return the result
    gfx_result line(const rect_type& ends) { return line(ends.x1, ends.y1, ends.x2, ends.y2); }
    /// @brief An open subpath through a path's points (SVG polyline). A fill
    /// closes it, as SVG does.
    /// @param path the points
    /// @return gfx_result::success, or an error
    gfx_result polyline(const_spath16 path) { return points(path, false); }
    /// @brief A closed subpath through a path's points (SVG polygon).
    /// @param path the points
    /// @return gfx_result::success, or an error
    gfx_result polygon(const_spath16 path) { return points(path, true); }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief The same, through float points.
    /// @param path the points
    /// @return gfx_result::success, or an error
    gfx_result polyline(const_pathr path) { return points(path, false); }
    /// @brief The same, through float points.
    /// @param path the points
    /// @return gfx_result::success, or an error
    gfx_result polygon(const_pathr path) { return points(path, true); }
#endif

    /// @brief The current point (as stored), in 24.8.
    /// @return the current point (as stored), in 24.8
    spoint32 current_raw() const { return spoint32(traits_type::to_raster(m_cx), traits_type::to_raster(m_cy)); }
    /// @brief The geometry as an edge source (see basic_geometry_view).
    /// @return the geometry as an edge source (see basic_geometry_view)
    view_type view() const {
        srect16 b(0, 0, 0, 0);
        const bool empty = !m_any || m_x2 <= m_x1 || m_y2 <= m_y1;
        if (!empty) {
            auto px = [](int32_t v) -> int16_t { return int16_t(v < -32768 ? -32768 : (v > 32767 ? 32767 : v)); };
            b = srect16(px(m_x1 >> helpers::raster_shift), px(m_y1 >> helpers::raster_shift), px((m_x2 - 1) >> helpers::raster_shift),
                        px((m_y2 - 1) >> helpers::raster_shift));
        }
        return view_type(m_data, m_count, b, empty, m_tolerance, m_x1, m_y1, m_x2, m_y2, m_any);
    }
    /// @brief The pixels the shape can touch; false when it has no area.
    /// @param out_bounds receives the result
    /// @return false when the shape has no area
    bool bounds(srect16* out_bounds) const { return view().bounds(out_bounds); }
    /// @brief An upper bound on the cells the edges touch (see the rasterizer).
    /// @return an upper bound on the cells the edges touch (see the rasterizer)
    uint32_t cells_estimate() const { return view().cells_estimate(); }
    /// @brief Calls sink.line() for each edge (see the rasterizer).
    /// @param sink receives the edges
    template <typename Sink>
    void edges(Sink& sink) const {
        view().edges(sink);
    }

   private:
    void take(basic_geometry& rhs) {
        m_alloc = rhs.m_alloc;
        m_first = rhs.m_first;
        m_first_cap = rhs.m_first_cap;
        m_data = rhs.m_data;
        m_cap = rhs.m_cap;
        m_count = rhs.m_count;
        m_max = rhs.m_max;
        m_cx = rhs.m_cx;
        m_cy = rhs.m_cy;
        m_sx = rhs.m_sx;
        m_sy = rhs.m_sy;
        m_kx = rhs.m_kx;
        m_ky = rhs.m_ky;
        m_last = rhs.m_last;
        m_open = rhs.m_open;
        m_move_at = rhs.m_move_at;
        m_x1 = rhs.m_x1;
        m_y1 = rhs.m_y1;
        m_x2 = rhs.m_x2;
        m_y2 = rhs.m_y2;
        m_any = rhs.m_any;
        m_tolerance = rhs.m_tolerance;
        rhs.m_data = rhs.m_first = nullptr;
        rhs.m_cap = rhs.m_first_cap = 0;
        rhs.m_alloc = nullptr;
        rhs.init_state();
    }
};

/// @brief A geometry in 24.8 fixed point (no floating point).
using geometry = basic_geometry<fixed24_8>;
/// @brief A geometry in 12.4 fixed point: half the memory, within +-2047 pixels.
using geometry16 = basic_geometry<math::fixed<int16_t, 4>>;
#ifndef GFX_NO_FLOATING_POINT
/// @brief A geometry in float.
using geometryr = basic_geometry<float>;
#endif

namespace draw {
/// @brief rasterize() of a geometry through a transform. Curves are cut finer
/// for how far the transform stretches them.
/// @param destination the draw destination
/// @param source the geometry
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param xform matrix::identity (no cost), a matrix or a matrixr
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Coord, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> rasterize(Destination& destination, const basic_geometry<Coord>& source,
                                                                                                     Paint paint, fill_rule rule, const Transform& xform, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::raster_draw(destination, source.view(), paint, rule, xform, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief rasterize() with a draw cache: scratch memory so big shapes and gradients draw faster.
/// @param destination the draw destination
/// @param source the geometry
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param xform matrix::identity (no cost), a matrix or a matrixr
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Coord, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> rasterize(Destination& destination, const basic_geometry<Coord>& source,
                                                                                                     Paint paint, fill_rule rule, const Transform& xform,
                                                                                                     draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::raster_draw(destination, source.view(), paint, rule, xform, &cache, helpers::clip_arg(clip));
}
}  // namespace draw
/// @brief Makes a clip shape from a geometry. The geometry must outlive the
/// draw and not change before it.
/// @param shape the geometry
/// @param rule how the geometry's overlapping areas are decided
/// @return the clip, to pass as a draw's clip argument
template <typename Coord>
shape_clip<basic_geometry_view<Coord>> clip_to(const basic_geometry<Coord>& shape, fill_rule rule = fill_rule::non_zero) {
    return shape_clip<basic_geometry_view<Coord>>{shape.view(), rule, srect16(), false};
}
/// @brief Makes a clip shape from a geometry, cropped to a rectangle as well.
/// The geometry must outlive the draw and not change before it.
/// @param shape the geometry
/// @param rule how the geometry's overlapping areas are decided
/// @param rect a clipping rectangle as well, in destination coordinates
/// @return the clip, to pass as a draw's clip argument
template <typename Coord>
shape_clip<basic_geometry_view<Coord>> clip_to(const basic_geometry<Coord>& shape, fill_rule rule, const pixel_rect& rect) {
    return shape_clip<basic_geometry_view<Coord>>{shape.view(), rule, rect, true};
}
/// @brief A geometry as an edge source (matrix::identity: as it is). The geometry
/// must outlive the result.
/// @param shape the geometry; it must outlive the result
/// @param xform the transform
/// @return a geometry as an edge source (matrix::identity: as it is)
template <typename Coord>
basic_geometry_view<Coord> transform(const basic_geometry<Coord>& shape, identity_matrix xform) {
    (void)xform;
    return shape.view();
}
/// @brief A geometry as an edge source through a 16.16 matrix; curves are cut finer
/// for how far it stretches them.
/// @param shape the geometry; it must outlive the result
/// @param xform the transform
/// @return a geometry as an edge source through a 16.16 matrix; curves are cut finer for how far it stretches them
template <typename Coord>
transformed_edges<basic_geometry_view<Coord>, helpers::raster_xform> transform(const basic_geometry<Coord>& shape, const matrix& xform) {
    return transformed_edges<basic_geometry_view<Coord>, helpers::raster_xform>(shape.view(), helpers::raster_xform(xform));
}
#ifndef GFX_NO_FLOATING_POINT
/// @brief The same, through a float matrix.
/// @param shape the geometry; it must outlive the result
/// @param xform the transform
/// @return the same, through a float matrix
template <typename Coord>
transformed_edges<basic_geometry_view<Coord>, helpers::raster_xformr> transform(const basic_geometry<Coord>& shape, const matrixr& xform) {
    return transformed_edges<basic_geometry_view<Coord>, helpers::raster_xformr>(shape.view(), helpers::raster_xformr(xform));
}
#endif
}  // namespace gfx
#endif
