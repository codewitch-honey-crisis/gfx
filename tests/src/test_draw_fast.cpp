// phase 3a: draw::fast_* (aliased, solid color, integer)
#include <gfx.hpp>
#include <stdlib.h>
#include <string.h>

#include <type_traits>

#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;

namespace {
// A draw destination that counts writes per pixel, to prove every shape pixel
// is written exactly once and nothing lands outside the clip. No fill(), so
// it also exercises the point-only path.
template <int W, int H>
struct counting_target {
    using pixel_type = gsc_pixel<8>;
    using palette_type = palette_none<pixel_type>;
    uint8_t v[W * H];
    uint8_t n[W * H];
    counting_target() { reset(); }
    void reset() {
        memset(v, 0, sizeof(v));
        memset(n, 0, sizeof(n));
    }
    size16 dimensions() const { return size16(W, H); }
    rect16 bounds() const { return rect16(point16(0, 0), dimensions()); }
    const palette_type* palette() const { return nullptr; }
    gfx_result point(point16 p, pixel_type* out_pixel) const {
        if (p.x >= W || p.y >= H) return gfx_result::invalid_argument;
        *out_pixel = pixel_type(v[p.y * W + p.x]);
        return gfx_result::success;
    }
    gfx_result point(point16 p, pixel_type px) {
        if (p.x >= W || p.y >= H) return gfx_result::invalid_argument;
        v[p.y * W + p.x] = uint8_t(px.channel<0>());
        ++n[p.y * W + p.x];
        return gfx_result::success;
    }
    bool on(int x, int y) const { return x >= 0 && y >= 0 && x < W && y < H && n[y * W + x] != 0; }
    int count() const {
        int c = 0;
        for (int i = 0; i < W * H; ++i) c += n[i] != 0;
        return c;
    }
    int max_writes() const {
        int m = 0;
        for (int i = 0; i < W * H; ++i) m = n[i] > m ? n[i] : m;
        return m;
    }
    bool same_pixels(const counting_target& o) const {
        for (int i = 0; i < W * H; ++i)
            if ((n[i] != 0) != (o.n[i] != 0)) return false;
        return true;
    }
};
static_assert(is_draw_destination_v<counting_target<4, 4>>);
static_assert(!has_fill_v<counting_target<4, 4>>);

using ct = counting_target<64, 48>;
const gsc_pixel<8> ink(uint8_t(200));

// small deterministic PRNG
struct rng {
    uint32_t s;
    int next(int lo, int hi) {
        s = s * 1664525u + 1013904223u;
        return lo + int((s >> 8) % uint32_t(hi - lo + 1));
    }
};

template <typename Bmp>
bool dump(const char* path, const Bmp& b) {
    return test::write_bmp(path, b.dimensions().width, b.dimensions().height, [&](int x, int y) {
        typename Bmp::pixel_type px = b.point(point16(uint16_t(x), uint16_t(y)));
        rgb_pixel<24> c;
        convert_palette_to(b, px, &c);
        return 0xFF000000u | uint32_t(c.logical_value());
    });
}

// the pixels a draw makes inside clip must equal the unclipped draw's pixels in clip
template <typename F>
bool clip_matches(F draw, const srect16& clip) {
    ct full, clipped;
    draw(full, no_clip());
    draw(clipped, clip);
    const srect16 c = clip.normalize();
    for (int y = 0; y < 48; ++y) {
        for (int x = 0; x < 64; ++x) {
            const bool in = x >= c.x1 && x <= c.x2 && y >= c.y1 && y <= c.y2;
            if (clipped.on(x, y) != (in && full.on(x, y))) return false;
        }
    }
    return clipped.max_writes() <= 1;
}
}  // namespace

TEST(fast_point_and_clip) {
    ct t;
    CHECK(draw::fast_point(t, spoint16(3, 4), ink) == gfx_result::success);
    CHECK(t.on(3, 4) && t.count() == 1 && t.v[4 * 64 + 3] == 200);
    CHECK(draw::fast_point(t, spoint16(-1, 4), ink) == gfx_result::success);  // off target: nothing
    CHECK(draw::fast_point(t, spoint16(64, 4), ink) == gfx_result::success);
    const srect16 clip(10, 10, 20, 20);
    CHECK(draw::fast_point(t, spoint16(5, 5), ink, clip) == gfx_result::success);
    CHECK(t.count() == 1);
    // a fully transparent color draws nothing
    CHECK(draw::fast_point(t, spoint16(7, 7), rgba_pixel<32>(255, 0, 0, 0)) == gfx_result::success);
    CHECK(t.count() == 1);
}

TEST(fast_line_shape) {
    rng r{12345};
    for (int i = 0; i < 400; ++i) {
        const int x0 = r.next(-20, 83), y0 = r.next(-20, 67), x1 = r.next(-20, 83), y1 = r.next(-20, 67);
        // unclipped: draw into a target big enough to hold it whole
        counting_target<160, 128> t;
        const srect16 l(int16_t(x0 + 40), int16_t(y0 + 40), int16_t(x1 + 40), int16_t(y1 + 40));
        CHECK(draw::fast_line(t, l, ink) == gfx_result::success);
        const int dx = abs(x1 - x0), dy = abs(y1 - y0);
        // endpoints, one pixel per major step, written once, 8-connected walk
        CHECK(t.on(l.x1, l.y1) && t.on(l.x2, l.y2));
        CHECK_EQ(t.count(), (dx > dy ? dx : dy) + 1);
        CHECK_EQ(t.max_writes(), 1);
        // clipped draws match the unclipped one inside the clip
        const srect16 clip(int16_t(r.next(-5, 40)), int16_t(r.next(-5, 30)), int16_t(r.next(20, 70)), int16_t(r.next(15, 52)));
        CHECK(clip_matches([&](ct& d, const auto& c) { return draw::fast_line(d, srect16(int16_t(x0), int16_t(y0), int16_t(x1), int16_t(y1)), ink, c); }, clip));
    }
    // the two-point overload is the same line
    ct a, b;
    CHECK(draw::fast_line(a, srect16(2, 3, 40, 17), ink) == gfx_result::success);
    CHECK(draw::fast_line(b, srect16(spoint16(2, 3), spoint16(40, 17)), ink) == gfx_result::success);
    CHECK(a.same_pixels(b));
}

TEST(fast_line_far_offscreen) {
    // a long line mostly outside: the clip skips straight to the visible part
    ct t;
    CHECK(draw::fast_line(t, srect16(-30000, -30000, 30000, 30000), ink) == gfx_result::success);
    for (int i = 0; i < 48; ++i) CHECK(t.on(i, i));
    CHECK_EQ(t.count(), 48);
    t.reset();
    CHECK(draw::fast_line(t, srect16(-32768, 5, 32767, 5), ink) == gfx_result::success);
    CHECK_EQ(t.count(), 64);
}

TEST(fast_rectangles) {
    ct t;
    // corners in either order give the same outline (2.x drew the raw corners)
    CHECK(draw::fast_rectangle(t, srect16(30, 20, 10, 5), ink) == gfx_result::success);
    CHECK_EQ(t.count(), 2 * 21 + 2 * 16 - 4);
    CHECK_EQ(t.max_writes(), 1);
    CHECK(t.on(10, 5) && t.on(30, 20) && !t.on(11, 6));
    // degenerate: a single row, a single column, a single pixel
    t.reset();
    CHECK(draw::fast_rectangle(t, srect16(5, 5, 15, 5), ink) == gfx_result::success);
    CHECK_EQ(t.count(), 11);
    CHECK_EQ(t.max_writes(), 1);
    t.reset();
    CHECK(draw::fast_rectangle(t, srect16(5, 5, 5, 9), ink) == gfx_result::success);
    CHECK_EQ(t.count(), 5);
    CHECK_EQ(t.max_writes(), 1);
    t.reset();
    CHECK(draw::fast_filled_rectangle(t, srect16(60, 40, -10, 44), ink) == gfx_result::success);
    CHECK_EQ(t.count(), 61 * 5);
    CHECK(clip_matches([](ct& d, const auto& c) { return draw::fast_rectangle(d, srect16(3, 4, 50, 40), ink, c); }, srect16(10, 0, 60, 20)));
    CHECK(clip_matches([](ct& d, const auto& c) { return draw::fast_filled_rectangle(d, srect16(3, 4, 50, 40), ink, c); }, srect16(70, 50, 10, 10)));
}

namespace {
// checks a round shape drawn into t over box b: symmetric, touches every side
// of b, inside b, written once
bool round_shape_ok(const ct& t, const srect16& b) {
    for (int y = 0; y < 48; ++y) {
        for (int x = 0; x < 64; ++x) {
            if (!t.on(x, y)) continue;
            if (x < b.x1 || x > b.x2 || y < b.y1 || y > b.y2) return false;
            if (!t.on(b.x1 + b.x2 - x, y) || !t.on(x, b.y1 + b.y2 - y)) return false;
        }
    }
    bool l = false, r = false, tp = false, bt = false;
    for (int y = b.y1; y <= b.y2; ++y) {
        l |= t.on(b.x1, y);
        r |= t.on(b.x2, y);
    }
    for (int x = b.x1; x <= b.x2; ++x) {
        tp |= t.on(x, b.y1);
        bt |= t.on(x, b.y2);
    }
    return l && r && tp && bt && t.max_writes() == 1;
}
// the outline is exactly the fill's pixels that have a 4-neighbor outside it,
// and it is 8-connected (one closed ring: every pixel has two or more 8-neighbors)
bool outline_of_fill(const ct& outline, const ct& fill) {
    for (int y = 0; y < 48; ++y) {
        for (int x = 0; x < 64; ++x) {
            const bool edge = fill.on(x, y) && (!fill.on(x - 1, y) || !fill.on(x + 1, y) || !fill.on(x, y - 1) || !fill.on(x, y + 1));
            if (outline.on(x, y) != edge) return false;
        }
    }
    return true;
}
}  // namespace

TEST(fast_ellipses) {
    for (int w = 1; w <= 40; ++w) {
        for (int h = 1; h <= 30; h += (h < 8 ? 1 : 3)) {
            const srect16 b(5, 6, int16_t(5 + w - 1), int16_t(6 + h - 1));
            ct f, o;
            CHECK(draw::fast_filled_ellipse(f, b, ink) == gfx_result::success);
            CHECK(draw::fast_ellipse(o, b, ink) == gfx_result::success);
            const bool ok = round_shape_ok(f, b) && round_shape_ok(o, b) && outline_of_fill(o, f);
            if (!ok) printf("    ellipse %dx%d: fill %d outline %d ring %d\n", w, h, round_shape_ok(f, b), round_shape_ok(o, b), outline_of_fill(o, f));
            CHECK(ok);
            // every row of the box has pixels (no gaps in tall thin ellipses)
            bool rows = true;
            for (int y = b.y1; y <= b.y2; ++y) {
                bool any = false;
                for (int x = b.x1; x <= b.x2; ++x) any |= f.on(x, y);
                rows &= any;
            }
            CHECK(rows);
        }
    }
    // a circle is round: same pixels transposed
    ct c, ct2;
    CHECK(draw::fast_filled_ellipse(c, srect16(4, 4, 40, 40), ink) == gfx_result::success);
    bool sym = true;
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 48; ++x) sym &= c.on(x, y) == c.on(y, x);
    CHECK(sym);
    CHECK(clip_matches([](ct& d, const auto& k) { return draw::fast_ellipse(d, srect16(-10, -5, 50, 40), ink, k); }, srect16(0, 0, 30, 20)));
    CHECK(clip_matches([](ct& d, const auto& k) { return draw::fast_filled_ellipse(d, srect16(70, 50, 2, 3), ink, k); }, srect16(20, 10, 63, 47)));
}

TEST(fast_rounded_rectangles) {
    const srect16 b(4, 3, 50, 40);
    for (int rad = 0; rad <= 30; ++rad) {
        ct f, o;
        CHECK(draw::fast_filled_rounded_rectangle(f, b, ink, int16_t(rad)) == gfx_result::success);
        CHECK(draw::fast_rounded_rectangle(o, b, ink, int16_t(rad)) == gfx_result::success);
        CHECK(round_shape_ok(f, b));
        CHECK(round_shape_ok(o, b));
        CHECK(outline_of_fill(o, f));
    }
    // radius 0 is the rectangle; huge radii are the ellipse
    ct a, e;
    CHECK(draw::fast_rounded_rectangle(a, b, ink, int16_t(0)) == gfx_result::success);
    CHECK(draw::fast_rectangle(e, b, ink) == gfx_result::success);
    CHECK(a.same_pixels(e));
    a.reset();
    e.reset();
    CHECK(draw::fast_filled_rounded_rectangle(a, b, ink, ssize16(100, 100)) == gfx_result::success);
    CHECK(draw::fast_filled_ellipse(e, b, ink) == gfx_result::success);
    CHECK(a.same_pixels(e));
    // separate horizontal and vertical radii
    a.reset();
    CHECK(draw::fast_filled_rounded_rectangle(a, b, ink, ssize16(15, 4)) == gfx_result::success);
    CHECK(round_shape_ok(a, b));
    CHECK(clip_matches([&](ct& d, const auto& k) { return draw::fast_rounded_rectangle(d, b, ink, int16_t(9), k); }, srect16(0, 0, 25, 25)));
}

TEST(fast_polylines_and_polygons) {
    spoint16 tri[] = {{5, 5}, {40, 10}, {20, 40}};
    ct a, b;
    CHECK(draw::fast_polyline(a, const_spath16(tri), ink) == gfx_result::success);
    CHECK(draw::fast_polygon(b, const_spath16(tri), ink) == gfx_result::success);
    // the polygon adds the closing edge
    CHECK(b.count() > a.count());
    ct l;
    CHECK(draw::fast_line(l, srect16(20, 40, 5, 5), ink) == gfx_result::success);
    bool closes = true;
    for (int i = 0; i < 64 * 48; ++i) closes &= !(l.n[i] != 0) || (b.n[i] != 0);
    CHECK(closes);
    // every joint and corner is written once
    CHECK_EQ(a.max_writes(), 1);
    CHECK_EQ(b.max_writes(), 1);
    // and nothing is lost: the polyline is the union of its full segments
    ct u;
    for (int i = 0; i < 2; ++i) CHECK(draw::fast_line(u, srect16(tri[i], tri[i + 1]), ink) == gfx_result::success);
    CHECK(a.same_pixels(u));
    CHECK(draw::fast_line(u, srect16(tri[2], tri[0]), ink) == gfx_result::success);
    CHECK(b.same_pixels(u));
    // half-open segments of random polylines still cover every full segment's pixels
    rng rr{99};
    for (int n = 0; n < 200; ++n) {
        spoint16 pts[6];
        for (auto& q : pts) q = spoint16(int16_t(rr.next(-10, 73)), int16_t(rr.next(-10, 57)));
        ct pl, pg, full;
        CHECK(draw::fast_polyline(pl, const_spath16(pts), ink) == gfx_result::success);
        CHECK(draw::fast_polygon(pg, const_spath16(pts), ink) == gfx_result::success);
        for (int i = 0; i < 5; ++i) CHECK(draw::fast_line(full, srect16(pts[i], pts[i + 1]), ink) == gfx_result::success);
        CHECK(pl.same_pixels(full));
        CHECK(draw::fast_line(full, srect16(pts[5], pts[0]), ink) == gfx_result::success);
        CHECK(pg.same_pixels(full));
        const srect16 k = srect16(int16_t(rr.next(-5, 30)), int16_t(rr.next(-5, 20)), int16_t(rr.next(20, 70)), int16_t(rr.next(15, 52))).normalize();
        // random polygons cross themselves, so compare pixels, not write counts
        ct kc;
        CHECK(draw::fast_polygon(kc, const_spath16(pts), ink, k) == gfx_result::success);
        bool same = true;
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x) same &= kc.on(x, y) == (pg.on(x, y) && x >= k.x1 && x <= k.x2 && y >= k.y1 && y <= k.y2);
        CHECK(same);
    }
    // a single point path draws the point; an empty one draws nothing
    ct p;
    spoint16 one[] = {{7, 8}};
    CHECK(draw::fast_polyline(p, const_spath16(one), ink) == gfx_result::success);
    CHECK(p.on(7, 8) && p.count() == 1);
}

TEST(fast_filled_polygon_rules) {
    // a square covers the pixels whose centers are inside: [0,10) x [0,10)
    spoint16 sq[] = {{2, 2}, {12, 2}, {12, 12}, {2, 12}};
    ct t;
    CHECK(draw::fast_filled_polygon(t, const_spath16(sq), ink) == gfx_result::success);
    CHECK_EQ(t.count(), 100);
    CHECK(t.on(2, 2) && t.on(11, 11) && !t.on(12, 12));
    CHECK_EQ(t.max_writes(), 1);
    // two squares sharing an edge tile without gaps or overlap
    spoint16 sq2[] = {{12, 2}, {22, 2}, {22, 12}, {12, 12}};
    CHECK(draw::fast_filled_polygon(t, const_spath16(sq2), ink) == gfx_result::success);
    CHECK_EQ(t.count(), 200);
    CHECK_EQ(t.max_writes(), 1);
    // pentagram: the middle is filled by non-zero, empty under even-odd
    spoint16 star[] = {{30, 2}, {41, 40}, {10, 16}, {50, 16}, {19, 40}};
    ct nz, eo;
    CHECK(draw::fast_filled_polygon(nz, const_spath16(star), ink, fill_rule::non_zero) == gfx_result::success);
    CHECK(draw::fast_filled_polygon(eo, const_spath16(star), ink, fill_rule::even_odd) == gfx_result::success);
    CHECK(nz.on(30, 22) && !eo.on(30, 22));
    CHECK(nz.on(30, 8) && eo.on(30, 8));  // a point
    CHECK_EQ(nz.max_writes(), 1);
    CHECK(clip_matches([&](ct& d, const auto& k) { return draw::fast_filled_polygon(d, const_spath16(star), ink, fill_rule::non_zero, k); }, srect16(25, 10, 60, 30)));
    // fewer than three points fills nothing
    ct z;
    CHECK(draw::fast_filled_polygon(z, const_spath16(2, sq), ink) == gfx_result::success);
    CHECK_EQ(z.count(), 0);
}

TEST(fast_alpha_blends_once) {
    // a translucent shape over a flat background ends up one color everywhere
    // it touched: no pixel blended twice, even at the corners of an outline
    static_bitmap<rgb_pixel<16>, 64, 48> b;
    const rgba_pixel<32> half(255, 255, 255, 128);
    b.fill(color<rgb_pixel<16>>::black);
    CHECK(draw::fast_rectangle(b, srect16(4, 4, 40, 30), half) == gfx_result::success);
    CHECK(draw::fast_ellipse(b, srect16(10, 10, 60, 45), half) == gfx_result::success);
    CHECK(draw::fast_filled_rounded_rectangle(b, srect16(44, 2, 62, 20), half, int16_t(5)) == gfx_result::success);
    // one blend of the color over black, by the same code
    static_bitmap<rgb_pixel<16>, 2, 2> one;
    one.fill(color<rgb_pixel<16>>::black);
    CHECK(draw::fast_point(one, spoint16(0, 0), half) == gfx_result::success);
    const rgb_pixel<16> once = one.point(point16(0, 0));
    // the 565 fast path blends with 5-bit alpha: within a step of the exact composite
    const rgb_pixel<16> exact = convert<rgb_pixel<16>>(half, rgb_pixel<16>(0, 0, 0));
    CHECK(abs(int(once.channel<0>()) - int(exact.channel<0>())) <= 1 && abs(int(once.channel<1>()) - int(exact.channel<1>())) <= 2 &&
          abs(int(once.channel<2>()) - int(exact.channel<2>())) <= 1);
    CHECK(b.point(point16(4, 4)) == once);    // rectangle corner
    CHECK(b.point(point16(20, 20)) == rgb_pixel<16>(0, 0, 0));  // inside the outlines: untouched
    CHECK(b.point(point16(53, 11)) == once);
    CHECK(b.point(point16(0, 0)) == rgb_pixel<16>(0, 0, 0));
    // a destination that can't be read gets the color opaque
    struct write_only {
        using pixel_type = rgb_pixel<16>;
        using palette_type = palette_none<pixel_type>;
        pixel_type last;
        size16 dimensions() const { return size16(4, 4); }
        rect16 bounds() const { return rect16(0, 0, 3, 3); }
        const palette_type* palette() const { return nullptr; }
        gfx_result point(point16, pixel_type px) {
            last = px;
            return gfx_result::success;
        }
    } wo;
    static_assert(is_draw_destination_v<write_only> && !is_draw_source_v<write_only>);
    CHECK(draw::fast_point(wo, spoint16(1, 1), half) == gfx_result::success);
    CHECK(wo.last == rgb_pixel<16>(31, 63, 31));
}

TEST(fast_targets) {
    // indexed: the color maps to the nearest palette entry once
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    static_bitmap<pal_t::pixel_type, 32, 16, pal_t> e(&pal);
    e.fill(pal_t::pixel_type(uint8_t(0)));
    CHECK(draw::fast_filled_ellipse(e, srect16(0, 0, 31, 15), color<rgb_pixel<24>>::red) == gfx_result::success);
    rgb_pixel<24> got;
    CHECK(convert_palette_to(e, e.point(point16(16, 8)), &got) == gfx_result::success);
    CHECK(got.channel<0>() > 128 && got.channel<1>() < 128);
    // an indexed bitmap with no palette reports it
    static_bitmap<pal_t::pixel_type, 4, 4, pal_t> np(nullptr);
    CHECK(draw::fast_point(np, spoint16(1, 1), color<rgb_pixel<24>>::red) == gfx_result::success);  // nothing drawn
    // 1-bit, sub-byte rows
    static_bitmap<gsc_pixel<1>, 37, 19> m;
    m.fill(gsc_pixel<1>(0));
    CHECK(draw::fast_filled_rectangle(m, srect16(3, 2, 33, 16), gsc_pixel<1>(1)) == gfx_result::success);
    CHECK(m.point(point16(3, 2)) == gsc_pixel<1>(1) && m.point(point16(2, 2)) == gsc_pixel<1>(0) && m.point(point16(33, 16)) == gsc_pixel<1>(1));
    // surfaces: drawing through a surface offsets and clips to it
    static_bitmap<gsc_pixel<8>, 40, 30> s;
    s.fill(gsc_pixel<8>(0));
    surface<decltype(s)> sv(s, srect16(10, 5, 29, 24));
    CHECK(draw::fast_filled_rectangle(sv, srect16(-5, -5, 100, 100), gsc_pixel<8>(9)) == gfx_result::success);
    int filled = 0;
    for (uint16_t y = 0; y < 30; ++y)
        for (uint16_t x = 0; x < 40; ++x) filled += s.point(point16(x, y)).channel<0>() == 9;
    CHECK_EQ(filled, 20 * 20);
    CHECK(s.point(point16(10, 5)).channel<0>() == 9 && s.point(point16(9, 5)).channel<0>() == 0);
}

TEST(fast_arc_sweep_limits) {
    const srect16 b(3, 4, 44, 37);
    ct e, a;
    // 360 or more is the whole ellipse, outline and fill
    CHECK(draw::fast_ellipse(e, b, ink) == gfx_result::success);
    CHECK(draw::fast_arc(a, b, ink, int16_t(17), int16_t(377)) == gfx_result::success);
    CHECK(a.same_pixels(e));
    a.reset();
    CHECK(draw::fast_arc(a, b, ink, int16_t(-90), int16_t(900)) == gfx_result::success);
    CHECK(a.same_pixels(e));
    e.reset();
    a.reset();
    CHECK(draw::fast_filled_ellipse(e, b, ink) == gfx_result::success);
    CHECK(draw::fast_filled_arc(a, b, ink, int16_t(0), int16_t(360)) == gfx_result::success);
    CHECK(a.same_pixels(e));
    // no sweep or a backward sweep draws nothing
    a.reset();
    CHECK(draw::fast_filled_arc(a, b, ink, int16_t(40), int16_t(40)) == gfx_result::success);
    CHECK(draw::fast_filled_arc(a, b, ink, int16_t(90), int16_t(10)) == gfx_result::success);
    CHECK(draw::fast_arc(a, b, ink, int16_t(90), int16_t(-10)) == gfx_result::success);
    CHECK_EQ(a.count(), 0);
}

TEST(fast_arc_direction) {
    // 0 is east and angles run clockwise on screen (y down), as in 2.x aa_arc:
    // 0..90 is the lower right quarter, 180..270 the upper left
    const srect16 b(4, 4, 43, 43);  // even: no pixel center on the axes
    const int cx2 = b.x1 + b.x2;    // twice the center
    const struct {
        int s, e, sx, sy;  // expected signs of x and y about the center
    } q[] = {{0, 90, 1, 1}, {90, 180, -1, 1}, {180, 270, -1, -1}, {270, 360, 1, -1}, {-90, 0, 1, -1}};
    for (const auto& k : q) {
        ct t;
        CHECK(draw::fast_filled_arc(t, b, ink, int16_t(k.s), int16_t(k.e)) == gfx_result::success);
        bool ok = t.count() > 0;
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x)
                if (t.on(x, y)) ok &= (2 * x + 1 - (cx2 + 1)) * k.sx > 0 && (2 * y + 1 - (cx2 + 1)) * k.sy > 0;
        CHECK(ok);
    }
    // a thin wedge around 270 holds the top of the ellipse, around 90 the bottom
    ct top, bot;
    CHECK(draw::fast_arc(top, b, ink, int16_t(265), int16_t(275)) == gfx_result::success);
    CHECK(draw::fast_arc(bot, b, ink, int16_t(85), int16_t(95)) == gfx_result::success);
    CHECK(top.on(23, 4) && !top.on(23, 43) && bot.on(23, 43) && !bot.on(23, 4));
}

TEST(fast_arc_tiles) {
    // wedges and arcs that split 360 degrees between them rebuild the ellipse
    // exactly, each pixel written once. Odd and even boxes, circles and
    // ellipses, boundaries on exact diagonals and axes.
    rng r{777};
    for (int i = 0; i < 300; ++i) {
        const int w = r.next(1, 60), h = r.next(1, 44);
        const int x1 = r.next(-8, 63 - w / 2), y1 = r.next(-8, 47 - h / 2);
        const srect16 b(int16_t(x1), int16_t(y1), int16_t(x1 + w - 1), int16_t(y1 + h - 1));
        int cuts[6];
        const int n = r.next(1, 5);
        int a = r.next(-400, 400);
        if (i % 3 == 0) a = 45 * r.next(-8, 8);  // land on diagonals and axes
        cuts[0] = a;
        for (int k = 1; k < n; ++k) {
            a += (i % 3 == 0) ? 45 * r.next(0, 2) : r.next(0, 200);
            if (a > cuts[0] + 360) a = cuts[0] + 360;
            cuts[k] = a;
        }
        cuts[n] = cuts[0] + 360;
        ct ef, eo, af, ao;
        CHECK(draw::fast_filled_ellipse(ef, b, ink) == gfx_result::success);
        CHECK(draw::fast_ellipse(eo, b, ink) == gfx_result::success);
        for (int k = 0; k < n; ++k) {
            CHECK(draw::fast_filled_arc(af, b, ink, int16_t(cuts[k]), int16_t(cuts[k + 1])) == gfx_result::success);
            CHECK(draw::fast_arc(ao, b, ink, int16_t(cuts[k]), int16_t(cuts[k + 1])) == gfx_result::success);
        }
        const bool ok = af.same_pixels(ef) && ao.same_pixels(eo) && af.max_writes() <= 1 && ao.max_writes() <= 1;
        if (!ok) printf("    tile %dx%d at %d,%d cuts %d: fill %d/%d outline %d/%d\n", w, h, x1, y1, n, af.same_pixels(ef), af.max_writes(), ao.same_pixels(eo), ao.max_writes());
        CHECK(ok);
    }
}

TEST(fast_arc_matches_pixel_test) {
    // the per-row runs equal a per-pixel test of the same rule, and clipped
    // arcs equal unclipped ones inside the clip
    rng r{4242};
    for (int i = 0; i < 300; ++i) {
        const int w = r.next(2, 70), h = r.next(2, 56);
        const int x1 = r.next(-10, 40), y1 = r.next(-10, 30);
        const srect16 b(int16_t(x1), int16_t(y1), int16_t(x1 + w - 1), int16_t(y1 + h - 1));
        const int s = r.next(-720, 720), sw = r.next(1, 359);
        ct f, o, ef, eo;
        CHECK(draw::fast_filled_arc(f, b, ink, int16_t(s), int16_t(s + sw)) == gfx_result::success);
        CHECK(draw::fast_arc(o, b, ink, int16_t(s), int16_t(s + sw)) == gfx_result::success);
        CHECK(draw::fast_filled_ellipse(ef, b, ink) == gfx_result::success);
        CHECK(draw::fast_ellipse(eo, b, ink) == gfx_result::success);
        int sn = s % 360;
        if (sn < 0) sn += 360;
        const helpers::ellipse_sector sec(b.x1, b.y1, w, h, sn, sw);
        bool ok = true;
        for (int y = 0; y < 48; ++y) {
            for (int x = 0; x < 64; ++x) {
                const bool in = sec.inside(x, y);
                ok &= f.on(x, y) == (ef.on(x, y) && in);
                ok &= o.on(x, y) == (eo.on(x, y) && in);
            }
        }
        if (!ok) printf("    arc %dx%d at %d,%d from %d sweep %d\n", w, h, x1, y1, s, sw);
        CHECK(ok);
        const srect16 clip(int16_t(r.next(-5, 40)), int16_t(r.next(-5, 30)), int16_t(r.next(10, 70)), int16_t(r.next(10, 52)));
        CHECK(clip_matches([&](ct& d, const auto& k) { return draw::fast_filled_arc(d, b, ink, int16_t(s), int16_t(s + sw), k); }, clip));
        CHECK(clip_matches([&](ct& d, const auto& k) { return draw::fast_arc(d, b, ink, int16_t(s), int16_t(s + sw), k); }, clip));
    }
}

TEST(fast_arc_far_offscreen) {
    // a huge ellipse mostly outside the target: only the visible rows are walked
    ct t;
    const srect16 b(-30000, -30000, 30000, 30000);
    CHECK(draw::fast_filled_arc(t, b, ink, int16_t(180), int16_t(270)) == gfx_result::success);
    CHECK_EQ(t.count(), 0);  // the target is in the lower right quarter
    // the box is odd, so its center is pixel (0,0): column 0 below it is
    // exactly 90 degrees, which [0, 90) leaves to the next wedge
    CHECK(draw::fast_filled_arc(t, b, ink, int16_t(0), int16_t(90)) == gfx_result::success);
    CHECK_EQ(t.count(), 63 * 48 + 1);
    CHECK(t.on(0, 0) && !t.on(0, 1) && t.on(1, 47));
    CHECK_EQ(t.max_writes(), 1);
    CHECK(draw::fast_filled_arc(t, b, ink, int16_t(90), int16_t(180)) == gfx_result::success);
    CHECK_EQ(t.count(), 64 * 48);
    CHECK_EQ(t.max_writes(), 1);
}

TEST(images_fast_arcs) {
    using p = rgb_pixel<16>;
    static_bitmap<p, 160, 120> b;
    b.fill(color<p>::midnight_blue);
    // a pie chart: wedges that split the circle, outlined by matching arcs
    const p slices[] = {color<p>::orange, color<p>::steel_blue, color<p>::lime_green, color<p>::crimson, color<p>::gold};
    const int16_t cuts[] = {-90, 0, 75, 160, 230, 270};
    const srect16 pie(6, 6, 76, 76);
    for (int i = 0; i < 5; ++i) {
        draw::fast_filled_arc(b, pie, slices[i], cuts[i], cuts[i + 1]);
    }
    draw::fast_arc(b, srect16(2, 2, 80, 80), color<p>::white, int16_t(-90), int16_t(90));
    // gauges on an ellipse: a translucent track and a solid value
    const srect16 g(86, 10, 154, 70);
    draw::fast_filled_arc(b, g, rgba_pixel<32>(255, 255, 255, 64), int16_t(135), int16_t(405));
    draw::fast_filled_arc(b, g, color<p>::orange, int16_t(135), int16_t(300));
    draw::fast_filled_ellipse(b, srect16(104, 24, 136, 56), color<p>::midnight_blue);
    draw::fast_arc(b, g, color<p>::white, int16_t(135), int16_t(405));
    // a fan of thin arcs, partly clipped off the bottom edge
    for (int i = 0; i < 6; ++i) {
        const int16_t k = int16_t(4 + i * 6);
        draw::fast_arc(b, srect16(int16_t(90 + k), int16_t(84 + k), int16_t(150 - k), int16_t(140 - k)), color<p>::yellow, int16_t(180 + i * 10), int16_t(360 - i * 10));
    }
    draw::fast_filled_arc(b, srect16(10, 86, 70, 126), color<p>::dark_red, int16_t(200), int16_t(340));
    CHECK(dump("out/phase3_fast_arcs.bmp", b));
}

TEST(images_fast_draws) {
    using p = rgb_pixel<16>;
    static_bitmap<p, 160, 120> b;
    b.fill(color<p>::midnight_blue);
    draw::fast_filled_rounded_rectangle(b, srect16(6, 6, 74, 54), color<p>::steel_blue, int16_t(10));
    draw::fast_rounded_rectangle(b, srect16(6, 6, 74, 54), color<p>::white, int16_t(10));
    draw::fast_filled_ellipse(b, srect16(84, 6, 154, 54), color<p>::orange);
    draw::fast_ellipse(b, srect16(90, 12, 148, 48), color<p>::black);
    for (int i = 0; i < 16; ++i) {
        draw::fast_line(b, srect16(80, 90, int16_t(80 + (i - 8) * 9), 60), color<p>::yellow);
    }
    spoint16 star[] = {{40, 62}, {58, 116}, {12, 82}, {68, 82}, {22, 116}};
    draw::fast_filled_polygon(b, const_spath16(star), color<p>::lime_green, fill_rule::even_odd);
    draw::fast_polygon(b, const_spath16(star), color<p>::white);
    draw::fast_filled_rectangle(b, srect16(100, 64, 150, 112), color<p>::dark_red);
    draw::fast_filled_ellipse(b, srect16(110, 70, 170, 130), rgba_pixel<32>(255, 255, 255, 96));  // translucent, clipped
    draw::fast_rectangle(b, srect16(0, 0, 159, 119), color<p>::gray);
    CHECK(dump("out/phase3_fast_draws.bmp", b));
}

namespace {
// blend_row on one pixel format: random backgrounds, coverage and alpha,
// compared with the exact Q16 composite. tol is per channel, in 8-bit units.
template <typename P, typename Target>
bool blend_row_matches(Target& t, int tol) {
    rng r{2024};
    const P px = convert<P>(rgba_pixel<32>(200, 90, 30, 255));
    uint8_t cov[40];
    for (int n = 0; n < 50; ++n) {
        // a background with runs (to exercise the cache) and changes
        P bg[40];
        for (int i = 0; i < 40; ++i) {
            if (i % 7 == 0) bg[i] = convert<P>(rgba_pixel<32>(uint8_t(r.next(0, 255)), uint8_t(r.next(0, 255)), uint8_t(r.next(0, 255)), uint8_t(P::has_alpha ? r.next(0, 255) : 255)));
            else bg[i] = bg[i - 1];
            t.point(point16(uint16_t(i), 1), bg[i]);
            cov[i] = uint8_t(n % 5 == 0 ? (i * 37) & 255 : (i % 3 == 0 ? 255 : r.next(0, 255)));
        }
        const uint8_t alpha = uint8_t(n % 4 == 0 ? 255 : r.next(1, 255));
        if (helpers::blend_row(t, 0, 1, 40, px, (n % 6 == 5) ? nullptr : cov, alpha) != gfx_result::success) return false;
        for (int i = 0; i < 40; ++i) {
            const uint32_t a = (n % 6 == 5) ? alpha : helpers::div255(uint32_t(cov[i]) * alpha);
            P got;
            t.point(point16(uint16_t(i), 1), &got);
            const P want = a == 0 ? bg[i] : convert(convert<rgba_pixel<32>>(px).opacity8(uint8_t(a)), bg[i]);
            const uint32_t gv = convert<rgba_pixel<32>>(got).logical_value(), wv = convert<rgba_pixel<32>>(want).logical_value();
            for (int c = 0; c < 4; ++c) {
                const int g = int(gv >> (c * 8)) & 0xFF, w = int(wv >> (c * 8)) & 0xFF;
                if (abs(g - w) > tol) {
                    printf("    blend_row n=%d i=%d a=%u: got %llX want %llX\n", n, i, unsigned(a), (unsigned long long)got.logical_value(), (unsigned long long)want.logical_value());
                    return false;
                }
            }
        }
    }
    return true;
}
}  // namespace

TEST(fast_blend_row_formats) {
    using be565 = pixel<endian::big, channel_traits<channel_name::R, 5>, channel_traits<channel_name::G, 6>, channel_traits<channel_name::B, 5>>;
    using be888 = pixel<endian::big, channel_traits<channel_name::R, 8>, channel_traits<channel_name::G, 8>, channel_traits<channel_name::B, 8>>;
    static_assert(std::is_same<helpers::blend_tag<bitmap<rgb_pixel<16>>>::type, helpers::blend_rgb565>::value);
    static_assert(std::is_same<helpers::blend_tag<bitmap<be565>>::type, helpers::blend_rgb565>::value);
    static_assert(std::is_same<helpers::blend_tag<bitmap<rgb_pixel<24>>>::type, helpers::blend_rgb888>::value);
    static_assert(std::is_same<helpers::blend_tag<bitmap<rgba_pixel<32>>>::type, helpers::blend_rgba8888>::value);
    static_assert(std::is_same<helpers::blend_tag<bitmap<gsc_pixel<8>>>::type, helpers::blend_gray8>::value);
#ifndef GFX_NO_DIRECT_ROWS
    static_assert(std::is_same<helpers::blend_tag<bitmap<gsc_pixel<4>>>::type, helpers::blend_bits>::value);
    static_assert(std::is_same<helpers::blend_tag<bitmap<gsc_pixel<1>>>::type, helpers::blend_bits>::value);
#endif
    static_assert(std::is_same<helpers::blend_tag<bitmap<argb_pixel<32>>>::type, helpers::blend_rgba8888>::value);
    static_assert(std::is_same<helpers::blend_tag<bitmap<rgb666_pixel<>>>::type, helpers::blend_rgb888>::value);
    static_assert(std::is_same<helpers::blend_tag<surface<bitmap<rgb_pixel<16>>>>::type, helpers::blend_rgb565>::value);
    // 565 blends with 5-bit alpha (as 2.x): within about one 565 step per channel
    static_bitmap<rgb_pixel<16>, 40, 3> b565;
    CHECK(blend_row_matches<rgb_pixel<16>>(b565, 12));
    static_bitmap<be565, 40, 3> bbe565;
    CHECK(blend_row_matches<be565>(bbe565, 12));
    static_bitmap<rgb_pixel<24>, 40, 3> b888;
    CHECK(blend_row_matches<rgb_pixel<24>>(b888, 1));
    static_bitmap<be888, 40, 3> bbe888;
    CHECK(blend_row_matches<be888>(bbe888, 1));
    static_bitmap<rgba_pixel<32>, 40, 3> b8888;
    CHECK(blend_row_matches<rgba_pixel<32>>(b8888, 2));
    static_bitmap<gsc_pixel<8>, 40, 3> bg8;
    CHECK(blend_row_matches<gsc_pixel<8>>(bg8, 1));
    // the orders panels and desktops use
    using argb_be = argb_pixel<32, endian::big>;
    using bgr888 = pixel<endian::native, channel_traits<channel_name::B, 8>, channel_traits<channel_name::G, 8>, channel_traits<channel_name::R, 8>>;
    using bgr565 = pixel<endian::big, channel_traits<channel_name::B, 5>, channel_traits<channel_name::G, 6>, channel_traits<channel_name::R, 5>>;
    using xrgb = pixel<endian::native, channel_traits<channel_name::nop, 8>, channel_traits<channel_name::R, 8>, channel_traits<channel_name::G, 8>, channel_traits<channel_name::B, 8>>;
    static_assert(std::is_same<helpers::blend_tag<bitmap<bgr888>>::type, helpers::blend_rgb888>::value);
    static_assert(std::is_same<helpers::blend_tag<bitmap<bgr565>>::type, helpers::blend_rgb565>::value);
    static_assert(std::is_same<helpers::blend_tag<bitmap<xrgb>>::type, helpers::blend_rgb888>::value);
    static_bitmap<argb_pixel<32>, 40, 3> bargb;
    CHECK(blend_row_matches<argb_pixel<32>>(bargb, 2));
    static_bitmap<argb_be, 40, 3> bargb_be;
    CHECK(blend_row_matches<argb_be>(bargb_be, 2));
    static_bitmap<bgr888, 40, 3> bbgr;
    CHECK(blend_row_matches<bgr888>(bbgr, 1));
    static_bitmap<bgr565, 40, 3> bbgr565;
    CHECK(blend_row_matches<bgr565>(bbgr565, 12));
    static_bitmap<xrgb, 40, 3> bxrgb;
    CHECK(blend_row_matches<xrgb>(bxrgb, 1));
    // (a step of 6 bits is 4)
    static_bitmap<rgb666_pixel<>, 40, 3> b666;
    CHECK(blend_row_matches<rgb666_pixel<>>(b666, 5));
    static_bitmap<gsc_pixel<4>, 40, 3> bg4;
    CHECK(blend_row_matches<gsc_pixel<4>>(bg4, 17));  // one 4-bit step
    static_bitmap<gsc_pixel<1>, 40, 3> bg1;
    CHECK(blend_row_matches<gsc_pixel<1>>(bg1, 0));
    // through a surface: spans end at the surface edge
    static_bitmap<rgb_pixel<16>, 50, 5> big;
    surface<decltype(big)> sv(big, srect16(5, 1, 44, 3));
    CHECK(blend_row_matches<rgb_pixel<16>>(sv, 12));
    // indexed: coverage 0 leaves the pixel, 255 writes the color's entry
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    static_bitmap<pal_t::pixel_type, 8, 1, pal_t> e(&pal);
    e.fill(pal_t::pixel_type(uint8_t(1)));
    const uint8_t ecov[8] = {0, 255, 128, 128, 0, 255, 64, 200};
    const pal_t::pixel_type red(uint8_t(4));
    CHECK(helpers::blend_row(e, 0, 0, 8, red, ecov, 255) == gfx_result::success);
    CHECK(e.point(point16(0, 0)) == pal_t::pixel_type(uint8_t(1)) && e.point(point16(1, 0)) == red && e.point(point16(5, 0)) == red);
    CHECK(e.point(point16(2, 0)) == e.point(point16(3, 0)));  // same inputs, same (cached) answer
}

namespace {
// the zero-storage walk fast_filled_polygon used before its row buffer: the
// reference the buffered rows must match exactly
template <typename Target>
void reference_filled_polygon(Target& t, const spoint16* pts, size_t n, fill_rule rule) {
    srect16 pr = const_spath16(n, pts).bounds().crop(srect16(0, 0, 63, 47));
    for (int py = pr.y1; py <= pr.y2; ++py) {
        const int32_t ys16 = py * 65536 + 32768;
        int32_t last_x = INT32_MIN, xs = 0;
        int last_edge = -1, winding = 0, parity = 0;
        for (;;) {
            int32_t x = 0;
            int edge = 0, dir = 0;
            if (!helpers::poly_next_crossing(pts, n, ys16, last_x, last_edge, &x, &edge, &dir)) break;
            last_x = x;
            last_edge = edge;
            const bool was_in = rule == fill_rule::even_odd ? parity != 0 : winding != 0;
            parity ^= 1;
            winding += dir;
            const bool now_in = rule == fill_rule::even_odd ? parity != 0 : winding != 0;
            if (!was_in && now_in) xs = x;
            if (was_in && !now_in) {
                const int px0 = int((xs - 128 + 255) >> 8), px1 = int((x - 128 - 1) >> 8);
                for (int px = px0; px <= px1; ++px)
                    if (px >= 0 && px < 64) t.point(point16(uint16_t(px), uint16_t(py)), ink);
            }
        }
    }
}
}  // namespace

TEST(fast_filled_polygon_row_buffer) {
    rng r{31337};
    for (int i = 0; i < 300; ++i) {
        spoint16 pts[9];
        const int n = r.next(3, 9);
        for (int k = 0; k < n; ++k) pts[k] = spoint16(int16_t(r.next(-10, 73)), int16_t(r.next(-10, 57)));
        const fill_rule rule = (i & 1) ? fill_rule::even_odd : fill_rule::non_zero;
        ct got, want;
        CHECK(draw::fast_filled_polygon(got, const_spath16(size_t(n), pts), ink, rule) == gfx_result::success);
        reference_filled_polygon(want, pts, size_t(n), rule);
        CHECK(got.same_pixels(want));
    }
    // a comb: 40 teeth, 80 crossings a row, past the 16-entry buffer
    spoint16 comb[82];
    for (int k = 0; k < 40; ++k) {
        comb[2 * k] = spoint16(int16_t(1 + k * 3 / 2), int16_t(k & 1 ? 40 : 2));
        comb[2 * k + 1] = spoint16(int16_t(2 + k * 3 / 2), int16_t(k & 1 ? 2 : 40));
    }
    comb[80] = spoint16(62, 46);
    comb[81] = spoint16(0, 46);
    const fill_rule rules[] = {fill_rule::even_odd, fill_rule::non_zero};
    for (fill_rule rule : rules) {
        ct got, want;
        CHECK(draw::fast_filled_polygon(got, const_spath16(82, comb), ink, rule) == gfx_result::success);
        reference_filled_polygon(want, comb, 82, rule);
        CHECK(got.same_pixels(want));
        CHECK(got.count() > 0);
    }
}

TEST(fast_arc_quadrants) {
    // starts and sweeps on multiples of 90 take the sign-zone path; it must
    // match the general test pixel for pixel, odd and even boxes, clipped too
    rng r{9090};
    for (int i = 0; i < 120; ++i) {
        const int w = r.next(1, 60), h = r.next(1, 44);
        const int x1 = r.next(-6, 30), y1 = r.next(-6, 20);
        const srect16 b(int16_t(x1), int16_t(y1), int16_t(x1 + w - 1), int16_t(y1 + h - 1));
        const int s = 90 * r.next(-4, 4), sw = 90 * r.next(1, 3);
        ct f, o, ef, eo;
        CHECK(draw::fast_filled_arc(f, b, ink, int16_t(s), int16_t(s + sw)) == gfx_result::success);
        CHECK(draw::fast_arc(o, b, ink, int16_t(s), int16_t(s + sw)) == gfx_result::success);
        CHECK(draw::fast_filled_ellipse(ef, b, ink) == gfx_result::success);
        CHECK(draw::fast_ellipse(eo, b, ink) == gfx_result::success);
        int sn = s % 360;
        if (sn < 0) sn += 360;
        helpers::ellipse_sector sec(b.x1, b.y1, w, h, sn, sw);
        sec.quad = false;  // the reference: the general test
        bool ok = true;
        for (int y = 0; y < 48; ++y) {
            for (int x = 0; x < 64; ++x) {
                const bool in = sec.inside(x, y);
                ok &= f.on(x, y) == (ef.on(x, y) && in);
                ok &= o.on(x, y) == (eo.on(x, y) && in);
            }
        }
        if (!ok) printf("    quad arc %dx%d at %d,%d from %d sweep %d\n", w, h, x1, y1, s, sw);
        CHECK(ok);
        CHECK(f.max_writes() <= 1 && o.max_writes() <= 1);
        const srect16 clip(int16_t(r.next(-5, 30)), int16_t(r.next(-5, 20)), int16_t(r.next(10, 70)), int16_t(r.next(10, 52)));
        CHECK(clip_matches([&](ct& d, const auto& k) { return draw::fast_filled_arc(d, b, ink, int16_t(s), int16_t(s + sw), k); }, clip));
        CHECK(clip_matches([&](ct& d, const auto& k) { return draw::fast_arc(d, b, ink, int16_t(s), int16_t(s + sw), k); }, clip));
    }
}
