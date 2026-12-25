// session 18: fractional coordinates, widths and radii in the anti-aliased
// draws (coord, coord_rect, coord_point, coord_path, corner_radii, scalar)
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "test_harness.hpp"

using namespace gfx;

namespace {
using gray = gsc_pixel<8>;
const gray white(uint8_t(255));
constexpr int W = 128, H = 96;
using gbmp = static_bitmap<gray, W, H>;
gbmp g_a, g_b;

const uint8_t* px(const gbmp& b) { return b.cbuffer().cdata; }
int at(const gbmp& b, int x, int y) { return px(b)[y * W + x]; }
void clear(gbmp& b) { b.fill(b.bounds(), gray(uint8_t(0))); }
bool same() { return memcmp(px(g_a), px(g_b), size_t(W * H)) == 0; }
long total(const gbmp& b) {
    long t = 0;
    for (int i = 0; i < W * H; ++i) t += px(b)[i];
    return t;
}
// the largest difference between the two bitmaps
int worst() {
    int w = 0;
    for (int i = 0; i < W * H; ++i) {
        const int d = int(px(g_a)[i]) - int(px(g_b)[i]);
        w = d > w ? d : -d > w ? -d : w;
    }
    return w;
}
struct rng {
    uint32_t s;
    int next(int lo, int hi) {
        s = s * 1103515245u + 12345u;
        return lo + int((s >> 8) % uint32_t(hi - lo + 1));
    }
};
constexpr fixed24_8 fx(int32_t raw) { return fixed24_8::from_raw(raw); }
// a in whole pixels, as each coordinate type
template <typename T>
rectx<T> as(const srect16& r) { return (rectx<T>)r; }

const spoint16 k_star[] = {spoint16(60, 5), spoint16(72, 40), spoint16(110, 40), spoint16(80, 60), spoint16(92, 90),
                           spoint16(60, 70), spoint16(28, 90), spoint16(40, 60), spoint16(10, 40), spoint16(48, 40)};
constexpr size_t k_n = 10;

// every named draw, from a rectangle, a path, a width and radii of any types
constexpr int k_kinds = 11;
template <typename Rect, typename Path, typename Num, typename Transform>
gfx_result draw_kind(gbmp& b, int kind, const Rect& r, const Path& p, Num width, corner_radii radii, angle a0, angle a1, const Transform& m) {
    draw_cache& c = draw_cache_none;
    switch (kind) {
        case 0: return draw::filled_ellipse(b, r, white, m);
        case 1: return draw::filled_arc(b, r, white, a0, a1, m);
        case 2: return draw::filled_rounded_rectangle(b, r, white, radii, m);
        case 3: return draw::filled_polygon(b, p, white, fill_rule::non_zero, m);
        case 4: return draw::line(b, r, white, width, line_cap::round, m);
        case 5: return draw::polyline(b, p, white, width, line_cap::butt, line_join::round, 4, m);
        case 6: return draw::polygon(b, p, white, width, line_join::miter, Num(4), m);
        case 7: return draw::rectangle(b, r, white, width, line_join::miter, 4, m, c);
        case 8: return draw::ellipse(b, r, white, width, m);
        case 9: return draw::arc(b, r, white, a0, a1, width, line_cap::butt, m);
        default: return draw::rounded_rectangle(b, r, white, radii, width, m);
    }
}
}  // namespace

TEST(coord_conversions) {
    STATIC_CHECK(coord(3).raw == 768);
    STATIC_CHECK(coord(-3).raw == -768);
    STATIC_CHECK(coord(uint8_t(200)).raw == 200 * 256);
    STATIC_CHECK(coord(uint16_t(65535)).raw == coord::raw_limit);
    STATIC_CHECK(coord(int32_t(-1000000)).raw == -coord::raw_limit);
    STATIC_CHECK(coord(int16_t(-32768)).raw == -coord::raw_limit);
    STATIC_CHECK(coord(fixed16_16::from_raw(0x18000)).raw == 0x180);
    STATIC_CHECK(coord(fixed16_16::from_raw(0x17F)).raw == 1);
    STATIC_CHECK(coord(fixed16_16::from_raw(0x180)).raw == 2);  // halves up, as fx_rescale
    STATIC_CHECK(coord(math::fixed<int16_t, 4>::from_raw(-24)).raw == -384);
    STATIC_CHECK(coord(ufixed16_16::from_raw(0xFFFFFFFFu)).raw == coord::raw_limit);
    STATIC_CHECK(scalar(fx(-0x180)).raw == -0x18000);
    STATIC_CHECK(scalar(coord(fx(0x180))).raw == 0x18000);
    STATIC_CHECK(scalar(40000).raw == scalar::raw_limit);
    STATIC_CHECK(scalar(fixed16_16::from_raw(-0x7FFFFFFF - 1)).raw == -0x7FFFFFFF - 1);
#ifndef GFX_NO_FLOATING_POINT
    STATIC_CHECK(coord(2.5f).raw == 640);
    STATIC_CHECK(coord(-2.5).raw == -640);
    STATIC_CHECK(coord(1e9f).raw == coord::raw_limit);
    STATIC_CHECK(coord(-1e9f).raw == -coord::raw_limit);
    STATIC_CHECK(scalar(0.25f).raw == 16384);
#endif
    // the fixed rescale rounds as fx_rescale does
    rng r{5};
    for (int i = 0; i < 2000; ++i) {
        const int32_t v = r.next(-8000000, 8000000) * 16;
        CHECK_EQ(coord(fixed16_16::from_raw(v)).raw, fixed24_8(fixed16_16::from_raw(v)).raw);
    }
    // radii and rectangles from any type
    CHECK_EQ(corner_radii(5).x.raw, 1280);
    CHECK_EQ(corner_radii(fx(300)).y.raw, 300);
    CHECK_EQ(corner_radii(ssize16(3, 4)).y.raw, 1024);
    const coord_rect c(rectfx(fx(384), fx(512), fx(-128), fx(1024)));
    CHECK(c.pixels() == srect16(-1, 2, 2, 4));
}

TEST(positioning_fixed) {
    // the positioning types over fixed24_8
    const rectfx r(pointfx(fx(256), fx(512)), sizefx(fx(2560), fx(1280)));
    CHECK(r.x2 == fixed24_8(10) && r.y2 == fixed24_8(6));
    CHECK(r.width() == fixed24_8(10) && r.dimensions() == sizefx(fixed24_8(10), fixed24_8(5)));
    CHECK_EQ(int(r.area()), 50);
    CHECK(r.offset(fx(128), fx(-128)).x1 == fx(384));
    CHECK(r.flip_all().normalize() == r);
    CHECK(r.inflate(fx(64), fx(64)).crop(r) == r);
    CHECK((srect16)rectfx(fx(384), fx(100), fx(-384), fx(640)) == srect16(2, 0, -1, 3));  // rounds, halves up
    CHECK((rectfx)srect16(1, 2, 3, 4) == rectfx(fixed24_8(1), fixed24_8(2), fixed24_8(3), fixed24_8(4)));
    CHECK(pointfx::zero == pointfx() && pointfx::max_.x.raw == 0x7FFFFFFF);
    const rectfx in = rectfx(fixed24_8(0), fixed24_8(0), fixed24_8(3), fixed24_8(3)).center(r);
    CHECK(in.x1 == fixed24_8(4) && in.y1.raw == 2 * 256 + 128);
    pointfx pts[] = {pointfx(fx(0), fx(0)), pointfx(fx(2560), fx(0)), pointfx(fx(0), fx(2560))};
    pathfx p(pts);
    CHECK(p.bounds() == rectfx(fx(0), fx(0), fx(2560), fx(2560)));
    CHECK(p.intersects(pointfx(fx(500), fx(500)), true));
    CHECK(!p.intersects(pointfx(fx(2000), fx(2000)), true));
    p.offset_in_place(fx(128), fx(0));
    CHECK(pts[0].x.raw == 128);
    rectfx parts[4];
    CHECK_EQ(int(r.split(rectfx(fixed24_8(3), fixed24_8(3), fixed24_8(4), fixed24_8(4)), 4, parts)), 4);
}

TEST(draw_whole_numbers_same_in_any_type) {
    // a whole number draws the same whatever type it comes in
    rng r{77};
    pointfx pf[k_n];
    for (size_t i = 0; i < k_n; ++i) pf[i] = (pointfx)k_star[i];
#ifndef GFX_NO_FLOATING_POINT
    pointr pr[k_n];
    for (size_t i = 0; i < k_n; ++i) pr[i] = (pointr)k_star[i];
#endif
    for (int it = 0; it < 30; ++it) {
        const srect16 b(int16_t(r.next(0, 60)), int16_t(r.next(0, 40)), int16_t(r.next(50, 127)), int16_t(r.next(30, 95)));
        const int w = r.next(1, 9), rx = r.next(0, 20), ry = r.next(0, 20), a0 = r.next(-90, 300), a1 = a0 + r.next(1, 350);
        for (int k = 0; k < k_kinds; ++k) {
            clear(g_a);
            CHECK(draw_kind(g_a, k, b, const_spath16(k_star), int16_t(w), ssize16(int16_t(rx), int16_t(ry)), a0, a1, matrix::identity) == gfx_result::success);
            clear(g_b);
            CHECK(draw_kind(g_b, k, (rect16)b, const_pathfx(pf), fixed24_8(w), sizefx(fixed24_8(rx), fixed24_8(ry)), fixed16_16(a0), fixed16_16(a1), matrix::identity) ==
                  gfx_result::success);
            CHECK(same());
#ifndef GFX_NO_FLOATING_POINT
            clear(g_b);
            CHECK(draw_kind(g_b, k, as<float>(b), const_pathr(pr), float(w), sizer(float(rx), float(ry)), float(a0), double(a1), matrix::identity) ==
                  gfx_result::success);
            CHECK(same());
#endif
        }
    }
}

TEST(draw_fractions_move_the_shape) {
    // a shape at fractional coordinates is the whole one moved by a matrix
    // (which moves the center line, the edges and the arcs' bounds alike)
    rng r{901};
    pointfx pf[k_n];
    long drawn = 0;
    for (int it = 0; it < 150; ++it) {
        const int32_t dx = r.next(-900, 900), dy = r.next(-900, 900);
        const srect16 b(int16_t(r.next(4, 60)), int16_t(r.next(4, 40)), int16_t(r.next(64, 122)), int16_t(r.next(44, 90)));
        const rectfx bf = as<fixed24_8>(b).offset(fx(dx), fx(dy));
        for (size_t i = 0; i < k_n; ++i) pf[i] = ((pointfx)k_star[i]).offset(fx(dx), fx(dy));
        const fixed24_8 w = fx(r.next(20, 2000));
        const sizefx rad(fx(r.next(200, 5000)), fx(r.next(200, 5000)));
        const fixed16_16 a0 = fixed16_16::from_raw(r.next(-100, 400) * 40000), a1 = a0 + fixed16_16::from_raw(r.next(1, 500) * 40000);
        const matrix m = matrix::create_translate(fx(dx), fx(dy));
        for (int k = 0; k < k_kinds; ++k) {
            clear(g_a);
            clear(g_b);
            CHECK(draw_kind(g_a, k, bf, const_pathfx(pf), w, rad, a0, a1, matrix::identity) == gfx_result::success);
            CHECK(draw_kind(g_b, k, b, const_spath16(k_star), w, rad, a0, a1, m) == gfx_result::success);
#ifdef GFX_THIN_LINES
            if (k == 4 || k == 5) {
                // (thin lines without a matrix aren't drawn by their edges: near is enough)
                long off = 0, all = total(g_b);
                for (int i = 0; i < W * H; ++i) off += labs(long(px(g_a)[i]) - long(px(g_b)[i]));
                if (off * 100 > all * 8 + 200000) printf("    kind %d by (%ld, %ld)/256: %ld of %ld\n", k, long(dx), long(dy), off, all);
                CHECK(off * 100 <= all * 8 + 200000);
                drawn += total(g_a) != 0;
                continue;
            }
#endif
            const int d = worst();
            if (d > 2) printf("    kind %d by (%ld, %ld)/256: off by %d\n", k, long(dx), long(dy), d);
            CHECK(d <= 2);
            drawn += total(g_a) != 0;
        }
    }
    CHECK(drawn > 1500);
}

TEST(draw_fractional_sizes_cover_their_area) {
    // sizes that are fractions cover exactly that much
    rng r{31};
    for (int it = 0; it < 200; ++it) {
        const int32_t x1 = r.next(256, 5000), y1 = r.next(256, 5000), w = r.next(300, 20000), h = r.next(300, 15000);
        // inclusive: the outer edge is a pixel past x2
        const rectfx b(fx(x1), fx(y1), fx(x1 + w - 256), fx(y1 + h - 256));
        clear(g_a);
        CHECK(draw::filled_rounded_rectangle(g_a, b, white, 0) == gfx_result::success);
        const long exact = long(int64_t(w) * h * 255 / 65536), got = total(g_a), slack = (w + h) / 128 + 4;
        if (got < exact - slack || got > exact + slack) printf("    %ld x %ld /256: %ld, not %ld\n", long(w), long(h), got, exact);
        CHECK(got >= exact - slack && got <= exact + slack);
        // a horizontal line: length times width
        const rectfx l(fx(x1), fx(40 * 256), fx(x1 + w), fx(40 * 256));
        const int32_t lw = r.next(30, 3000);
        clear(g_a);
        CHECK(draw::line(g_a, l, white, fx(lw)) == gfx_result::success);
        const long le = long(int64_t(w) * lw * 255 / 65536), lg = total(g_a), ls = (w + lw) / 100 + w / 200 + 6;  // (half the width rounds up to 1/256)
        CHECK(lg >= le - ls && lg <= le + ls);
    }
    // half a pixel is half coverage
    clear(g_a);
    CHECK(draw::filled_rounded_rectangle(g_a, coord_rect(fx(10 * 256 + 128), 10, 19, 19), white, 0) == gfx_result::success);
    CHECK_EQ(at(g_a, 9, 12), 0);
    CHECK(at(g_a, 10, 12) >= 127 && at(g_a, 10, 12) <= 128);
    CHECK_EQ(at(g_a, 11, 12), 255);
    CHECK_EQ(at(g_a, 19, 12), 255);
    CHECK_EQ(at(g_a, 20, 12), 0);
    // widths under a pixel fade
    clear(g_a);
    CHECK(draw::line(g_a, srect16(10, 20, 60, 20), white, fx(64)) == gfx_result::success);
    CHECK(at(g_a, 30, 20) >= 62 && at(g_a, 30, 20) <= 65);
}

TEST(geometry_uses_coordinates_as_given) {
    // SVG's rule, unlike the named draws': a rectangle from 10 to 19 is 9
    // pixels wide, and a line runs along the coordinate, not a pixel center
    uint8_t mem[256];
    geometry g(mem, sizeof(mem));
    CHECK(g.rectangle(10, 10, 9, 9) == gfx_result::success);
    clear(g_a);
    CHECK(draw::filled_path(g_a, g, white) == gfx_result::success);
    CHECK_EQ(total(g_a), 81L * 255);
    CHECK_EQ(at(g_a, 18, 18), 255);
    CHECK_EQ(at(g_a, 19, 18), 0);
    clear(g_a);
    CHECK(draw::filled_rounded_rectangle(g_a, srect16(10, 10, 19, 19), white, 0) == gfx_result::success);
    CHECK_EQ(total(g_a), 100L * 255);
    g.clear();
    CHECK(g.move_to(10, 20) == gfx_result::success && g.line_to(50, 20) == gfx_result::success);
    clear(g_a);
    CHECK(draw::path(g_a, g, white, 1) == gfx_result::success);
    CHECK(at(g_a, 30, 19) >= 127 && at(g_a, 30, 19) <= 128 && at(g_a, 30, 20) >= 127 && at(g_a, 30, 20) <= 128);
}

TEST(polygon_clip_and_transform_take_any_path) {
    pointfx pf[k_n];
    for (size_t i = 0; i < k_n; ++i) pf[i] = (pointfx)k_star[i];
    clear(g_a);
    clear(g_b);
    CHECK(draw::filled_ellipse(g_a, srect16(5, 5, 110, 90), white, clip_to(const_spath16(k_star))) == gfx_result::success);
    CHECK(draw::filled_ellipse(g_b, srect16(5, 5, 110, 90), white, clip_to(pathfx(pf), fill_rule::non_zero, srect16(0, 0, W - 1, H - 1))) == gfx_result::success);
    CHECK(total(g_a) > 0 && same());
    // an array, straight in
    clear(g_a);
    clear(g_b);
    CHECK(draw::filled_polygon(g_a, k_star, white) == gfx_result::success);
    CHECK(draw::rasterize(g_b, transform(const_pathfx(pf), matrix::identity), white) == gfx_result::success);
    CHECK(total(g_a) > 0 && same());
    clear(g_b);
    CHECK(draw::rasterize(g_b, transform(coord_path(pf), matrix::create_translate(0, 0)), white) == gfx_result::success);
    CHECK(same());
}

TEST(icon_and_copy_between_pixels) {
    // a fractional location is the whole one moved by a matrix, and the
    // coverage it lays down is the icon's
    uint8_t bits[16 * 12];
    long sum = 0;
    for (int i = 0; i < 16 * 12; ++i) {
        bits[i] = uint8_t(i * 29);
        // clear edges, so none of it falls outside the rectangle
        if (i % 16 == 0 || i % 16 == 15 || i < 16 || i >= 16 * 11) bits[i] = 0;
        sum += bits[i];
    }
    const const_bitmap<alpha_pixel<8>> ic(size16(16, 12), bits);
    const const_bitmap<gray> pic(size16(16, 12), bits);
    for (int32_t d = 0; d < 256; d += 51) {
        const pointfx loc(fx(20 * 256 + d), fx(30 * 256 + 255 - d));
        const matrix m = matrix::create_translate(fx(d), fx(255 - d));
        clear(g_a);
        clear(g_b);
        CHECK(draw::icon(g_a, loc, ic, white) == gfx_result::success);
        CHECK(draw::icon(g_b, spoint16(20, 30), ic, white, m) == gfx_result::success);
        CHECK(worst() <= 2);  // (a matrix within 1/64 px of whole snaps)
        const long got = total(g_a);
        if (got < sum - 200 || got > sum + 200) printf("    icon at %ld/256: %ld, not %ld\n", long(d), got, sum);
        CHECK(got >= sum - 200 && got <= sum + 200);
        clear(g_a);
        clear(g_b);
        CHECK(draw::copy(g_a, loc, pic, copy_mode::blend, matrix::identity, resample_mode::bilinear) == gfx_result::success);
        CHECK(draw::copy(g_b, spoint16(20, 30), pic, copy_mode::blend, m, resample_mode::bilinear) == gfx_result::success);
        if (worst() > 1) printf("    copy at %ld/256: off by %d\n", long(d), worst());
        CHECK(worst() <= 1);
    }
    // whole numbers in a fractional type are the plain draw
    clear(g_a);
    clear(g_b);
    CHECK(draw::icon(g_a, pointfx(fixed24_8(20), fixed24_8(30)), ic, white) == gfx_result::success);
    CHECK(draw::icon(g_b, point16(20, 30), ic, white) == gfx_result::success);
    CHECK(total(g_a) == sum && same());
}

TEST(matrix_fractional_angles) {
    // whole degrees are the table's, fractions lie between
    for (int d = -720; d <= 720; ++d) {
        CHECK_EQ(math::sin_angle(d), int32_t(math::sin_deg(d)));
        CHECK_EQ(math::cos_angle(d), int32_t(math::cos_deg(d)));
    }
    const matrix a = matrix::create_rotate(30), b = matrix::create_rotate(fixed16_16::from_raw(30 * 65536 + 32768)), c = matrix::create_rotate(31);
    CHECK(a.b.raw < b.b.raw && b.b.raw < c.b.raw && a.a.raw > b.a.raw && b.a.raw > c.a.raw);
#ifndef GFX_NO_FLOATING_POINT
    for (float d = -400.0f; d < 400.0f; d += 7.3f) {
        const matrixr r = matrixr::create_rotate(d * 3.14159265f / 180.0f);
        const matrix m = matrix::create_rotate(d);
        CHECK(math::abs(m.a.raw - fixed16_16(r.a).raw) <= 12 && math::abs(m.b.raw - fixed16_16(r.b).raw) <= 12);
    }
#endif
    // a fit to fractional bounds: its corners land there
    const matrix f = matrix::create_fit_to(ssize16(10, 20), coord_rect(fx(384), fx(640), fx(384 + 3200 - 256), fx(640 + 5120 - 256)));
    fixed16_16 x, y;
    f.map(fixed16_16(10), fixed16_16(20), &x, &y);
    CHECK_EQ(x.raw, (384 + 3200) * 256);
    CHECK_EQ(y.raw, (640 + 5120) * 256);
}

TEST(filled_rectangle_fractions) {
    // whole numbers: fast_filled_rectangle's pixels, in any corner order
    static uint8_t am[64 * 48], bm[64 * 48];
    using gray = gsc_pixel<8>;
    bitmap<gray> a(size16(64, 48), am), b(size16(64, 48), bm);
    const gray on(uint8_t(255)), off(uint8_t(0));
    const srect16 rects[] = {srect16(3, 4, 40, 30), srect16(40, 30, 3, 4), srect16(7, 7, 7, 7), srect16(-20, -5, 100, 90), srect16(70, 3, 90, 9)};
    static uint8_t mem[2048];
    draw_cache cache(mem, sizeof(mem));
    for (const srect16& r : rects) {
        a.fill(a.bounds(), off);
        CHECK(draw::fast_filled_rectangle(a, r, on) == gfx_result::success);
        for (int k = 0; k < 4; ++k) {
            b.fill(b.bounds(), off);
            const gfx_result res = k == 0   ? draw::filled_rectangle(b, r, on)
                                   : k == 1 ? draw::filled_rectangle(b, r, on, cache)
                                   : k == 2 ? draw::filled_rectangle(b, r.offset(-2, -3), on, matrix::create_translate(2, 3))
                                            : draw::filled_rectangle(b, r.offset(-2, -3), on, matrix::create_translate(2, 3), cache);
            CHECK(res == gfx_result::success);
            CHECK(memcmp(am, bm, sizeof(am)) == 0);
        }
    }
    // fractions: each pixel's coverage is the part of it inside, x times y
    for (int k = 0; k < 200; ++k) {
        const int32_t x1 = 5 * 256 + k * 37 % 700, y1 = 6 * 256 + k * 91 % 700, x2 = x1 + 300 + k * 53 % 9000, y2 = y1 + 260 + k * 29 % 7000;
        b.fill(b.bounds(), off);
        CHECK(draw::filled_rectangle(b, rectfx(fixed24_8::from_raw(x1), fixed24_8::from_raw(y1), fixed24_8::from_raw(x2), fixed24_8::from_raw(y2)), on) == gfx_result::success);
        const auto part = [](int32_t lo, int32_t hi, int p) {
            const int32_t l = p * 256 > lo ? p * 256 : lo, h = p * 256 + 256 < hi ? p * 256 + 256 : hi;
            return h > l ? h - l : 0;
        };
        bool ok = true;
        for (int y = 0; y < 48; ++y) {
            for (int x = 0; x < 64; ++x) {
                const int32_t want = (part(x1, x2 + 256, x) * part(y1, y2 + 256, y) * 255 + 32768) / 65536;
                ok = ok && math::abs(want - int32_t(bm[y * 64 + x])) <= 1;
            }
        }
        CHECK(ok);
    }
    // clipped, by a rectangle and by a shape
    a.fill(a.bounds(), off);
    b.fill(b.bounds(), off);
    CHECK(draw::filled_rectangle(a, srect16(0, 0, 63, 47), on, srect16(9, 9, 20, 30)) == gfx_result::success);
    CHECK(draw::filled_rectangle(b, srect16(0, 0, 63, 47), on, clip_to(rounded_rectangle_edges(srect16(9, 9, 20, 30), corner_radii()))) == gfx_result::success);
    CHECK(memcmp(am, bm, sizeof(am)) == 0 && am[9 * 64 + 9] == 255 && am[8 * 64 + 9] == 0);
}
