// phase 7: paints (textures, gradients, solid paints) on the anti-aliased draws
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "bmp_out.hpp"
#include "test_harness.hpp"
#include "test_near.hpp"

using namespace gfx;

namespace {
using gray = gsc_pixel<8>;
using rgb16 = rgb_pixel<16>;
using rgba32 = rgba_pixel<32>;
const gray white(uint8_t(255));
const gray black(uint8_t(0));
constexpr int W = 128, H = 96;
using gbmp = static_bitmap<gray, W, H>;
using cbmp = static_bitmap<rgb16, W, H>;

uint8_t at(const gbmp& b, int x, int y) { return b.cbuffer().cdata[y * W + x]; }
void clear(gbmp& b, gray c = black) { b.fill(b.bounds(), c); }
bool same(const gbmp& a, const gbmp& b) { return memcmp(a.cbuffer().cdata, b.cbuffer().cdata, size_t(W * H)) == 0; }
template <typename B>
bool same_bytes(const B& a, const B& b) {
    return a.cbuffer().length == b.cbuffer().length && memcmp(a.cbuffer().cdata, b.cbuffer().cdata, a.cbuffer().length) == 0;
}
void save(const char* name, const gbmp& b) {
    (void)test::write_bmp(name, W, H, [&](int x, int y) {
        const uint32_t v = at(b, x, y);
        return 0xFF000000u | (v << 16) | (v << 8) | v;
    });
}
void save(const char* name, const cbmp& b) {
    (void)test::write_bmp(name, W, H, [&](int x, int y) {
        rgb16 p;
        (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
        const auto c = convert<rgb_pixel<24>>(p);
        return 0xFF000000u | uint32_t(c.logical_value());
    });
}
// stop offsets in fixed point, so the tests build without floats too
const ufixed16_16 half_way = ufixed16_16::from_raw(32768);
const ufixed16_16 three_tenths = ufixed16_16::from_raw(19661);
int iabs(int v) { return v < 0 ? -v : v; }
// a test pattern: every pixel different along x and y
using pbmp = static_bitmap<gray, 16, 12>;
void pattern(pbmp& p) {
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 16; ++x) (void)p.point(point16(uint16_t(x), uint16_t(y)), gray(uint8_t(x * 9 + y * 5 + 3)));
}
// gfx3 has no draw::stretch: a stretch is a copy through a fit matrix
template <typename D, typename S, typename Clip = no_clip>
gfx_result test_stretch(D& d, const srect16& bounds, const S& src, const rect16& sr, resample_mode mode, const matrix& after, draw_cache& cache = draw_cache_none,
                        const Clip& clip = Clip()) {
    const matrix fit = matrix::create_fit_to(ssize16(int16_t(sr.width()), int16_t(sr.height())), bounds.normalize());
    return draw::copy(d, spoint16(0, 0), src, sr, copy_mode::blend, fit * after, mode, cache, clip);
}
template <typename D, typename S, typename Clip = no_clip>
gfx_result test_stretch(D& d, const srect16& bounds, const S& src, const rect16& sr, resample_mode mode = resample_mode::automatic, draw_cache& cache = draw_cache_none,
                        const Clip& clip = Clip()) {
    return test_stretch(d, bounds, src, sr, mode, matrix::create_translate(int16_t(0), int16_t(0)), cache, clip);
}
template <typename D, typename S, typename Clip = no_clip>
gfx_result test_stretch(D& d, const srect16& bounds, const S& src, resample_mode mode = resample_mode::automatic, draw_cache& cache = draw_cache_none,
                        const Clip& clip = Clip()) {
    return test_stretch(d, bounds, src, src.bounds(), mode, cache, clip);
}
}  // namespace

// a paint of one color draws exactly what the color does
TEST(paint_uniform_equals_solid) {
    static_bitmap<gray, 1, 1> one;
    one.fill(one.bounds(), gray(uint8_t(200)));
    const gradient_stop<gray> st[] = {{0, gray(uint8_t(200))}, {1, gray(uint8_t(200))}};
    const linear_gradient lg(spoint16(0, 0), spoint16(50, 10), st);
    static gbmp a, b, c, d;
    const srect16 shapes[] = {srect16(10, 8, 90, 60), srect16(3, 3, 20, 30), srect16(-20, -10, 40, 40)};
    for (const auto& r : shapes) {
        clear(a, gray(uint8_t(40)));
        clear(b, gray(uint8_t(40)));
        clear(c, gray(uint8_t(40)));
        clear(d, gray(uint8_t(40)));
        CHECK(draw::filled_ellipse(a, r, gray(uint8_t(200))) == gfx_result::success);
        CHECK(draw::filled_ellipse(b, r, texture(one)) == gfx_result::success);
        CHECK(draw::filled_ellipse(c, r, lg) == gfx_result::success);
        CHECK(draw::filled_ellipse(d, r, solid_paint<gray>(gray(uint8_t(200)))) == gfx_result::success);
        CHECK(same(a, b));
        CHECK(same(a, c));
        CHECK(same(a, d));
        // strokes too
        clear(a);
        clear(b);
        CHECK(draw::ellipse(a, r, gray(uint8_t(200)), 3) == gfx_result::success);
        CHECK(draw::ellipse(b, r, lg, 3) == gfx_result::success);
        CHECK(same(a, b));
    }
    // a bare draw source is a texture at its origin
    clear(a);
    clear(b);
    CHECK(draw::filled_ellipse(a, srect16(5, 5, 60, 40), one) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, srect16(5, 5, 60, 40), gray(uint8_t(200))) == gfx_result::success);
    CHECK(same(a, b));
}

// a texture placed one to one copies its source's pixels
TEST(paint_texture_one_to_one) {
    static pbmp p;
    pattern(p);
    static gbmp a, b;
    const spoint16 offs[] = {spoint16(0, 0), spoint16(7, 5), spoint16(-3, 2), spoint16(100, 80)};
    for (const auto& o : offs) {
        clear(a);
        clear(b);
        // a rectangle exactly over the texture: pixel corners, so no AA edge
        const srect16 r(o.x, o.y, int16_t(o.x + 15), int16_t(o.y + 11));
        CHECK(draw::filled_rounded_rectangle(a, r, texture(p, o, spread_method::none), 0) == gfx_result::success);
        CHECK(draw::copy(b, o, p) == gfx_result::success);
        CHECK(same(a, b));
    }
    // repeat: a big rectangle tiles it
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), texture(p, spoint16(5, 3)), 0) == gfx_result::success);
    bool ok = true;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int sx = ((x - 5) % 16 + 16) % 16, sy = ((y - 3) % 12 + 12) % 12;
            if (at(a, x, y) != uint8_t(sx * 9 + sy * 5 + 3)) ok = false;
        }
    CHECK(ok);
    // reflect and pad, one row
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, 63, 0), texture(p, spoint16(16, 0), spread_method::reflect), 0) == gfx_result::success);
    for (int x = 0; x < 64; ++x) {
        int i = ((x - 16) % 32 + 32) % 32;
        if (i >= 16) i = 31 - i;
        CHECK_EQ(int(at(a, x, 0)), i * 9 + 3);
    }
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, 63, 0), texture(p, spoint16(16, 0), spread_method::pad), 0) == gfx_result::success);
    CHECK_EQ(int(at(a, 0, 0)), 3);
    CHECK_EQ(int(at(a, 60, 0)), 15 * 9 + 3);
    // none: nothing outside
    clear(a, gray(uint8_t(1)));
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, 63, 0), texture(p, spoint16(16, 0), spread_method::none), 0) == gfx_result::success);
    CHECK_EQ(int(at(a, 0, 0)), 1);
    CHECK_EQ(int(at(a, 40, 0)), 1);
    CHECK_EQ(int(at(a, 20, 0)), 4 * 9 + 3);
}

// the paint follows the draw's matrix
TEST(paint_follows_draw_matrix) {
    static pbmp p;
    pattern(p);
    static gbmp a, b;
    clear(a);
    clear(b);
    const srect16 r(0, 0, 40, 30);
    CHECK(draw::filled_ellipse(a, r, texture(p), matrix::create_translate(fixed16_16(20), fixed16_16(10))) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, r.offset(20, 10), texture(p, spoint16(20, 10))) == gfx_result::success);
    CHECK(test::near_pixels(a, b));
    const gradient_stop<gray> st[] = {{0, black}, {1, white}};
    const linear_gradient lg(spoint16(0, 0), spoint16(40, 0), st);
    clear(a);
    clear(b);
    CHECK(draw::filled_ellipse(a, r, lg, matrix::create_translate(fixed16_16(20), fixed16_16(10))) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, r.offset(20, 10), linear_gradient(spoint16(20, 0), spoint16(60, 0), st)) == gfx_result::success);
    CHECK(test::near_pixels(a, b));
    // a rotation turns the gradient with the shape: rotated a half turn about
    // the shape's center, dark and light swap sides
    clear(a);
    const matrix half = matrix::create_rotate(180, spoint16(60, 40));
    CHECK(draw::filled_rounded_rectangle(a, srect16(20, 20, 99, 59), linear_gradient(spoint16(20, 0), spoint16(100, 0), st), 0, half) ==
          gfx_result::success);
    CHECK(at(a, 25, 40) > 200);
    CHECK(at(a, 95, 40) < 55);
#ifndef GFX_NO_FLOATING_POINT
    clear(b);
    CHECK(draw::filled_rounded_rectangle(b, srect16(20, 20, 99, 59), linear_gradient(spoint16(20, 0), spoint16(100, 0), st), 0,
                                         matrixr::create_rotate(3.14159265f, pointr(60, 40))) == gfx_result::success);
    int worst = 0;
    for (int y = 22; y < 58; ++y)
        for (int x = 22; x < 98; ++x) worst = iabs(int(at(a, x, y)) - int(at(b, x, y))) > worst ? iabs(int(at(a, x, y)) - int(at(b, x, y))) : worst;
    CHECK(worst <= 3);
#endif
}

TEST(paint_linear_gradient) {
    static gbmp a;
    const gradient_stop<gray> st[] = {{0, black}, {1, white}};
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), linear_gradient(spoint16(0, 0), spoint16(W, 0), st), 0) == gfx_result::success);
    save("paint_linear.bmp", a);
    // pixel x's center is at (x + 0.5) / W
    int worst = 0;
    for (int x = 0; x < W; ++x) {
        const int want = (2 * x + 1) * 255 / (2 * W);
        worst = iabs(int(at(a, x, 50)) - want) > worst ? iabs(int(at(a, x, 50)) - want) : worst;
        CHECK_EQ(int(at(a, x, 0)), int(at(a, x, 95)));
    }
    CHECK(worst <= 2);
    // a diagonal: constant along the perpendicular
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), linear_gradient(spoint16(0, 0), spoint16(60, 60), st), 0) == gfx_result::success);
    for (int i = 0; i < 30; ++i) CHECK(iabs(int(at(a, 30 + i, 30 - i)) - int(at(a, 30, 30))) <= 1);
    // hard stops stay hard
    const gradient_stop<gray> hard[] = {{0, black}, {half_way, black}, {half_way, white}, {1, white}};
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), linear_gradient(spoint16(0, 0), spoint16(W, 0), hard), 0) == gfx_result::success);
    CHECK_EQ(int(at(a, W / 2 - 1, 10)), 0);
    CHECK_EQ(int(at(a, W / 2, 10)), 255);
    // repeat and reflect
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, 0), linear_gradient(spoint16(0, 0), spoint16(32, 0), st, spread_method::repeat), 0) ==
          gfx_result::success);
    for (int x = 0; x < 32; ++x) CHECK(iabs(int(at(a, x, 0)) - int(at(a, x + 64, 0))) <= 1);
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, 0), linear_gradient(spoint16(0, 0), spoint16(32, 0), st, spread_method::reflect), 0) ==
          gfx_result::success);
    for (int x = 0; x < 32; ++x) CHECK(iabs(int(at(a, x, 0)) - int(at(a, 63 - x, 0))) <= 1);
    // pad
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, 0), linear_gradient(spoint16(40, 0), spoint16(80, 0), st), 0) == gfx_result::success);
    CHECK_EQ(int(at(a, 10, 0)), 0);
    CHECK_EQ(int(at(a, 120, 0)), 255);
    // degenerate ends: the last stop
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, 9, 9), linear_gradient(spoint16(5, 5), spoint16(5, 5), st), 0) == gfx_result::success);
    CHECK_EQ(int(at(a, 3, 3)), 255);
    // long gradients keep their precision
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, 0), linear_gradient(spoint16(-20000, 0), spoint16(20000, 0), st), 0) == gfx_result::success);
    CHECK(iabs(int(at(a, 0, 0)) - 128) <= 2);  // within half of one of 256 entries, plus rounding
}

TEST(paint_radial_gradient) {
    static gbmp a;
    const gradient_stop<gray> st[] = {{0, white}, {1, black}};
    clear(a, gray(uint8_t(7)));
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), radial_gradient(spoint16(64, 48), 40, st), 0) == gfx_result::success);
    save("paint_radial.bmp", a);
    CHECK(at(a, 64, 48) >= 250);
    // symmetric about the center (pixel centers at x + 0.5: 64 + d and 63 - d)
    for (int d = 0; d < 40; ++d) {
        CHECK(iabs(int(at(a, 64 + d, 48)) - int(at(a, 63 - d, 48))) <= 1);
        CHECK(iabs(int(at(a, 64, 48 + d)) - int(at(a, 64, 47 - d))) <= 1);
        // radial: the same along x and y
        CHECK(iabs(int(at(a, 64 + d, 48)) - int(at(a, 64, 48 + d))) <= 1);
    }
    // t = distance / r
    for (int d = 0; d < 40; ++d) CHECK(iabs(int(at(a, 64 + d, 48)) - (255 - (2 * d + 1) * 255 / 80)) <= 3);
    CHECK_EQ(int(at(a, 120, 48)), 0);  // pad past the edge
    // the focal form: focal point at (44, 48), fr 0. At the focal point t = 0,
    // on the circle t = 1, and between them t rises along the ray.
    clear(a);
    const radial_gradient fg({64, 48}, 40, {44, 48}, 0, st, 2);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), fg, 0) == gfx_result::success);
    save("paint_radial_focal.bmp", a);
    CHECK(at(a, 44, 48) >= 245);
    CHECK(at(a, 25, 48) <= 20);
    CHECK(at(a, 103, 48) <= 20);
    for (int x = 46; x < 100; ++x) CHECK(at(a, x, 48) <= at(a, x - 1, 48) + 1);
    // focal at the center through the focal path (fr > 0 forces it) matches
    // the plain radial where the focal circle is small
    static gbmp b;
    clear(a);
    clear(b);
    const gradient_stop<gray> st2[] = {{0, white}, {1, black}};
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), radial_gradient({64, 48}, 40, {64, 48}, 0, st2, 2), 0) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(b, srect16(0, 0, W - 1, H - 1), radial_gradient({64, 48}, 40, {64, 48}, fixed16_16::from_raw(1), st2, 2), 0) ==
          gfx_result::success);
    int worst = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) worst = iabs(int(at(a, x, y)) - int(at(b, x, y))) > worst ? iabs(int(at(a, x, y)) - int(at(b, x, y))) : worst;
    CHECK(worst <= 2);
}

// The focal form with fr 0 and the focal point inside the circle takes
// radial_eval::focal_fast(): within half an entry (257 Q16 units) of the
// general solver at every pixel inside the outer circle, exactly 1 past it
// when padded, and only where set() allows it.
TEST(paint_radial_focal_fast_path) {
    const gradient_stop<gray> st[] = {{0, white}, {1, black}};
    const int offs[][2] = {{0, 0}, {-40, -30}, {60, 0}, {0, -80}, {-90, 10}, {-95, 0}, {96, 10}, {-66, -66}, {50, 50}, {3, -2}};
    for (const auto& o : offs) {
        const radial_gradient<gray> g({160, 120}, 100, {160 + o[0], 120 + o[1]}, 0, st, 2);
        helpers::radial_eval e;
        e.set(g);
        CHECK(e.fast);
        uint32_t hint = 0;
        int worst = 0;
        bool padded_ok = true;
        for (int y = 0; y < 240; y += 1) {
            for (int x = 0; x < 320; x += 1) {
                int32_t nu, nv, te, tf;
                e.norm((int32_t(x) << 16) + 32768, (int32_t(y) << 16) + 32768, &nu, &nv);
                const bool ae = e.focal(nu, nv, &te);
                if (!e.focal_fast(nu, nv, &tf, &hint, true)) padded_ok = false;
                if (tf == 65536 && (!ae || te >= 65536 - 160)) continue;  // padded past the circle
                if (!ae) {
                    padded_ok = false;
                    continue;
                }
                const int d = iabs(int(te - tf));
                worst = d > worst ? d : worst;
            }
        }
        CHECK(padded_ok);
        CHECK(worst <= 160);
    }
    // the general solver keeps the rest: fr above 0, the focal point near the
    // edge (|A| under 1/16 of r^2) or outside the circle
    helpers::radial_eval e;
    e.set(radial_gradient<gray>({160, 120}, 100, {150, 120}, 4, st, 2));
    CHECK(!e.fast);
    e.set(radial_gradient<gray>({160, 120}, 100, {258, 120}, 0, st, 2));
    CHECK(!e.fast);
    e.set(radial_gradient<gray>({160, 120}, 100, {300, 120}, 0, st, 2));
    CHECK(!e.fast);
}

TEST(paint_conic_gradient) {
    static gbmp a;
    const gradient_stop<gray> st[] = {{0, black}, {1, white}};
    clear(a);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), conic_gradient(spoint16(64, 48), 0, st), 0) == gfx_result::success);
    save("paint_conic.bmp", a);
    // east 0, south (clockwise on screen) a quarter, west a half, north three quarters
    CHECK(at(a, 100, 48) <= 3);
    CHECK(iabs(int(at(a, 64, 80)) - 64) <= 3);
    CHECK(iabs(int(at(a, 20, 48)) - 128) <= 3);
    CHECK(iabs(int(at(a, 64, 10)) - 191) <= 3);
}

// colors convert both ways: 565 destinations, rgba stops with alpha, indexed
// stops through their palette, indexed destinations
TEST(paint_pixel_types_and_palettes) {
    static cbmp a, b;
    a.fill(a.bounds(), rgb16(0, 0, 31));
    b.fill(b.bounds(), rgb16(0, 0, 31));
    // translucent paint over 565 equals the translucent solid color
    const rgba32 half_red(255, 0, 0, 128);
    const gradient_stop<rgba32> st[] = {{0, half_red}, {1, half_red}};
    CHECK(draw::filled_ellipse(a, srect16(10, 10, 100, 80), linear_gradient(spoint16(0, 0), spoint16(10, 0), st)) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, srect16(10, 10, 100, 80), half_red) == gfx_result::success);
    int worst = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            rgb16 p, q;
            (void)a.point(point16(uint16_t(x), uint16_t(y)), &p);
            (void)b.point(point16(uint16_t(x), uint16_t(y)), &q);
            const int d = iabs(int(p.channel<0>()) - int(q.channel<0>())) + iabs(int(p.channel<2>()) - int(q.channel<2>()));
            worst = d > worst ? d : worst;
        }
    CHECK(worst <= 1);
    // a gradient of indexed stops, through their palette, into 565
    using ega = indexed_pixel<4>;
    ega_palette<rgb_pixel<24>> pal;
    const gradient_stop<ega> est[] = {{0, ega(0)}, {1, ega(15)}};  // black to white
    const linear_gradient<ega, ega_palette<rgb_pixel<24>>> eg({0, 0}, {W, 0}, est, 2, spread_method::pad, &pal);
    a.fill(a.bounds(), rgb16(0, 0, 0));
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, 3), eg, 0) == gfx_result::success);
    rgb16 l, r;
    (void)a.point(point16(2, 1), &l);
    (void)a.point(point16(W - 3, 1), &r);
    CHECK(l.channel<1>() <= 4);
    CHECK(r.channel<1>() >= 59);
    // into an indexed destination: nearest palette entries
    static static_bitmap<ega, W, 8, ega_palette<rgb_pixel<24>>> ib(&pal);
    ib.fill(ib.bounds(), ega(0));
    const gradient_stop<rgb_pixel<24>> gst[] = {{0, rgb_pixel<24>(0, 0, 0)}, {1, rgb_pixel<24>(255, 255, 255)}};
    CHECK(draw::filled_rounded_rectangle(ib, srect16(0, 0, W - 1, 7), linear_gradient(spoint16(0, 0), spoint16(W, 0), gst), 0) == gfx_result::success);
    ega e0, e1;
    (void)ib.point(point16(1, 3), &e0);
    (void)ib.point(point16(W - 2, 3), &e1);
    CHECK_EQ(int(e0.channel<0>()), 0);
    CHECK_EQ(int(e1.channel<0>()), 15);
    // solid_paint with its own palette
    a.fill(a.bounds(), rgb16(0, 0, 0));
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, 9, 9), solid_paint<ega, ega_palette<rgb_pixel<24>>>(ega(12), &pal), 0) == gfx_result::success);
    rgb16 sp;
    (void)a.point(point16(4, 4), &sp);
    CHECK(sp.channel<0>() >= 30);  // EGA 12 is bright red
    // a texture over an rgba source with alpha blends by it
    static static_bitmap<rgba32, 4, 4> tex;
    tex.fill(tex.bounds(), half_red);
    a.fill(a.bounds(), rgb16(0, 0, 31));
    b.fill(b.bounds(), rgb16(0, 0, 31));
    CHECK(draw::filled_ellipse(a, srect16(10, 10, 100, 80), texture(tex)) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, srect16(10, 10, 100, 80), half_red) == gfx_result::success);
    worst = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            rgb16 p, q;
            (void)a.point(point16(uint16_t(x), uint16_t(y)), &p);
            (void)b.point(point16(uint16_t(x), uint16_t(y)), &q);
            const int d = iabs(int(p.channel<0>()) - int(q.channel<0>())) + iabs(int(p.channel<2>()) - int(q.channel<2>()));
            worst = d > worst ? d : worst;
        }
    CHECK(worst <= 1);
}

TEST(paint_samplers) {
    static pbmp p;
    pattern(p);
    // every sampler is exact at pixel centers
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 16; ++x) {
            gray n, l, c, want;
            (void)p.point(point16(uint16_t(x), uint16_t(y)), &want);
            CHECK(sample(p, x * 65536 / 65536 * 1, y, &n, resample_mode::nearest) == gfx_result::success);  // integers are corners
            CHECK(sample(p, fixed16_16::from_raw(x * 65536 + 32768), fixed16_16::from_raw(y * 65536 + 32768), &l, resample_mode::bilinear) ==
                  gfx_result::success);
            CHECK(sample(p, fixed24_8::from_raw(x * 256 + 128), fixed24_8::from_raw(y * 256 + 128), &c, resample_mode::bicubic) ==
                  gfx_result::success);
            CHECK(n == want);
            CHECK(l == want);
            CHECK(c == want);
        }
#ifndef GFX_NO_FLOATING_POINT
    // halfway between two pixels, bilinear is their mean
    gray m, a0, a1;
    (void)p.point(point16(3, 2), &a0);
    (void)p.point(point16(4, 2), &a1);
    CHECK(sample(p, 4.0f, 2.5f, &m, resample_mode::bilinear) == gfx_result::success);
    CHECK(iabs(int(m.channel<0>()) - (int(a0.channel<0>()) + int(a1.channel<0>()) + 1) / 2) <= 1);
#endif
    // stretched 2x with nearest: each pixel doubled
    static gbmp a;
    clear(a);
    CHECK(test_stretch(a, srect16(0, 0, 31, 23), p, resample_mode::nearest) == gfx_result::success);
    bool ok = true;
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 32; ++x) {
            gray s;
            (void)p.point(point16(uint16_t(x / 2), uint16_t(y / 2)), &s);
            if (at(a, x, y) != s.channel<0>()) ok = false;
        }
    CHECK(ok);
    // 2x bilinear and bicubic stay within the source's range, and match
    // nearest-of-pixel at the 2x grid's anchors within rounding
    for (resample_mode sm : {resample_mode::bilinear, resample_mode::bicubic, resample_mode::automatic}) {
        clear(a);
        CHECK(test_stretch(a, srect16(0, 0, 63, 47), p, sm) == gfx_result::success);
        // monotonic along rows, as the pattern is
        for (int y = 2; y < 45; ++y)
            for (int x = 3; x < 60; ++x) CHECK(at(a, x + 1, y) + 2 >= at(a, x, y));
    }
    // shrinking by 2 with bilinear: the mean of 2x2 blocks
    static static_bitmap<gray, 8, 6> small;
    small.fill(small.bounds(), black);
    CHECK(test_stretch(small, srect16(0, 0, 7, 5), p, resample_mode::bilinear) == gfx_result::success);
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 8; ++x) {
            gray o, q00, q11;
            (void)small.point(point16(uint16_t(x), uint16_t(y)), &o);
            (void)p.point(point16(uint16_t(2 * x), uint16_t(2 * y)), &q00);
            (void)p.point(point16(uint16_t(2 * x + 1), uint16_t(2 * y + 1)), &q11);
            CHECK(iabs(int(o.channel<0>()) - (int(q00.channel<0>()) + int(q11.channel<0>()) + 1) / 2) <= 1);
        }
}

// a gradient is a draw source: copying it, painting with it and texturing
// with it agree
TEST(paint_gradient_as_source) {
    const gradient_stop<rgb16> st[] = {{0, rgb16(31, 0, 0)}, {half_way, rgb16(0, 63, 0)}, {1, rgb16(0, 0, 31)}};
    const linear_gradient lg(spoint16(0, 0), spoint16(100, 40), st);
    CHECK(is_draw_source_v<linear_gradient<rgb16>>);
    // copying the gradient, painting with it, and a texture over it: the same
    static cbmp a, c, d;
    CHECK(draw::copy(a, spoint16(0, 0), lg) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(c, srect16(0, 0, W - 1, H - 1), lg, 0) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(d, srect16(0, 0, W - 1, H - 1), texture(lg), 0) == gfx_result::success);
    save("paint_source.bmp", c);
    CHECK(same_bytes(a, c));
    CHECK(same_bytes(a, d));
    // into another pixel type: each pixel through the gradient's point()
    static gbmp ga, gc;
    CHECK(draw::copy(ga, spoint16(0, 0), lg) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(gc, srect16(0, 0, W - 1, H - 1), lg, 0) == gfx_result::success);
    // point() gives the gradient's own pixel type (565), so the copy is 565's
    // precision away from painting straight to gray
    int gworst = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) gworst = iabs(int(at(ga, x, y)) - int(at(gc, x, y))) > gworst ? iabs(int(at(ga, x, y)) - int(at(gc, x, y))) : gworst;
    CHECK(gworst <= 4);
    // a texture over the gradient itself is the gradient, placed
    static cbmp e, f;
    CHECK(draw::filled_ellipse(e, srect16(4, 4, 120, 90), texture(lg, matrix::create_rotate(30, spoint16(64, 48)))) == gfx_result::success);
    CHECK(draw::filled_ellipse(f, srect16(4, 4, 120, 90), lg.transformed(matrix::create_rotate(30, spoint16(64, 48)))) == gfx_result::success);
    CHECK(same_bytes(e, f));
}

// identical output with any cache, banded and clipped: the paint is
// evaluated per pixel, never per band
TEST(paint_identical_with_any_cache) {
    static pbmp p;
    pattern(p);
    const gradient_stop<gray> st[] = {{0, black}, {three_tenths, white}, {1, gray(uint8_t(90))}};
    const radial_gradient rg(spoint16(60, 40), 50, st, spread_method::reflect);
    static gbmp ref, a;
    static uint8_t mem[65536];
    const srect16 clip(10, 5, 110, 80);
    // stripes: hard stops, which the table leaves to exact per-pixel colors
    const gradient_stop<gray> stripes[] = {{0, black}, {three_tenths, black}, {three_tenths, white}, {half_way, white}, {half_way, gray(uint8_t(120))}, {1, black}};
    const linear_gradient<gray> sg(spoint16(10, 0), spoint16(50, 20), stripes, spread_method::repeat);
    for (int which = 0; which < 4; ++which) {
        auto drawit = [&](gbmp& dst, draw_cache& cache) {
            clear(dst);
            const matrix m = matrix::create_rotate(17, spoint16(64, 48));
            if (which == 3) return draw::filled_ellipse(dst, srect16(2, 2, 125, 93), sg, m, cache, clip);
            if (which == 0) return draw::filled_ellipse(dst, srect16(2, 2, 125, 93), rg, m, cache, clip);
            if (which == 1) return draw::filled_ellipse(dst, srect16(2, 2, 125, 93), texture(p, spread_method::reflect), m, cache, clip);
            return draw::line(dst, srect16(5, 90, 120, 6), rg, 9, line_cap::round, cache, clip);
        };
        CHECK(drawit(ref, draw_cache_none) == gfx_result::success);
        for (size_t sz : {size_t(16), size_t(64), size_t(300), size_t(2048), size_t(65536)}) {
            draw_cache cache(mem, sz);
            CHECK(drawit(a, cache) == gfx_result::success);
            CHECK(same(ref, a));
        }
        // a heap cache that starts small: it grows during the draw while the
        // gradient's table is held at its front, and the table moves with it
        {
            draw_cache grow(default_allocator(), 300);
            CHECK(drawit(a, grow) == gfx_result::success);
            CHECK(same(ref, a));
            CHECK(grow.size() > 300);  // it grew, and the hold was given back
            CHECK(drawit(a, grow) == gfx_result::success);  // and works again
            CHECK(same(ref, a));
        }
    }
}

// paints through shape clips and on strokes of every kind
TEST(paint_clips_and_strokes) {
    const gradient_stop<gray> st[] = {{0, black}, {1, white}};
    const linear_gradient lg(spoint16(0, 0), spoint16(W, H), st);
    static gbmp a, b;
    // a clipped paint is the paint times the clip's coverage: against a white
    // fill through the same clip, every pixel is at most the gradient's value
    clear(a);
    clear(b);
    const auto cl = clip_to(ellipse_edges(srect16(20, 10, 100, 80)), fill_rule::non_zero);
    CHECK(draw::filled_rounded_rectangle(a, srect16(0, 0, W - 1, H - 1), lg, 0, cl) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(b, srect16(0, 0, W - 1, H - 1), white, 0, cl) == gfx_result::success);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            if (at(b, x, y) == 0) CHECK_EQ(int(at(a, x, y)), 0);
            if (at(b, x, y) == 255) CHECK(at(a, x, y) > 0 || x + y < 4);
        }
    // strokes take paints
    clear(a);
    const spoint16 pts[] = {spoint16(10, 10), spoint16(60, 80), spoint16(110, 15)};
    CHECK(draw::polyline(a, const_spath16(pts), lg, 5, line_cap::round, line_join::round) == gfx_result::success);
    CHECK(draw::arc(a, srect16(20, 20, 100, 80), lg, 30, 300, 4) == gfx_result::success);
    CHECK(draw::rounded_rectangle(a, srect16(5, 5, 120, 90), lg, 10, 2) == gfx_result::success);
    uint8_t buf[256];
    geometry g(buf, sizeof(buf));
    g.move_to(10, 50);
    g.cubic_to(40, 0, 80, 100, 120, 50);
    CHECK(draw::path(a, g, lg, 3) == gfx_result::success);
    CHECK(draw::filled_path(a, g, lg, fill_rule::non_zero) == gfx_result::success);
    save("paint_strokes.bmp", a);
    CHECK(at(a, 60, 80) > 0);
}

// paint chosen at runtime draws what the paint it holds does
TEST(paint_any_paint) {
    static pbmp p;
    pattern(p);
    const gradient_stop<gray> st[] = {{0, black}, {half_way, white}, {1, gray(uint8_t(60))}};
    const linear_gradient<gray> lg(spoint16(0, 0), spoint16(90, 30), st);
    const radial_gradient<gray> rg(spoint16(60, 40), 35, st, spread_method::reflect);
    const conic_gradient<gray> cg(spoint16(60, 40), 30, st);
    static gbmp a, b;
    const srect16 r(4, 3, 120, 90);
    const matrix m = matrix::create_rotate(11, spoint16(60, 45));
    auto both = [&](const any_paint<gray>& ap, auto direct) {
        clear(a);
        clear(b);
        CHECK(draw::filled_ellipse(a, r, ap, m) == gfx_result::success);
        CHECK(draw::filled_ellipse(b, r, direct, m) == gfx_result::success);
        CHECK(same(a, b));
    };
    both(any_paint<gray>(gray(uint8_t(170))), gray(uint8_t(170)));
    both(any_paint<gray>(lg), lg);
    both(any_paint<gray>(rg), rg);
    both(any_paint<gray>(cg), cg);
    both(any_paint<gray>(texture(p, spoint16(3, 2), spread_method::reflect)), texture(p, spoint16(3, 2), spread_method::reflect));
    both(any_paint<gray>(p), p);
    // none draws nothing
    clear(a, gray(uint8_t(9)));
    const any_paint<gray> nothing;
    CHECK(nothing.which() == any_paint<gray>::kind::none);
    CHECK(draw::filled_ellipse(a, r, nothing) == gfx_result::success);
    CHECK_EQ(int(at(a, 60, 45)), 9);
    // pixel_type and palette_type are exposed by every paint
    CHECK((helpers::is_same_v<any_paint<gray>::pixel_type, gray>));
    CHECK((helpers::is_same_v<texture<pbmp>::pixel_type, gray>));
    CHECK((helpers::is_same_v<texture<pbmp>::palette_type, pbmp::palette_type>));
    CHECK((helpers::is_same_v<linear_gradient<gray>::palette_type, palette_none<gray>>));
}

// copy() and stretch() through a clip shape: the copy is the source as a
// texture through the shape, and a shape covering everything is the plain copy
TEST(paint_copy_and_stretch_through_clip_shapes) {
    using abmp = static_bitmap<rgba32, 20, 14>;
    static abmp src;
    for (int y = 0; y < 14; ++y)
        for (int x = 0; x < 20; ++x)
            (void)src.point(point16(uint16_t(x), uint16_t(y)), rgba32(uint8_t(x * 12), uint8_t(y * 17), uint8_t(255 - x * 7), uint8_t(x == 3 ? 255 : 90 + x * 8)));
    static cbmp a, b;
    const rgb16 bg = convert<rgb16>(rgba32(30, 60, 90, 255));
    const spoint16 loc(41, 33);
    const rect16 sr(2, 1, 18, 12);
    const srect16 land(41, 33, 41 + 16, 33 + 11);
    // a clip shape covering everything equals the rect-clipped copy
    a.fill(a.bounds(), bg);
    b.fill(b.bounds(), bg);
    CHECK(draw::copy(a, loc, src, sr, copy_mode::blend) == gfx_result::success);
    CHECK(draw::copy(b, loc, src, sr, copy_mode::blend, clip_to(rounded_rectangle_edges(srect16(0, 0, W - 1, H - 1), ssize16(0, 0)))) ==
          gfx_result::success);
    CHECK(same_bytes(a, b));
    // through an ellipse: the source as a texture filling the ellipse
    const srect16 eb(36, 30, 62, 48);
    a.fill(a.bounds(), bg);
    b.fill(b.bounds(), bg);
    CHECK(draw::copy(a, loc, src, sr, copy_mode::blend, clip_to(ellipse_edges(eb))) == gfx_result::success);
    const texture<abmp> t(src, spoint16(int16_t(loc.x - sr.x1), int16_t(loc.y - sr.y1)), spread_method::none, resample_mode::nearest);
    CHECK(draw::filled_ellipse(b, eb, t, land) == gfx_result::success);
    CHECK(same_bytes(a, b));
    // at an opacity, and with the clip's own rectangle
    a.fill(a.bounds(), bg);
    b.fill(b.bounds(), bg);
    const srect16 kr(30, 30, 50, 60);
    CHECK(draw::copy(a, loc, src, sr, copy_mode::blend, uint8_t(100), clip_to(ellipse_edges(eb), fill_rule::non_zero, kr)) == gfx_result::success);
    const texture<abmp> t100(src, spoint16(int16_t(loc.x - sr.x1), int16_t(loc.y - sr.y1)), spread_method::none, resample_mode::nearest, uint8_t(100));
    CHECK(draw::filled_ellipse(b, eb, t100, land.crop(kr)) == gfx_result::success);
    CHECK(same_bytes(a, b));
    // replace ignores the source's alpha: inside the shape the pixels are opaque
    a.fill(a.bounds(), bg);
    CHECK(draw::copy(a, loc, src, sr, copy_mode::replace, clip_to(rounded_rectangle_edges(land, ssize16(0, 0)))) == gfx_result::success);
    bool opaque = true;
    for (int y = 0; y <= 11; ++y)
        for (int x = 0; x <= 16; ++x) {
            rgba32 s;
            rgb16 d;
            (void)src.point(point16(uint16_t(sr.x1 + x), uint16_t(sr.y1 + y)), &s);
            (void)a.point(point16(uint16_t(loc.x + x), uint16_t(loc.y + y)), &d);
            opaque &= d == convert<rgb16>(s.opacity8(255));
        }
    CHECK(opaque);
    rgb16 o;
    (void)a.point(point16(40, 33), &o);
    CHECK(o == bg);  // outside the landing rectangle: untouched
    // the whole source, and an unsigned location
    a.fill(a.bounds(), bg);
    b.fill(b.bounds(), bg);
    CHECK(draw::copy(a, point16(5, 6), src, copy_mode::blend, clip_to(ellipse_edges(srect16(0, 0, 30, 30)))) == gfx_result::success);
    CHECK(draw::copy(b, spoint16(5, 6), src, src.bounds(), copy_mode::blend, clip_to(ellipse_edges(srect16(0, 0, 30, 30)))) == gfx_result::success);
    CHECK(same_bytes(a, b));
    // nothing at opacity 0, or off the destination
    a.fill(a.bounds(), bg);
    b.fill(b.bounds(), bg);
    CHECK(draw::copy(a, loc, src, sr, copy_mode::blend, uint8_t(0), clip_to(ellipse_edges(eb))) == gfx_result::success);
    CHECK(draw::copy(a, spoint16(-100, -100), src, copy_mode::blend, clip_to(ellipse_edges(eb))) == gfx_result::success);
    CHECK(same_bytes(a, b));
    // stretch through a clip shape is the stretch times the clip's coverage
    static gbmp g1, g2, cov;
    pbmp p;
    pattern(p);
    clear(g1);
    clear(g2);
    clear(cov);
    const srect16 sb(10, 8, 100, 80);
    CHECK(test_stretch(g1, sb, p, resample_mode::bilinear, draw_cache_none, clip_to(ellipse_edges(srect16(0, 0, 90, 70)))) == gfx_result::success);
    CHECK(test_stretch(g2, sb, p, resample_mode::bilinear) == gfx_result::success);
    CHECK(draw::filled_ellipse(cov, srect16(0, 0, 90, 70), white) == gfx_result::success);
    long off = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int c = at(cov, x, y);
            const int want = (at(g2, x, y) * c + 127) / 255;
            off += iabs(at(g1, x, y) - want) > 1;
        }
    CHECK_EQ(off, 0L);
}

// copy() through a transform: the identity is the plain draw, a whole-pixel
// translation is a moved draw, a quarter turn turns the pixels, and a
// stretch (a fit matrix) moved by whole pixels is the stretch moved
TEST(paint_copy_and_stretch_through_transforms) {
    using abmp = static_bitmap<rgba32, 20, 14>;
    static abmp src;
    for (int y = 0; y < 14; ++y)
        for (int x = 0; x < 20; ++x)
            (void)src.point(point16(uint16_t(x), uint16_t(y)), rgba32(uint8_t(x * 12), uint8_t(y * 17), uint8_t(255 - x * 7), uint8_t(x == 3 ? 255 : 90 + x * 8)));
    static cbmp a, b;
    const rgb16 bg = convert<rgb16>(rgba32(30, 60, 90, 255));
    const rect16 sr(2, 1, 18, 12);
    const srect16 kr(0, 0, 60, 50);
    // identity: the plain copy (blend, opacity, replace; a clip rect)
    for (int k = 0; k < 3; ++k) {
        const copy_mode md = k == 2 ? copy_mode::replace : copy_mode::blend;
        a.fill(a.bounds(), bg);
        b.fill(b.bounds(), bg);
        if (k == 1) {
            CHECK(draw::copy(a, spoint16(41, 33), src, sr, md, uint8_t(120), kr) == gfx_result::success);
            CHECK(draw::copy(b, spoint16(41, 33), src, sr, md, uint8_t(120), matrix::identity, resample_mode::automatic, kr) == gfx_result::success);
        } else {
            CHECK(draw::copy(a, spoint16(41, 33), src, sr, md, kr) == gfx_result::success);
            CHECK(draw::copy(b, spoint16(41, 33), src, sr, md, matrix::identity, resample_mode::automatic, kr) == gfx_result::success);
        }
        CHECK(same_bytes(a, b));
    }
    // a whole-pixel translation: the copy moved, through any clip
    a.fill(a.bounds(), bg);
    b.fill(b.bounds(), bg);
    const auto disc = clip_to(ellipse_edges(srect16(30, 25, 75, 60)));
    CHECK(draw::copy(a, spoint16(41, 33), src, sr, copy_mode::blend, disc) == gfx_result::success);
    CHECK(draw::copy(b, spoint16(31, 30), src, sr, copy_mode::blend, matrix::create_translate(fixed16_16(10), fixed16_16(3)), resample_mode::automatic, disc) ==
          gfx_result::success);
    CHECK(same_bytes(a, b));
    // a quarter turn about the landing rectangle's top left corner: pixel
    // (x, y) of the copy lands at (-y - 1, x) from that corner
    a.fill(a.bounds(), bg);
    const spoint16 o(60, 20);
    const matrix q = matrix::create_rotate(90, spoint16(60, 20));
    CHECK(draw::copy(a, o, src, sr, copy_mode::replace, q) == gfx_result::success);
    long off = 0;
    for (int y = 0; y <= 11; ++y)
        for (int x = 0; x <= 16; ++x) {
            rgba32 s;
            rgb16 d;
            (void)src.point(point16(uint16_t(sr.x1 + x), uint16_t(sr.y1 + y)), &s);
            (void)a.point(point16(uint16_t(o.x - y - 1), uint16_t(o.y + x)), &d);
            const auto w = convert<rgb_pixel<24>>(convert<rgb16>(s.opacity8(255)));
            const auto g = convert<rgb_pixel<24>>(d);
            off += iabs(int(w.channel8<0>()) - int(g.channel8<0>())) > 8;
            off += iabs(int(w.channel8<1>()) - int(g.channel8<1>())) > 8;
            off += iabs(int(w.channel8<2>()) - int(g.channel8<2>())) > 8;
        }
    CHECK_EQ(off, 0L);
    // a stretch then a whole-pixel move is the stretch at the moved bounds
    static gbmp g1, g2;
    pbmp p;
    pattern(p);
    clear(g1);
    clear(g2);
    CHECK(test_stretch(g1, srect16(10, 8, 70, 50), p, resample_mode::bilinear) == gfx_result::success);
    CHECK(test_stretch(g2, srect16(10, 8, 70, 50), p, p.bounds(), resample_mode::bilinear, matrix::create_translate(int16_t(0), int16_t(0))) == gfx_result::success);
    CHECK(same(g1, g2));
    clear(g1);
    clear(g2);
    CHECK(test_stretch(g1, srect16(17, 13, 77, 55), p, p.bounds(), resample_mode::bilinear) == gfx_result::success);
    CHECK(test_stretch(g2, srect16(10, 8, 70, 50), p, p.bounds(), resample_mode::bilinear, matrix::create_translate(fixed16_16(7), fixed16_16(5))) ==
          gfx_result::success);
    CHECK(same(g1, g2));
}

namespace {
// a non-indexed target with no palette() at all (gfx 2.x's model: only
// indexed targets carry one)
struct bare_target {
    using pixel_type = rgb16;
    using palette_type = palette_none<rgb16>;
    rgb16 px[32 * 24];
    size16 dimensions() const { return size16(32, 24); }
    rect16 bounds() const { return dimensions().bounds(); }
    gfx_result point(point16 p, rgb16* out) const {
        *out = px[p.y * 32 + p.x];
        return gfx_result::success;
    }
    gfx_result point(point16 p, rgb16 v) {
        px[p.y * 32 + p.x] = v;
        return gfx_result::success;
    }
};
}  // namespace

TEST(palette_only_on_indexed_targets) {
    using pal_t = ega_palette<rgb_pixel<24>>;
    using ega_bmp = static_bitmap<pal_t::pixel_type, 8, 8, pal_t>;
    static_assert(!has_palette_v<cbmp>, "a non-indexed bitmap has no palette()");
    static_assert(has_palette_v<ega_bmp>, "an indexed bitmap has palette()");
    static_assert(!has_palette_v<bare_target> && is_draw_destination_v<bare_target> && is_draw_source_v<bare_target>, "palette() is optional");
    static_assert(!has_palette_v<surface<cbmp>>, "a surface over a non-indexed target has no palette()");
    static_assert(palette_of(bare_target()) == nullptr, "palette_of gives null without one");
    static bare_target t, u;
    for (auto& p : t.px) p = rgb16(0, 0, 0);
    for (auto& p : u.px) p = rgb16(0, 0, 0);
    const rgba32 c(200, 100, 50, 160);
    CHECK(draw::fast_filled_ellipse(t, srect16(1, 1, 20, 15), c) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(t, srect16(4, 3, 30, 22), c, int16_t(5)) == gfx_result::success);
    pbmp p;
    pattern(p);
    CHECK(test_stretch(t, srect16(2, 2, 25, 20), p) == gfx_result::success);
    CHECK(draw::copy(u, spoint16(0, 0), t) == gfx_result::success);
    CHECK(memcmp(t.px, u.px, sizeof(t.px)) == 0);
    // indexed targets still go through their palette
    static pal_t pal;
    static ega_bmp e(&pal);
    CHECK(palette_of(e) == e.palette() && e.palette() != nullptr);
}

// bilinear and bicubic textures between pixels of one opaque layout filter in
// those channels; they agree with the rgba path (an rgb888 destination)
// within a step, in both byte orders
TEST(paint_filters_in_destination_channels) {
    using rgb16be = pixel<endian::big, channel_traits<channel_name::R, 5>, channel_traits<channel_name::G, 6>, channel_traits<channel_name::B, 5>>;
    static_assert(helpers::paint_same_opaque_layout<rgb16, rgb16be>(), "565 in either byte order shares a layout");
    static_assert(!helpers::paint_same_opaque_layout<rgb16, rgb_pixel<24>>(), "565 and 888 don't");
    static_assert(!helpers::paint_same_opaque_layout<rgba32, rgba32>(), "alpha takes the rgba path");
    static static_bitmap<rgb16, 16, 12> src;
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 16; ++x)
            (void)src.point(point16(uint16_t(x), uint16_t(y)), convert<rgb16>(rgb_pixel<24>(uint8_t(x * 16), uint8_t(255 - y * 20), uint8_t((x * y * 7) & 255))));
    static cbmp a;
    static static_bitmap<rgb16be, W, H> b;
    static static_bitmap<rgb_pixel<24>, W, H> r;
    const resample_mode modes[] = {resample_mode::bilinear, resample_mode::bicubic};
    for (int m = 0; m < 2; ++m) {
        for (int k = 0; k < 2; ++k) {
            a.fill(a.bounds(), rgb16(0, 0, 0));
            b.fill(b.bounds(), rgb16be(0, 0, 0));
            r.fill(r.bounds(), rgb_pixel<24>(0, 0, 0));
            if (k == 0) {  // an enlarging stretch
                CHECK(test_stretch(a, srect16(3, 2, 120, 90), src, modes[m]) == gfx_result::success);
                CHECK(test_stretch(b, srect16(3, 2, 120, 90), src, modes[m]) == gfx_result::success);
                CHECK(test_stretch(r, srect16(3, 2, 120, 90), src, modes[m]) == gfx_result::success);
            } else {  // a rotated texture
                const texture<static_bitmap<rgb16, 16, 12>> t(src, matrix::create_scale(fixed16_16(5), fixed16_16(5)), spread_method::repeat, modes[m]);
                const matrix rot = matrix::create_rotate(23, spoint16(64, 48));
                CHECK(draw::filled_ellipse(a, srect16(10, 5, 118, 90), t, rot) == gfx_result::success);
                CHECK(draw::filled_ellipse(b, srect16(10, 5, 118, 90), t, rot) == gfx_result::success);
                CHECK(draw::filled_ellipse(r, srect16(10, 5, 118, 90), t, rot) == gfx_result::success);
            }
            // compare where the shape covers the pixel fully: at the edges the
            // two destinations blend at different precisions
            static gbmp cov;
            clear(cov);
            if (k == 0) {
                cov.fill(cov.bounds(), white);
            } else {
                (void)draw::filled_ellipse(cov, srect16(10, 5, 118, 90), white, matrix::create_rotate(23, spoint16(64, 48)));
            }
            long off = 0, diff_be = 0;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    if (at(cov, x, y) != 255) continue;
                    rgb16 pa;
                    rgb16be pb;
                    rgb_pixel<24> pr;
                    (void)a.point(point16(uint16_t(x), uint16_t(y)), &pa);
                    (void)b.point(point16(uint16_t(x), uint16_t(y)), &pb);
                    (void)r.point(point16(uint16_t(x), uint16_t(y)), &pr);
                    diff_be += pa.logical_value() != pb.logical_value();
                    // in 565 steps: the rgba path's 8-bit result against ours
                    off += iabs(int(pa.channel<0>()) * 255 / 31 - int(pr.channel<0>())) > 255 / 31 + 1;
                    off += iabs(int(pa.channel<1>()) * 255 / 63 - int(pr.channel<1>())) > 255 / 63 + 1;
                    off += iabs(int(pa.channel<2>()) * 255 / 31 - int(pr.channel<2>())) > 255 / 31 + 1;
                }
            if (off) printf("    mode %d case %d: %ld channels off\n", m, k, off);
            CHECK_EQ(off, 0L);
            CHECK_EQ(diff_be, 0L);
        }
    }
}

namespace {
// a picture with no memory to read rows from: each pixel is asked for
template <typename Px>
struct asked_source {
    using pixel_type = Px;
    using palette_type = palette_none<Px>;
    const bitmap<Px>& src;
    size16 dimensions() const { return src.dimensions(); }
    rect16 bounds() const { return src.bounds(); }
    gfx_result point(point16 location, Px* out) const { return src.point(location, out); }
};
template <typename Px>
void bilinear_rows_match() {
    static uint8_t sm[23 * 17 * 4], am[90 * 70 * 4], bm[90 * 70 * 4];
    bitmap<Px> src(size16(23, 17), sm), a(size16(90, 70), am), b(size16(90, 70), bm);
    uint32_t seed = 5;
    for (size_t i = 0; i < sizeof(sm); ++i) {
        seed = seed * 1103515245u + 12345u;
        sm[i] = uint8_t(seed >> 16);
    }
    const asked_source<Px> asked{src};
    const matrix placed[] = {matrix::create_scale(fixed16_16::from_raw(216269), fixed16_16::from_raw(176947)), matrix::create_scale(fixed16_16::from_raw(39322), fixed16_16::from_raw(45875)), matrix::create_rotate(33, spoint16(11, 8)) * matrix::create_scale(3, 3),
                             matrix::create_scale(-2, 3) * matrix::create_translate(60, 5), matrix::create_translate(fixed16_16::from_raw(30000), fixed16_16::from_raw(1234))};
    const spread_method spreads[] = {spread_method::pad, spread_method::repeat, spread_method::reflect};
    for (const matrix& m : placed) {
        for (const spread_method s : spreads) {
            a.clear(a.bounds());
            b.clear(b.bounds());
            CHECK(draw::filled_rounded_rectangle(a, srect16(2, 3, 86, 66), texture(src, m, s, resample_mode::bilinear), 9) == gfx_result::success);
            CHECK(draw::filled_rounded_rectangle(b, srect16(2, 3, 86, 66), texture(asked, m, s, resample_mode::bilinear), 9) == gfx_result::success);
            CHECK(memcmp(am, bm, sizeof(am)) == 0);
        }
    }
}
}  // namespace
// reading a picture's rows straight from memory gives what asking for its pixels does
TEST(paint_bilinear_rows) {
    bilinear_rows_match<rgb_pixel<16>>();
    bilinear_rows_match<rgb_pixel<24>>();
    bilinear_rows_match<gsc_pixel<8>>();
}
// a gradient straight down or across is drawn a row at a time, or one row over again,
// however short: each pixel is still the gradient's
TEST(paint_straight_gradients) {
    static uint8_t mem[80 * 60 * 3];
    bitmap<rgb_pixel<24>> b(size16(80, 60), mem);
    static const gradient_stop<rgb_pixel<24>> stops[] = {{0, rgb_pixel<24>(250, 10, 90)}, {1, rgb_pixel<24>(5, 200, 30)}};
    for (int k = 0; k < 40; ++k) {
        const int n = 2 + k;
        const bool down = (k & 1) != 0;
        const linear_gradient g = down ? linear_gradient(spoint16(0, 10), spoint16(0, int16_t(10 + n)), stops) : linear_gradient(spoint16(12, 0), spoint16(int16_t(12 + n), 0), stops);
        draw_cache cache(default_allocator());
        for (draw_cache* c : {&cache, &draw_cache_none}) {
            b.clear(b.bounds());
            CHECK(draw::filled_rounded_rectangle(b, srect16(8, 6, 71, 55), g, 12, *c) == gfx_result::success);
            bool same = true;
            for (int y = 18; y < 44; ++y) {
                for (int x = 8; x < 72; ++x) {
                    rgb_pixel<24> want;
                    (void)g.point(point16(uint16_t(x), uint16_t(y)), &want);
                    if (b.point(point16(uint16_t(x), uint16_t(y))) != want) same = false;
                }
            }
            CHECK(same);
        }
    }
}
