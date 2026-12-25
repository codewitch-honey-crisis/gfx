// anti-aliased strokes: lines, polylines, polygons, box shapes, geometries,
// caps, joins, miter limits and dashes
#include <gfx.hpp>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;

namespace {
using gray = gsc_pixel<8>;
const gray white(uint8_t(255));
const gray black(uint8_t(0));
constexpr int W = 256, H = 220;
using gbmp = static_bitmap<gray, W, H>;
constexpr double pi = 3.14159265358979;

const uint8_t* px(const gbmp& b) { return b.cbuffer().cdata; }
uint8_t at(const gbmp& b, int x, int y) { return px(b)[y * W + x]; }
long total(const gbmp& b) {
    long t = 0;
    for (int i = 0; i < W * H; ++i) t += px(b)[i];
    return t;
}
void clear(gbmp& b) { b.fill(b.bounds(), black); }
bool same(const gbmp& a, const gbmp& b) { return memcmp(px(a), px(b), size_t(W * H)) == 0; }
int max_diff(const gbmp& a, const gbmp& b) {
    int m = 0;
    for (int i = 0; i < W * H; ++i) {
        const int d = px(a)[i] > px(b)[i] ? px(a)[i] - px(b)[i] : px(b)[i] - px(a)[i];
        if (d > m) m = d;
    }
    return m;
}
void save(const char* name, const gbmp& b) {
    (void)test::write_bmp(name, W, H, [&](int x, int y) {
        const uint32_t v = at(b, x, y);
        return 0xFF000000u | (v << 16) | (v << 8) | v;
    });
}
// the coverage drawn, in pixels
double area(const gbmp& b) { return double(total(b)) / 255.0; }
// |got - want| within slack pixels plus permille of want
bool near(double got, double want, double slack, double permille) {
    const double d = got > want ? got - want : want - got;
    return d <= slack + want * permille / 1000.0;
}

// Checks that a stroke's edges form closed contours: at every point as many
// edges leave as arrive. (An unclosed contour floods a row with coverage.)
struct closure_sink {
    struct ev {
        int32_t x, y, d;
    };
    static constexpr int cap = 60000;
    ev* v;
    int n = 0;
    bool overflow = false;
    explicit closure_sink(ev* buf) : v(buf) {}
    bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        if (n + 2 > cap) {
            overflow = true;
            return false;
        }
        v[n++] = ev{x0, y0, 1};
        v[n++] = ev{x1, y1, -1};
        return true;
    }
    static int cmp(const void* a, const void* b) {
        const ev& p = *(const ev*)a;
        const ev& q = *(const ev*)b;
        if (p.x != q.x) return p.x < q.x ? -1 : 1;
        if (p.y != q.y) return p.y < q.y ? -1 : 1;
        return 0;
    }
    // points whose edges don't balance
    int open_points() {
        qsort(v, size_t(n), sizeof(ev), cmp);
        int bad = 0;
        for (int i = 0; i < n;) {
            int j = i, s = 0;
            while (j < n && v[j].x == v[i].x && v[j].y == v[i].y) s += v[j++].d;
            if (s != 0) ++bad;
            i = j;
        }
        return bad;
    }
};
closure_sink::ev g_ev[closure_sink::cap];
uint8_t g_geo[8192];
uint8_t g_cache[1 << 16];

uint32_t g_rand = 12345;
int rnd(int n) {
    g_rand = g_rand * 1103515245u + 12345u;
    return int((g_rand >> 8) % uint32_t(n));
}
// a random geometry of lines, curves, arcs, closes and shapes
void random_geometry(geometry& g) {
    const int k = rnd(5) + 1;
    (void)g.move_to(rnd(200) + 10, rnd(200) + 10);
    for (int i = 0; i < k; ++i) {
        switch (rnd(6)) {
            case 0: (void)g.line_to(rnd(200) + 10, rnd(200) + 10); break;
            case 1: (void)g.quad_to(rnd(200) + 10, rnd(200) + 10, rnd(200) + 10, rnd(200) + 10); break;
            case 2: (void)g.cubic_to(rnd(200) + 10, rnd(200) + 10, rnd(200) + 10, rnd(200) + 10, rnd(200) + 10, rnd(200) + 10); break;
            case 3: (void)g.arc_to(rnd(80) + 1, rnd(80) + 1, rnd(360), rnd(2) != 0, rnd(2) != 0, rnd(200) + 10, rnd(200) + 10); break;
            case 4: (void)g.close(); break;
            default: (void)g.vertical_line_to(rnd(200) + 10); break;
        }
    }
    if (rnd(3) == 0) (void)g.circle(rnd(200) + 10, rnd(200) + 10, rnd(60) + 1);
    if (rnd(3) == 0) (void)g.rectangle(rnd(180) + 10, rnd(180) + 10, rnd(60) + 1, rnd(60) + 1, rnd(20), rnd(20));
    if (rnd(4) == 0) (void)g.line(50, 50, 50, 50);  // zero length: a dot or a square, or nothing
}
int16_t g_dash[5];
// a random style: width 1/16 to about 19 px, any cap, join and limit, maybe dashed
stroke_style random_style() {
    stroke_style s(fixed24_8::from_raw(rnd(300 * 16) + 16), line_cap(rnd(3)), line_join(rnd(3)), fixed24_8::from_raw(rnd(6 * 256) + 256));
    const int nd = rnd(5);
    for (int i = 0; i < nd; ++i) g_dash[i] = int16_t(rnd(20));
    if (nd != 0) s = s.dashed(g_dash, size_t(nd), fixed24_8::from_raw(rnd(100 * 256) - 50 * 256));
    return s;
}
}  // namespace

TEST(stroke_line_areas) {
    gbmp b;
    // a w-wide line of length L: L*w, plus w*w for square caps, pi*w*w/4 for round
    const struct {
        srect16 l;
        int16_t w;
    } cases[] = {{srect16(10, 20, 110, 20), 4}, {srect16(10, 20, 110, 90), 4}, {srect16(200, 10, 30, 150), 9}, {srect16(40, 200, 41, 20), 1}};
    for (const auto& c : cases) {
        const double dx = c.l.x2 - c.l.x1, dy = c.l.y2 - c.l.y1, len = sqrt(dx * dx + dy * dy);
        const double cap_add[3] = {0, double(c.w) * c.w, pi * c.w * c.w / 4};
        for (int k = 0; k < 3; ++k) {
            clear(b);
            CHECK(draw::line(b, c.l, white, c.w, line_cap(k)) == gfx_result::success);
            CHECK(near(area(b), len * c.w + cap_add[k], 1.0, 3));
        }
    }
    // fractional widths through a stroke style
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(fixed24_8::from_raw(640))) == gfx_result::success);  // 2.5 px
    CHECK(near(area(b), 250.0, 0.5, 2));
    save("stroke_lines.bmp", b);
}

TEST(stroke_line_on_pixel_centers) {
    gbmp b;
    // a 1 pixel stroke between pixels lands on those pixels' row or column;
    // square caps cover the end pixels whole, butt caps half of them
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 50, 20), white, 1, line_cap::square) == gfx_result::success);
    bool ok = true;
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 70; ++x) ok = ok && at(b, x, y) == ((y == 20 && x >= 10 && x <= 50) ? 255 : 0);
    }
    CHECK(ok);
    clear(b);
    CHECK(draw::line(b, srect16(30, 60, 30, 5), white, 1) == gfx_result::success);
    ok = true;
    for (int y = 6; y <= 59; ++y) ok = ok && at(b, 30, y) == 255 && at(b, 29, y) == 0 && at(b, 31, y) == 0;
    CHECK(ok);
    CHECK(at(b, 30, 5) >= 127 && at(b, 30, 5) <= 128);
    CHECK(at(b, 30, 60) >= 127 && at(b, 30, 60) <= 128);
}

TEST(stroke_rectangle_matches_fast) {
    // a 1 pixel rectangle covers exactly the pixels fast_rectangle draws
    gbmp a, b;
    const srect16 rs[] = {srect16(10, 10, 100, 80), srect16(5, 150, 6, 210), srect16(200, 30, 120, 40), srect16(50, 100, 52, 102)};
    for (const srect16& r : rs) {
        clear(a);
        clear(b);
        CHECK(draw::rectangle(a, r, white, 1) == gfx_result::success);
        CHECK(draw::fast_rectangle(b, r, white) == gfx_result::success);
        CHECK(same(a, b));
    }
    // a wider one: a frame of width w centered on the edge pixels' centers
    clear(a);
    CHECK(draw::rectangle(a, srect16(20, 20, 120, 100), white, 6) == gfx_result::success);
    // outer edges 3 px out from 20.5 and 120.5: 106 x 86, less 94 x 74
    // (about 0.6 px more at each inner corner, where two pieces' edges overlap)
    CHECK(near(area(a), 106.0 * 86.0 - 94.0 * 74.0, 3.0, 0));
    CHECK(at(a, 17, 17) == 64 && at(a, 18, 18) == 255 && at(a, 16, 16) == 0);  // the miter corner, at 17.5
    clear(a);
    CHECK(draw::rectangle(a, srect16(20, 20, 120, 100), white, 6, line_join::bevel) == gfx_result::success);
    CHECK(near(area(a), 106.0 * 86.0 - 94.0 * 74.0 - 4 * 4.5, 3.0, 0));
    CHECK(at(a, 17, 17) == 0);
}

TEST(stroke_join_areas) {
    // an L of two 100 px segments, width 10: 2000, less the inner overlap
    // (25), plus the outer join: miter 25, round 25*pi/4, bevel 12.5
    gbmp b;
    static const spoint16 L[] = {{20, 20}, {120, 20}, {120, 120}};
    const double want[3] = {2000.0, 1975.0 + 25 * pi / 4, 1987.5};
    for (int j = 0; j < 3; ++j) {
        clear(b);
        CHECK(draw::polyline(b, const_spath16(L), white, 10, line_cap::butt, line_join(j)) == gfx_result::success);
        CHECK(near(area(b), want[j], 2.0, 0));
    }
    // a sharp turn (about 23 degrees): past a miter limit of 4 it bevels
    static const spoint16 V[] = {{20, 100}, {200, 120}, {20, 140}};
    gbmp m4, m10, bev;
    clear(m4);
    clear(m10);
    clear(bev);
    CHECK(draw::polyline(m4, const_spath16(V), white, 8, line_cap::butt, line_join::miter, 4) == gfx_result::success);
    CHECK(draw::polyline(m10, const_spath16(V), white, 8, line_cap::butt, line_join::miter, 10) == gfx_result::success);
    CHECK(draw::polyline(bev, const_spath16(V), white, 8, line_cap::butt, line_join::bevel) == gfx_result::success);
    CHECK(same(m4, bev));
    CHECK(area(m10) > area(bev) + 50);
    CHECK(at(m10, 230, 120) == 255);  // the miter's tip, about 4.9 widths out
    save("stroke_joins.bmp", m10);
}

TEST(stroke_edges_are_closed) {
    // every point balances, for random geometries in every style
    g_rand = 1;
    int bad = 0, overflow = 0;
    for (int it = 0; it < 1500; ++it) {
        geometry g(g_geo, sizeof(g_geo));
        random_geometry(g);
        const stroke_style s = random_style();
        closure_sink c(g_ev);
        stroke(g, s).edges(c);
        if (c.overflow) {
            ++overflow;
            continue;
        }
        if (c.open_points() != 0) ++bad;
    }
    CHECK_EQ(bad, 0);
    CHECK(overflow < 10);
    // and the shapes
    g_dash[0] = 7;
    g_dash[1] = 3;
    g_dash[2] = 0;
    for (int w = 1; w < 30; w += 7) {
        const stroke_style styles[] = {stroke_style(w, line_cap::round), stroke_style(w, line_cap::square), stroke_style(w).dashed(g_dash, 3)};
        for (const stroke_style& s : styles) {
            const helpers::stroke_params p(s);
            closure_sink c1(g_ev);
            stroke_edges<helpers::stroke_arc_source>(helpers::stroke_arc_source(srect16(10, 10, 150, 90), 30, 250), p).edges(c1);
            CHECK_EQ(c1.open_points(), 0);
            closure_sink c2(g_ev);
            stroke_edges<helpers::stroke_rrect_source>(helpers::stroke_rrect_source(srect16(10, 10, 150, 90), ssize16(20, 12)), p).edges(c2);
            CHECK_EQ(c2.open_points(), 0);
            closure_sink c3(g_ev);
            stroke_edges<helpers::stroke_ellipse_source>(helpers::stroke_ellipse_source(srect16(10, 10, 150, 90)), p).edges(c3);
            CHECK_EQ(c3.open_points(), 0);
        }
    }
}

TEST(stroke_identical_with_any_cache) {
    // banded, tiled and one-pass strokes write the same pixels (strokes skip
    // pieces outside a band; dashes walk everything)
    g_rand = 99;
    gbmp a, b;
    int diffs = 0;
    for (int it = 0; it < 60; ++it) {
        geometry g(g_geo, sizeof(g_geo));
        random_geometry(g);
        const stroke_style s = random_style();
        clear(a);
        draw_cache all(g_cache, sizeof(g_cache));
        CHECK(draw::path(a, g, white, s, all) == gfx_result::success);
        const size_t sizes[] = {16, 64, 200, 1024, 0};
        for (size_t sz : sizes) {
            clear(b);
            if (sz != 0) {
                draw_cache c(g_cache, sz);
                const gfx_result rr = draw::path(b, g, white, s, c);
                CHECK(rr == gfx_result::success);
            } else {
                CHECK(draw::path(b, g, white, s) == gfx_result::success);
            }
            if (!same(a, b)) ++diffs;
        }
        // clipped: the same pixels inside the clip
        const srect16 cr(30, 40, 170, 150);
        clear(b);
        draw_cache c64(g_cache, 64);
        CHECK(draw::path(b, g, white, s, c64, cr) == gfx_result::success);
        bool ok = true;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) ok = ok && at(b, x, y) == (cr.intersects(spoint16(int16_t(x), int16_t(y))) ? at(a, x, y) : 0);
        }
        if (!ok) ++diffs;
    }
    CHECK_EQ(diffs, 0);
}

TEST(stroke_dashes) {
    gbmp b, c;
    const int16_t d1[] = {10, 10};
    // half of a 100 px line, 4 wide
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d1)) == gfx_result::success);
    CHECK(near(area(b), 200.0, 0.5, 2));
    CHECK(at(b, 15, 20) == 255 && at(b, 25, 20) == 0 && at(b, 35, 20) == 255);
    // an offset of 10 swaps on and off
    clear(c);
    CHECK(draw::line(c, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d1, fixed24_8(10))) == gfx_result::success);
    CHECK(at(c, 15, 20) == 0 && at(c, 25, 20) == 255);
    // a negative offset is the same as its positive remainder
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d1, fixed24_8(-10))) == gfx_result::success);
    CHECK(same(b, c));
    // an odd count repeats: {10} is {10, 10}
    const int16_t d2[] = {10};
    clear(c);
    CHECK(draw::line(c, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d2)) == gfx_result::success);
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d1)) == gfx_result::success);
    CHECK(same(b, c));
    // zero-length dashes with round caps are dots: at 0, 10, ..., 100
    const int16_t d3[] = {0, 10};
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(4, line_cap::round).dashed(d3)) == gfx_result::success);
    CHECK(near(area(b), 11 * pi * 4, 1.0, 50));  // 2 px discs: 12 chords, 4.5% under pi r^2
    // a negative length, or all zeros, draws solid
    const int16_t d4[] = {10, -2}, d5[] = {0, 0};
    clear(c);
    CHECK(draw::line(c, srect16(10, 20, 110, 20), white, 4) == gfx_result::success);
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d4)) == gfx_result::success);
    CHECK(same(b, c));
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d5)) == gfx_result::success);
    CHECK(same(b, c));
    // fixed-point lengths
    const fixed24_8 d6[] = {fixed24_8(10), fixed24_8(10)};
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d6)) == gfx_result::success);
    clear(c);
    CHECK(draw::line(c, srect16(10, 20, 110, 20), white, stroke_style(4).dashed(d1)) == gfx_result::success);
    CHECK(same(b, c));
#ifndef GFX_NO_FLOATING_POINT
    const float d7[] = {10.f, 10.f};
    clear(b);
    CHECK(draw::line(b, srect16(10, 20, 110, 20), white, stroke_style(4.f).dashed(d7, 2)) == gfx_result::success);
    CHECK(same(b, c));
#endif
}

TEST(stroke_dash_seams) {
    gbmp a, b;
    // a dash longer than a closed contour is the undashed stroke
    static const spoint16 sq[] = {{20, 20}, {120, 20}, {120, 120}, {20, 120}};
    const int16_t lng[] = {1000, 10};
    clear(a);
    clear(b);
    CHECK(draw::polygon(a, const_spath16(sq), white, 6) == gfx_result::success);
    CHECK(draw::polygon(b, const_spath16(sq), white, stroke_style(6).dashed(lng)) == gfx_result::success);
    CHECK(same(a, b));
    // a dash running over the start of a closed contour joins there: the
    // start corner gets its miter, not two butt ends
    const int16_t d[] = {50, 25};  // 400 = 5 * 75 + 25: on at the end
    clear(b);
    CHECK(draw::polygon(b, const_spath16(sq), white, stroke_style(6).dashed(d)) == gfx_result::success);
    CHECK(at(b, 17, 17) == 64 && at(b, 18, 18) == 255);  // butt ends there would leave the corner empty
    // an ellipse dashed with a dash longer than it is a closed walk of it:
    // close to its ring (the walk is the exact-width offset, about 1% fuller
    // on this 90 x 65 ellipse; the ring is exact only on a circle)
    clear(a);
    clear(b);
    CHECK(draw::ellipse(a, srect16(20, 20, 200, 150), white, 5) == gfx_result::success);
    CHECK(draw::ellipse(b, srect16(20, 20, 200, 150), white, stroke_style(5).dashed(lng)) == gfx_result::success);
    CHECK(near(area(b), area(a), 2.0, 12));
    save("stroke_dash_seam.bmp", b);
}

TEST(stroke_box_shapes) {
    gbmp a, b;
    // a circle's ring: 2 pi r w (the chords sit a little inside)
    clear(a);
    CHECK(draw::ellipse(a, srect16(10, 10, 110, 110), white, 6) == gfx_result::success);
    CHECK(near(area(a), 2 * pi * 50 * 6, 0, 5));
    // 1 pixel: the ring sits on fast_ellipse's outline
    clear(a);
    clear(b);
    CHECK(draw::ellipse(a, srect16(20, 30, 180, 120), white, 1) == gfx_result::success);
    CHECK(draw::fast_ellipse(b, srect16(20, 30, 180, 120), white) == gfx_result::success);
    long inside = 0, all = 0;
    for (int i = 0; i < W * H; ++i) {
        all += px(a)[i];
        if (px(b)[i] != 0) inside += px(a)[i];
    }
    CHECK(inside * 100 > all * 65);  // an anti-aliased 1 px ring straddles two pixels
    // arcs that split 360 degrees with butt ends tile the ring
    clear(a);
    CHECK(draw::ellipse(a, srect16(10, 10, 110, 110), white, 8) == gfx_result::success);
    double sum = 0;
    const int16_t cuts[] = {0, 40, 90, 200, 360};
    for (int i = 0; i < 4; ++i) {
        clear(b);
        CHECK(draw::arc(b, srect16(10, 10, 110, 110), white, cuts[i], cuts[i + 1], 8) == gfx_result::success);
        sum += area(b);
    }
    CHECK(near(sum, area(a), 2.0, 2));
    // an arc of 360 or more is the ellipse; 0 or less is nothing
    clear(b);
    CHECK(draw::arc(b, srect16(10, 10, 110, 110), white, 30, 400, 8) == gfx_result::success);
    CHECK(same(a, b));
    clear(b);
    CHECK(draw::arc(b, srect16(10, 10, 110, 110), white, 30, 30, 8) == gfx_result::success);
    CHECK_EQ(total(b), 0);
    // round caps add a half disc at each end
    clear(a);
    clear(b);
    CHECK(draw::arc(a, srect16(10, 10, 110, 110), white, 0, 90, 8) == gfx_result::success);
    CHECK(draw::arc(b, srect16(10, 10, 110, 110), white, 0, 90, 8, line_cap::round) == gfx_result::success);
    CHECK(near(area(b) - area(a), pi * 16, 1.0, 20));
    // rounded rectangle: the center line's length times the width
    clear(a);
    CHECK(draw::rounded_rectangle(a, srect16(20, 20, 220, 150), white, 21, 6) == gfx_result::success);
    const double cl = 2 * (200 - 40) + 2 * (130 - 40) + 2 * pi * 20;
    CHECK(near(area(a), cl * 6, 0, 5));
    // radius 0 is the rectangle
    clear(a);
    clear(b);
    CHECK(draw::rounded_rectangle(a, srect16(20, 20, 220, 150), white, 0, 6) == gfx_result::success);
    CHECK(draw::rectangle(b, srect16(20, 20, 220, 150), white, 6) == gfx_result::success);
    CHECK(same(a, b));
    save("stroke_shapes.bmp", a);
}

TEST(stroke_geometry) {
    gbmp a, b;
    // a geometry's circle is the ellipse stroke's ring, pixel for pixel
    {
        geometry g(g_geo, sizeof(g_geo));
        CHECK(g.circle(fixed24_8::from_raw(60 * 256 + 128), fixed24_8::from_raw(60 * 256 + 128), 50) == gfx_result::success);
        clear(a);
        clear(b);
        CHECK(draw::path(a, g, white, 6) == gfx_result::success);
        CHECK(draw::ellipse(b, srect16(10, 10, 110, 110), white, 6) == gfx_result::success);
        CHECK(same(a, b));
    }
    // a polyline through pixel centers is the integer polyline
    {
        static const spoint16 Z[] = {{20, 40}, {80, 20}, {60, 90}, {130, 60}, {100, 30}};
        geometry g(g_geo, sizeof(g_geo));
        CHECK(g.move_to(fixed24_8::from_raw(20 * 256 + 128), fixed24_8::from_raw(40 * 256 + 128)) == gfx_result::success);
        for (int i = 1; i < 5; ++i) CHECK(g.line_to(fixed24_8::from_raw(Z[i].x * 256 + 128), fixed24_8::from_raw(Z[i].y * 256 + 128)) == gfx_result::success);
        for (int j = 0; j < 3; ++j) {
            clear(a);
            clear(b);
            CHECK(draw::path(a, g, white, 9, line_cap(j), line_join(j)) == gfx_result::success);
            CHECK(draw::polyline(b, const_spath16(Z), white, 9, line_cap(j), line_join(j)) == gfx_result::success);
            CHECK(same(a, b));
        }
    }
    // a circle from arcs (cubics): about 2 pi r w; the cubics' joints are
    // smooth, so miter and round agree closely
    {
        geometry g(g_geo, sizeof(g_geo));
        CHECK(g.move_to(160, 110) == gfx_result::success);
        CHECK(g.arc_to(60, 60, 0, false, true, 40, 110) == gfx_result::success);
        CHECK(g.arc_to(60, 60, 0, false, true, 160, 110) == gfx_result::success);
        CHECK(g.close() == gfx_result::success);
        clear(a);
        clear(b);
        CHECK(draw::path(a, g, white, 10, line_cap::butt, line_join::miter) == gfx_result::success);
        CHECK(draw::path(b, g, white, 10, line_cap::butt, line_join::round) == gfx_result::success);
        CHECK(near(area(a), 2 * pi * 60 * 10, 0, 5));
        CHECK(max_diff(a, b) <= 8);
    }
    // an open subpath is capped; closing it joins instead
    {
        geometry g(g_geo, sizeof(g_geo));
        CHECK(g.move_to(20, 20) == gfx_result::success);
        CHECK(g.line_to(120, 20) == gfx_result::success);
        CHECK(g.line_to(120, 120) == gfx_result::success);
        CHECK(g.line_to(20, 120) == gfx_result::success);
        clear(a);
        CHECK(draw::path(a, g, white, 10, line_cap::round) == gfx_result::success);
        CHECK(at(a, 17, 20) == 255);   // the round cap behind the start
        CHECK(at(a, 20, 66) == 0);     // no fourth side
        CHECK(g.close() == gfx_result::success);
        clear(b);
        CHECK(draw::path(b, g, white, 10, line_cap::round) == gfx_result::success);
        CHECK(at(b, 20, 66) == 255);   // the closing side
        CHECK(at(b, 16, 16) == 255);   // a mitered corner
    }
    // strokes that overlap fill as one: no holes where pieces cross
    {
        geometry g(g_geo, sizeof(g_geo));
        CHECK(g.circle(100, 100, 50) == gfx_result::success);
        CHECK(g.line(20, 100, 180, 100) == gfx_result::success);
        CHECK(g.rectangle(60, 60, 80, 80) == gfx_result::success);
        clear(a);
        CHECK(draw::path(a, g, white, 8) == gfx_result::success);
        CHECK(at(a, 50, 100) == 255 && at(a, 150, 100) == 255 && at(a, 60, 100) == 255 && at(a, 100, 60) == 255);
        save("stroke_geometry.bmp", a);
    }
    // geometry16 and geometryr stroke as geometry does for whole coordinates
    {
        geometry g(g_geo, 4096);
        geometry16 g16(g_geo + 4096, 2048);
        CHECK(g.move_to(30, 30) == gfx_result::success);
        CHECK(g16.move_to(30, 30) == gfx_result::success);
        CHECK(g.cubic_to(100, 0, 160, 200, 220, 120) == gfx_result::success);
        CHECK(g16.cubic_to(100, 0, 160, 200, 220, 120) == gfx_result::success);
        clear(a);
        clear(b);
        CHECK(draw::path(a, g, white, 7, line_cap::round) == gfx_result::success);
        CHECK(draw::path(b, g16, white, 7, line_cap::round) == gfx_result::success);
        CHECK(same(a, b));
#ifndef GFX_NO_FLOATING_POINT
        geometryr gr(g_geo + 6144, 2048);
        CHECK(gr.move_to(30, 30) == gfx_result::success);
        CHECK(gr.cubic_to(100, 0, 160, 200, 220, 120) == gfx_result::success);
        clear(b);
        CHECK(draw::path(b, gr, white, stroke_style(7.f, line_cap::round)) == gfx_result::success);
        CHECK(same(a, b));
#endif
    }
    // filled_path is rasterize
    {
        geometry g(g_geo, sizeof(g_geo));
        CHECK(g.ellipse(100, 90, 70, 40) == gfx_result::success);
        clear(a);
        clear(b);
        CHECK(draw::filled_path(a, g, white) == gfx_result::success);
        CHECK(draw::rasterize(b, g, white) == gfx_result::success);
        CHECK(same(a, b));
    }
}

TEST(stroke_degenerate) {
    gbmp b;
    // width 0 draws nothing
    clear(b);
    CHECK(draw::line(b, srect16(10, 10, 100, 100), white, 0) == gfx_result::success);
    CHECK(draw::ellipse(b, srect16(10, 10, 100, 100), white, stroke_style(0)) == gfx_result::success);
    CHECK_EQ(total(b), 0);
    // a zero-length line: nothing butt, a disc round, a square square
    clear(b);
    CHECK(draw::line(b, srect16(50, 50, 50, 50), white, 10) == gfx_result::success);
    CHECK_EQ(total(b), 0);
    CHECK(draw::line(b, srect16(50, 50, 50, 50), white, 10, line_cap::round) == gfx_result::success);
    CHECK(near(area(b), pi * 25, 0.5, 30));  // 16 chords
    clear(b);
    CHECK(draw::line(b, srect16(50, 50, 50, 50), white, 10, line_cap::square) == gfx_result::success);
    CHECK(near(area(b), 100, 0.5, 0));
    // a path reversing on itself (180 degree turns) in every join: the
    // second segment lies on the first, so its anti-aliased edges (the half
    // covered rows 45 and 55, 90 px each) are counted twice and come out
    // whole: the overlap cost of strokes from pieces, at its largest
    static const spoint16 R[] = {{20, 50}, {150, 50}, {60, 50}};
    for (int j = 0; j < 3; ++j) {
        clear(b);
        CHECK(draw::polyline(b, const_spath16(R), white, 10, line_cap::butt, line_join(j)) == gfx_result::success);
        const double want = 1300 + 90 + (j == 1 ? pi * 25 / 2 : 0);
        CHECK(near(area(b), want, 3.0, 2));
        CHECK(at(b, 100, 50) == 255 && at(b, 151, 50) == (j == 1 ? 255 : 0));
    }
    // a 1x1 ellipse and a zero-size rounded rectangle don't fail
    clear(b);
    CHECK(draw::ellipse(b, srect16(30, 30, 30, 30), white, 4) == gfx_result::success);
    CHECK(draw::rounded_rectangle(b, srect16(60, 30, 60, 30), white, 5, 4) == gfx_result::success);
    CHECK(total(b) > 0);
    // far off the target
    clear(b);
    CHECK(draw::line(b, srect16(-30000, -30000, 30000, 30000), white, 3) == gfx_result::success);
    CHECK(at(b, 100, 100) == 255);
}

TEST(stroke_transforms) {
    gbmp a, b;
    // identity is the plain draw
    static const spoint16 Z[] = {{20, 40}, {80, 20}, {60, 90}, {130, 60}, {100, 30}};
    clear(a);
    clear(b);
    CHECK(draw::polyline(a, const_spath16(Z), white, 9, line_cap::round, line_join::round, 4) == gfx_result::success);
    CHECK(draw::polyline(b, const_spath16(Z), white, 9, line_cap::round, line_join::round, 4, matrix::identity) == gfx_result::success);
    CHECK(same(a, b));
    clear(b);
    CHECK(draw::polyline(b, const_spath16(Z), white, 9, line_cap::round, line_join::round, 4, matrix()) == gfx_result::success);
    CHECK(same(a, b));
    // a scale scales the stroke: a 3x geometry at width 3 is the 1x one at width 1, scaled 3
    {
        geometry g1(g_geo, 4096), g3(g_geo + 4096, 4096);
        CHECK(g1.move_to(10, 10) == gfx_result::success);
        CHECK(g1.cubic_to(40, 0, 60, 60, 70, 40) == gfx_result::success);
        CHECK(g1.line_to(20, 60) == gfx_result::success);
        CHECK(g3.move_to(30, 30) == gfx_result::success);
        CHECK(g3.cubic_to(120, 0, 180, 180, 210, 120) == gfx_result::success);
        CHECK(g3.line_to(60, 180) == gfx_result::success);
        clear(a);
        clear(b);
        CHECK(draw::path(a, g3, white, 9, line_cap::round, line_join::round, 4) == gfx_result::success);
        CHECK(draw::path(b, g1, white, 3, line_cap::round, line_join::round, 4, matrix::create_scale(fixed16_16(3), fixed16_16(3))) == gfx_result::success);
        CHECK(near(area(b), area(a), 3.0, 5));
        // an uneven scale widens the pen one way: a horizontal line 2 wide,
        // scaled 1 by 4, is 8 tall
        clear(b);
        geometry gl(g_geo, 1024);
        CHECK(gl.line(10, 10, 110, 10) == gfx_result::success);
        CHECK(draw::path(b, gl, white, stroke_style(2), matrix::create_scale(fixed16_16(1), fixed16_16(4))) == gfx_result::success);
        CHECK(near(area(b), 800, 1.0, 3));
    }
#ifndef GFX_NO_FLOATING_POINT
    // matrixr: a quarter turn of a line
    clear(a);
    clear(b);
    CHECK(draw::line(a, srect16(100, 20, 100, 120), white, 5) == gfx_result::success);
    CHECK(draw::line(b, srect16(20, 100, 120, 100), white, stroke_style(5), matrixr::create_rotate(-3.14159265f / 2.f, pointr(100.5f, 100.5f))) ==
          gfx_result::success);
    CHECK(near(area(b), area(a), 1.0, 3));
#endif
    // a transformed stroke banded the same as one pass
    clear(a);
    clear(b);
    draw_cache all(g_cache, sizeof(g_cache)), c32(g_cache, 32);
    CHECK(draw::ellipse(a, srect16(40, 40, 200, 120), white, 7, matrix::create_rotate(30, spoint16(120, 80)), all) == gfx_result::success);
    CHECK(draw::ellipse(b, srect16(40, 40, 200, 120), white, 7, matrix::create_rotate(30, spoint16(120, 80)), c32) == gfx_result::success);
    CHECK(same(a, b));
}

TEST(stroke_clips_and_overloads) {
    gbmp a, b, f;
    // a clip shape multiplies coverage
    const auto clip = clip_to(ellipse_edges(srect16(40, 40, 160, 140)));
    clear(a);
    CHECK(draw::rectangle(a, srect16(30, 30, 170, 150), white, 25, line_join::miter, 4, clip) == gfx_result::success);
    clear(b);
    CHECK(draw::rectangle(b, srect16(30, 30, 170, 150), white, 25) == gfx_result::success);
    clear(f);
    CHECK(draw::filled_ellipse(f, srect16(40, 40, 160, 140), white) == gfx_result::success);
    int worst = 0;
    for (int i = 0; i < W * H; ++i) {
        const int want = (px(b)[i] * px(f)[i] + 127) / 255;
        const int d = want > px(a)[i] ? want - px(a)[i] : px(a)[i] - want;
        if (d > worst) worst = d;
    }
    CHECK(worst <= 1);
    // a clip rect crops
    const srect16 cr(0, 0, 100, 219);
    clear(a);
    CHECK(draw::rectangle(a, srect16(30, 30, 170, 150), white, 25, line_join::miter, 4, cr) == gfx_result::success);
    CHECK(at(a, 150, 30) == 0 && at(a, 40, 30) == 255);
    // unsigned overloads
    clear(a);
    clear(b);
    CHECK(draw::line(a, rect16(10, 10, 200, 150), white, 3) == gfx_result::success);
    CHECK(draw::line(b, srect16(10, 10, 200, 150), white, 3) == gfx_result::success);
    CHECK(same(a, b));
    clear(a);
    clear(b);
    CHECK(draw::ellipse(a, rect16(10, 10, 200, 150), white, 3) == gfx_result::success);
    CHECK(draw::ellipse(b, srect16(10, 10, 200, 150), white, 3) == gfx_result::success);
    CHECK(same(a, b));
    clear(a);
    clear(b);
    CHECK(draw::arc(a, rect16(10, 10, 200, 150), white, 10, 300, 3, line_cap::round) == gfx_result::success);
    CHECK(draw::arc(b, srect16(10, 10, 200, 150), white, 10, 300, 3, line_cap::round) == gfx_result::success);
    CHECK(same(a, b));
    clear(a);
    clear(b);
    CHECK(draw::rounded_rectangle(a, rect16(10, 10, 200, 150), white, 12, 3) == gfx_result::success);
    CHECK(draw::rounded_rectangle(b, srect16(10, 10, 200, 150), white, ssize16(12, 12), stroke_style(3)) == gfx_result::success);
    CHECK(same(a, b));
    clear(a);
    clear(b);
    CHECK(draw::rectangle(a, rect16(10, 10, 200, 150), white, 3) == gfx_result::success);
    CHECK(draw::rectangle(b, srect16(10, 10, 200, 150), white, stroke_style(3)) == gfx_result::success);
    CHECK(same(a, b));
    // a stroke as a clip shape
    {
        geometry g(g_geo, sizeof(g_geo));
        CHECK(g.circle(100, 100, 60) == gfx_result::success);
        clear(a);
        CHECK(draw::rasterize(a, rounded_rectangle_edges(srect16(0, 0, 255, 219), ssize16(0, 0)), white, fill_rule::non_zero, clip_to(stroke(g, stroke_style(10)))) == gfx_result::success);
        clear(b);
        CHECK(draw::path(b, g, white, 10) == gfx_result::success);
        CHECK(max_diff(a, b) <= 1);
    }
}

TEST(stroke_translucent_565) {
    // a translucent stroke blends each pixel once, overlaps included
    using bmp565 = static_bitmap<rgb_pixel<16>, 96, 64>;
    bmp565 b;
    b.fill(b.bounds(), rgb_pixel<16>(0, 0, 0));
    const rgba_pixel<32> c(255, 255, 255, 128);
    static const spoint16 V[] = {{10, 10}, {80, 30}, {10, 50}, {60, 5}};
    CHECK(draw::polyline(b, const_spath16(V), c, 9, line_cap::round, line_join::round) == gfx_result::success);
    int top = 0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 96; ++x) {
            rgb_pixel<16> p;
            (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
            if (p.channel8<1>() > top) top = p.channel8<1>();
        }
    }
    CHECK(top >= 120 && top <= 132);  // once: twice would be about 190
}

#ifdef GFX_HAS_PROGMEM
static const spoint16 k_pm_zig[] GFX_PROGMEM = {{20, 40}, {80, 20}, {60, 90}, {130, 60}, {100, 30}};
TEST(stroke_progmem_paths) {
    static const spoint16 ram[] = {{20, 40}, {80, 20}, {60, 90}, {130, 60}, {100, 30}};
    gbmp a, b;
    clear(a);
    clear(b);
    CHECK(draw::polyline(a, progmem_spath16(k_pm_zig), white, 7, line_cap::round, line_join::round) == gfx_result::success);
    CHECK(draw::polyline(b, const_spath16(ram), white, 7, line_cap::round, line_join::round) == gfx_result::success);
    CHECK(same(a, b));
    clear(a);
    clear(b);
    CHECK(draw::polygon(a, progmem_spath16(k_pm_zig), white, stroke_style(5)) == gfx_result::success);
    CHECK(draw::polygon(b, const_spath16(ram), white, stroke_style(5)) == gfx_result::success);
    CHECK(same(a, b));
}
#endif

TEST(stroke_estimates_bound) {
    // the shapes' cell estimates (which spare the rasterizer a counting walk)
    // are upper bounds on what the walk counts
    g_rand = 5;
    spoint16 pts[12];
    int under = 0;
    auto chk = [&under](const auto& s) {
        helpers::raster_estimate_sink w;
        s.edges(w);
        if (s.cells_estimate() < w.cells) ++under;
    };
    for (int it = 0; it < 3000; ++it) {
        const helpers::stroke_params p(stroke_style(fixed24_8::from_raw(rnd(40 * 256) + 16), line_cap(rnd(3)), line_join(rnd(3)),
                                                    fixed24_8::from_raw(rnd(10 * 256) + 256)));
        const int n = rnd(10) + 2;
        for (int i = 0; i < n; ++i) pts[i] = spoint16(int16_t(rnd(300)), int16_t(rnd(300)));
        chk(stroke_edges<helpers::stroke_path_source<false>>(helpers::stroke_path_source<false>(const_spath16(size_t(n), pts)), p));
        chk(stroke_edges<helpers::stroke_path_source<true>>(helpers::stroke_path_source<true>(const_spath16(size_t(n), pts)), p));
        const srect16 r(int16_t(rnd(300)), int16_t(rnd(300)), int16_t(rnd(300)), int16_t(rnd(300)));
        chk(stroke_edges<helpers::stroke_line_source>(helpers::stroke_line_source(r), p));
        chk(stroke_edges<helpers::stroke_ellipse_source>(helpers::stroke_ellipse_source(r), p));
        chk(stroke_edges<helpers::stroke_arc_source>(helpers::stroke_arc_source(r, int16_t(rnd(720) - 360), int16_t(rnd(720) - 360)), p));
        chk(stroke_edges<helpers::stroke_rrect_source>(helpers::stroke_rrect_source(r, ssize16(int16_t(rnd(60)), int16_t(rnd(60)))), p));
    }
    CHECK_EQ(under, 0);
}

TEST(raster_band_growth_after_empty_bands) {
    // empty bands double the band height; one too tall for even its row heads
    // must be halved, not fail (found with dashed strokes, whose gaps leave
    // empty bands)
    gbmp a, b;
    geometry g(g_geo, sizeof(g_geo));
    CHECK(g.circle(60, 8, 6) == gfx_result::success);
    CHECK(g.circle(200, 210, 6) == gfx_result::success);
    clear(a);
    CHECK(draw::filled_path(a, g, white) == gfx_result::success);
    for (size_t sz = 16; sz <= 400; sz += 24) {
        draw_cache c(g_cache, sz);
        clear(b);
        CHECK(draw::filled_path(b, g, white, fill_rule::non_zero, c) == gfx_result::success);
        CHECK(same(a, b));
        clear(b);
        CHECK(draw::path(b, g, white, 3, line_cap::butt, line_join::miter, 4, c, clip_to(ellipse_edges(srect16(0, 0, 255, 219)))) == gfx_result::success);
    }
}

namespace {
// draws a source through the edge-list path (in bytes of memory) or the
// banded path, into b; returns whether the edge list was used
template <typename Source>
bool draw_path_kind(gbmp& b, const Source& src, fill_rule rule, size_t bytes, bool edge_list) {
    helpers::solid_span_renderer<gbmp, gray> rn(b, white, nullptr);
    srect16 area;
    if (!src.bounds(&area)) return edge_list;
    area = area.normalize();
    if (!area.intersects(rn.clip())) return edge_list;
    area = area.crop(rn.clip());
    if (edge_list) {
        helpers::raster_edges_result er;
        (void)helpers::raster_run_edges(src, area, rule, g_cache, bytes, rn, &er);
        return er == helpers::raster_edges_result::done;
    }
    if (bytes != sizeof(g_cache)) {
        // dense bands, re-walked
        if (helpers::raster_dense_rows(int32_t(area.x2) - int32_t(area.x1) + 1, bytes) < 1) return false;
        (void)helpers::raster_run_dense_bands(src, area, rule, g_cache, bytes, rn);
        return true;
    }
    helpers::raster_estimate_sink est;
    src.edges(est);
    (void)helpers::raster_run(src, area, rule, g_cache, bytes, est.cells, rn);
    return false;
}
}  // namespace

TEST(raster_edge_list_matches_banded) {
    // the edge-list path and the dense bands write the same pixels as the banded cells, at every
    // memory size where it fits (and its fallbacks: a row whose cells
    // overflow, more edges active at once than fit)
    g_rand = 4242;
    gbmp a, b;
    int diffs = 0, used = 0, runs = 0;
    for (int it = 0; it < 120; ++it) {
        geometry g(g_geo, sizeof(g_geo));
        random_geometry(g);
        const stroke_style s = random_style();
        const fill_rule rule = rnd(2) != 0 ? fill_rule::even_odd : fill_rule::non_zero;
        const size_t sizes[] = {300, 512, 700, 1024, 2048, 6000, 65536};
        for (int kind = 0; kind < 2; ++kind) {
            clear(a);
            if (kind == 0) {
                (void)draw_path_kind(a, g.view(), rule, sizeof(g_cache), false);
            } else {
                (void)draw_path_kind(a, stroke(g, s), fill_rule::non_zero, sizeof(g_cache), false);
            }
            for (size_t sz : sizes) {
                clear(b);
                const bool u = kind == 0 ? draw_path_kind(b, g.view(), rule, sz, true) : draw_path_kind(b, stroke(g, s), fill_rule::non_zero, sz, true);
                ++runs;
                if (u) {
                    ++used;
                    if (!same(a, b)) ++diffs;
                }
                // dense bands at the same size
                clear(b);
                const bool ud = kind == 0 ? draw_path_kind(b, g.view(), rule, sz, false) : draw_path_kind(b, stroke(g, s), fill_rule::non_zero, sz, false);
                if (ud && !same(a, b)) ++diffs;
            }
        }
    }
    CHECK_EQ(diffs, 0);
    printf("    edge list used in %d of %d\n", used, runs);
    CHECK(used > runs / 4);
}

#ifdef GFX_THIN_LINES
namespace {
// a stroke's edges, and nothing else of it
struct by_edges {
    stroke_edges<helpers::stroke_path_source<false>> s;
    bool bounds(srect16* out_bounds) const { return s.bounds(out_bounds); }
    template <typename Sink>
    void edges(Sink& sink) const {
        s.edges(sink);
    }
};
}  // namespace
#endif
// thin lines and round-joined polylines are drawn by distance, not by edges
// (stroke_thin): close to the edges' coverage, whatever the clip, the cache and the memory
TEST(stroke_thin_lines) {
#ifdef GFX_THIN_LINES
    static uint8_t ma[100 * 100], mb[100 * 100], edges_mem[32768];
    bitmap<gray> a(size16(100, 100), ma), b(size16(100, 100), mb);
    uint32_t seed = 77;
    int64_t all_a = 0, all_b = 0, all_d = 0;
    const auto rnd = [&](int n) {
        seed = seed * 1103515245u + 12345u;
        return int((seed >> 16) % unsigned(n));
    };
    for (int k = 0; k < 400; ++k) {
        a.fill(black);
        b.fill(black);
        fixed24_8 w;
        w.raw = 128 + rnd(1400);
        const line_cap cap = rnd(2) ? line_cap::round : line_cap::butt;
        pointfx p[6];
        const int n = k & 1 ? 2 : 3 + rnd(4);
        for (int i = 0; i < n; ++i) {
            p[i].x.raw = rnd(100 * 256);
            p[i].y.raw = rnd(100 * 256);
        }
        const const_pathfx path(size_t(n), p);
        draw_cache big(edges_mem, sizeof(edges_mem));
        CHECK(draw::polyline(a, path, white, w, cap, line_join::round, 4, draw_cache_none) == gfx_result::success);
        CHECK(draw::rasterize(b, by_edges{helpers::make_stroke(helpers::stroke_path_source<false>(path), helpers::stroke_params(w, cap, line_join::round, 4))}, white, fill_rule::non_zero, big) ==
              gfx_result::success);
        int64_t sa = 0, sb = 0, sd = 0;
        for (int i = 0; i < 100 * 100; ++i) {
            sa += ma[i];
            sb += mb[i];
            sd += ma[i] > mb[i] ? ma[i] - mb[i] : mb[i] - ma[i];
        }
        // (a hairline that doubles back is brighter by its edges: it's drawn over itself)
        CHECK(sd * 100 <= sb * 30 + 200000);
        all_a += sa;
        all_b += sb;
        all_d += sd;
        // drawn in strips it's the same
        b.fill(black);
        for (int y = 0; y < 100; y += 17) CHECK(draw::polyline(b, path, white, w, cap, line_join::round, 4, draw_cache_none, srect16(0, int16_t(y), 60, int16_t(y + 16))) == gfx_result::success);
        for (int y = 0; y < 100; y += 17) CHECK(draw::polyline(b, path, white, w, cap, line_join::round, 4, draw_cache_none, srect16(61, int16_t(y), 99, int16_t(y + 16))) == gfx_result::success);
        CHECK(memcmp(ma, mb, sizeof(ma)) == 0);
    }
    CHECK(all_d * 100 <= all_b * 3);
    CHECK(all_a * 100 <= all_b * 101 && all_b * 100 <= all_a * 101);
    // wider than a tile, and more points than have their directions kept
    static uint8_t mw[700 * 20], mv[700 * 20];
    bitmap<gray> wide(size16(700, 20), mw), strips(size16(700, 20), mv);
    static spoint16 z[90];
    for (int i = 0; i < 90; ++i) z[i] = spoint16(int16_t(i * 8 - 5), int16_t(i & 1 ? 3 : 15));
    wide.fill(black);
    strips.fill(black);
    CHECK(draw::polyline(wide, const_spath16(z), white, 2, line_cap::butt, line_join::round, 4, draw_cache_none) == gfx_result::success);
    for (int x = 0; x < 700; x += 100) {
        CHECK(draw::polyline(strips, const_spath16(z), white, 2, line_cap::butt, line_join::round, 4, draw_cache_none, srect16(int16_t(x), 0, int16_t(x + 99), 19)) == gfx_result::success);
    }
    CHECK(memcmp(mw, mv, sizeof(mw)) == 0);
    CHECK(mw[9 * 700 + 350] != 0 || mw[9 * 700 + 351] != 0 || mw[9 * 700 + 352] != 0 || mw[9 * 700 + 353] != 0);
    // points on top of each other are the rasterizer's
    const spoint16 same[] = {spoint16(10, 10), spoint16(10, 10), spoint16(30, 14)};
    a.fill(black);
    CHECK(draw::polyline(a, const_spath16(same), white, 3, line_cap::round, line_join::round, 4, draw_cache_none) == gfx_result::success);
    CHECK(ma[12 * 100 + 20] == 255);
#endif
}
// level and upright lines with flat ends are drawn as the rectangles they are: what the
// edges give, within a level for rounding, whatever the direction, dashes and clip
TEST(stroke_bars) {
#ifdef GFX_THIN_LINES
    static uint8_t ma[100 * 100], mb[100 * 100];
    bitmap<gray> a(size16(100, 100), ma), b(size16(100, 100), mb);
    uint32_t seed = 79;
    const auto rnd = [&](int n) {
        seed = seed * 1103515245u + 12345u;
        return int((seed >> 16) % unsigned(n));
    };
    draw_cache edges(default_allocator());
    int most = 0;
    for (int k = 0; k < 1500; ++k) {
        a.fill(black);
        b.fill(black);
        fixed24_8 w;
        w.raw = 40 + rnd(2200);
        stroke_style style(w, rnd(2) ? line_cap::square : line_cap::butt);
        fixed24_8 dash[4];
        const size_t count = size_t(1 + rnd(4));
        for (size_t i = 0; i < count; ++i) dash[i].raw = 200 + rnd(3000);
        if (rnd(4) != 0) style = style.dashed(dash, count, fixed24_8(rnd(60) - 30));
        pointfx p[2];
        p[0].x.raw = rnd(140 * 256) - 20 * 256;
        p[0].y.raw = rnd(140 * 256) - 20 * 256;
        p[1] = p[0];
        (k & 1 ? p[1].x : p[1].y).raw = rnd(140 * 256) - 20 * 256;
        if (p[0].x.raw == p[1].x.raw && p[0].y.raw == p[1].y.raw) continue;
        const const_pathfx path(2, p);
        CHECK(draw::polyline(a, path, white, style, draw_cache_none) == gfx_result::success);
        CHECK(draw::rasterize(b, by_edges{helpers::make_stroke(helpers::stroke_path_source<false>(path), helpers::stroke_params(style))}, white, fill_rule::non_zero, edges) ==
              gfx_result::success);
        // (square ends that overlap fill as one here, and a little too strongly by their edges)
        bool overlaps = false;
        if (style.cap == line_cap::square && style.dash != nullptr) {
            for (size_t i = 0; i < count; ++i) overlaps = overlaps || dash[i].raw <= w.raw + 256;
        }
        for (int i = 0; i < 100 * 100 && !overlaps; ++i) {
            const int d = ma[i] > mb[i] ? ma[i] - mb[i] : mb[i] - ma[i];
            if (d > most) most = d;
        }
        b.fill(black);
        for (int y = 0; y < 100; y += 17) {
            CHECK(draw::polyline(b, path, white, style, draw_cache_none, srect16(0, int16_t(y), 60, int16_t(y + 16))) == gfx_result::success);
            CHECK(draw::polyline(b, path, white, style, draw_cache_none, srect16(61, int16_t(y), 99, int16_t(y + 16))) == gfx_result::success);
        }
        CHECK(memcmp(ma, mb, sizeof(ma)) == 0);
    }
    printf("    bars: at most %d from their edges\n", most);
    CHECK(most <= 3);
#endif
}
// and so are their dashes, where the edges of them all would take a lot of memory
TEST(stroke_thin_dashes) {
#ifdef GFX_THIN_LINES
    static uint8_t ma[100 * 100], mb[100 * 100];
    bitmap<gray> a(size16(100, 100), ma), b(size16(100, 100), mb);
    uint32_t seed = 78;
    int64_t all_a = 0, all_b = 0, all_d = 0;
    const auto rnd = [&](int n) {
        seed = seed * 1103515245u + 12345u;
        return int((seed >> 16) % unsigned(n));
    };
    draw_cache edges(default_allocator());
    for (int k = 0; k < 400; ++k) {
        a.fill(black);
        b.fill(black);
        fixed24_8 w;
        w.raw = 384 + rnd(1400);
        const line_cap cap = rnd(2) ? line_cap::round : line_cap::butt;
        // on, off: at least a pixel each, or a round dot. An odd count too
        int16_t dash[4];
        const size_t count = size_t(1 + rnd(4));
        for (size_t i = 0; i < count; ++i) dash[i] = int16_t(2 + rnd(14));
        if (cap == line_cap::round && count == 2 && rnd(3) == 0) dash[0] = 0;
        const stroke_style style = stroke_style(w, cap, line_join::round).dashed(dash, count, fixed24_8(rnd(60) - 30));
        pointfx p[6];
        const int n = k & 1 ? 2 : 3 + rnd(4);
        for (int i = 0; i < n; ++i) {
            p[i].x.raw = rnd(100 * 256);
            p[i].y.raw = rnd(100 * 256);
        }
        const const_pathfx path(size_t(n), p);
        CHECK(draw::polyline(a, path, white, style, draw_cache_none) == gfx_result::success);
        CHECK(draw::rasterize(b, by_edges{helpers::make_stroke(helpers::stroke_path_source<false>(path), helpers::stroke_params(style))}, white, fill_rule::non_zero, edges) ==
              gfx_result::success);
        int64_t sa = 0, sb = 0, sd = 0;
        for (int i = 0; i < 100 * 100; ++i) {
            sa += ma[i];
            sb += mb[i];
            sd += ma[i] > mb[i] ? ma[i] - mb[i] : mb[i] - ma[i];
        }
        CHECK(sd * 100 <= sb * 15 + 200000);
        all_a += sa;
        all_b += sb;
        all_d += sd;
        // drawn in strips it's the same
        b.fill(black);
        for (int y = 0; y < 100; y += 17) CHECK(draw::polyline(b, path, white, style, draw_cache_none, srect16(0, int16_t(y), 60, int16_t(y + 16))) == gfx_result::success);
        for (int y = 0; y < 100; y += 17) CHECK(draw::polyline(b, path, white, style, draw_cache_none, srect16(61, int16_t(y), 99, int16_t(y + 16))) == gfx_result::success);
        CHECK(memcmp(ma, mb, sizeof(ma)) == 0);
    }
    printf("    dashes by distance: ink %+.2f%%, off by %.2f%%\n", 100.0 * double(all_a - all_b) / double(all_b), 100.0 * double(all_d) / double(all_b));
    CHECK(all_d * 100 <= all_b * 5);
    CHECK(all_a * 100 <= all_b * 102 && all_b * 100 <= all_a * 102);
    // the bench's: 32 points, some 300 dashes. No cache gets big for it
    static uint8_t mz[320 * 240];
    bitmap<gray> z(size16(320, 240), mz);
    spoint16 zig[32];
    for (int i = 0; i < 32; ++i) zig[i] = spoint16(int16_t(10 + i * 19 / 2), int16_t(i & 1 ? 60 : 180));
    const int16_t on_off[] = {8, 4};
    stats_allocator heap(default_allocator());
    draw_cache cache(heap);
    z.fill(black);
    CHECK(draw::polyline(z, const_spath16(zig), white, stroke_style(3, line_cap::round, line_join::round).dashed(on_off), cache) == gfx_result::success);
    CHECK(heap.peak() == 0);
#endif
}
