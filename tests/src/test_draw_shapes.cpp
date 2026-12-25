// phase 4: the shape generators (ellipse, pie wedge, rounded rectangle) on the
// cell rasterizer
#include <gfx.hpp>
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
void save(const char* name, const gbmp& b) {
    (void)test::write_bmp(name, W, H, [&](int x, int y) {
        const uint32_t v = at(b, x, y);
        return 0xFF000000u | (v << 16) | (v << 8) | v;
    });
}
struct rng {
    uint32_t s;
    int next(int lo, int hi) {
        s = s * 1103515245u + 12345u;
        return lo + int((s >> 8) % uint32_t(hi - lo + 1));
    }
};
// pi * 1e6, for areas without floats
constexpr long k_pi_e6 = 3141593;
}  // namespace

TEST(shape_ellipse_area_and_fast_pixels) {
    // coverage sums to the ellipse's area (within the chords' shortfall), and
    // the pixels at least half covered are fast_filled_ellipse's, give or
    // take a few on the boundary
    const srect16 boxes[] = {srect16(10, 10, 109, 79), srect16(5, 5, 20, 20), srect16(40, 30, 46, 34), srect16(0, 0, 127, 95), srect16(60, 10, 61, 90)};
    for (const srect16& r : boxes) {
        gbmp a, f;
        clear(a);
        clear(f);
        CHECK(draw::filled_ellipse(a, r, white) == gfx_result::success);
        CHECK(draw::fast_filled_ellipse(f, r, white) == gfx_result::success);
        const long w = r.x2 - r.x1 + 1, h = r.y2 - r.y1 + 1;
        const long exact = long(int64_t(k_pi_e6) * w * h * 255 / 4 / 1000000);  // area * 255 (64-bit: long is 32 on -m32)
        const long got = total(a);
        // chords cut a little off (at most 1/8 px times the perimeter), rounding adds a little
        const long perim = 2 * (w + h);
        if (!(got <= exact + perim * 4 && got >= exact - perim * 40)) printf("    ellipse %ldx%ld: coverage %ld, area %ld\n", w, h, got, exact);
        CHECK(got <= exact + perim * 4 && got >= exact - perim * 40);
        // (thin shapes cover under half of most pixels, so this only holds from 4 px up)
        const bool thick = w >= 4 && h >= 4;
        long diff = 0;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) diff += ((at(a, x, y) >= 128) != (at(f, x, y) != 0));
        }
        if (thick && diff > perim / 8 + 2) printf("    ellipse %ldx%ld: %ld pixels differ from fast\n", w, h, diff);
        CHECK(!thick || diff <= perim / 8 + 2);
        // nothing outside the box
        bool inside = true;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (at(a, x, y) && (x < r.x1 || x > r.x2 || y < r.y1 || y > r.y2)) inside = false;
            }
        }
        CHECK(inside);
    }
    gbmp a;
    clear(a);
    (void)draw::filled_ellipse(a, srect16(10, 10, 109, 79), white);
    save("aa_filled_ellipse.bmp", a);
}

TEST(shape_ellipse_symmetric) {
    // the quarters are mirrored, so the coverage is too
    const srect16 r(14, 9, 113, 86);
    gbmp a;
    clear(a);
    (void)draw::filled_ellipse(a, r, white);
    bool ok = true;
    for (int y = r.y1; y <= r.y2; ++y) {
        for (int x = r.x1; x <= r.x2; ++x) {
            const int mx = r.x1 + r.x2 - x, my = r.y1 + r.y2 - y;
            const int d1 = int(at(a, x, y)) - int(at(a, mx, y)), d2 = int(at(a, x, y)) - int(at(a, x, my));
            if (d1 > 1 || d1 < -1 || d2 > 1 || d2 < -1) ok = false;
        }
    }
    CHECK(ok);
}

TEST(shape_identical_with_any_cache) {
    // banding and tiling don't change a pixel, for each generator
    static uint8_t big[64 * 1024];
    const size_t sizes[] = {16, 40, 64, 200, 512, 2048, sizeof(big)};
    for (int shape = 0; shape < 4; ++shape) {
        auto draw = [&](gbmp& b, draw_cache& c, const auto& clip) {
            switch (shape) {
                case 0: return draw::filled_ellipse(b, srect16(3, 4, 120, 90), white, c, clip);
                case 1: return draw::filled_arc(b, srect16(3, 4, 120, 90), white, 20, 290, c, clip);
                case 2: return draw::filled_rounded_rectangle(b, srect16(6, 5, 117, 88), white, ssize16(30, 18), c, clip);
                default: return draw::filled_arc(b, srect16(-40, -30, 150, 120), white, -35, 10, c, clip);
            }
        };
        gbmp ref;
        clear(ref);
        draw_cache all(big, sizeof(big));
        CHECK(draw(ref, all, no_clip()) == gfx_result::success);
        CHECK(total(ref) > 0);
        bool ok = true;
        for (size_t s : sizes) {
            gbmp b;
            clear(b);
            draw_cache c(big, s);
            CHECK(draw(b, c, no_clip()) == gfx_result::success);
            ok &= same(b, ref);
        }
        gbmp st;
        clear(st);
        CHECK(draw(st, draw_cache_none, no_clip()) == gfx_result::success);
        ok &= same(st, ref);
        if (!ok) printf("    shape %d differs with a small cache\n", shape);
        CHECK(ok);
        // clipped matches unclipped inside the clip, and is empty outside
        const srect16 clip(20, 15, 70, 60);
        gbmp k;
        clear(k);
        draw_cache c64(big, 64);
        CHECK(draw(k, c64, clip) == gfx_result::success);
        bool kok = true;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const bool in = x >= clip.x1 && x <= clip.x2 && y >= clip.y1 && y <= clip.y2;
                kok &= at(k, x, y) == (in ? at(ref, x, y) : 0);
            }
        }
        CHECK(kok);
    }
}

TEST(shape_degenerate_forms_match) {
    // a rounded rectangle with radii of half its size is the ellipse, with
    // radius 0 the plain rectangle; a 360 degree wedge is the ellipse
    const srect16 r(7, 6, 100, 71);
    gbmp e, rr, re, a360, a720, rect, ff;
    clear(e);
    clear(rr);
    clear(re);
    clear(a360);
    clear(a720);
    clear(rect);
    clear(ff);
    (void)draw::filled_ellipse(e, r, white);
    (void)draw::filled_rounded_rectangle(rr, r, white, ssize16(1000, 1000));
    (void)draw::filled_arc(a360, r, white, 0, 360);
    (void)draw::filled_arc(a720, r, white, 45, 500);
    (void)draw::filled_rounded_rectangle(rect, r, white, int16_t(0));
    (void)draw::fast_filled_rectangle(ff, r, white);
    CHECK(same(rr, e));
    CHECK(same(a360, e));
    CHECK(same(a720, e));
    CHECK(same(rect, ff));
    gbmp none;
    clear(none);
    CHECK(draw::filled_arc(none, r, white, 90, 90) == gfx_result::success);
    CHECK(draw::filled_arc(none, r, white, 90, 10) == gfx_result::success);
    CHECK_EQ(total(none), 0L);
    (void)draw::filled_rounded_rectangle(re, srect16(10, 10, 109, 79), white, ssize16(20, 12));
    save("aa_filled_rounded_rectangle.bmp", re);
}

TEST(shape_wedges_tile_the_ellipse) {
    // wedges that split 360 degrees share their edges exactly, so their
    // coverages add up to the ellipse's (each draw rounds once per pixel)
    rng g{4242};
    for (int t = 0; t < 40; ++t) {
        const int w = g.next(3, 120), h = g.next(3, 90);
        const int x = g.next(-10, W - 10), y = g.next(-10, H - 10);
        const srect16 r(int16_t(x), int16_t(y), int16_t(x + w - 1), int16_t(y + h - 1));
        int cuts[5];
        const int n = g.next(2, 5);
        int a = g.next(-360, 360);
        for (int i = 0; i < n; ++i) {
            cuts[i] = a;
            a += g.next(1, (360 - (a - cuts[0])) / (n - i));  // leaves room for the rest
        }
        static long sum[W * H];
        for (long& v : sum) v = 0;
        for (int i = 0; i < n; ++i) {
            const int s = cuts[i], e = i + 1 < n ? cuts[i + 1] : cuts[0] + 360;
            gbmp b;
            clear(b);
            CHECK(draw::filled_arc(b, r, white, int16_t(s), int16_t(e)) == gfx_result::success);
            for (int k = 0; k < W * H; ++k) sum[k] += px(b)[k];
        }
        gbmp e;
        clear(e);
        (void)draw::filled_ellipse(e, r, white);
        bool ok = true;
        long worst_in = 0, worst_edge = 0;
        for (int k = 0; k < W * H; ++k) {
            const long d = sum[k] - long(px(e)[k]);
            const long ad = d < 0 ? -d : d;
            if (px(e)[k] == 255) {
                if (ad > worst_in) worst_in = ad;
            } else if (ad > worst_edge) {
                worst_edge = ad;
            }
        }
        ok = worst_in <= n;
        if (!ok) printf("    wedges %dx%d at %d,%d (%d cuts): interior off by %ld, edge by %ld\n", w, h, x, y, n, worst_in, worst_edge);
        CHECK(ok);
    }
}

TEST(shape_wedge_inside_its_sector) {
    // a wedge's pixels lie in the fast_filled_arc sector, plus a pixel of anti-aliasing
    rng g{777};
    for (int t = 0; t < 60; ++t) {
        const int w = g.next(10, 120), h = g.next(10, 90);
        const srect16 r(int16_t(g.next(0, 10)), int16_t(g.next(0, 6)), int16_t(0), int16_t(0));
        const srect16 box(r.x1, r.y1, int16_t(r.x1 + w - 1 < W - 1 ? r.x1 + w - 1 : W - 1), int16_t(r.y1 + h - 1 < H - 1 ? r.y1 + h - 1 : H - 1));
        const int s = g.next(-180, 360), sw = g.next(5, 300);
        gbmp a, f;
        clear(a);
        clear(f);
        (void)draw::filled_arc(a, box, white, int16_t(s), int16_t(s + sw));
        (void)draw::fast_filled_arc(f, box, white, int16_t(s), int16_t(s + sw));
        bool ok = true;
        long full_missing = 0;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (at(a, x, y) == 0) continue;
                // the tip: the pixels touching the exact center are partly
                // covered, but fast_filled_arc gives the center pixel to 0 degrees
                const int cx2 = box.x1 + box.x2 + 1, cy2 = box.y1 + box.y2 + 1;  // twice the center (corners)
                if (2 * x + 1 >= cx2 - 3 && 2 * x + 1 <= cx2 + 3 && 2 * y + 1 >= cy2 - 3 && 2 * y + 1 <= cy2 + 3) continue;
                // some fast pixel within one step
                bool near = false;
                for (int dy = -1; dy <= 1 && !near; ++dy) {
                    for (int dx = -1; dx <= 1 && !near; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx >= 0 && yy >= 0 && xx < W && yy < H && at(f, xx, yy)) near = true;
                    }
                }
                // slivers narrower than a pixel (a thin wedge's tip, the acute
                // corner of a flat ellipse) hold no pixel centers, so fast draws
                // nothing there; anti-aliased, they may only be partly covered
                if (!near && at(a, x, y) >= 128) ok = false;
                if (at(a, x, y) == 255 && !at(f, x, y)) ++full_missing;
            }
        }
        if (!ok || full_missing) printf("    wedge %dx%d at %d,%d from %d sweep %d: near %d, full-but-not-fast %ld\n", w, h, box.x1, box.y1, s, sw, int(ok), full_missing);
        CHECK(ok);
        CHECK(full_missing == 0);
    }
}

TEST(shape_rgb565_alpha_and_offscreen) {
    // through the 565 compositor, translucent, and shapes far off the target
    using bmp565 = static_bitmap<rgb_pixel<16>, 64, 48>;
    bmp565 b;
    b.fill(b.bounds(), color<rgb_pixel<16>>::white);
    const rgba_pixel<32> ink(0, 0, 255, 128);
    CHECK(draw::filled_ellipse(b, srect16(4, 4, 59, 43), ink) == gfx_result::success);
    rgb_pixel<16> c;
    (void)b.point(point16(32, 24), &c);
    CHECK(c.channel<channel_name::B>() == 31 && c.channel<channel_name::R>() > 10 && c.channel<channel_name::R>() < 22);
    // a huge ellipse whose edge crosses the bitmap: the middle is covered
    CHECK(draw::filled_ellipse(b, srect16(-20000, -9000, 20031, 9023), color<rgb_pixel<16>>::black) == gfx_result::success);
    (void)b.point(point16(32, 24), &c);
    CHECK(c.value == color<rgb_pixel<16>>::black.value);
    // wholly off the target: nothing happens
    bmp565 o;
    o.fill(o.bounds(), color<rgb_pixel<16>>::white);
    CHECK(draw::filled_rounded_rectangle(o, srect16(100, 100, 300, 200), color<rgb_pixel<16>>::black, int16_t(10)) == gfx_result::success);
    CHECK(draw::filled_arc(o, srect16(-300, -300, -100, -100), color<rgb_pixel<16>>::black, 0, 90) == gfx_result::success);
    bool untouched = true;
    for (int y = 0; y < 48; ++y) {
        for (int x = 0; x < 64; ++x) {
            rgb_pixel<16> p;
            (void)o.point(point16(uint16_t(x), uint16_t(y)), &p);
            untouched &= p.value == color<rgb_pixel<16>>::white.value;
        }
    }
    CHECK(untouched);
}

TEST(unsigned_overloads_match_signed) {
    // as in gfx 2.x, every routine taking an srect16 (spoint16) also takes a
    // rect16 (point16), and draws the same thing
    const rect16 u(5, 4, 100, 80);
    const srect16 s(5, 4, 100, 80);
    static uint8_t cbuf[4096];
    draw_cache c(cbuf, sizeof(cbuf));
    for (int k = 0; k < 17; ++k) {
        gbmp a, b;
        clear(a);
        clear(b);
        auto both = [&](gfx_result ra, gfx_result rb) { CHECK(ra == gfx_result::success && rb == gfx_result::success); };
        switch (k) {
            case 0: both(draw::fast_point(a, point16(7, 9), white), draw::fast_point(b, spoint16(7, 9), white)); break;
            case 1: both(draw::fast_line(a, u, white), draw::fast_line(b, s, white)); break;
            case 2: both(draw::fast_rectangle(a, u, white), draw::fast_rectangle(b, s, white)); break;
            case 3: both(draw::fast_filled_rectangle(a, u, white), draw::fast_filled_rectangle(b, s, white)); break;
            case 4: both(draw::fast_ellipse(a, u, white), draw::fast_ellipse(b, s, white)); break;
            case 5: both(draw::fast_filled_ellipse(a, u, white), draw::fast_filled_ellipse(b, s, white)); break;
            case 6: both(draw::fast_arc(a, u, white, 30, 250), draw::fast_arc(b, s, white, 30, 250)); break;
            case 7: both(draw::fast_filled_arc(a, u, white, 30, 250), draw::fast_filled_arc(b, s, white, 30, 250)); break;
            case 8: both(draw::fast_rounded_rectangle(a, u, white, ssize16(9, 6)), draw::fast_rounded_rectangle(b, s, white, ssize16(9, 6))); break;
            case 9: both(draw::fast_rounded_rectangle(a, u, white, int16_t(7)), draw::fast_rounded_rectangle(b, s, white, int16_t(7))); break;
            case 10: both(draw::fast_filled_rounded_rectangle(a, u, white, ssize16(9, 6)), draw::fast_filled_rounded_rectangle(b, s, white, ssize16(9, 6))); break;
            case 11: both(draw::fast_filled_rounded_rectangle(a, u, white, int16_t(7)), draw::fast_filled_rounded_rectangle(b, s, white, int16_t(7))); break;
            case 12: both(draw::filled_ellipse(a, u, white, c), draw::filled_ellipse(b, s, white, c)); break;
            case 13: both(draw::filled_arc(a, u, white, 30, 250, c), draw::filled_arc(b, s, white, 30, 250, c)); break;
            case 14: both(draw::filled_rounded_rectangle(a, u, white, ssize16(9, 6), c), draw::filled_rounded_rectangle(b, s, white, ssize16(9, 6), c)); break;
            case 15: both(draw::filled_rounded_rectangle(a, u, white, int16_t(7), c), draw::filled_rounded_rectangle(b, s, white, int16_t(7), c)); break;
            default: {
                gbmp src;
                clear(src);
                (void)draw::fast_filled_ellipse(src, srect16(0, 0, 40, 30), white);
                both(draw::copy(a, point16(10, 12), src, rect16(0, 0, 40, 30), copy_mode::replace), draw::copy(b, spoint16(10, 12), src, rect16(0, 0, 40, 30), copy_mode::replace));
                break;
            }
        }
        CHECK(total(a) > 0);
        if (!same(a, b)) printf("    unsigned overload %d differs\n", k);
        CHECK(same(a, b));
    }
}

namespace {
uint8_t clip_mul(uint8_t a, uint8_t b) { return b == 255 ? a : (a == 255 ? b : uint8_t((uint32_t(a) * b + 128 + ((uint32_t(a) * b + 128) >> 8)) >> 8)); }
const spoint16 k_clip_star[10] = {spoint16(64, 2), spoint16(76, 34), spoint16(124, 36), spoint16(84, 56), spoint16(104, 94),
                                  spoint16(64, 70), spoint16(24, 94), spoint16(44, 56), spoint16(4, 36), spoint16(52, 34)};
// draws shape k (unclipped, or through clip c)
template <typename Clip>
gfx_result clip_case(gbmp& b, int k, draw_cache& cache, const Clip& c) {
    switch (k) {
        case 0: return draw::filled_ellipse(b, srect16(3, 4, 120, 90), white, cache, c);
        case 1: return draw::filled_arc(b, srect16(3, 4, 120, 90), white, 20, 290, cache, c);
        case 2: return draw::filled_rounded_rectangle(b, srect16(6, 5, 117, 88), white, ssize16(30, 18), cache, c);
        case 3: return draw::filled_polygon(b, const_spath16(10, k_clip_star), white, fill_rule::even_odd, cache, c);
        default: return draw::rasterize(b, arc_edges(srect16(-40, -30, 150, 120), -35, 10), white, fill_rule::non_zero, cache, c);
    }
}
}  // namespace

TEST(shape_clip_is_the_coverage_product) {
    // through a clip shape, each pixel is the drawn shape's coverage times the
    // clip shape's, rounded once, for every shape and clip (within a step: a small shape's
    // coverage alone comes from its mirrored quarter)
    static uint8_t big[64 * 1024];
    draw_cache all(big, sizeof(big));
    const srect16 rect(10, 8, 110, 85);
    for (int ci = 0; ci < 4; ++ci) {
        gbmp cov_c;
        clear(cov_c);
        switch (ci) {
            case 0: (void)draw::filled_ellipse(cov_c, srect16(20, 10, 107, 80), white, all); break;
            case 1: (void)draw::filled_rounded_rectangle(cov_c, srect16(15, 20, 100, 70), white, int16_t(14), all); break;
            case 2: (void)draw::filled_polygon(cov_c, const_spath16(10, k_clip_star), white, fill_rule::even_odd, all); break;
            default: (void)draw::filled_arc(cov_c, srect16(0, 0, 127, 95), white, 200, 430, all, rect); break;
        }
        for (int k = 0; k < 5; ++k) {
            gbmp cov_s, got;
            clear(cov_s);
            clear(got);
            CHECK(clip_case(cov_s, k, all, no_clip()) == gfx_result::success);
            gfx_result r;
            switch (ci) {
                case 0: r = clip_case(got, k, all, clip_to(ellipse_edges(srect16(20, 10, 107, 80)))); break;
                case 1: r = clip_case(got, k, all, clip_to(rounded_rectangle_edges(srect16(15, 20, 100, 70), ssize16(14, 14)))); break;
                case 2: r = clip_case(got, k, all, clip_to(const_spath16(10, k_clip_star), fill_rule::even_odd)); break;
                default: r = clip_case(got, k, all, clip_to(arc_edges(srect16(0, 0, 127, 95), 200, 430), fill_rule::non_zero, rect)); break;
            }
            CHECK(r == gfx_result::success);
            long bad = 0;
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) bad += !test::near_pixel(gray(at(got, x, y)), gray(clip_mul(at(cov_s, x, y), at(cov_c, x, y))));
            }
            if (bad) printf("    clip %d shape %d: %ld pixels off the product\n", ci, k, bad);
            CHECK_EQ(bad, 0L);
            CHECK(total(got) > 0);
        }
    }
}

TEST(shape_clip_identical_with_any_cache) {
    // banding and tiling (both shapes' cells share the memory) don't change a pixel
    static uint8_t big[64 * 1024];
    const size_t sizes[] = {16, 40, 64, 120, 200, 512, 2048, sizeof(big)};
    const auto clip = clip_to(rounded_rectangle_edges(srect16(15, 12, 110, 80), ssize16(25, 25)));
    for (int k = 0; k < 5; ++k) {
        gbmp ref;
        clear(ref);
        draw_cache all(big, sizeof(big));
        CHECK(clip_case(ref, k, all, clip) == gfx_result::success);
        bool ok = true;
        for (size_t s : sizes) {
            gbmp b;
            clear(b);
            draw_cache c(big, s);
            CHECK(clip_case(b, k, c, clip) == gfx_result::success);
            ok &= same(b, ref);
        }
        gbmp st;
        clear(st);
        CHECK(clip_case(st, k, draw_cache_none, clip) == gfx_result::success);
        ok &= same(st, ref);
        if (!ok) printf("    clipped shape %d differs with a small cache\n", k);
        CHECK(ok);
    }
}

TEST(shape_clip_edges) {
    static uint8_t big[16 * 1024];
    draw_cache all(big, sizeof(big));
    // a clip covering everything is no clip
    for (int k = 0; k < 5; ++k) {
        gbmp a, b;
        clear(a);
        clear(b);
        (void)clip_case(a, k, all, no_clip());
        (void)clip_case(b, k, all, clip_to(rounded_rectangle_edges(srect16(-50, -50, 200, 200), ssize16(0, 0))));
        CHECK(test::near_pixels(a, b));
    }
    // disjoint, or an empty clip shape: nothing, successfully
    gbmp n;
    clear(n);
    CHECK(draw::filled_ellipse(n, srect16(0, 0, 40, 40), white, all, clip_to(ellipse_edges(srect16(60, 50, 120, 90)))) == gfx_result::success);
    CHECK(draw::filled_ellipse(n, srect16(0, 0, 40, 40), white, all, clip_to(arc_edges(srect16(0, 0, 40, 40), 10, 10))) == gfx_result::success);
    const spoint16 two[2] = {spoint16(0, 0), spoint16(30, 30)};
    CHECK(draw::filled_ellipse(n, srect16(0, 0, 40, 40), white, all, clip_to(const_spath16(2, two))) == gfx_result::success);
    CHECK_EQ(total(n), 0L);
    // the clip rect crops as well
    const srect16 r(30, 20, 70, 60);
    gbmp a, b;
    clear(a);
    clear(b);
    (void)draw::filled_ellipse(a, srect16(3, 4, 120, 90), white, all, clip_to(ellipse_edges(srect16(10, 5, 110, 90)), fill_rule::non_zero, r));
    (void)draw::filled_ellipse(b, srect16(3, 4, 120, 90), white, all, clip_to(ellipse_edges(srect16(10, 5, 110, 90))));
    bool ok = true;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const bool in = x >= r.x1 && x <= r.x2 && y >= r.y1 && y <= r.y2;
            ok &= at(a, x, y) == (in ? at(b, x, y) : 0);
        }
    }
    CHECK(ok);
    // unsigned rects take clips too
    gbmp u, s2;
    clear(u);
    clear(s2);
    const auto cl = clip_to(ellipse_edges(srect16(10, 5, 110, 90)));
    (void)draw::filled_rounded_rectangle(u, rect16(5, 5, 100, 80), white, int16_t(9), all, cl);
    (void)draw::filled_rounded_rectangle(s2, srect16(5, 5, 100, 80), white, int16_t(9), all, cl);
    CHECK(same(u, s2));
    save("aa_clipped.bmp", a);
    gbmp pic;
    clear(pic);
    (void)draw::filled_polygon(pic, const_spath16(10, k_clip_star), white, fill_rule::non_zero, all, clip_to(ellipse_edges(srect16(14, 6, 113, 89))));
    save("aa_star_clipped_to_ellipse.bmp", pic);
}

TEST(shape_clip_rgb565_translucent) {
    // through the 565 compositor at half alpha: the clip scales the alpha
    using bmp565 = static_bitmap<rgb_pixel<16>, 64, 48>;
    bmp565 b;
    b.fill(b.bounds(), color<rgb_pixel<16>>::white);
    const rgba_pixel<32> ink(0, 0, 255, 128);
    CHECK(draw::filled_rounded_rectangle(b, srect16(0, 0, 63, 47), ink, int16_t(0), clip_to(ellipse_edges(srect16(8, 8, 55, 39)))) ==
          gfx_result::success);
    rgb_pixel<16> c, o;
    (void)b.point(point16(32, 24), &c);
    (void)b.point(point16(1, 1), &o);
    CHECK(c.channel<channel_name::B>() == 31 && c.channel<channel_name::R>() > 10 && c.channel<channel_name::R>() < 22);
    CHECK(o.value == color<rgb_pixel<16>>::white.value);
}

// ---- fractional angles ----

TEST(angle_conversions) {
    static_assert(angle(90).raw == 90 * 65536 && angle(int16_t(-45)).raw == -45 * 65536, "integers");
    static_assert(angle(uint8_t(200)).raw == 200 * 65536 && angle(270ul).raw == 270 * 65536 && angle(-30ll).raw == -30 * 65536, "any integer type");
    static_assert(angle(40000).raw == angle::raw_limit && angle(-40000).raw == -angle::raw_limit && angle(4000000000u).raw == angle::raw_limit, "saturates");
    CHECK_EQ(angle(fixed16_16::from_raw(1474560)).raw, 1474560);  // 22.5
    CHECK_EQ(angle(fixed24_8::from_raw(-128)).raw, -32768);       // -0.5
    CHECK_EQ(angle(fixed24_8::from_raw(INT32_MAX)).raw, angle::raw_limit);
    CHECK_EQ(angle(fixed24_8::from_raw(INT32_MIN)).raw, -angle::raw_limit);
#ifndef GFX_NO_FLOATING_POINT
    CHECK_EQ(angle(22.5f).raw, 1474560);
    CHECK_EQ(angle(-0.25).raw, -16384);
    CHECK(angle(1e20f).raw == angle::raw_limit && angle(-1e20).raw == -angle::raw_limit);
#endif
}

TEST(arc_fractional_angles) {
    const auto deg = [](int32_t hundredths) { return fixed16_16::from_raw(int32_t(int64_t(hundredths) * 65536 / 100)); };
    const srect16 r(4, 6, 119, 88);
    gbmp a, b;
    // whole degrees are the same in any type
    CHECK(draw::filled_arc(a, r, white, 30, 250) == gfx_result::success);
    CHECK(draw::filled_arc(b, r, white, deg(3000), deg(25000)) == gfx_result::success);
    CHECK(same(a, b));
    a.fill(a.bounds(), black);
    b.fill(b.bounds(), black);
    CHECK(draw::arc(a, r, white, -30, 100, 5, line_cap::round) == gfx_result::success);
    CHECK(draw::arc(b, r, white, deg(-3000), deg(10000), 5, line_cap::round) == gfx_result::success);
    CHECK(same(a, b));
    // the area grows with every quarter degree, where whole degrees would stand still
    uint32_t last = 0;
    for (int32_t e = 1000; e <= 1300; e += 25) {
        b.fill(b.bounds(), black);
        CHECK(draw::filled_arc(b, r, white, 0, deg(e)) == gfx_result::success);
        uint32_t sum = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                gray g;
                (void)b.point(point16(uint16_t(x), uint16_t(y)), &g);
                sum += g.channel<0>();
            }
        CHECK(sum > last);
        last = sum;
    }
    // wedges split at a fractional angle add up to the whole, as closely as at
    // whole degrees (29 steps at worst for either: the split puts one more
    // vertex on the curve). A sector's bounds that cropped a pixel would show
    // as up to 255
    static uint8_t cbuf[1 << 15];
    draw_cache c(cbuf, sizeof(cbuf));
    for (int32_t s = -9010; s < 36000; s += 1733) {
        gbmp whole, p1, p2;
        const angle a0 = deg(s), mid = deg(s + 4037), a1 = deg(s + 11391);
        (void)draw::filled_arc(whole, r, white, a0, a1, c);
        (void)draw::filled_arc(p1, r, white, a0, mid, c);
        (void)draw::filled_arc(p2, r, white, mid, a1, c);
        int worst = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const point16 pt{uint16_t(x), uint16_t(y)};
                gray g, g1, g2;
                (void)whole.point(pt, &g);
                (void)p1.point(pt, &g1);
                (void)p2.point(pt, &g2);
                const int d = int(g.channel<0>()) - int(g1.channel<0>()) - int(g2.channel<0>());
                if (d > worst) worst = d;
                if (-d > worst) worst = -d;
            }
        CHECK(worst <= 32);
    }
    // the limits: empty, full, and a difference that passes 2^31
    b.fill(b.bounds(), black);
    CHECK(draw::filled_arc(b, r, white, deg(1050), deg(1050)) == gfx_result::success);
    CHECK(same(b, gbmp()));
    a.fill(a.bounds(), black);
    CHECK(draw::filled_arc(a, r, white, -40000, 40000) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, r, white) == gfx_result::success);
    CHECK(same(a, b));
}

// ---- the cache argument ----

TEST(draw_cache_none_and_overloads) {
    const srect16 r(4, 6, 119, 88), k(20, 20, 90, 60);
    static_draw_cache<4096> c;
    draw_cache& none = draw_cache_none;
    gbmp ref, b;
    CHECK(draw::filled_ellipse(ref, r, white, k) == gfx_result::success);  // a clip with no cache before it
    CHECK(draw::filled_ellipse(b, r, white, none, k) == gfx_result::success);
    CHECK(same(ref, b));
    b.fill(b.bounds(), black);
    CHECK(draw::filled_ellipse(b, r, white, c, k) == gfx_result::success);
    CHECK(same(ref, b));
    ref.fill(ref.bounds(), black);
    b.fill(b.bounds(), black);
    CHECK(draw::line(ref, r, white, 5, line_cap::round, matrix::create_rotate(10), k) == gfx_result::success);
    CHECK(draw::line(b, r, white, 5, line_cap::round, matrix::create_rotate(10), c, k) == gfx_result::success);
    CHECK(same(ref, b));
    // nothing changes draw_cache_none, so threads can share it
    CHECK(none.high_water() == 0 && none.size() == 0 && none.data() == nullptr && !none.can_grow());
    CHECK(!none.reserve(100) && none.hold_front(64) == nullptr);
    none.release_front();
    none.release();
    CHECK(none.high_water() == 0 && none.size() == 0);
}

namespace {
// the heap, until it has given out a set amount
struct small_heap final {
    size_t left, failures;
    static void* allocate(void* s, size_t size, size_t align) {
        small_heap& h = *static_cast<small_heap*>(s);
        if (size > h.left) {
            ++h.failures;
            return nullptr;
        }
        h.left -= size;
        return default_allocator().allocate(default_allocator().state, size, align);
    }
    static void deallocate(void* s, void* p, size_t size) {
        static_cast<small_heap*>(s)->left += size;
        default_allocator().deallocate(default_allocator().state, p, size);
    }
};
}  // namespace

TEST(draw_cache_that_cannot_grow) {
    // a cache with some memory that then can't get more keeps what it had, and
    // the draw goes on in it (run this under ASan: it once drew in freed memory)
    static spoint16 zig[400];
    for (int i = 0; i < 400; ++i) zig[i] = spoint16(int16_t(2 + (i * 37) % 123), int16_t((i & 1) ? 3 + i % 40 : 92 - i % 40));
    const const_spath16 path(400, zig);
    gbmp want, got;
    clear(want);
    CHECK(draw::filled_polygon(want, path, white, fill_rule::even_odd) == gfx_result::success);
    CHECK(total(want) > 0);
    for (size_t room : {size_t(0), size_t(600), size_t(2000), size_t(5000), size_t(20000)}) {
        small_heap heap{room, 0};
        allocator alloc{&small_heap::allocate, nullptr, &small_heap::deallocate, &heap};
        {
            draw_cache cache(alloc, room / 2);
            const size_t had = cache.size();
            clear(got);
            CHECK(draw::filled_polygon(got, path, white, fill_rule::even_odd, cache) == gfx_result::success);
            CHECK(same(got, want));
            CHECK(cache.size() >= had);
            // and again, clipped to a shape
            clear(got);
            CHECK(draw::filled_polygon(got, path, white, fill_rule::even_odd, cache, clip_to(rounded_rectangle_edges(srect16(0, 0, W - 1, H - 1), corner_radii()))) ==
                  gfx_result::success);
            CHECK(same(got, want));
            // asking for the impossible doesn't lose what's there
            const size_t size = cache.size();
            CHECK(!cache.reserve(size_t(1) << 20) && cache.size() == size && (size == 0 || cache.data() != nullptr));
        }
        CHECK_EQ(heap.left, room);
    }
}

// a small round shape, filled or outlined, is drawn as half of itself and the mirror image:
// the same as from all of its edges, at every size, odd and even
TEST(small_shapes_are_their_edges) {
    static uint8_t mem[24 * 1024];
    static uint8_t big[32 * 1024];
    draw_cache all(big, sizeof(big));
    edge_list list(mem, sizeof(mem));
    const srect16 clips[] = {srect16(0, 0, W - 1, H - 1), srect16(0, 14, W - 1, 21), srect16(9, 0, 30, H - 1)};
    int worst = 0;
    const auto apart = [&](const gbmp& a, const gbmp& b) {
        for (int i = 0; i < W * H; ++i) {
            const int d = int(px(a)[i]) - int(px(b)[i]);
            worst = d > worst ? d : -d > worst ? -d : worst;
        }
    };
    for (int w = 1; w <= 60; w += w < 12 ? 1 : 7) {
        for (int h = 1; h <= 60; h += h < 12 ? 1 : 9) {
            const srect16 r(5, 6, int16_t(4 + w), int16_t(5 + h));
            const rounded_rectangle_edges round(r, corner_radii(coord(w / 3), coord(h / 4)));
            const ellipse_edges oval(r);
            for (int k = 0; k < 2; ++k) {
                list.clear();
                if (k == 0) (void)flatten_edges(round, list);
                else (void)flatten_edges(oval, list);
                CHECK(!list.empty());
                for (const srect16& c : clips) {
                    static gbmp a, b;
                    clear(a);
                    clear(b);
                    CHECK((k == 0 ? draw::rasterize(a, round, white, fill_rule::non_zero, c) : draw::rasterize(a, oval, white, fill_rule::non_zero, c)) == gfx_result::success);
                    CHECK(draw::rasterize(b, list, white, fill_rule::non_zero, all, c) == gfx_result::success);
                    apart(a, b);
                }
            }
            for (int width = 1; width <= 7; width += 2) {
                static gbmp a, b;
                clear(a);
                clear(b);
                // (a matrix that isn't quite the identity takes the edges' way)
                const matrix still = matrix::create_translate(fixed16_16::from_raw(1), fixed16_16::from_raw(1));
                const int16_t radius = int16_t((w < h ? w : h) / 3);
                CHECK(draw::rounded_rectangle(a, r, white, radius, width, all) == gfx_result::success);
                CHECK(draw::rounded_rectangle(b, r, white, radius, width, still, all) == gfx_result::success);
                CHECK(draw::ellipse(a, r.offset(66, 0), white, width, all) == gfx_result::success);
                CHECK(draw::ellipse(b, r.offset(66, 0), white, width, still, all) == gfx_result::success);
                apart(a, b);
            }
        }
    }
    if (worst > 2) printf("    small shapes: %d apart\n", worst);
    CHECK(worst <= 2);
}

// whole-pixel rectangles and their outlines, exactly: every pixel wholly in or out
TEST(whole_rectangles) {
    static const gradient_stop<gray> flat[] = {{0, white}, {1, white}};
    const linear_gradient paint(spoint16(0, 0), spoint16(40, 30), flat);
    const srect16 clips[] = {srect16(0, 0, W - 1, H - 1), srect16(12, 9, 25, 17), srect16(0, 0, 11, 40)};
    int bad = 0;
    for (int w = 2; w < 24; w += 3) {
        for (int h = 2; h < 24; h += 5) {
            const srect16 r(10, 8, int16_t(9 + w), int16_t(7 + h));
            for (const srect16& c : clips) {
                for (int width = 0; width <= 9; ++width) {  // 0: filled
                    if (width != 0 && (width & 1) == 0) continue;  // (an even one ends in half a pixel)
                    static gbmp a, b;
                    clear(a);
                    clear(b);
                    if (width == 0) {
                        CHECK(draw::filled_rectangle(a, r, white, c) == gfx_result::success);
                        CHECK(draw::filled_rectangle(b, r, paint, c) == gfx_result::success);
                    } else {
                        CHECK(draw::rectangle(a, r, white, width, line_join::miter, 4, c) == gfx_result::success);
                        CHECK(draw::rectangle(b, r, paint, width, line_join::miter, 4, c) == gfx_result::success);
                    }
                    const int o = width / 2;
                    for (int y = 0; y < H; ++y) {
                        for (int x = 0; x < W; ++x) {
                            const bool outer = x >= r.x1 - o && x <= r.x2 + o && y >= r.y1 - o && y <= r.y2 + o;
                            const bool hole = width != 0 && x > r.x1 + o && x < r.x2 - o && y > r.y1 + o && y < r.y2 - o;
                            const bool in = outer && !hole && x >= c.x1 && x <= c.x2 && y >= c.y1 && y <= c.y2;
                            bad += at(a, x, y) != (in ? 255 : 0);
                            bad += at(b, x, y) != (in ? 255 : 0);
                        }
                    }
                }
            }
        }
    }
    CHECK_EQ(bad, 0);
}

// A window onto a small round shape: only the corner that shows is worked out, and it has
// to be the whole shape's, wherever the window's edges fall
template <typename P>
static int windows_onto_shapes(int count) {
    const size16 size(70, 50);
    static uint8_t m1[70 * 50 * 4], m2[70 * 50 * 4];
    bitmap<P> whole(size, m1), tiled(size, m2);
    uint32_t seed = 7;
    const auto pick = [&](int from, int to) {
        seed = seed * 1103515245u + 12345u;
        return from + int((seed >> 16) % uint32_t(to - from + 1));
    };
    int bad = 0;
    for (int i = 0; i < count; ++i) {
        memset(m1, 0x55, sizeof(m1));
        memset(m2, 0x55, sizeof(m2));
        const int x = pick(-10, 30), y = pick(-10, 25), w = pick(0, 60), h = pick(0, 45), r = pick(1, 24), what = pick(0, 7);
        const srect16 box(int16_t(x), int16_t(y), int16_t(x + w), int16_t(y + h));
        const rgba_pixel<32> color(230, 90, 20, uint8_t(pick(0, 1) != 0 ? 255 : 140));
        const gradient_stop<rgba_pixel<32>> stops[] = {{0, rgba_pixel<32>(255, 0, 0, 255)}, {1, rgba_pixel<32>(0, 0, 255, 120)}};
        const linear_gradient upright(spoint16(0, int16_t(y)), spoint16(0, int16_t(y + h + 1)), stops);
        const auto shape = [&](bitmap<P>& to, const srect16& clip) {
            switch (what) {
                case 0: case 1: return draw::filled_rounded_rectangle(to, box, color, int16_t(r), draw_cache_none, clip);
                case 2: return draw::filled_ellipse(to, box, color, draw_cache_none, clip);
                case 3: return draw::rounded_rectangle(to, box, color, int16_t(r), 1 + r % 5, draw_cache_none, clip);
                case 4: return draw::ellipse(to, box, color, 1 + r % 5, draw_cache_none, clip);
                case 5: return draw::filled_ellipse(to, box, upright, draw_cache_none, clip);
                default: return draw::filled_rounded_rectangle(to, box, upright, int16_t(r), draw_cache_none, clip);
            }
        };
        if (shape(whole, srect16(0, 0, 69, 49)) != gfx_result::success) ++bad;
        const int tw = pick(1, 40), th = pick(1, 30);
        for (int ty = 0; ty < 50; ty += th) {
            for (int tx = 0; tx < 70; tx += tw) {
                const srect16 tile(int16_t(tx), int16_t(ty), int16_t(tx + tw > 70 ? 69 : tx + tw - 1), int16_t(ty + th > 50 ? 49 : ty + th - 1));
                if (shape(tiled, tile) != gfx_result::success) ++bad;
            }
        }
        if (!test::near_pixels(whole, tiled)) ++bad;
    }
    return bad;
}
TEST(shapes_windows_match_the_whole) {
    CHECK_EQ(windows_onto_shapes<rgb_pixel<16>>(1500), 0);
    CHECK_EQ(windows_onto_shapes<gsc_pixel<8>>(1500), 0);
    // (not straight into memory)
    CHECK_EQ(windows_onto_shapes<gsc_pixel<4>>(500), 0);
}
