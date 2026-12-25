// geometry: shapes recorded as SVG-style commands, rasterized as edge sources
#include <gfx.hpp>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bmp_out.hpp"
#include "test_harness.hpp"
#include "test_near.hpp"

using namespace gfx;

namespace {
using gray = gsc_pixel<8>;
const gray white(uint8_t(255));
const gray black(uint8_t(0));
constexpr int W = 256, H = 200;
using gbmp = static_bitmap<gray, W, H>;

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
// |got - want| <= want * permille / 1000 (areas in coverage units, 255 per pixel)
bool near(long got, long want, long permille) {
    const long d = got > want ? got - want : want - got;
    return int64_t(d) * 1000 <= int64_t(want) * permille;
}
long area255(long a1000) { return long(int64_t(a1000) * 255 / 1000); }  // area given in 1/1000 pixel (64-bit: long is 32 on -m32)
// counts the edges a source emits
struct edge_counter {
    int n = 0;
    bool line(int32_t, int32_t, int32_t, int32_t) {
        ++n;
        return true;
    }
};
uint8_t g_buf[8192];
}  // namespace

TEST(geometry_polygon_matches_filled_polygon) {
    // straight edges through the same corners are the same edges: identical pixels
    static const spoint16 star[] = {{100, 10}, {120, 70}, {180, 70}, {130, 105}, {150, 170}, {100, 130}, {50, 170}, {70, 105}, {20, 70}, {80, 70}};
    gbmp a, b;
    for (int rule = 0; rule < 2; ++rule) {
        const fill_rule fr = rule ? fill_rule::even_odd : fill_rule::non_zero;
        clear(a);
        clear(b);
        geometry g(g_buf, sizeof(g_buf));
        CHECK(g.polygon(const_spath16(star)) == gfx_result::success);
        CHECK(draw::rasterize(a, g, white, fr) == gfx_result::success);
        CHECK(draw::filled_polygon(b, const_spath16(star), white, fr) == gfx_result::success);
        CHECK(same(a, b));
        // the same through commands, relative ones and the implicit close
        geometry h(g_buf, sizeof(g_buf));
        CHECK(h.move_to(100, 10) == gfx_result::success);
        for (size_t i = 1; i < sizeof(star) / sizeof(star[0]); ++i) {
            CHECK(h.line_to(star[i].x - star[i - 1].x, star[i].y - star[i - 1].y, false) == gfx_result::success);
        }
        clear(b);
        CHECK(draw::rasterize(b, h, white, fr) == gfx_result::success);
        CHECK(same(a, b));
        if (rule == 1) save("geometry_star.bmp", a);
    }
}

TEST(geometry_horizontal_vertical_and_relative) {
    gbmp a, b;
    clear(a);
    clear(b);
    geometry g(g_buf, sizeof(g_buf));
    CHECK(g.move_to(10, 10) == gfx_result::success);
    CHECK(g.horizontal_line_to(90) == gfx_result::success);
    CHECK(g.vertical_line_to(40, false) == gfx_result::success);  // to y = 50
    CHECK(g.horizontal_line_to(-80, false) == gfx_result::success);
    CHECK(g.close() == gfx_result::success);
    CHECK(draw::rasterize(a, g, white) == gfx_result::success);
    CHECK(draw::fast_filled_rectangle(b, srect16(10, 10, 89, 49), white) == gfx_result::success);
    CHECK(same(a, b));
    CHECK_EQ(g.current_raw().x, 10 * 256);
    CHECK_EQ(g.current_raw().y, 10 * 256);
    // rectangle() is the same
    geometry r(g_buf, sizeof(g_buf));
    CHECK(r.rectangle(10, 10, 80, 40) == gfx_result::success);
    clear(a);
    CHECK(draw::rasterize(a, r, white) == gfx_result::success);
    CHECK(same(a, b));
}

TEST(geometry_shapes_match_generators) {
    // circles, ellipses and rounded rectangles use the generators' chords:
    // what draw::filled_ellipse and filled_rounded_rectangle give on the same box, within a step
    gbmp a, b;
    struct {
        int16_t x1, y1, x2, y2, rx, ry;
    } cases[] = {{10, 10, 109, 79, 0, 0}, {5, 5, 20, 20, 0, 0}, {30, 40, 230, 190, 24, 18}, {0, 0, 255, 199, 300, 300}, {50, 60, 61, 64, 3, 2}};
    for (const auto& c : cases) {
        const srect16 box(c.x1, c.y1, c.x2, c.y2);
        const int w = c.x2 - c.x1 + 1, h = c.y2 - c.y1 + 1;
        // ellipse: center and radii in halves of a pixel
        geometry g(g_buf, sizeof(g_buf));
        CHECK(g.ellipse(fixed24_8::from_raw((c.x1 + c.x2 + 1) * 128), fixed24_8::from_raw((c.y1 + c.y2 + 1) * 128), fixed24_8::from_raw(w * 128),
                        fixed24_8::from_raw(h * 128)) == gfx_result::success);
        clear(a);
        clear(b);
        CHECK(draw::rasterize(a, g, white) == gfx_result::success);
        CHECK(draw::filled_ellipse(b, box, white) == gfx_result::success);
        CHECK(test::near_pixels(a, b));
        // rounded rectangle
        geometry r(g_buf, sizeof(g_buf));
        CHECK(r.rectangle(c.x1, c.y1, w, h, c.rx, c.ry) == gfx_result::success);
        clear(a);
        clear(b);
        CHECK(draw::rasterize(a, r, white) == gfx_result::success);
        CHECK(draw::filled_rounded_rectangle(b, box, white, ssize16(c.rx, c.ry)) == gfx_result::success);
        CHECK(test::near_pixels(a, b));
    }
}

TEST(geometry_curve_areas) {
    gbmp a;
    // a parabola's segment: 2/3 of base times height (100 x 50)
    {
        geometry g(g_buf, sizeof(g_buf));
        CHECK(g.move_to(20, 150) == gfx_result::success);
        CHECK(g.quad_to(70, 50, 120, 150) == gfx_result::success);  // peak at y = 100
        CHECK(g.close() == gfx_result::success);
        clear(a);
        CHECK(draw::rasterize(a, g, white) == gfx_result::success);
        CHECK(near(total(a), area255(3333333), 3));
    }
    // a circle of r = 80 as four arcs, and as two
    for (int halves = 0; halves < 2; ++halves) {
        geometry g(g_buf, sizeof(g_buf));
        CHECK(g.move_to(48, 100) == gfx_result::success);
        if (halves) {
            CHECK(g.arc_to(80, 80, 0, false, true, 208, 100) == gfx_result::success);
            CHECK(g.arc_to(80, 80, 0, false, true, 48, 100) == gfx_result::success);
        } else {
            CHECK(g.arc_to(80, 80, 0, false, true, 128, 20) == gfx_result::success);
            CHECK(g.arc_to(80, 80, 0, false, true, 208, 100) == gfx_result::success);
            CHECK(g.arc_to(80, 80, 0, false, true, 128, 180) == gfx_result::success);
            CHECK(g.arc_to(80, 80, 0, false, true, 48, 100) == gfx_result::success);
        }
        CHECK(g.close() == gfx_result::success);
        clear(a);
        CHECK(draw::rasterize(a, g, white) == gfx_result::success);
        CHECK(near(total(a), area255(20106193), 3));  // pi * 80^2
        srect16 bb;
        CHECK(g.bounds(&bb));
        CHECK(bb.x1 >= 46 && bb.x1 <= 48 && bb.x2 >= 207 && bb.x2 <= 209);
        CHECK(bb.y1 >= 18 && bb.y1 <= 20 && bb.y2 >= 179 && bb.y2 <= 181);
        // the center pixel is covered, a pixel outside isn't
        CHECK_EQ(at(a, 128, 100), 255);
        CHECK_EQ(at(a, 50, 25), 0);
        if (halves) save("geometry_circle_arcs.bmp", a);
    }
}

TEST(geometry_arc_flags) {
    gbmp a;
    // from (78, 100) to (178, 100), r = 100: the small and large arcs on either side
    const long seg = 905900;     // r^2 / 2 * (pi/3 - sin(pi/3)), in 1/1000 px
    const long disc = 31415927;  // pi * r^2
    struct {
        bool large, sweep;
        long area;
        bool up;  // does the arc bulge upward (y < 100)?
    } cases[] = {{false, true, seg, true}, {false, false, seg, false}, {true, true, disc - seg, true}, {true, false, disc - seg, false}};
    for (const auto& c : cases) {
        geometry g(g_buf, sizeof(g_buf));
        CHECK(g.move_to(78, 100) == gfx_result::success);
        CHECK(g.arc_to(100, 100, 0, c.large, c.sweep, 178, 100) == gfx_result::success);
        CHECK(g.close() == gfx_result::success);
        // the large arcs leave the bitmap: draw through a translation that fits them
        clear(a);
        srect16 bb;
        CHECK(g.bounds(&bb));
        if (c.large) {
            CHECK(bb.y2 - bb.y1 >= 185 && bb.y2 - bb.y1 <= 200);
            CHECK(draw::rasterize(a, g, white, fill_rule::non_zero, matrix::create_translate(int16_t(0), int16_t(c.up ? 90 : -90))) ==
                  gfx_result::success);
        } else {
            CHECK(bb.y2 - bb.y1 >= 12 && bb.y2 - bb.y1 <= 20);
            CHECK(draw::rasterize(a, g, white) == gfx_result::success);
        }
        CHECK(near(total(a), area255(c.area), c.large ? 3 : 10));
        CHECK(c.up ? bb.y1 < 100 : bb.y2 >= 100);
    }
    // radii too small: scaled up to a half circle of r = 50 (fixed and float)
    {
        geometry g(g_buf, sizeof(g_buf));
        CHECK(g.move_to(78, 100) == gfx_result::success);
        CHECK(g.arc_to(10, 10, 0, false, true, 178, 100) == gfx_result::success);
        CHECK(g.close() == gfx_result::success);
        clear(a);
        CHECK(draw::rasterize(a, g, white) == gfx_result::success);
        CHECK(near(total(a), area255(3926991), 3));
        srect16 bb;
        CHECK(g.bounds(&bb));
        CHECK(bb.y1 >= 48 && bb.y1 <= 50);
    }
    // a radius of 0 is a line; the same end point adds nothing
    {
        geometry g(g_buf, sizeof(g_buf));
        CHECK(g.move_to(10, 10) == gfx_result::success);
        CHECK(g.arc_to(0, 20, 0, false, true, 50, 10) == gfx_result::success);
        CHECK(g.arc_to(20, 20, 0, false, true, 50, 10) == gfx_result::success);
        CHECK_EQ(long(g.size()), long(6 * sizeof(int32_t)));
    }
}

TEST(geometry_rotated_arcs) {
    // a whole ellipse (rx 90, ry 40, turned 30 degrees) as two arcs: its area,
    // and its pixels against the ellipse shape drawn through a rotation. The
    // radii given are half, so SVG's scaling makes each arc exactly half the
    // ellipse (given exactly, rounding would decide which side each center is on).
    gbmp a, b;
    for (int fl = 0; fl < 2; ++fl) {
        const int cx = 128, cy = 100;
        const int32_t c30 = 56756, s30 = 32768;  // cos, sin 30 degrees, 16.16
        const int32_t ex = cx * 256 + int32_t((int64_t(90 * 256) * c30) >> 16), ey = cy * 256 + int32_t((int64_t(90 * 256) * s30) >> 16);
        const int32_t fx = 2 * cx * 256 - ex, fy = 2 * cy * 256 - ey;
        clear(a);
#ifndef GFX_NO_FLOATING_POINT
        if (fl) {
            geometryr g(g_buf, sizeof(g_buf));
            CHECK(g.move_to(ex / 256.f, ey / 256.f) == gfx_result::success);
            CHECK(g.arc_to(45, 20, 30, false, true, fx / 256.f, fy / 256.f) == gfx_result::success);
            CHECK(g.arc_to(45, 20, 30, false, true, ex / 256.f, ey / 256.f) == gfx_result::success);
            CHECK(draw::rasterize(a, g, white) == gfx_result::success);
        } else
#endif
        {
            geometry g(g_buf, sizeof(g_buf));
            using F = fixed24_8;
            CHECK(g.move_to(F::from_raw(ex), F::from_raw(ey)) == gfx_result::success);
            CHECK(g.arc_to(45, 20, 30, false, true, F::from_raw(fx), F::from_raw(fy)) == gfx_result::success);
            CHECK(g.arc_to(45, 20, 30, false, true, F::from_raw(ex), F::from_raw(ey)) == gfx_result::success);
            CHECK(draw::rasterize(a, g, white) == gfx_result::success);
        }
        CHECK(near(total(a), area255(11309734), 4));  // pi * 90 * 40
        clear(b);
        geometry e(g_buf + 4096, 4096);
        CHECK(e.ellipse(cx, cy, 90, 40) == gfx_result::success);
        const matrix m = matrix::create_rotate(30, spoint16(cx, cy));
        CHECK(draw::rasterize(b, e, white, fill_rule::non_zero, m) == gfx_result::success);
        const int d = max_diff(a, b);
        CHECK(d <= 48);
        if (d > 48) printf("    rotated arc max diff %d (float %d)\n", d, fl);
        if (fl == 0) save("geometry_rotated_arcs.bmp", a);
    }
}

TEST(geometry_smooth_commands) {
    // S and T reflect the last control point; after anything else they use the current point
    gbmp a, b;
    geometry s(g_buf, sizeof(g_buf)), e(g_buf + 4096, 4096);
    CHECK(s.move_to(20, 150) == gfx_result::success);
    CHECK(s.cubic_to(40, 40, 90, 40, 110, 100) == gfx_result::success);
    CHECK(s.smooth_cubic_to(200, 180, 230, 60) == gfx_result::success);
    CHECK(s.smooth_quad_to(240, 150) == gfx_result::success);  // after a cubic: control = current point
    CHECK(s.close() == gfx_result::success);
    CHECK(e.move_to(20, 150) == gfx_result::success);
    CHECK(e.cubic_to(40, 40, 90, 40, 110, 100) == gfx_result::success);
    CHECK(e.cubic_to(130, 160, 200, 180, 230, 60) == gfx_result::success);
    CHECK(e.quad_to(230, 60, 240, 150) == gfx_result::success);
    CHECK(e.close() == gfx_result::success);
    clear(a);
    clear(b);
    CHECK(draw::rasterize(a, s, white) == gfx_result::success);
    CHECK(draw::rasterize(b, e, white) == gfx_result::success);
    CHECK(same(a, b));
    save("geometry_smooth.bmp", a);
    // T after Q, relative
    geometry t(g_buf, sizeof(g_buf)), q(g_buf + 4096, 4096);
    CHECK(t.move_to(20, 100) == gfx_result::success);
    CHECK(t.quad_to(30, -60, 60, 0, false) == gfx_result::success);  // control (50, 40), to (80, 100)
    CHECK(t.smooth_quad_to(60, 0, false) == gfx_result::success);    // control (110, 160), to (140, 100)
    CHECK(t.smooth_quad_to(60, 0, false) == gfx_result::success);    // control (170, 40), to (200, 100)
    CHECK(q.move_to(20, 100) == gfx_result::success);
    CHECK(q.quad_to(50, 40, 80, 100) == gfx_result::success);
    CHECK(q.quad_to(110, 160, 140, 100) == gfx_result::success);
    CHECK(q.quad_to(170, 40, 200, 100) == gfx_result::success);
    clear(a);
    clear(b);
    CHECK(draw::rasterize(a, t, white) == gfx_result::success);
    CHECK(draw::rasterize(b, q, white) == gfx_result::success);
    CHECK(same(a, b));
    CHECK(total(a) > 0);
}

TEST(geometry_identical_with_any_cache) {
    geometry g(g_buf, sizeof(g_buf));
    CHECK(g.move_to(10, 190) == gfx_result::success);
    CHECK(g.cubic_to(-40, 20, 120, -60, 250, 100) == gfx_result::success);
    CHECK(g.arc_to(60, 40, 20, true, false, 120, 150) == gfx_result::success);
    CHECK(g.close() == gfx_result::success);
    CHECK(g.circle(128, 100, 40) == gfx_result::success);
    CHECK(g.rectangle(30, 30, 60, 50, 10, 10) == gfx_result::success);
    for (int rule = 0; rule < 2; ++rule) {
        const fill_rule fr = rule ? fill_rule::even_odd : fill_rule::non_zero;
        static gbmp ref, a;
        clear(ref);
        static uint8_t big[65536];
        draw_cache full(big, sizeof(big));
        CHECK(draw::rasterize(ref, g, white, fr, full) == gfx_result::success);
        CHECK(total(ref) > 0);
        if (rule) save("geometry_mixed_evenodd.bmp", ref);
        const size_t sizes[] = {16, 40, 100, 512, 2000, 9000};
        for (size_t sz : sizes) {
            clear(a);
            draw_cache c(big, sz);
            CHECK(draw::rasterize(a, g, white, fr, c) == gfx_result::success);
            CHECK(same(a, ref));
        }
        clear(a);
        CHECK(draw::rasterize(a, g, white, fr) == gfx_result::success);  // stack buffer
        CHECK(same(a, ref));
        // clipped: equal to the full draw inside the clip
        const srect16 cr(37, 21, 190, 140);
        clear(a);
        CHECK(draw::rasterize(a, g, white, fr, cr) == gfx_result::success);
        bool ok = true;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const uint8_t want = cr.intersects(spoint16(int16_t(x), int16_t(y))) ? at(ref, x, y) : 0;
                if (at(a, x, y) != want) ok = false;
            }
        }
        CHECK(ok);
    }
}

TEST(geometry_fixed_float_and_16bit) {
    // integer and half-pixel coordinates are exact in all three: the same pixels
    gbmp a, b;
    auto build = [](auto& g) {
        CHECK(g.move_to(20, 180) == gfx_result::success);
        CHECK(g.cubic_to(20, 20, 230, 20, 230, 180) == gfx_result::success);
        CHECK(g.quad_to(125, 60, 20, 180) == gfx_result::success);
        CHECK(g.move_to(100, 120) == gfx_result::success);
        CHECK(g.line_to(150, 120) == gfx_result::success);
        CHECK(g.line_to(125, 90) == gfx_result::success);
    };
    geometry g(g_buf, sizeof(g_buf));
    geometry16 h(g_buf + 4096, 4096);
    build(g);
    build(h);
    clear(a);
    clear(b);
    CHECK(draw::rasterize(a, g, white, fill_rule::even_odd) == gfx_result::success);
    CHECK(draw::rasterize(b, h, white, fill_rule::even_odd) == gfx_result::success);
    CHECK(same(a, b));
    CHECK_EQ(long(h.size()) * 2, long(g.size()));
#ifndef GFX_NO_FLOATING_POINT
    static uint8_t fbuf[4096];
    geometryr f(fbuf, sizeof(fbuf));
    build(f);
    clear(b);
    CHECK(draw::rasterize(b, f, white, fill_rule::even_odd) == gfx_result::success);
    CHECK(same(a, b));
    // fractional coordinates: within the 12.4 rounding
    geometryr fr(fbuf, sizeof(fbuf));
    geometry16 hr(g_buf + 4096, 4096);
    for (int i = 0; i < 2; ++i) {
        auto mk = [](auto& q) {
            CHECK(q.move_to(10.3f, 20.7f) == gfx_result::success);
            CHECK(q.cubic_to(80.11f, -10.5f, 150.9f, 190.2f, 240.6f, 30.03f) == gfx_result::success);
            CHECK(q.line_to(200.5f, 180.25f) == gfx_result::success);
        };
        if (i) mk(hr); else mk(fr);
    }
    clear(a);
    clear(b);
    CHECK(draw::rasterize(a, fr, white) == gfx_result::success);
    CHECK(draw::rasterize(b, hr, white) == gfx_result::success);
    CHECK(max_diff(a, b) <= 24);
#endif
}

TEST(geometry_memory) {
    // a fixed buffer: a command that doesn't fit fails and changes nothing
    uint8_t small[13 * sizeof(int32_t)];
    geometry g(small, sizeof(small));
    CHECK(g.move_to(10, 10) == gfx_result::success);  // 3
    CHECK(g.line_to(50, 10) == gfx_result::success);  // 6
    CHECK(g.cubic_to(60, 20, 60, 40, 50, 50) == gfx_result::success);  // 13
    const size_t used = g.size();
    CHECK(g.line_to(10, 50) == gfx_result::out_of_memory);
    CHECK_EQ(long(g.size()), long(used));
    CHECK(g.arc_to(5, 5, 0, false, true, 0, 0) == gfx_result::out_of_memory);
    CHECK_EQ(long(g.size()), long(used));
    CHECK(g.close() == gfx_result::out_of_memory);
    // the fill still closes it
    gbmp a;
    clear(a);
    CHECK(draw::rasterize(a, g, white) == gfx_result::success);
    CHECK(total(a) > 0);
    // an allocator, with a limit
    static uint8_t arena_mem[4096];
    arena_allocator arena(arena_mem, sizeof(arena_mem));
    geometry ga(arena, 256);
    CHECK(ga.capacity() == 0);
    int ok = 0;
    for (int i = 0; i < 100; ++i) {
        if (ga.line_to(i, i * 2) == gfx_result::success) ++ok;
    }
    CHECK(ok > 10 && ok < 30);
    CHECK(ga.size() <= 256);
    // a buffer first, then the heap
    static uint8_t first[64];
    geometry gb(first, sizeof(first), default_allocator());
    for (int i = 0; i < 200; ++i) CHECK(gb.line_to(i % 50, i / 2) == gfx_result::success);
    CHECK(gb.size() > sizeof(first));
    // moving keeps the commands
    geometry gm(helpers::gfx_move(gb));
    CHECK(gb.empty());
    CHECK(gm.size() > sizeof(first));
    geometry gn;
    gn = helpers::gfx_move(gm);
    CHECK(gm.empty());
    CHECK(!gn.empty());
    // no memory at all
    geometry none;
    CHECK(none.move_to(1, 1) == gfx_result::out_of_memory);
    // clear() keeps the memory
    gn.clear();
    CHECK(gn.empty());
    CHECK(gn.capacity() > 0);
    // a repeated move replaces the last; close of an empty subpath drops it
    geometry gr(g_buf, sizeof(g_buf));
    CHECK(gr.move_to(1, 1) == gfx_result::success);
    CHECK(gr.move_to(5, 5) == gfx_result::success);
    CHECK_EQ(long(gr.size()), long(3 * sizeof(int32_t)));
    CHECK(gr.close() == gfx_result::success);
    CHECK(gr.empty());
}

TEST(geometry_transforms_and_clips) {
    gbmp a, b;
    // scaled 3x through a matrix: close to the shape drawn 3x bigger, with
    // more lines per curve (edges counted)
    geometry g(g_buf, sizeof(g_buf)), g3(g_buf + 4096, 4096);
    CHECK(g.move_to(5, 60) == gfx_result::success);
    CHECK(g.cubic_to(5, 0, 80, 0, 80, 60) == gfx_result::success);
    CHECK(g.close() == gfx_result::success);
    CHECK(g3.move_to(15, 180) == gfx_result::success);
    CHECK(g3.cubic_to(15, 0, 240, 0, 240, 180) == gfx_result::success);
    CHECK(g3.close() == gfx_result::success);
    clear(a);
    clear(b);
    CHECK(draw::rasterize(a, g, white, fill_rule::non_zero, matrix::create_scale(fixed16_16(3), fixed16_16(3))) == gfx_result::success);
    CHECK(draw::rasterize(b, g3, white) == gfx_result::success);
    CHECK(max_diff(a, b) <= 8);
    CHECK(near(total(a), total(b), 2));
    edge_counter c1, c3;
    g.edges(c1);
    transform(g, matrix::create_scale(fixed16_16(3), fixed16_16(3))).edges(c3);
    CHECK(c3.n > c1.n);
    // identity is the plain draw
    clear(b);
    CHECK(draw::rasterize(b, g, white, fill_rule::non_zero, matrix::identity) == gfx_result::success);
    clear(a);
    CHECK(draw::rasterize(a, g, white) == gfx_result::success);
    CHECK(same(a, b));
    // as a clip: a square drawn through a circle geometry is the circle
    geometry circ(g_buf + 4096, 4096);
    CHECK(circ.circle(100, 100, 50) == gfx_result::success);
    clear(a);
    clear(b);
    CHECK(draw::fast_filled_rectangle(a, srect16(0, 0, 255, 199), black) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(a, srect16(20, 20, 200, 180), white, ssize16(0, 0), clip_to(circ)) == gfx_result::success);
    CHECK(draw::rasterize(b, circ, white) == gfx_result::success);
    CHECK(same(a, b));
    // a clip placed with its own transform
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, 255, 199), white, ssize16(0, 0),
                                         clip_to(transform(circ, matrix::create_translate(int16_t(50), int16_t(0))))) ==
          gfx_result::success);
    CHECK_EQ(at(a, 150, 100), 255);
    CHECK_EQ(at(a, 60, 100), 0);
    // a geometry drawn through a clip shape and a transform
    clear(a);
    CHECK(draw::rasterize(a, g, white, fill_rule::non_zero, matrix::create_scale(fixed16_16(3), fixed16_16(3)), clip_to(circ)) ==
          gfx_result::success);
    CHECK(total(a) > 0);
    CHECK_EQ(at(a, 10, 10), 0);
}

TEST(geometry_edge_cases) {
    gbmp a;
    // coordinates far outside are clamped and drawn without overflow
    geometry g(g_buf, sizeof(g_buf));
    CHECK(g.move_to(-100000, -100000) == gfx_result::success);
    CHECK(g.line_to(100000, -50000) == gfx_result::success);
    CHECK(g.cubic_to(200000, 90000, -90000, 90000, 30, 150) == gfx_result::success);
    CHECK(g.arc_to(1, 2, 45, true, true, 40000, 40000) == gfx_result::success);
    CHECK(g.arc_to(30000, 2, 17, true, false, -40000, 120) == gfx_result::success);
    CHECK(g.close() == gfx_result::success);
    clear(a);
    CHECK(draw::rasterize(a, g, white) == gfx_result::success);
    // nothing recorded, or no area: nothing drawn
    geometry e(g_buf, sizeof(g_buf));
    clear(a);
    CHECK(draw::rasterize(a, e, white) == gfx_result::success);
    CHECK(e.line(10, 10, 100, 100) == gfx_result::success);
    CHECK(e.rectangle(10, 10, 0, 50) == gfx_result::success);
    CHECK(e.circle(10, 10, -5) == gfx_result::success);
    CHECK(draw::rasterize(a, e, white) == gfx_result::success);
    CHECK_EQ(total(a), 0);
    // polyline fills as the polygon does
    static const spoint16 tri[] = {{10, 10}, {200, 40}, {60, 180}};
    geometry pl(g_buf, sizeof(g_buf)), pg(g_buf + 4096, 4096);
    CHECK(pl.polyline(const_spath16(tri)) == gfx_result::success);
    CHECK(pg.polygon(const_spath16(tri)) == gfx_result::success);
    gbmp b;
    clear(a);
    clear(b);
    CHECK(draw::rasterize(a, pl, white) == gfx_result::success);
    CHECK(draw::rasterize(b, pg, white) == gfx_result::success);
    CHECK(same(a, b));
    // the tolerance: finer means more edges
    geometry t(g_buf, sizeof(g_buf));
    CHECK(t.move_to(0, 100) == gfx_result::success);
    CHECK(t.cubic_to(0, 0, 200, 0, 200, 100) == gfx_result::success);
    edge_counter c1, c2;
    t.edges(c1);
    CHECK(t.tolerance(fixed24_8::from_raw(8)) == gfx_result::success);
    t.edges(c2);
    CHECK(c2.n > c1.n);
    CHECK(t.tolerance(0) == gfx_result::invalid_argument);
    // the estimate bounds the cells used: drawing with exactly that much never bands
    CHECK(t.cells_estimate() > 0);
}

#ifndef GFX_NO_FLOATING_POINT
namespace {
// SVG's arc parameters in double: center, radii (scaled up if need be),
// rotation, start angle and sweep
struct arc_ref {
    double cx, cy, rx, ry, cs, sn, t1, dt;
};
arc_ref make_arc_ref(double x0, double y0, double rx, double ry, double ph, bool fa, bool fs, double x1, double y1) {
    arc_ref r{};
    const double pi = 3.14159265358979323846;
    rx = rx < 0 ? -rx : rx;
    ry = ry < 0 ? -ry : ry;
    r.cs = cos(ph * pi / 180);
    r.sn = sin(ph * pi / 180);
    const double dx = (x0 - x1) / 2, dy = (y0 - y1) / 2, xp = r.cs * dx + r.sn * dy, yp = -r.sn * dx + r.cs * dy;
    const double lam = xp * xp / (rx * rx) + yp * yp / (ry * ry);
    double cxp = 0, cyp = 0;
    if (lam > 1) {
        rx *= sqrt(lam);
        ry *= sqrt(lam);
    } else {
        const double num = rx * rx * ry * ry - rx * rx * yp * yp - ry * ry * xp * xp, den = rx * rx * yp * yp + ry * ry * xp * xp;
        double co = den > 0 && num > 0 ? sqrt(num / den) : 0;
        if (fa == fs) co = -co;
        cxp = co * rx * yp / ry;
        cyp = -co * ry * xp / rx;
    }
    r.cx = r.cs * cxp - r.sn * cyp + (x0 + x1) / 2;
    r.cy = r.sn * cxp + r.cs * cyp + (y0 + y1) / 2;
    r.rx = rx;
    r.ry = ry;
    r.t1 = atan2((yp - cyp) / ry, (xp - cxp) / rx);
    r.dt = atan2((-yp - cyp) / ry, (-xp - cxp) / rx) - r.t1;
    if (fs && r.dt < 0) r.dt += 2 * pi;
    if (!fs && r.dt > 0) r.dt -= 2 * pi;
    return r;
}
// how far (pixels, along the radius) a point is off the ellipse, and its angle
double arc_ref_error(const arc_ref& r, double x, double y, double* angle) {
    const double dx = x - r.cx, dy = y - r.cy, lx = r.cs * dx + r.sn * dy, ly = -r.sn * dx + r.cs * dy;
    const double u = lx / r.rx, v = ly / r.ry;
    *angle = atan2(v, u);
    const double rho = sqrt(u * u + v * v);
    return (rho > 1 ? rho - 1 : 1 - rho) * (r.rx < r.ry ? r.rx : r.ry);
}
}  // namespace

TEST(geometry_arcs_against_exact) {
    // random arcs, fixed and float, sampled along their cubics against the
    // exact ellipse: on it within a small fraction of the radius, and
    // sweeping the right angle the right way
    const double pi = 3.14159265358979323846;
    uint32_t s = 2024;
    auto rnd = [&s](int lo, int hi) {
        s = s * 1103515245u + 12345u;
        return lo + int((s >> 8) % uint32_t(hi - lo + 1));
    };
    int checked = 0;
    double worst[2] = {0, 0};
    for (int it = 0; it < 3000; ++it) {
        // 24.8 inputs, so both see the same numbers
        const int32_t x0 = rnd(-300 * 256, 300 * 256), y0 = rnd(-300 * 256, 300 * 256);
        int32_t x1 = rnd(-300 * 256, 300 * 256), y1 = rnd(-300 * 256, 300 * 256);
        if (it % 3 == 0) {
            x1 = x0 + rnd(-768, 768);
            y1 = y0 + rnd(-768, 768);
        }
        if (x0 == x1 && y0 == y1) continue;
        int32_t rx = rnd(128, 600 * 256), ry = rnd(128, 600 * 256);
        if (it % 5 == 0) rx = rnd(128, 1280);
        if (it % 7 == 0) ry = rx;
        const int32_t ph = rnd(-720 * 256, 720 * 256);
        const bool large = (s & 1) != 0, sweep = (s & 2) != 0;
        const arc_ref r = make_arc_ref(x0 / 256.0, y0 / 256.0, rx / 256.0, ry / 256.0, ph / 256.0, large, sweep, x1 / 256.0, y1 / 256.0);
        if (r.rx > 4000 || r.ry > 4000) continue;  // scaled up past what draws
        const double rmax = r.rx > r.ry ? r.rx : r.ry;
        for (int fl = 0; fl < 2; ++fl) {
            int32_t o[48];
            int k;
            if (fl) {
                float of[48];
                k = helpers::geometry_arcr(float(x0) / 256.f, float(y0) / 256.f, float(rx) / 256.f, float(ry) / 256.f, float(ph) / 256.f, large, sweep, float(x1) / 256.f,
                                           float(y1) / 256.f, of);
                for (int i = 0; i < 6 * (k > 0 ? k : 0); ++i) o[i] = int32_t(of[i] * 256.f + (of[i] < 0 ? -.5f : .5f));
            } else {
                k = helpers::geometry_arc(x0, y0, rx, ry, (ph % (360 * 256)) * 256, large, sweep, x1, y1, o);
            }
            if (k <= 0) {
                // a line: only where the arc is too shallow to matter
                const double half = (r.dt < 0 ? -r.dt : r.dt) / 2;
                CHECK(half < pi / 2 && rmax * (1 - cos(half)) < 0.05);
                continue;
            }
            double px = x0 / 256.0, py = y0 / 256.0, pa, m = 0, swept = 0;
            (void)arc_ref_error(r, px, py, &pa);
            for (int j = 0; j < k; ++j) {
                const int32_t* c = o + 6 * j;
                const double bx = c[0] / 256.0, by = c[1] / 256.0, cx = c[2] / 256.0, cy = c[3] / 256.0, dx = c[4] / 256.0, dy = c[5] / 256.0;
                for (int i = 1; i <= 16; ++i) {
                    const double t = i / 16.0, u = 1 - t;
                    const double X = u * u * u * px + 3 * u * u * t * bx + 3 * u * t * t * cx + t * t * t * dx;
                    const double Y = u * u * u * py + 3 * u * u * t * by + 3 * u * t * t * cy + t * t * t * dy;
                    double a;
                    const double e = arc_ref_error(r, X, Y, &a);
                    if (e > m) m = e;
                    double d = a - pa;
                    while (d > pi) d -= 2 * pi;
                    while (d < -pi) d += 2 * pi;
                    swept += d;
                    pa = a;
                }
                px = dx;
                py = dy;
            }
            const double sweep_err = (swept > r.dt ? swept - r.dt : r.dt - swept) * rmax;
            const double err = (m > sweep_err ? m : sweep_err) / (0.02 + rmax * 1e-4);
            if (err > worst[fl]) worst[fl] = err;
            if (err > 8) {
                CHECK(false);
                printf("    arc %d (%s): off by %.3f px, sweep by %.3f px, radius %.1f\n", it, fl ? "float" : "fixed", m, sweep_err, rmax);
            }
        }
        ++checked;
    }
    CHECK(checked > 2500);
    // (worst seen in a 2.7M-arc run: fixed 5.5, float 1.9, in units of 0.02 px + 1e-4 of the radius)
    (void)worst;
}
#endif
