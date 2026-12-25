#ifndef GFX_DRAW_FAST_HPP
#define GFX_DRAW_FAST_HPP

/// @file gfx_draw_fast.hpp
/// draw::fast_* : aliased (hard-edged), integer-only drawing.
///
/// Every routine takes a draw destination, integer geometry, a color of any
/// pixel type and an optional clip rectangle, and returns a gfx_result.
///  * The color converts to the destination's pixel type once per call
///    (through the destination's palette when it is indexed).
///  * A color with partial alpha blends over the destination when the
///    destination can be read, and draws opaque otherwise. Every pixel of a
///    shape is written exactly once, so corners and shared edges don't
///    double-blend.
///  * Geometry is in signed 16-bit coordinates and may lie partly or wholly
///    outside the destination; it is clipped.
///  * Nothing allocates.
///
/// Rectangles are inclusive (x2,y2 is the last pixel). Lines are given as a
/// rectangle from (x1,y1) to (x2,y2), or as two points.
#include "gfx_draw_common.hpp"
#include "gfx_math.hpp"

namespace gfx {
namespace helpers {
// A box of W x H pixels whose corners are quarters of a cw x ch ellipse
// (cw <= W, ch <= H). cw = W and ch = H is an ellipse; smaller corners make a
// rounded rectangle. A pixel is inside when its center is inside the
// ellipse inscribed in its corner box.
struct round_shape {
    int W, H, cw, ch;
    // fraction bits for the corner math: 8, or fewer for corners over 255
    // pixels, so that cw^2 << (2 * frac) stays under 2^32 and every step of
    // inset() is 32-bit (no 64-bit multiplies: they're library calls on
    // Xtensa and Cortex-M). Corners up to 255 wide are exact to 1/256 px;
    // up to 4095, to 1/16.
    int frac;
    // the step of inset()'s s between neighboring corner rows: 2 * (cw << frac) / ch
    uint32_t step_q, step_r;
    round_shape(int w, int h, int cw_, int ch_) : W(w), H(h), cw(cw_), ch(ch_), frac(8), step_q(0), step_r(0) {
        int bits = 0;
        for (uint32_t v = uint32_t(cw_); v; v >>= 1) ++bits;
        if (16 - bits < frac) frac = 16 - bits;
        if (frac < 0) frac = 0;
        if (ch > 0) {
            const uint32_t k2 = (uint32_t(cw) << frac) * 2;
            step_q = k2 / uint32_t(ch);
            step_r = k2 - step_q * uint32_t(ch);
        }
    }
    // what inset() carries from one corner row to the next. Rows are taken
    // in order, so both values step instead of being recomputed.
    struct walk {
        // the last corner row's half-width (-1: none yet). Neighboring rows
        // differ by a few pixels, so stepping from it replaces a square root.
        int d = -1;
        // s for the last |t| (at), with its division remainder. |t| moves by
        // 2 between neighboring rows, so s steps by a fixed quotient and
        // remainder: the same floor, with no divide per row.
        int at = -1;
        uint32_t s = 0, rem = 0;
    };
    // left inset of row y (0 <= y < H); the row spans [inset, W-1-inset].
    int inset(int y, walk* hint) const {
        int ry;
        const int half = ch / 2;
        if (y < half) {
            ry = y;
        } else if (y >= H - half) {
            ry = y - (H - ch);
        } else {
            return 0;
        }
        // the middle row(s) span the full width, so the shape always touches its box
        if (ry == ch / 2 || ((ch & 1) == 0 && ry == ch / 2 - 1)) return 0;
        // corner row ry: pixel x is inside when (2x+1-cw)^2/cw^2 + t^2/ch^2 <= 1,
        // t = 2ry+1-ch. With F fraction bits: d^2 << 2F <= (cw^2 << 2F) - s^2
        const int t = 2 * ry + 1 - ch;
        const int at = t < 0 ? -t : t;  // < ch
        // s = (at * cw << F) / ch
        const uint32_t k = uint32_t(cw) << frac, uch = uint32_t(ch);
        const int step = at - hint->at;
        if (step == 0) {
            // the same |t| (the rows either side of the middle)
        } else if (step == 2 || step == -2) {
            const uint32_t q = step_q, r = step_r;
            if (step > 0) {
                hint->s += q;
                hint->rem += r;
                if (hint->rem >= uch) {
                    hint->rem -= uch;
                    ++hint->s;
                }
            } else {
                hint->s -= q;
                if (hint->rem < r) {
                    hint->rem += uch - r;
                    --hint->s;
                } else {
                    hint->rem -= r;
                }
            }
        } else {
            const uint32_t n = uint32_t(at) * k;
            hint->s = n / uch;
            hint->rem = n - hint->s * uch;
        }
        hint->at = at;
        const uint32_t s = hint->s;
        const uint32_t lim = (uint32_t(cw) * uint32_t(cw)) << (2 * frac);
        // d = floor(sqrt(X) >> F) = the largest d with d^2 <= X >> 2F
        const uint32_t xs = (lim > s * s ? lim - s * s : 0) >> (2 * frac);
        int d;
        if (hint->d < 0) {
            d = int(math::isqrt(xs));
        } else {
            // step d with running squares: (d+1)^2 = d^2 + 2d + 1
            d = hint->d;
            uint32_t dd = uint32_t(d) * uint32_t(d);
            while (d < cw && dd + 2 * uint32_t(d) + 1 <= xs) {
                dd += 2 * uint32_t(d) + 1;
                ++d;
            }
            while (d > 0 && dd > xs) {
                --d;
                dd -= 2 * uint32_t(d) + 1;
            }
        }
        hint->d = d;
        if (d > cw - 1) d = cw - 1;
        if ((d & 1) != ((cw - 1) & 1)) --d;
        if (d < 0) d = (cw - 1) & 1;  // keep at least the middle pixel(s)
        return (cw - 1 - d) / 2;
    }
};
// draws a round_shape at r: filled, or its one-pixel outline (the pixels
// inside with a 4-neighbor outside). Every pixel is written once.
template <typename Writer>
gfx_result draw_round_shape(Writer& w, const srect16& r, int cw, int ch, bool filled) {
    const round_shape sh(r.x2 - r.x1 + 1, r.y2 - r.y1 + 1, cw, ch);
    const srect16& c = w.clip();
    int y0 = c.y1 - r.y1, y1 = c.y2 - r.y1;
    if (y0 < 0) y0 = 0;
    if (y1 > sh.H - 1) y1 = sh.H - 1;
    gfx_result res = gfx_result::success;
    round_shape::walk hint;  // insets are taken in row order, so each steps from the last
    if (filled) {
        for (int y = y0; y <= y1 && res == gfx_result::success; ++y) {
            const int in = sh.inset(y, &hint);
            res = w.hline(r.x1 + in, r.x2 - in, r.y1 + y);
        }
        return res;
    }
    // rolling insets of the rows above and below
    int prev = y0 > 0 ? sh.inset(y0 - 1, &hint) : sh.W;
    int cur = sh.inset(y0, &hint);
    for (int y = y0; y <= y1 && res == gfx_result::success; ++y) {
        const int next = y + 1 < sh.H ? sh.inset(y + 1, &hint) : sh.W;
        if (prev == 0 && cur == 0 && next == 0 && sh.W > 2) {
            // the straight sides of a rounded rectangle: every row to the last
            // full-width middle row is a pixel at each edge, so draw two columns
            int ye = sh.H - sh.ch / 2 - 2;
            if (ye > y1) ye = y1;
            if (ye > y) {
                res = w.vline(r.x1, r.y1 + y, r.y1 + ye);
                if (res == gfx_result::success) res = w.vline(r.x2, r.y1 + y, r.y1 + ye);
                // carry on at ye + 1: its row above is full width, its own inset
                // is a middle row's (these don't move the hint)
                prev = 0;
                cur = sh.inset(ye + 1, &hint);
                y = ye;
                continue;
            }
        }
        int edge = prev > next ? prev : next;  // the outer neighbor's inset
        int last = edge - 1;                   // left segment: [cur, last]
        if (last < cur) last = cur;
        const int py = r.y1 + y;
        if (cur + last >= sh.W - 1 - 1 || last >= sh.W - 1 - last) {
            // segments meet: one run
            res = w.hline(r.x1 + cur, r.x2 - cur, py);
        } else {
            res = w.hline(r.x1 + cur, r.x1 + last, py);
            if (res == gfx_result::success) res = w.hline(r.x2 - last, r.x2 - cur, py);
        }
        prev = cur;
        cur = next;
    }
    return res;
}

// The clip skip of a Bresenham line: the minor-axis step count k and error e
// after skipping ilo major steps (k = ceil((dmin * ilo - e0) / dmaj), e =
// dmaj * k - (dmin * ilo - e0), which is in [0, dmaj)). 32-bit for spans under
// 32,768 pixels (every line within the int16 range but the longest); 64-bit
// past that.
inline void line_clip_skip(int32_t dmin, int32_t ilo, int32_t e0, int32_t dmaj, int32_t* k, int32_t* e) {
    if (dmin < 32768 && ilo < 32768) {
        const int32_t t = dmin * ilo - e0;  // < 2^30
        *k = math::ceil_div<int32_t>(t, dmaj);
        *e = dmaj * *k - t;
    } else {
        const int64_t t = int64_t(dmin) * ilo - e0;
        const int64_t kk = math::ceil_div<int64_t>(t, dmaj);
        *k = int32_t(kk);
        *e = int32_t(int64_t(dmaj) * kk - t);
    }
}

// clipped Bresenham that writes whole horizontal or vertical runs at a time.
// last = false leaves off the end pixel, so joined segments share no pixels.
template <typename Writer>
gfx_result fast_line_impl(Writer& w, int x0, int y0, int x1, int y1, bool last = true) {
    const srect16& c = w.clip();
    const int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    const int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    if (!last && dx == 0 && dy == 0) return gfx_result::success;
    if (x0 == x1) return w.vline(x0, y0, last ? y1 : y1 - sy);
    if (y0 == y1) return w.hline(x0, last ? x1 : x1 - sx, y0);
    const int end = last ? 0 : 1;  // major steps left off the end
    gfx_result r = gfx_result::success;
    if (dx >= dy) {
        const int32_t e0 = dx / 2;
        // skip straight to the first column inside the clip
        int ilo, ihi;
        if (sx > 0) {
            ilo = c.x1 - x0;
            ihi = c.x2 - x0;
        } else {
            ilo = x0 - c.x2;
            ihi = x0 - c.x1;
        }
        if (ilo < 0) ilo = 0;
        if (ihi > dx - end) ihi = dx - end;
        if (ilo > ihi) return gfx_result::success;
        int32_t k, e;
        line_clip_skip(dy, ilo, e0, dx, &k, &e);
        int cur_y = y0 + sy * int(k);
        int run_x0 = x0 + sx * ilo;
        for (int i = ilo; i <= ihi; ++i) {
            if ((sy > 0 && cur_y > c.y2) || (sy < 0 && cur_y < c.y1)) break;
            e -= dy;
            bool step = false;
            if (e < 0) {
                e += dx;
                step = true;
            }
            if (step && i < ihi) {
                r = w.hline(run_x0, x0 + sx * i, cur_y);
                if (r != gfx_result::success) return r;
                cur_y += sy;
                run_x0 = x0 + sx * (i + 1);
            } else if (i == ihi) {
                r = w.hline(run_x0, x0 + sx * i, cur_y);
                if (r != gfx_result::success) return r;
            }
        }
    } else {
        const int32_t e0 = dy / 2;
        int ilo, ihi;
        if (sy > 0) {
            ilo = c.y1 - y0;
            ihi = c.y2 - y0;
        } else {
            ilo = y0 - c.y2;
            ihi = y0 - c.y1;
        }
        if (ilo < 0) ilo = 0;
        if (ihi > dy - end) ihi = dy - end;
        if (ilo > ihi) return gfx_result::success;
        int32_t k, e;
        line_clip_skip(dx, ilo, e0, dy, &k, &e);
        int cur_x = x0 + sx * int(k);
        int run_y0 = y0 + sy * ilo;
        for (int i = ilo; i <= ihi; ++i) {
            if ((sx > 0 && cur_x > c.x2) || (sx < 0 && cur_x < c.x1)) break;
            e -= dx;
            bool step = false;
            if (e < 0) {
                e += dy;
                step = true;
            }
            if (step && i < ihi) {
                r = w.vline(cur_x, run_y0, y0 + sy * i);
                if (r != gfx_result::success) return r;
                cur_x += sx;
                run_y0 = y0 + sy * (i + 1);
            } else if (i == ihi) {
                r = w.vline(cur_x, run_y0, y0 + sy * i);
                if (r != gfx_result::success) return r;
            }
        }
    }
    return r;
}

// x (in 24.8) where edge a-b crosses the horizontal line at ys16 (16.16),
// which must be a pixel center (row + 0.5).
// x = a.x + (y - a.y) * dx / dy, truncated. y - a.y is an odd number of
// halves, k/2, so the 24.8 offset is k * dx * 128 / dy. When |k| and |dx| are
// under 4096 (any screen-sized polygon) that is all 32-bit, with the same
// truncation as the 64-bit form used beyond.
inline int32_t poly_edge_x(const spoint16& a, const spoint16& b, int32_t ys16) {
    const int32_t k = int32_t((int64_t(ys16) - math::fx_from_int<16>(int64_t(a.y))) >> 15);
    const int32_t dyv = int32_t(b.y) - a.y;
    const int32_t dxv = int32_t(b.x) - a.x;
    if (k > -4096 && k < 4096 && dxv > -4096 && dxv < 4096) {
        return math::fx_from_int<8>(int32_t(a.x)) + (k * dxv * 128) / dyv;
    }
    return int32_t(math::fx_from_int<8>(int64_t(a.x)) + math::trunc_div<int64_t>(int64_t(k) * dxv * 128, dyv));
}
// the next crossing strictly after (last_x, last_edge) in (x, edge) order.
// O(n) per crossing and zero storage.
// Points is anything indexable to spoint16: a path in RAM or in PROGMEM
template <typename Points>
bool poly_next_crossing(const Points& pts, size_t n, int32_t ys16, int32_t last_x, int last_edge,
                        int32_t* out_x, int* out_edge, int* out_dir) {
    bool found = false;
    *out_x = 0;
    *out_edge = 0;
    *out_dir = 0;
    for (size_t i = 0; i < n; ++i) {
        const spoint16 a = pts[i];
        const spoint16 b = pts[(i + 1 == n) ? 0 : i + 1];
        const bool a_above = math::fx_from_int<16>(int32_t(a.y)) < ys16;
        if (a_above == (math::fx_from_int<16>(int32_t(b.y)) < ys16)) continue;
        const int32_t x = poly_edge_x(a, b, ys16);
        if (x < last_x || (x == last_x && int(i) <= last_edge)) continue;
        if (!found || x < *out_x || (x == *out_x && int(i) < *out_edge)) {
            found = true;
            *out_x = x;
            *out_edge = int(i);
            *out_dir = a_above ? 1 : -1;
        }
    }
    return found;
}

// The angular part of an arc: the pixels of a W x H box at (x0,y0) whose
// centers lie at a parametric angle in [start, start+sweep), 0 < sweep < 360.
// A pixel center (u,v) relative to the box center maps to the circle point
// (u*H, v*W), so the test is integer cross products against the start and
// end directions: no division and no atan2. 0 = east, clockwise on screen.
// The center pixel of an odd-sized box counts as east (angle 0), so arcs that
// split 360 degrees between them tile the ellipse with no gaps or overlaps.
struct ellipse_sector {
    int x0, y0, W, H;
    int32_t sx, sy, ex, ey;  // start/end directions: Q15, or fewer bits when narrow
    bool reflex;             // sweep > 180
    // 32-bit math: pixel centers in the box map to |p| < W*H, so with the
    // directions cut to 30 - bits(W*H) bits every product fits in 32 bits.
    // Xtensa has no 64-bit multiply. The cut divides toward zero, so a
    // direction and its opposite stay exact negatives and arcs still tile.
    bool narrow;
    // start and sweep on multiples of 90 degrees (quarter, half and
    // three-quarter arcs, as 2.x drew): the angle class of a pixel is just the
    // signs of its offsets from the center, so rows need no multiplies
    bool quad;
    int qs, qw;  // start and sweep in half-quadrant steps (0..7, 2/4/6)

    static int32_t cut(int32_t v, int32_t div) { return v / div; }
    ellipse_sector(int box_x, int box_y, int w, int h, int start, int32_t sweep)
        : x0(box_x), y0(box_y), W(w), H(h), sx(math::cos_deg(start)), sy(math::sin_deg(start)),
          ex(math::cos_deg(int((start + sweep) % 360))), ey(math::sin_deg(int((start + sweep) % 360))), reflex(sweep > 180), narrow(false),
          quad(start % 90 == 0 && sweep % 90 == 0), qs(start / 90 * 2), qw(int(sweep / 90 * 2)) {
        uint32_t m = uint32_t(w) * uint32_t(h);  // both under 2^16
        int bits = 0;
        while (m) {
            ++bits;
            m >>= 1;
        }
        const int dirbits = 30 - bits;
        if (dirbits >= 8) {
            narrow = true;
            if (dirbits < 15) {
                const int32_t div = int32_t(1) << (15 - dirbits);
                sx = cut(sx, div);
                sy = cut(sy, div);
                ex = cut(ex, div);
                ey = cut(ey, div);
            }
        }
    }

    // the circle-space position of pixel (x,y)'s center
    template <typename T>
    void map(int x, int y, T* px, T* py) const {
        *px = T(2 * (x - x0) + 1 - W) * T(H);
        *py = T(2 * (y - y0) + 1 - H) * T(W);
        if (*px == 0 && *py == 0) *px = 1;  // the center counts as east
    }
    // P on or clockwise of ray A (within 180 degrees), start ray included
    template <typename T>
    static bool after(int32_t ax, int32_t ay, T px, T py) {
        const T c = T(ax) * py - T(ay) * px;
        return c > 0 || (c == 0 && T(ax) * px + T(ay) * py > 0);
    }
    // P counterclockwise of ray B (within 180 degrees), the ray itself excluded,
    // its opposite included
    template <typename T>
    static bool before(int32_t bx, int32_t by, T px, T py) {
        const T c = T(bx) * py - T(by) * px;
        return c < 0 || (c == 0 && T(bx) * px + T(by) * py < 0);
    }
    // any pixel, inside the box or not (64-bit, for checks)
    bool inside(int x, int y) const {
        int64_t px, py;
        map(x, y, &px, &py);
        if (reflex) return !(after(ex, ey, px, py) && before(sx, sy, px, py));
        return after(sx, sy, px, py) && before(ex, ey, px, py);
    }
    // the pixels of [lo,hi] on row y that pass a test that is monotone along a
    // row (true on one end, false on the other). out = [a,b], empty if a > b.
    // lo..hi and y are inside the box.
    template <bool After>
    void half_line(int32_t dx, int32_t dy, int lo, int hi, int y, int* a, int* b) const {
        auto test = [&](int x) {
            if (narrow) {
                int32_t px, py;
                map(x, y, &px, &py);
                return After ? after(dx, dy, px, py) : before(dx, dy, px, py);
            }
            int64_t px, py;
            map(x, y, &px, &py);
            return After ? after(dx, dy, px, py) : before(dx, dy, px, py);
        };
        const bool tl = test(lo), th = test(hi);
        if (tl == th) {
            *a = tl ? lo : 1;
            *b = tl ? hi : 0;
            return;
        }
        // find the last x whose result matches the low end's. The test's
        // cross product dx*py - dy*px is linear in x, so solve where it
        // crosses zero (one 32-bit divide), then settle the exact pixel with
        // the test itself: neighbors of the estimate, not a binary search.
        int l = lo;
        bool solved = false;
        if (narrow && dy != 0) {
            int32_t px0, py;
            map(lo, y, &px0, &py);
            (void)px0;
            // px(x) = (2(x - x0) + 1 - W) * H is zero at x' = dx*py / (dy*H)
            const int32_t den = dy * H;
            const int32_t q = (dx * py) / den;  // |dx*py| < 2^30, |den| < 2^30
            int xb = x0 + int(math::floor_div<int32_t>(q + W - 1, 2));
            if (xb < lo) xb = lo;
            if (xb > hi - 1) xb = hi - 1;
            // the estimate is within a pixel or two; step to the exact edge
            int guard = 8;
            while (xb < hi && test(xb + 1) == tl && --guard) ++xb;
            while (xb > lo && test(xb) != tl && --guard) --xb;
            if (guard > 0 && test(xb) == tl && (xb == hi || test(xb + 1) != tl)) {
                l = xb;
                solved = true;
            }
        }
        if (!solved) {
            int h = hi;
            l = lo;
            while (h - l > 1) {
                const int m = l + (h - l) / 2;
                (test(m) == tl ? l : h) = m;
            }
        }
        if (tl) {
            *a = lo;
            *b = l;
        } else {
            *a = l + 1;
            *b = hi;
        }
    }
    // quad sectors: the runs of row y within [lo,hi], from sign zones. Exactly
    // the general test's answer with axis-aligned directions: the angle class
    // (0 = east, 1 = between east and south, 2 = south, ... 7) is fixed per
    // zone, and the center pixel counts as east.
    int quad_spans(int lo, int hi, int y, int* out_values) const {
        const int ys = 2 * (y - y0) + 1 - H;  // sign of py
        const int xc2 = 2 * x0 + W - 1;       // twice the center column
        // zones: x < center (px < 0), x == center (px == 0, odd W), x > center
        const int neg_hi = (xc2 - 1) >> 1;     // last x with 2x < xc2
        const int pos_lo = (xc2 >> 1) + 1;     // first x with 2x > xc2
        auto cls = [&](int pxs) {
            if (ys > 0) return pxs > 0 ? 1 : (pxs == 0 ? 2 : 3);
            if (ys == 0) return pxs < 0 ? 4 : 0;  // the center (0,0) is east
            return pxs < 0 ? 5 : (pxs == 0 ? 6 : 7);
        };
        auto in = [&](int k) { return ((k - qs) & 7) < qw; };
        int n = 0;
        int run_a = 0, run_b = -1;  // the open run
        auto zone = [&](int a, int b, bool inside) {
            if (a < lo) a = lo;
            if (b > hi) b = hi;
            if (a > b) return;
            if (inside) {
                if (run_b >= run_a && run_b + 1 == a) {
                    run_b = b;
                } else {
                    if (run_b >= run_a) {
                        out_values[2 * n] = run_a;
                        out_values[2 * n + 1] = run_b;
                        ++n;
                    }
                    run_a = a;
                    run_b = b;
                }
            }
        };
        zone(lo, neg_hi, in(cls(-1)));
        if ((xc2 & 1) == 0) zone(xc2 >> 1, xc2 >> 1, in(cls(0)));
        zone(pos_lo, hi, in(cls(1)));
        if (run_b >= run_a) {
            out_values[2 * n] = run_a;
            out_values[2 * n + 1] = run_b;
            ++n;
        }
        return n;
    }
    // the runs of row y within [lo,hi] (lo <= hi) that are inside: up to two,
    // as x pairs in out. returns how many.
    int spans(int lo, int hi, int y, int* out_values) const {
        if (quad) return quad_spans(lo, hi, y, out_values);
        int a1, b1, a2, b2;
        if (!reflex) {
            half_line<true>(sx, sy, lo, hi, y, &a1, &b1);
            half_line<false>(ex, ey, lo, hi, y, &a2, &b2);
            const int a = a1 > a2 ? a1 : a2, b = b1 < b2 ? b1 : b2;
            if (a > b) return 0;
            out_values[0] = a;
            out_values[1] = b;
            return 1;
        }
        // the complement of the convex gap [end, start)
        half_line<true>(ex, ey, lo, hi, y, &a1, &b1);
        half_line<false>(sx, sy, lo, hi, y, &a2, &b2);
        const int a = a1 > a2 ? a1 : a2, b = b1 < b2 ? b1 : b2;
        if (a > b) {
            out_values[0] = lo;
            out_values[1] = hi;
            return 1;
        }
        int n = 0;
        if (a > lo) {
            out_values[0] = lo;
            out_values[1] = a - 1;
            n = 1;
        }
        if (b < hi) {
            out_values[2 * n] = b + 1;
            out_values[2 * n + 1] = hi;
            ++n;
        }
        return n;
    }
};

// The box that holds every pixel of an ellipse_sector: the center, the two
// end points, and each axis extreme (0, 90, 180, 270 degrees) the sweep
// passes, plus a margin for pixel rounding. Rows and columns outside it can't
// be in the sector, so the arc never walks them.
inline srect16 sector_bounds(const srect16& r, int start, int32_t sweep) {
    const int32_t cx2 = int32_t(r.x1) + r.x2, cy2 = int32_t(r.y1) + r.y2;  // twice the center
    const int32_t w = int32_t(r.x2) - r.x1 + 1, h = int32_t(r.y2) - r.y1 + 1;
    int32_t x1 = cx2, x2 = cx2, y1 = cy2, y2 = cy2;  // in half pixels
    auto add = [&](int32_t x, int32_t y) {
        if (x < x1) x1 = x;
        if (x > x2) x2 = x;
        if (y < y1) y1 = y;
        if (y > y2) y2 = y;
    };
    const int e = int((start + sweep) % 360);
    // size * trig / 32767, as a shift: off by a fraction of a pixel at most,
    // which the margin covers. A box can be 65535 wide.
    // floor(size * trig >> trig_shift) in unsigned 32-bit: |size| <= 65535 and
    // |trig| <= 32767, so the product is under 2^31
    auto scale = [](int32_t size, int32_t trig) {
        const bool neg = (size < 0) != (trig < 0);
        const uint32_t u = uint32_t(size < 0 ? -size : size) * uint32_t(trig < 0 ? -trig : trig);
        constexpr uint32_t mask = (uint32_t(1) << math::trig_shift) - 1u;
        return neg ? -int32_t((u + mask) >> math::trig_shift) : int32_t(u >> math::trig_shift);
    };
    add(cx2 + scale(w, math::cos_deg(start)), cy2 + scale(h, math::sin_deg(start)));
    add(cx2 + scale(w, math::cos_deg(e)), cy2 + scale(h, math::sin_deg(e)));
    for (int k = 0; k < 4; ++k) {
        int d = k * 90 - start;
        if (d < 0) d += 360;
        if (d < sweep) add(cx2 + (k == 0 ? w : k == 2 ? -w : 0), cy2 + (k == 1 ? h : k == 3 ? -h : 0));
    }
    // half pixels to pixels, two pixels of margin, inside the box
    auto px = [](int32_t v2, int32_t lo, int32_t hi, int32_t margin) {
        int32_t v = math::floor_div<int32_t>(v2, 2) + margin;
        return int16_t(math::clamp(v, lo, hi));
    };
    return srect16(px(x1, r.x1, r.x2, -2), px(y1, r.y1, r.y2, -2), px(x2, r.x1, r.x2, 2), px(y2, r.y1, r.y2, 2));
}

// forwards the runs of a writer that fall inside an ellipse_sector. Its clip
// is the writer's cut down to the sector's bounds, so round_shape only walks
// rows the sector can reach.
template <typename Writer>
class sector_writer final {
    Writer& m_w;
    const ellipse_sector& m_s;
    srect16 m_clip;
    bool m_empty;

   public:
    sector_writer(Writer& w, const ellipse_sector& s, const srect16& bounds) : m_w(w), m_s(s), m_clip(), m_empty(!bounds.intersects(w.clip())) {
        m_clip = m_empty ? srect16(0, 0, -1, -1) : bounds.crop(w.clip());
    }
    bool empty() const { return m_empty; }
    const srect16& clip() const { return m_clip; }
    // a column, as one-pixel rows (round_shape only asks for these on the
    // straight sides of rounded rectangles; an ellipse's arcs have none)
    gfx_result vline(int x, int ya, int yb) {
        const int lo = ya < yb ? ya : yb, hi = ya < yb ? yb : ya;
        for (int y = lo; y <= hi; ++y) {
            const gfx_result r = hline(x, x, y);
            if (r != gfx_result::success) return r;
        }
        return gfx_result::success;
    }
    gfx_result hline(int xa, int xb, int y) {
        const srect16& c = m_clip;
        if (m_empty || y < c.y1 || y > c.y2) return gfx_result::success;
        int lo = xa < xb ? xa : xb, hi = xa < xb ? xb : xa;
        if (lo < c.x1) lo = c.x1;
        if (hi > c.x2) hi = c.x2;
        if (lo > hi) return gfx_result::success;
        int sp[4];
        const int n = m_s.spans(lo, hi, y, sp);
        for (int i = 0; i < n; ++i) {
            const gfx_result r = m_w.hline(sp[2 * i], sp[2 * i + 1], y);
            if (r != gfx_result::success) return r;
        }
        return gfx_result::success;
    }
};

// forwards a writer's runs cropped to a rectangle (which is also its clip)
template <typename Writer>
class rect_writer final {
    Writer& m_w;
    srect16 m_clip;

   public:
    rect_writer(Writer& w, const srect16& clip) : m_w(w), m_clip(clip) {}
    const srect16& clip() const { return m_clip; }
    gfx_result hline(int xa, int xb, int y) {
        if (y < m_clip.y1 || y > m_clip.y2) return gfx_result::success;
        int lo = xa < xb ? xa : xb, hi = xa < xb ? xb : xa;
        if (lo < m_clip.x1) lo = m_clip.x1;
        if (hi > m_clip.x2) hi = m_clip.x2;
        return lo > hi ? gfx_result::success : m_w.hline(lo, hi, y);
    }
    gfx_result vline(int x, int ya, int yb) {
        if (x < m_clip.x1 || x > m_clip.x2) return gfx_result::success;
        int lo = ya < yb ? ya : yb, hi = ya < yb ? yb : ya;
        if (lo < m_clip.y1) lo = m_clip.y1;
        if (hi > m_clip.y2) hi = m_clip.y2;
        return lo > hi ? gfx_result::success : m_w.vline(x, lo, hi);
    }
};

// A quad sector (start and sweep on multiples of 90 degrees) as at most a
// few rectangles: each of ellipse_sector's 8 angle classes (the east, south,
// west and north rays, and the open quadrants between them) is a rectangle
// of the box, and neighbors in the sweep merge. A quarter arc is one
// rectangle (plus the center pixel, when it starts east on an odd x odd box).
// Writes the rectangles to out (room for 8) and returns how many.
inline int quad_sector_rects(const srect16& r, int qs, int qw, srect16* out_bounds) {
    // the zones of ellipse_sector::quad_spans, as pixel ranges
    const int32_t xc2 = int32_t(r.x1) + r.x2, yc2 = int32_t(r.y1) + r.y2;
    const int32_t xneg = math::floor_div<int32_t>(xc2 - 1, 2), xpos = math::floor_div<int32_t>(xc2, 2) + 1;
    const int32_t yneg = math::floor_div<int32_t>(yc2 - 1, 2), ypos = math::floor_div<int32_t>(yc2, 2) + 1;
    const bool xmid = (xc2 & 1) == 0, ymid = (yc2 & 1) == 0;  // a center column / row exists
    const int32_t xm = xc2 / 2, ym = yc2 / 2;                   // exact when they exist
    int n = 0;
    auto add = [&](bool exists, int32_t xa, int32_t xb, int32_t ya, int32_t yb) {
        if (!exists || xa > xb || ya > yb) return;
        srect16 k{int16_t(xa), int16_t(ya), int16_t(xb), int16_t(yb)};
        // merge with an earlier rectangle when the union is a rectangle
        for (int i = 0; i < n; ++i) {
            srect16& o = out_bounds[i];
            if (o.x1 == k.x1 && o.x2 == k.x2 && (o.y2 + 1 == k.y1 || k.y2 + 1 == o.y1)) {
                o.y1 = o.y1 < k.y1 ? o.y1 : k.y1;
                o.y2 = o.y2 > k.y2 ? o.y2 : k.y2;
                return;
            }
            if (o.y1 == k.y1 && o.y2 == k.y2 && (o.x2 + 1 == k.x1 || k.x2 + 1 == o.x1)) {
                o.x1 = o.x1 < k.x1 ? o.x1 : k.x1;
                o.x2 = o.x2 > k.x2 ? o.x2 : k.x2;
                return;
            }
        }
        out_bounds[n++] = k;
    };
    for (int i = 0; i < qw; ++i) {
        switch ((qs + i) & 7) {
            case 0: add(ymid, xmid ? xm : xpos, r.x2, ym, ym); break;  // east ray, with the center
            case 1: add(true, xpos, r.x2, ypos, r.y2); break;
            case 2: add(xmid, xm, xm, ypos, r.y2); break;
            case 3: add(true, r.x1, xneg, ypos, r.y2); break;
            case 4: add(ymid, r.x1, xneg, ym, ym); break;
            case 5: add(true, r.x1, xneg, r.y1, yneg); break;
            case 6: add(xmid, xm, xm, r.y1, yneg); break;
            default: add(true, xpos, r.x2, r.y1, yneg); break;
        }
    }
    // a second pass catches merges that only became possible after a later
    // piece filled a gap (three-quarter arcs)
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            srect16& a = out_bounds[i];
            const srect16& b = out_bounds[j];
            const bool vert = a.x1 == b.x1 && a.x2 == b.x2 && (a.y2 + 1 == b.y1 || b.y2 + 1 == a.y1);
            const bool horz = a.y1 == b.y1 && a.y2 == b.y2 && (a.x2 + 1 == b.x1 || b.x2 + 1 == a.x1);
            if (!vert && !horz) continue;
            a = srect16(a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1, a.x2 > b.x2 ? a.x2 : b.x2, a.y2 > b.y2 ? a.y2 : b.y2);
            out_bounds[j] = out_bounds[--n];
            j = i;  // start over against the grown rectangle
        }
    }
    return n;
}

// fast_arc / fast_filled_arc
template <typename Writer>
gfx_result fast_arc_impl(Writer& w, const srect16& bounds, int16_t start_angle, int16_t end_angle, bool filled) {
    const int32_t sweep = int32_t(end_angle) - int32_t(start_angle);
    if (sweep <= 0 || !w.visible()) return gfx_result::success;
    const srect16 r = bounds.normalize();
    const bool degenerate = r.x1 == r.x2 || r.y1 == r.y2;
    if (sweep >= 360) {
        if (degenerate) return w.rect(r.x1, r.y1, r.x2, r.y2);
        return draw_round_shape(w, r, r.x2 - r.x1 + 1, r.y2 - r.y1 + 1, filled);
    }
    int s = start_angle % 360;
    if (s < 0) s += 360;
    if (!degenerate && s % 90 == 0 && sweep % 90 == 0) {
        // quarter, half and three-quarter arcs: the shape clipped to a few
        // rectangles, with no per-row sector test. Same pixels as the general
        // path (fast_arc_quadrants checks it against the sector test).
        srect16 rects[8];
        const int n = quad_sector_rects(r, s / 90 * 2, int(sweep / 90 * 2), rects);
        for (int i = 0; i < n; ++i) {
            if (!rects[i].intersects(w.clip())) continue;
            rect_writer<Writer> rw(w, rects[i].crop(w.clip()));
            const gfx_result res = draw_round_shape(rw, r, r.x2 - r.x1 + 1, r.y2 - r.y1 + 1, filled);
            if (res != gfx_result::success) return res;
        }
        return gfx_result::success;
    }
    const ellipse_sector sec(r.x1, r.y1, r.x2 - r.x1 + 1, r.y2 - r.y1 + 1, s, sweep);
    sector_writer<Writer> sw(w, sec, sector_bounds(r, s, sweep));
    if (sw.empty()) return gfx_result::success;
    if (degenerate) {
        // a one-pixel-wide or one-pixel-tall box is its own outline and fill
        const srect16& c = sw.clip();
        for (int y = c.y1; y <= c.y2; ++y) {
            const gfx_result res = sw.hline(r.x1, r.x2, y);
            if (res != gfx_result::success) return res;
        }
        return gfx_result::success;
    }
    return draw_round_shape(sw, r, r.x2 - r.x1 + 1, r.y2 - r.y1 + 1, filled);
}
}  // namespace helpers

/// @brief Drawing routines. See gfx_draw_fast.hpp for the fast_* family.
// The public fast_ draws take an optional clip rectangle (an srect16) as
// their last argument. Clip shapes are for the anti-aliased draws.
#define GFX_FAST_CLIP_RESULT(Clip) helpers::enable_if_t<helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result>
namespace helpers {
// true for a clip a fast_ draw takes; a clip shape is a readable error, and
// anything else isn't a clip (the overload drops out)
template <typename Clip, bool IsClip>
struct fast_clip_check {
    static constexpr bool value = false;
};
template <typename Clip, bool IsClip>
inline constexpr bool fast_clip_check_v = fast_clip_check<Clip, IsClip>::value;
template <typename Clip>
struct fast_clip_check<Clip, true> {
    static_assert(is_rect_clip_v<Clip>, "draw::fast_ routines take a clipping rectangle (srect16) only; clip shapes need the anti-aliased draws");
    static constexpr bool value = true;
};
}  // namespace helpers
namespace draw {

/// @brief Draws one pixel.
/// @param destination the draw destination
/// @param location the pixel
/// @param color the color, in any pixel type
/// @param clip optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_point(Destination& destination, spoint16 location, PixelType color, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    const uint8_t alpha = color.opacity8();
    if (alpha == 0) return gfx_result::success;
    if constexpr (PixelType::has_alpha && is_draw_source_v<Destination>) {
        if (alpha < 255) {
            // translucent: the writer blends
            helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
            return w.pixel(location.x, location.y);
        }
    }
    // opaque: one bounds test and the destination's own point(), with no
    // writer to set up (this is the per-pixel path many fallbacks take)
    const size16 d = destination.dimensions();
    if (location.x < 0 || location.y < 0 || location.x >= int(d.width) || location.y >= int(d.height)) return gfx_result::success;
    if (const srect16* const cp = helpers::clip_rect(clip)) {
        const srect16 c = cp->normalize();
        if (location.x < c.x1 || location.x > c.x2 || location.y < c.y1 || location.y > c.y2) return gfx_result::success;
    }
    typename Destination::pixel_type px;
    if (convert_palette_from(destination, color.opacity8(255), &px) != gfx_result::success) return gfx_result::success;  // no palette: nothing drawn
    return destination.point(point16(uint16_t(location.x), uint16_t(location.y)), px);
}

/// @brief Draws a one-pixel line from (x1,y1) to (x2,y2), both ends included.
/// @param destination the draw destination
/// @param line the endpoints, as a rectangle's two corners
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_line(Destination& destination, const srect16& line, PixelType color, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible()) return gfx_result::success;
    return helpers::fast_line_impl(w, line.x1, line.y1, line.x2, line.y2);
}

/// @brief Draws the outline of a rectangle, one pixel wide.
/// @param destination the draw destination
/// @param bounds the rectangle (inclusive; corners in any order)
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_rectangle(Destination& destination, const srect16& bounds, PixelType color, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible()) return gfx_result::success;
    const srect16 r = bounds.normalize();
    gfx_result res = w.hline(r.x1, r.x2, r.y1);
    if (res != gfx_result::success || r.y1 == r.y2) return res;
    res = w.hline(r.x1, r.x2, r.y2);
    if (res != gfx_result::success || r.y2 - r.y1 < 2) return res;
    res = w.vline(r.x1, r.y1 + 1, r.y2 - 1);
    if (res != gfx_result::success || r.x1 == r.x2) return res;
    return w.vline(r.x2, r.y1 + 1, r.y2 - 1);
}

/// @brief Fills a rectangle.
/// @param destination the draw destination
/// @param bounds the rectangle (inclusive; corners in any order)
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_rectangle(Destination& destination, const srect16& bounds, PixelType color, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    return w.rect(bounds.x1, bounds.y1, bounds.x2, bounds.y2);
}

/// @brief Draws the outline of the ellipse that fits a rectangle, one pixel wide.
/// @param destination the draw destination
/// @param bounds the rectangle the ellipse fits (inclusive; corners in any order)
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_ellipse(Destination& destination, const srect16& bounds, PixelType color, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible()) return gfx_result::success;
    const srect16 r = bounds.normalize();
    if (r.x1 == r.x2 || r.y1 == r.y2) return w.rect(r.x1, r.y1, r.x2, r.y2);
    return helpers::draw_round_shape(w, r, r.x2 - r.x1 + 1, r.y2 - r.y1 + 1, false);
}

/// @brief Fills the ellipse that fits a rectangle.
/// @param destination the draw destination
/// @param bounds the rectangle the ellipse fits (inclusive; corners in any order)
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_ellipse(Destination& destination, const srect16& bounds, PixelType color, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible()) return gfx_result::success;
    const srect16 r = bounds.normalize();
    if (r.x1 == r.x2 || r.y1 == r.y2) return w.rect(r.x1, r.y1, r.x2, r.y2);
    return helpers::draw_round_shape(w, r, r.x2 - r.x1 + 1, r.y2 - r.y1 + 1, true);
}

/// @brief Draws part of the outline of the ellipse that fits a rectangle, one pixel
/// wide: the pixels of fast_ellipse() between two angles.
///
/// Angles are whole degrees with 0 at east (3 o'clock), increasing clockwise
/// on screen, as in 2.x's aa_arc. The arc sweeps clockwise from start_angle to
/// end_angle: a sweep (end_angle - start_angle) of 0 or less draws nothing,
/// and 360 or more draws the whole ellipse. Either angle may be negative or
/// past 360. On an ellipse the angles are parametric, as in SVG and the
/// canvas ellipse() call: 45 degrees is the point (rx*cos 45, ry*sin 45) from
/// the center. On a circle that is the geometric angle.
///
/// A pixel belongs to the arc when its center is at an angle in
/// [start_angle, end_angle), so arcs that split 360 degrees between them
/// draw each pixel of the ellipse once.
/// @param destination the draw destination
/// @param bounds the rectangle the ellipse fits (inclusive; corners in any order)
/// @param color the color, in any pixel type
/// @param start_angle where the arc starts, in degrees
/// @param end_angle where the arc ends, in degrees, clockwise from start_angle
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_arc(Destination& destination, const srect16& bounds, PixelType color, int16_t start_angle, int16_t end_angle, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    return helpers::fast_arc_impl(w, bounds, start_angle, end_angle, false);
}

/// @brief Fills a pie wedge of the ellipse that fits a rectangle: the pixels of
/// fast_filled_ellipse() between two angles. The angles work as they do for
/// fast_arc(). Wedges that split 360 degrees between them fill the ellipse
/// with each pixel written once. A very narrow wedge can miss the center
/// pixel(s): only pixels whose centers fall inside the wedge are drawn.
/// @param destination the draw destination
/// @param bounds the rectangle the ellipse fits (inclusive; corners in any order)
/// @param color the color, in any pixel type
/// @param start_angle where the wedge starts, in degrees
/// @param end_angle where the wedge ends, in degrees, clockwise from start_angle
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_arc(Destination& destination, const srect16& bounds, PixelType color, int16_t start_angle, int16_t end_angle, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    return helpers::fast_arc_impl(w, bounds, start_angle, end_angle, true);
}

/// @brief Draws the outline of a rectangle with rounded corners, one pixel wide.
/// @param destination the draw destination
/// @param bounds the rectangle (inclusive; corners in any order)
/// @param color the color, in any pixel type
/// @param radii the corner radii, horizontal and vertical; clamped to half the
///   rectangle's size (radii at least that large draw an ellipse)
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_rounded_rectangle(Destination& destination, const srect16& bounds, PixelType color, ssize16 radii, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible()) return gfx_result::success;
    const srect16 r = bounds.normalize();
    const int wd = r.x2 - r.x1 + 1, ht = r.y2 - r.y1 + 1;
    int a = radii.width > 0 ? radii.width * 2 : 0, b = radii.height > 0 ? radii.height * 2 : 0;
    if (a > wd) a = wd;
    if (b > ht) b = ht;
    if (a < 2 || b < 2) return fast_rectangle(destination, r, color, clip);
    return helpers::draw_round_shape(w, r, a, b, false);
}
/// @brief Draws the outline of a rectangle with rounded corners of one radius.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param radius the radius
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_rounded_rectangle(Destination& destination, const srect16& bounds, PixelType color, int16_t radius, const Clip& clip = Clip()) {
    return fast_rounded_rectangle(destination, bounds, color, ssize16(radius, radius), clip);
}

/// @brief Fills a rectangle with rounded corners.
/// @param destination the draw destination
/// @param bounds the rectangle (inclusive; corners in any order)
/// @param color the color, in any pixel type
/// @param radii the corner radii, horizontal and vertical; clamped to half the
///   rectangle's size (radii at least that large fill an ellipse)
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_rounded_rectangle(Destination& destination, const srect16& bounds, PixelType color, ssize16 radii, const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    helpers::solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible()) return gfx_result::success;
    const srect16 r = bounds.normalize();
    const int wd = r.x2 - r.x1 + 1, ht = r.y2 - r.y1 + 1;
    int a = radii.width > 0 ? radii.width * 2 : 0, b = radii.height > 0 ? radii.height * 2 : 0;
    if (a > wd) a = wd;
    if (b > ht) b = ht;
    if (a < 2 || b < 2) return w.rect(r.x1, r.y1, r.x2, r.y2);
    return helpers::draw_round_shape(w, r, a, b, true);
}
/// @brief Fills a rectangle with rounded corners of one radius.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param radius the radius
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_rounded_rectangle(Destination& destination, const srect16& bounds, PixelType color, int16_t radius, const Clip& clip = Clip()) {
    return fast_filled_rounded_rectangle(destination, bounds, color, ssize16(radius, radius), clip);
}

// Unsigned overloads, as in gfx 2.x: each takes a rect16 (or point16) and
// forwards to its srect16 (spoint16) twin.

/// @brief fast_point() at an unsigned location.
/// @param destination the draw destination
/// @param location the location
/// @param color the color
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_point(Destination& destination, point16 location, PixelType color, const Clip& clip = Clip()) {
    return fast_point(destination, (spoint16)location, color, clip);
}
/// @brief fast_line() with unsigned endpoints.
/// @param destination the draw destination
/// @param line the line
/// @param color the color
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_line(Destination& destination, const rect16& line, PixelType color, const Clip& clip = Clip()) {
    return fast_line(destination, (srect16)line, color, clip);
}
/// @brief fast_rectangle() with an unsigned rectangle.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_rectangle(Destination& destination, const rect16& bounds, PixelType color, const Clip& clip = Clip()) {
    return fast_rectangle(destination, (srect16)bounds, color, clip);
}
/// @brief fast_filled_rectangle() with an unsigned rectangle.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_rectangle(Destination& destination, const rect16& bounds, PixelType color, const Clip& clip = Clip()) {
    return fast_filled_rectangle(destination, (srect16)bounds, color, clip);
}
/// @brief fast_ellipse() with an unsigned rectangle.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_ellipse(Destination& destination, const rect16& bounds, PixelType color, const Clip& clip = Clip()) {
    return fast_ellipse(destination, (srect16)bounds, color, clip);
}
/// @brief fast_filled_ellipse() with an unsigned rectangle.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_ellipse(Destination& destination, const rect16& bounds, PixelType color, const Clip& clip = Clip()) {
    return fast_filled_ellipse(destination, (srect16)bounds, color, clip);
}
/// @brief fast_arc() with an unsigned rectangle.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param start_angle the start, in degrees
/// @param end_angle the end, in degrees
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_arc(Destination& destination, const rect16& bounds, PixelType color, int16_t start_angle, int16_t end_angle, const Clip& clip = Clip()) {
    return fast_arc(destination, (srect16)bounds, color, start_angle, end_angle, clip);
}
/// @brief fast_filled_arc() with an unsigned rectangle.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param start_angle the start, in degrees
/// @param end_angle the end, in degrees
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_arc(Destination& destination, const rect16& bounds, PixelType color, int16_t start_angle, int16_t end_angle, const Clip& clip = Clip()) {
    return fast_filled_arc(destination, (srect16)bounds, color, start_angle, end_angle, clip);
}
/// @brief fast_rounded_rectangle() with an unsigned rectangle.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param radii the radii
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_rounded_rectangle(Destination& destination, const rect16& bounds, PixelType color, ssize16 radii, const Clip& clip = Clip()) {
    return fast_rounded_rectangle(destination, (srect16)bounds, color, radii, clip);
}
/// @brief fast_rounded_rectangle() with an unsigned rectangle and one radius.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param radius the radius
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_rounded_rectangle(Destination& destination, const rect16& bounds, PixelType color, int16_t radius, const Clip& clip = Clip()) {
    return fast_rounded_rectangle(destination, (srect16)bounds, color, radius, clip);
}
/// @brief fast_filled_rounded_rectangle() with an unsigned rectangle.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param radii the radii
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_rounded_rectangle(Destination& destination, const rect16& bounds, PixelType color, ssize16 radii, const Clip& clip = Clip()) {
    return fast_filled_rounded_rectangle(destination, (srect16)bounds, color, radii, clip);
}
/// @brief fast_filled_rounded_rectangle() with an unsigned rectangle and one radius.
/// @param destination the draw destination
/// @param bounds the bounding rectangle
/// @param color the color
/// @param radius the radius
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_rounded_rectangle(Destination& destination, const rect16& bounds, PixelType color, int16_t radius, const Clip& clip = Clip()) {
    return fast_filled_rounded_rectangle(destination, (srect16)bounds, color, radius, clip);
}

}  // namespace draw

namespace helpers {
// the polyline and polygon draws on any path indexable to spoint16 (RAM or PROGMEM)
template <typename Destination, typename PixelType, typename Path>
gfx_result fast_polyline(Destination& destination, const Path& path, PixelType color, const srect16* clip) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible() || path.empty()) return gfx_result::success;
    if (path.size() == 1) {
        const spoint16 p = path[0];
        return w.pixel(p.x, p.y);
    }
    // each segment leaves off its end pixel, which the next one starts with
    spoint16 a = path[0];
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const spoint16 b = path[i + 1];
        const gfx_result r = fast_line_impl(w, a.x, a.y, b.x, b.y, false);
        a = b;
        if (r != gfx_result::success) return r;
    }
    const spoint16 last = path[path.size() - 1];
    return w.pixel(last.x, last.y);
}

template <typename Destination, typename PixelType, typename Path>
gfx_result fast_polygon(Destination& destination, const Path& path, PixelType color, const srect16* clip) {
    if (path.size() < 3) return fast_polyline(destination, path, color, clip);
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible()) return gfx_result::success;
    // every edge leaves off its end pixel, which the next edge starts with
    for (size_t i = 0; i < path.size(); ++i) {
        const spoint16 a = path[i], b = path[i + 1 == path.size() ? 0 : i + 1];
        const gfx_result r = fast_line_impl(w, a.x, a.y, b.x, b.y, false);
        if (r != gfx_result::success) return r;
    }
    return gfx_result::success;
}

template <typename Destination, typename PixelType, typename Path>
gfx_result fast_filled_polygon(Destination& destination, const Path& path, PixelType color, fill_rule rule, const srect16* clip) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    const size_t n = path.size();
    if (n < 3) return gfx_result::success;
    solid_writer<Destination, PixelType> w(destination, color, helpers::clip_rect(clip));
    if (!w.visible()) return gfx_result::success;
    srect16 pr = path.bounds();
    if (!pr.intersects(w.clip())) return gfx_result::success;
    pr = pr.crop(w.clip());
    const Path& pts = path;
    // each row's crossings, sorted by (x, edge): a small fixed buffer, so each
    // edge's crossing is computed once per row. A row with more crossings
    // than fit falls back to the zero-storage walk (O(points) per crossing).
    constexpr int k_buf = 16;
    int32_t cx[k_buf];
    int8_t cdir[k_buf];
    for (int py = pr.y1; py <= pr.y2; ++py) {
        const int32_t ys16 = math::fx_from_int<16>(int32_t(py)) + math::fx_half<16>;  // pixel center
        int winding = 0, parity = 0;
        int32_t xs = 0;
        // one crossing, in order: fills the pixels whose centers (x + 0.5) are
        // in [xs, x) when the span ends
        auto cross = [&](int32_t x, int dir) -> gfx_result {
            bool was_in, now_in;
            if (rule == fill_rule::even_odd) {
                was_in = parity != 0;
                parity ^= 1;
                now_in = parity != 0;
            } else {
                was_in = winding != 0;
                winding += dir;
                now_in = winding != 0;
            }
            if (!was_in && now_in) {
                xs = x;
            } else if (was_in && !now_in) {
                const int px0 = int(math::fx_ceil<8>(xs - math::fx_half<8>));
                const int px1 = int(math::fx_floor<8>(x - math::fx_half<8> - 1));
                if (px0 <= px1) return w.hline(px0, px1, py);
            }
            return gfx_result::success;
        };
        int count = 0;
        bool fits = true;
        for (size_t i = 0; i < n; ++i) {
            const spoint16 a = pts[i];
            const spoint16 b = pts[(i + 1 == n) ? 0 : i + 1];
            const bool a_above = math::fx_from_int<16>(int32_t(a.y)) < ys16;
            if (a_above == (math::fx_from_int<16>(int32_t(b.y)) < ys16)) continue;
            if (count == k_buf) {
                fits = false;
                break;
            }
            // edges come in index order, so equal x keeps edge order
            const int32_t x = poly_edge_x(a, b, ys16);
            int at = count;
            while (at > 0 && cx[at - 1] > x) {
                cx[at] = cx[at - 1];
                cdir[at] = cdir[at - 1];
                --at;
            }
            cx[at] = x;
            cdir[at] = int8_t(a_above ? 1 : -1);
            ++count;
        }
        if (fits) {
            for (int c = 0; c < count; ++c) {
                const gfx_result r = cross(cx[c], cdir[c]);
                if (r != gfx_result::success) return r;
            }
            continue;
        }
        int32_t last_x = INT32_MIN;
        int last_edge = -1;
        for (;;) {
            int32_t x = 0;
            int edge = 0, dir = 0;
            if (!poly_next_crossing(pts, n, ys16, last_x, last_edge, &x, &edge, &dir)) break;
            last_x = x;
            last_edge = edge;
            const gfx_result r = cross(x, dir);
            if (r != gfx_result::success) return r;
        }
    }
    return gfx_result::success;
}
}  // namespace helpers

namespace draw {
/// @brief Draws connected one-pixel lines through a path's points, without closing it.
/// Each joint is written once. Segments that cross or double back over each
/// other still overlap there.
/// @param destination the draw destination
/// @param path the points
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_polyline(Destination& destination, const_spath16 path, PixelType color, const Clip& clip = Clip()) {
    return helpers::fast_polyline(destination, path, color, helpers::clip_rect(clip));
}
#ifdef GFX_HAS_PROGMEM
/// @brief The same, for a path over a PROGMEM array.
/// @param destination the draw destination
/// @param path the points
/// @param color the color
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_polyline(Destination& destination, progmem_spath16 path, PixelType color, const Clip& clip = Clip()) {
    return helpers::fast_polyline(destination, path, color, helpers::clip_rect(clip));
}
#endif

/// @brief Draws the closed outline through a path's points, one pixel wide. Each
/// corner is written once. Edges that cross each other still overlap there.
/// @param destination the draw destination
/// @param path the points; the last connects back to the first
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_polygon(Destination& destination, const_spath16 path, PixelType color, const Clip& clip = Clip()) {
    return helpers::fast_polygon(destination, path, color, helpers::clip_rect(clip));
}
#ifdef GFX_HAS_PROGMEM
/// @brief The same, for a path over a PROGMEM array.
/// @param destination the draw destination
/// @param path the points
/// @param color the color
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_polygon(Destination& destination, progmem_spath16 path, PixelType color, const Clip& clip = Clip()) {
    return helpers::fast_polygon(destination, path, color, helpers::clip_rect(clip));
}
#endif

/// @brief Fills the polygon through a path's points. Pixels whose centers are inside
/// the shape are filled. No memory is allocated. Each row's crossings go in a
/// 16-entry stack buffer (112 bytes), so the cost is O(points) per row; a row
/// with more crossings falls back to an O(points^2) walk with no storage.
/// @param destination the draw destination
/// @param path the points; the last connects back to the first
/// @param color the color, in any pixel type
/// @param rule how overlapping and self-intersecting areas are decided
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_polygon(Destination& destination, const_spath16 path, PixelType color, fill_rule rule = fill_rule::non_zero, const Clip& clip = Clip()) {
    return helpers::fast_filled_polygon(destination, path, color, rule, helpers::clip_rect(clip));
}
#ifdef GFX_HAS_PROGMEM
/// @brief The same, for a path over a PROGMEM array.
/// @param destination the draw destination
/// @param path the points
/// @param color the color
/// @param rule how overlapping and self-intersecting areas are decided
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
GFX_FAST_CLIP_RESULT(Clip) fast_filled_polygon(Destination& destination, progmem_spath16 path, PixelType color, fill_rule rule = fill_rule::non_zero, const Clip& clip = Clip()) {
    return helpers::fast_filled_polygon(destination, path, color, rule, helpers::clip_rect(clip));
}
#endif
#undef GFX_FAST_CLIP_RESULT
// draw::fast_icon and draw::icon are in gfx_draw_icon.hpp

// #include "gfx_text.hpp"
// #include "gfx_font.hpp"
//  not entirely sure about the sig, but something like this
// template <typename Destination, typename PixelType>
// gfx_result fast_text(Destination& destination, const srect16& bounds, text_info& info, text_layout& layout, uint8_t rotation, PixelType color,
// font_glyph_cache* font_cache = nullptr, const Clip& clip = Clip())
//  not sure if rotation should be above, or part of text_layout
}  // namespace draw
}  // namespace gfx
#endif
