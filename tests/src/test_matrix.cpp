// matrix and matrixr, and the rasterized draws through them
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "bmp_out.hpp"
#include "test_harness.hpp"
#include "test_near.hpp"

using namespace gfx;
#ifndef GFX_NO_FLOATING_POINT
// degrees to radians, for matrixr (which takes radians, as 2.x does)
constexpr float k_rad = 0.017453292519943295f;
#endif

namespace {
using gray = gsc_pixel<8>;
const gray white(uint8_t(255));
const gray black(uint8_t(0));
constexpr int W = 128, H = 96;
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
long diff_sum(const gbmp& a, const gbmp& b, int* worst) {
    long s = 0;
    *worst = 0;
    for (int i = 0; i < W * H; ++i) {
        const int d = int(px(a)[i]) - int(px(b)[i]);
        const int ad = d < 0 ? -d : d;
        s += ad;
        if (ad > *worst) *worst = ad;
    }
    return s;
}
void save(const char* name, const gbmp& b) {
    (void)test::write_bmp(name, W, H, [&](int x, int y) {
        const uint32_t v = at(b, x, y);
        return 0xFF000000u | (v << 16) | (v << 8) | v;
    });
}
#ifndef GFX_NO_FLOATING_POINT
bool near(float a, float b, float tol) { return a - b <= tol && b - a <= tol; }
#endif
fixed16_16 fx(int v) { return fixed16_16(int32_t(v)); }
const spoint16 k_star[10] = {spoint16(64, 6), spoint16(74, 34), spoint16(110, 36), spoint16(80, 54), spoint16(96, 86),
                             spoint16(64, 66), spoint16(32, 86), spoint16(48, 54), spoint16(18, 36), spoint16(54, 34)};
}  // namespace

TEST(matrix_basics) {
    // identity is its own type, and converts to either matrix
    static_assert(is_transform_v<identity_matrix> && is_transform_v<matrix>, "transforms");
#ifndef GFX_NO_FLOATING_POINT
    static_assert(is_transform_v<const matrixr&>, "float transforms");
#endif
    static_assert(!is_transform_v<draw_cache> && !is_transform_v<int>, "not transforms");
    const matrix i = matrix::identity;
    CHECK(i.is_identity() && matrix().is_identity());
#ifndef GFX_NO_FLOATING_POINT
    const matrixr ir = matrixr::identity;
    CHECK(ir.is_identity());
#endif
    // A * B is A first: translate then scale doubles the translation
    const matrix ts = matrix::create_translate(int16_t(10), int16_t(4)) * matrix::create_scale(fx(2), fx(3));
    fixed16_16 x, y;
    ts.map(fx(1), fx(1), &x, &y);
    CHECK(x == fx(22) && y == fx(15));
    // the operations apply their step first, as in 2.x
    const matrix st = matrix::create_scale(fx(2), fx(3)).translate(int16_t(10), int16_t(4));
    CHECK(st == ts);
    // 90 degrees clockwise on screen: east goes south
    spoint16 p;
    matrix::create_rotate(90).map_point(spoint16(10, 0), &p);
    CHECK(p.x == 0 && p.y == 10);
    matrix::create_rotate(90, spoint16(50, 50)).map_point(spoint16(60, 50), &p);
    CHECK(p.x == 50 && p.y == 60);
    // in place matches the copying forms
    matrix ip = matrix::create_scale(fx(2), fx(3));
    ip.translate_in_place(int16_t(10), int16_t(4));
    CHECK(ip == st);
    // invert round trips
    const matrix m = matrix::create_rotate(37).scale(fx(3), fx(2)).translate(int16_t(-20), int16_t(9));
    matrix inv;
    CHECK(matrix::invert(m, &inv));
    for (int k = 0; k < 8; ++k) {
        const spoint16 q(int16_t(k * 37 - 100), int16_t(k * 11 - 40));
        spoint16 r1, r2;
        m.map_point(q, &r1);
        (m * inv).map_point(q, &r2);
        CHECK(r2.x >= q.x - 1 && r2.x <= q.x + 1 && r2.y >= q.y - 1 && r2.y <= q.y + 1);
    }
    CHECK(!matrix::invert(matrix::create_scale(fx(0), fx(1)), nullptr));
    // skew: tan 45 is 1
    matrix::create_skew_x(45).map_point(spoint16(0, 10), &p);
    CHECK(p.x == 10 && p.y == 10);
    // map_rect: the pixels a rotated rectangle covers
    srect16 rr;
    matrix::create_rotate(90).map_rect(srect16(0, 0, 9, 4), &rr);
    CHECK(rr == srect16(-5, 0, -1, 9));
    // fit: 10x10 content into 100x50 at (20, 30)
    matrix::create_fit_to(ssize16(10, 10), srect16(20, 30, 119, 79)).map_point(spoint16(10, 10), &p);
    CHECK(p.x == 120 && p.y == 80);
    matrix::create_fit_preserve(ssize16(10, 10), srect16(20, 30, 119, 79)).map_point(spoint16(0, 0), &p);
    CHECK(p.x == 45 && p.y == 30);
#ifndef GFX_NO_FLOATING_POINT
    // matrixr agrees with matrix at whole degrees, and goes between them
    for (int a = -180; a <= 360; a += 23) {
        const matrix mf = matrix::create_rotate(int16_t(a));
        const matrixr mr = matrixr::create_rotate(float(a) * k_rad);
        CHECK(near(mf.a.to_float(), mr.a, 1e-4f) && near(mf.b.to_float(), mr.b, 1e-4f) && near(mf.c.to_float(), mr.c, 1e-4f));
    }
    const matrixr back(m);
    const matrix again(back);
    CHECK(again == m);
    pointr pf;
    matrixr::create_rotate(1.5707963f, pointr(50, 50)).map_point(pointr(60, 50), &pf);
    CHECK(near(pf.x, 50, 1e-4f) && near(pf.y, 60, 1e-4f));
    matrixr ri;
    CHECK(matrixr::invert(matrixr::create_rotate(0.21816616f).scale(2, 3), &ri));
#endif
    // positioning constants are fields
    CHECK(spoint16::zero.x == 0 && spoint16::zero.y == 0 && ssize16::max_.width == 32767 && ssize16::min_.height == -32768);
    CHECK(point16::max_.x == 65535 && size16::zero.width == 0 && point16::min_.y == 0);
    // compile-time constants on every compiler (gfx's coordinate types are specialized)
    constexpr spoint16 z = spoint16::zero;
    static_assert(spoint16::zero.x == 0 && point16::max_.x == 65535 && ssize32::min_.width < 0 && size16::zero.height == 0, "constexpr constants");
#ifndef GFX_NO_FLOATING_POINT
    static_assert(pointr::zero.x == 0.f && sizer::zero.width == 0.f, "float constants");
#endif
    CHECK(z == spoint16(0, 0));
}

TEST(matrix_identity_draws_untransformed) {
    // matrix::identity is the untransformed draw at compile time; a matrix or
    // matrixr that is the identity takes it after one check: same pixels
    static uint8_t big[16 * 1024];
    draw_cache c(big, sizeof(big));
    for (int k = 0; k < 4; ++k) {
        gbmp ref, a, b, r;
        clear(ref);
        clear(a);
        clear(b);
        clear(r);
        auto draw = [&](gbmp& t, auto m) {
            switch (k) {
                case 0: return draw::filled_ellipse(t, srect16(3, 4, 120, 90), white, m, c);
                case 1: return draw::filled_arc(t, srect16(3, 4, 120, 90), white, 20, 290, m, c);
                case 2: return draw::filled_rounded_rectangle(t, srect16(6, 5, 117, 88), white, int16_t(20), m, c);
                default: return draw::filled_polygon(t, const_spath16(10, k_star), white, fill_rule::even_odd, m, c);
            }
        };
        switch (k) {
            case 0: (void)draw::filled_ellipse(ref, srect16(3, 4, 120, 90), white, c); break;
            case 1: (void)draw::filled_arc(ref, srect16(3, 4, 120, 90), white, 20, 290, c); break;
            case 2: (void)draw::filled_rounded_rectangle(ref, srect16(6, 5, 117, 88), white, int16_t(20), c); break;
            default: (void)draw::filled_polygon(ref, const_spath16(10, k_star), white, fill_rule::even_odd, c); break;
        }
        CHECK(draw(a, matrix::identity) == gfx_result::success);
        CHECK(draw(b, matrix()) == gfx_result::success);
#ifndef GFX_NO_FLOATING_POINT
        CHECK(draw(r, matrixr()) == gfx_result::success);
#else
        CHECK(draw(r, matrix()) == gfx_result::success);
#endif
        CHECK(same(a, ref) && same(b, ref) && same(r, ref));
    }
}

TEST(matrix_exact_transforms) {
    // whole-pixel translations, 90 degree turns and 2x scales map 24.8
    // points exactly, so they equal drawing the moved geometry directly
    static uint8_t big[16 * 1024];
    draw_cache c(big, sizeof(big));
    // translation, every shape
    const matrix t = matrix::create_translate(int16_t(7), int16_t(-5));
    gbmp a, b;
    clear(a);
    clear(b);
    (void)draw::filled_ellipse(a, srect16(3, 9, 100, 80), white, t, c);
    (void)draw::filled_ellipse(b, srect16(10, 4, 107, 75), white, c);
    CHECK(test::near_pixels(a, b));
    clear(a);
    clear(b);
    (void)draw::filled_arc(a, srect16(3, 9, 100, 80), white, 30, 250, t, c);
    (void)draw::filled_arc(b, srect16(10, 4, 107, 75), white, 30, 250, c);
    CHECK(same(a, b));
    clear(a);
    clear(b);
    (void)draw::filled_rounded_rectangle(a, rect16(3, 9, 100, 80), white, ssize16(15, 9), t, c);
    (void)draw::filled_rounded_rectangle(b, srect16(10, 4, 107, 75), white, ssize16(15, 9), c);
    CHECK(test::near_pixels(a, b));
    // a quarter turn and a 2x scale of a polygon
    spoint16 moved[10];
    const matrix rot = matrix::create_rotate(90, spoint16(64, 48));
    rot.map_points(k_star, moved, 10);
    clear(a);
    clear(b);
    (void)draw::filled_polygon(a, const_spath16(10, k_star), white, fill_rule::non_zero, rot, c);
    (void)draw::filled_polygon(b, const_spath16(10, moved), white, fill_rule::non_zero, c);
    CHECK(same(a, b));
    const spoint16 tri[3] = {spoint16(5, 4), spoint16(40, 10), spoint16(15, 33)}, tri2[3] = {spoint16(10, 8), spoint16(80, 20), spoint16(30, 66)};
    clear(a);
    clear(b);
    (void)draw::filled_polygon(a, const_spath16(3, tri), white, fill_rule::non_zero, matrix::create_scale(fx(2), fx(2)), c);
    (void)draw::filled_polygon(b, const_spath16(3, tri2), white, fill_rule::non_zero, c);
    CHECK(same(a, b));
#ifndef GFX_NO_FLOATING_POINT
    // the same through matrixr
    clear(a);
    (void)draw::filled_polygon(a, const_spath16(3, tri), white, fill_rule::non_zero, matrixr::create_scale(2, 2), c);
    CHECK(same(a, b));
#endif
}

TEST(matrix_rotation_and_scale_quality) {
    static uint8_t big[32 * 1024];
    draw_cache c(big, sizeof(big));
    // any rotation keeps a rectangle's area (coverage sums to it): float
    // angles through matrixr, or whole degrees through matrix without floats
    for (int k = 0; k < 6; ++k) {
        gbmp a;
        clear(a);
#ifndef GFX_NO_FLOATING_POINT
        const float ang = 7.3f + 31.7f * float(k);
        const matrixr rm = matrixr::create_rotate(ang * k_rad, pointr(64, 48));
#else
        const int ang = 7 + 32 * k;
        const matrix rm = matrix::create_rotate(int16_t(ang), spoint16(64, 48));
#endif
        CHECK(draw::filled_rounded_rectangle(a, srect16(34, 28, 93, 67), white, int16_t(0), rm, c) == gfx_result::success);
        const long area = 60L * 40L * 255L, got = total(a);
        if (got < area - 255 * 4 || got > area + 255 * 4) printf("    rotated %.1f: coverage %ld, area %ld\n", double(ang), got, area);
        CHECK(got >= area - 255 * 4 && got <= area + 255 * 4);
    }
    // a small ellipse scaled up gets more chords: it matches the big one
    // drawn directly, near enough (without scale_steps its 2-chord quarters
    // would be far off)
    gbmp big8, direct;
    clear(big8);
    clear(direct);
    (void)draw::filled_ellipse(big8, srect16(1, 1, 10, 8), white, matrix::create_scale(fx(8), fx(8)), c);
    (void)draw::filled_ellipse(direct, srect16(8, 8, 87, 71), white, c);
    int worst;
    const long d = diff_sum(big8, direct, &worst);
    if (worst > 40 || d > 255 * 12) printf("    8x ellipse: diff %ld, worst %d\n", d, worst);
    CHECK(worst <= 40 && d <= 255 * 12);
    save("matrix_star_rotated.bmp", [&] {
        gbmp t;
        clear(t);
        (void)draw::filled_polygon(t, const_spath16(10, k_star), white, fill_rule::non_zero, matrix::create_rotate(20, spoint16(64, 48)), c);
        return t;
    }());
}

TEST(matrix_clip_semantics) {
    // a draw's matrix moves the drawn shape only: a clip shape and a clip rect
    // stay in destination coordinates. transform() places a clip shape
    // with a matrix of its own.
    static uint8_t big[32 * 1024];
    draw_cache c(big, sizeof(big));
    const matrix t = matrix::create_translate(int16_t(9), int16_t(6));
    const auto oval = ellipse_edges(srect16(10, 4, 100, 80));
    // the clip stays put while the shape moves
    gbmp a, b;
    clear(a);
    clear(b);
    (void)draw::filled_rounded_rectangle(a, srect16(5, 5, 90, 70), white, int16_t(0), t, c, clip_to(oval));
    (void)draw::filled_rounded_rectangle(b, srect16(14, 11, 99, 76), white, int16_t(0), c, clip_to(oval));
    CHECK(same(a, b));
    // moving the clip too takes transform(), with any matrix
    gbmp a2, b2;
    clear(a2);
    clear(b2);
    (void)draw::filled_rounded_rectangle(a2, srect16(5, 5, 90, 70), white, int16_t(0), t, c, clip_to(transform(oval, t)));
    (void)draw::filled_rounded_rectangle(b2, srect16(14, 11, 99, 76), white, int16_t(0), c, clip_to(ellipse_edges(srect16(19, 10, 109, 86))));
    CHECK(same(a2, b2));
    // matrix::identity through transform() is the shape itself
    gbmp i1, i2;
    clear(i1);
    clear(i2);
    (void)draw::filled_ellipse(i1, srect16(5, 5, 90, 70), white, c, clip_to(transform(oval, matrix::identity)));
    (void)draw::filled_ellipse(i2, srect16(5, 5, 90, 70), white, c, clip_to(oval));
    CHECK(same(i1, i2));
    // the rect is not moved
    const srect16 r(20, 15, 60, 50);
    gbmp k, u;
    clear(k);
    clear(u);
    (void)draw::filled_ellipse(k, srect16(5, 5, 90, 70), white, t, c, r);
    (void)draw::filled_ellipse(u, srect16(5, 5, 90, 70), white, t, c);
    bool ok = true;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const bool in = x >= r.x1 && x <= r.x2 && y >= r.y1 && y <= r.y2;
            ok &= at(k, x, y) == (in ? at(u, x, y) : 0);
        }
    }
    CHECK(ok);
    // a clip shape with a rotation of its own, under a different draw matrix:
    // the same as drawing both rotated polygons directly
    const spoint16 sq[4] = {spoint16(30, 20), spoint16(100, 20), spoint16(100, 76), spoint16(30, 76)};
    spoint16 star_r[10], sq_r[4];
    const matrix rot = matrix::create_rotate(90, spoint16(64, 48));
    const matrix rot2 = matrix::create_rotate(180, spoint16(64, 48));
    rot.map_points(k_star, star_r, 10);
    rot2.map_points(sq, sq_r, 4);
    gbmp p1, p2;
    clear(p1);
    clear(p2);
    (void)draw::filled_polygon(p1, const_spath16(10, k_star), white, fill_rule::non_zero, rot, c, clip_to(transform(const_spath16(4, sq), rot2)));
    (void)draw::filled_polygon(p2, const_spath16(10, star_r), white, fill_rule::non_zero, c, clip_to(const_spath16(4, sq_r)));
    CHECK(same(p1, p2));
    CHECK(total(p1) > 0);
    // a transformed generator in draw::rasterize: as the plain shape at the moved box
    gbmp g1, g2;
    clear(g1);
    clear(g2);
    (void)draw::rasterize(g1, transform(rounded_rectangle_edges(srect16(4, 8, 100, 80), ssize16(12, 9)), t), white, fill_rule::non_zero, c);
    (void)draw::filled_rounded_rectangle(g2, srect16(13, 14, 109, 86), white, ssize16(12, 9), c);
    CHECK(test::near_pixels(g1, g2));
}

TEST(matrix_identical_with_any_cache) {
    static uint8_t big[64 * 1024];
    const size_t sizes[] = {16, 40, 64, 200, 512, 2048, sizeof(big)};
#ifndef GFX_NO_FLOATING_POINT
    const matrixr m = matrixr::create_rotate(23.5f * k_rad, pointr(64, 48)).scale(1.1f, 0.9f);
#else
    const matrix m = matrix::create_rotate(int16_t(23), spoint16(64, 48)).scale(fixed16_16::from_raw(72090), fixed16_16::from_raw(58982));  // 1.1, 0.9
#endif
    const auto clip = clip_to(rounded_rectangle_edges(srect16(15, 12, 110, 80), ssize16(25, 25)));
    for (int k = 0; k < 3; ++k) {
        auto draw = [&](gbmp& t, draw_cache& cc) {
            switch (k) {
                case 0: return draw::filled_ellipse(t, srect16(10, 8, 117, 87), white, m, cc);
                case 1: return draw::filled_polygon(t, const_spath16(10, k_star), white, fill_rule::even_odd, m, cc);
                default: return draw::filled_arc(t, srect16(10, 8, 117, 87), white, 40, 300, m, cc, clip);
            }
        };
        gbmp ref;
        clear(ref);
        draw_cache all(big, sizeof(big));
        CHECK(draw(ref, all) == gfx_result::success);
        CHECK(total(ref) > 0);
        bool ok = true;
        for (size_t s : sizes) {
            gbmp b;
            clear(b);
            draw_cache cc(big, s);
            CHECK(draw(b, cc) == gfx_result::success);
            ok &= same(b, ref);
        }
        gbmp st;
        clear(st);
        CHECK(draw(st, draw_cache_none) == gfx_result::success);
        ok &= same(st, ref);
        if (!ok) printf("    transformed shape %d differs with a small cache\n", k);
        CHECK(ok);
    }
}

TEST(matrix_user_sources) {
    // draw::rasterize with an edge source of one's own goes through the
    // transform too, and a runtime identity draws it untransformed. (A user
    // source has no scale_steps, so compare under translation, which doesn't
    // stretch.)
    static uint8_t big[16 * 1024];
    draw_cache c(big, sizeof(big));
    const matrix t = matrix::create_translate(int16_t(6), int16_t(-3));
    gbmp a, b, i, p;
    clear(a);
    clear(b);
    clear(i);
    clear(p);
    CHECK(draw::rasterize(a, arc_edges(srect16(4, 8, 110, 88), 15, 300), white, fill_rule::non_zero, t, c) == gfx_result::success);
    CHECK(draw::filled_arc(b, srect16(10, 5, 116, 85), white, 15, 300, c) == gfx_result::success);
    CHECK(same(a, b));
    CHECK(draw::rasterize(i, arc_edges(srect16(4, 8, 110, 88), 15, 300), white, fill_rule::non_zero, matrix(), c) == gfx_result::success);
    CHECK(draw::rasterize(p, arc_edges(srect16(4, 8, 110, 88), 15, 300), white, fill_rule::non_zero, c) == gfx_result::success);
    CHECK(same(i, p));
    // and through a clip shape, which stays put
    gbmp k1, k2;
    clear(k1);
    clear(k2);
    const auto panel = clip_to(rounded_rectangle_edges(srect16(20, 20, 80, 70), ssize16(12, 12)));
    (void)draw::rasterize(k1, ellipse_edges(srect16(4, 8, 110, 88)), white, fill_rule::non_zero, t, c, panel);
    (void)draw::rasterize(k2, ellipse_edges(srect16(10, 5, 116, 85)), white, fill_rule::non_zero, c, panel);
    CHECK(same(k1, k2));
}

#ifndef GFX_NO_FLOATING_POINT
TEST(matrixr_maps_in_float) {
    // matrixr maps each vertex in float, so a big scale-down (a large SVG
    // viewBox onto a small screen) keeps its precision. 16.16 coefficients
    // can't hold 0.0032 exactly (it becomes 0.00320435): the same shape
    // through matrix comes out about 0.14% too big on each axis.
    static uint8_t big[16 * 1024];
    draw_cache c(big, sizeof(big));
    const spoint16 box[4] = {spoint16(0, 0), spoint16(30000, 0), spoint16(30000, 20000), spoint16(0, 20000)};
    const matrixr fr = matrixr::create_scale(0.0032f, 0.0032f).translate(3125.f, 3125.f);  // 30000 x 20000 -> 96 x 64 at (10, 10)
    gbmp a, q;
    clear(a);
    clear(q);
    CHECK(draw::filled_polygon(a, const_spath16(4, box), white, fill_rule::non_zero, fr, c) == gfx_result::success);
    const long area = 96L * 64L * 255L, got = total(a);
    if (got < area - 255 || got > area + 255) printf("    matrixr: coverage %ld, area %ld\n", got, area);
    CHECK(got >= area - 255 && got <= area + 255);  // within one pixel's worth
    CHECK(at(a, 10, 10) == 255 && at(a, 105, 73) == 255 && at(a, 9, 40) == 0 && at(a, 106, 40) == 0);
    // the fixed form, for comparison: measurably bigger
    CHECK(draw::filled_polygon(q, const_spath16(4, box), white, fill_rule::non_zero, matrix(fr), c) == gfx_result::success);
    const long gq = total(q);
    CHECK(gq > got + 255 * 10);
    // a rotation by a fraction of a degree keeps the area too
    gbmp r;
    clear(r);
    (void)draw::filled_polygon(r, const_spath16(4, box), white, fill_rule::non_zero,
                               matrixr::create_scale(0.0032f, 0.0032f).translate(3125.f, 3125.f).rotate(0.0123f, pointr(58, 42)), c);
    const long gr = total(r);
    if (gr < area - 255 * 2 || gr > area + 255 * 2) printf("    rotated matrixr: coverage %ld, area %ld\n", gr, area);
    CHECK(gr >= area - 255 * 2 && gr <= area + 255 * 2);
}
#endif
