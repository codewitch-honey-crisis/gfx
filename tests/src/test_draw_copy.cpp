// phase 3a: draw::copy
#include <gfx.hpp>
#include <string.h>

#include "test_harness.hpp"
#include "test_clip.hpp"

using namespace gfx;

namespace {
struct rng {
    uint32_t s;
    int next(int lo, int hi) {
        s = s * 1664525u + 1013904223u;
        return lo + int((s >> 8) % uint32_t(hi - lo + 1));
    }
};
// fills a bitmap with a deterministic pattern of colors from rgba
template <typename Bmp>
void pattern(Bmp& b, uint32_t seed, bool with_alpha = false) {
    rng r{seed};
    using P = typename Bmp::pixel_type;
    for (uint16_t y = 0; y < b.dimensions().height; ++y) {
        for (uint16_t x = 0; x < b.dimensions().width; ++x) {
            // runs of one color (to exercise the conversion cache), then changes
            const int k = (x / 3 + y) % 5;
            const rgba_pixel<32> c(uint8_t(k * 50 + r.next(0, 3)), uint8_t(200 - k * 40), uint8_t((x * 7 + y * 3) & 255),
                                   uint8_t(with_alpha ? (k == 0 ? 0 : k == 4 ? 255 : r.next(1, 254)) : 255));
            P px;
            convert_palette_from(b, c, &px);
            b.point(point16(x, y), px);
        }
    }
}
// the reference: the same copy pixel by pixel, the slow and obvious way
template <typename Dst, typename Src>
void reference_copy(Dst& d, spoint16 loc, const Src& s, const rect16& sr0, const srect16* clip, copy_mode mode) {
    const rect16 sr = sr0.normalize();
    for (int y = sr.y1; y <= sr.y2; ++y) {
        for (int x = sr.x1; x <= sr.x2; ++x) {
            if (x >= s.dimensions().width || y >= s.dimensions().height) continue;
            const int dx = loc.x + (x - sr.x1), dy = loc.y + (y - sr.y1);
            if (dx < 0 || dy < 0 || dx >= d.dimensions().width || dy >= d.dimensions().height) continue;
            if (clip) {
                const srect16 c = clip->normalize();
                if (dx < c.x1 || dx > c.x2 || dy < c.y1 || dy > c.y2) continue;
            }
            typename Src::pixel_type sp;
            s.point(point16(uint16_t(x), uint16_t(y)), &sp);
            typename Dst::pixel_type out, bg;
            d.point(point16(uint16_t(dx), uint16_t(dy)), &bg);
            if (Src::pixel_type::has_alpha && mode == copy_mode::blend) {
                if (sp.opacity8() == 0) continue;
                convert_palette(d, s, sp, &out, &bg);
            } else if constexpr (Src::pixel_type::has_alpha && !Dst::pixel_type::has_alpha) {
                convert_palette(d, s, sp.opacity8(255), &out);
            } else {
                convert_palette(d, s, sp, &out);
            }
            d.point(point16(uint16_t(dx), uint16_t(dy)), out);
        }
    }
}
// compares two bitmaps pixel by pixel through rgba8888, within tol per channel
template <typename B>
bool close(const B& a, const B& b, int tol) {
    for (uint16_t y = 0; y < a.dimensions().height; ++y) {
        for (uint16_t x = 0; x < a.dimensions().width; ++x) {
            rgba_pixel<32> ca, cb;
            convert_palette_to(a, a.point(point16(x, y)), &ca);
            convert_palette_to(b, b.point(point16(x, y)), &cb);
            const uint32_t va = ca.logical_value(), vb = cb.logical_value();
            for (int c = 0; c < 4; ++c) {
                const int d = int((va >> (c * 8)) & 255) - int((vb >> (c * 8)) & 255);
                if (d > tol || d < -tol) {
                    printf("    copy mismatch at %d,%d: %08X vs %08X\n", x, y, unsigned(va), unsigned(vb));
                    return false;
                }
            }
        }
    }
    return true;
}
// random copies of one source type to one destination type, against the reference
template <typename DP, typename SP, typename DPal = palette_none<DP>, typename SPal = palette_none<SP>>
bool copies_match(int tol, const DPal* dpal = nullptr, const SPal* spal = nullptr, copy_mode mode = copy_mode::blend, uint32_t seed = 1) {
    static_bitmap<SP, 23, 17, SPal> src(spal);
    static_bitmap<DP, 31, 21, DPal> got(dpal), want(dpal);
    rng r{seed};
    for (int n = 0; n < 40; ++n) {
        pattern(src, uint32_t(n + 7), SP::has_alpha);
        pattern(got, uint32_t(n + 99));
        memcpy(want.buffer().data, got.buffer().data, got.buffer().length);
        const rect16 sr(uint16_t(r.next(0, 30)), uint16_t(r.next(0, 20)), uint16_t(r.next(0, 30)), uint16_t(r.next(0, 20)));
        const spoint16 loc(int16_t(r.next(-12, 28)), int16_t(r.next(-10, 18)));
        srect16 clip(int16_t(r.next(-3, 15)), int16_t(r.next(-3, 10)), int16_t(r.next(10, 34)), int16_t(r.next(8, 24)));
        const srect16* cp = (n % 3 == 0) ? &clip : nullptr;
        if (test::with_clip(cp, [&](const auto& k) { return draw::copy(got, loc, src, sr, mode, k); }) != gfx_result::success) return false;
        reference_copy(want, loc, src, sr, cp, mode);
        if (!close(got, want, tol)) {
            printf("    n=%d src (%d,%d)-(%d,%d) at %d,%d\n", n, sr.x1, sr.y1, sr.x2, sr.y2, loc.x, loc.y);
            return false;
        }
    }
    return true;
}
}  // namespace

TEST(copy_same_type) {
    // raw: exact
    CHECK(copies_match<rgb_pixel<16>, rgb_pixel<16>>(0));
    CHECK(copies_match<rgb_pixel<24>, rgb_pixel<24>>(0));
    CHECK(copies_match<gsc_pixel<1>, gsc_pixel<1>>(0));
    CHECK(copies_match<gsc_pixel<4>, gsc_pixel<4>>(0));
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    CHECK((copies_match<pal_t::pixel_type, pal_t::pixel_type, pal_t, pal_t>(0, &pal, &pal)));
    // rgba8888 onto itself: blend, and replace (exact)
    CHECK(copies_match<rgba_pixel<32>, rgba_pixel<32>>(2));
    CHECK((copies_match<rgba_pixel<32>, rgba_pixel<32>, palette_none<rgba_pixel<32>>, palette_none<rgba_pixel<32>>>(0, nullptr, nullptr, copy_mode::replace)));
}

TEST(copy_conversions) {
    // conversion goes through the same convert(); one 565 step of slack where
    // the fast blend quantizes alpha
    CHECK(copies_match<rgb_pixel<16>, rgb_pixel<24>>(0));
    CHECK(copies_match<rgb_pixel<24>, rgb_pixel<16>>(0));
    CHECK(copies_match<gsc_pixel<8>, rgb_pixel<24>>(0));
    CHECK(copies_match<gsc_pixel<1>, rgb_pixel<16>>(0));
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    CHECK((copies_match<pal_t::pixel_type, rgb_pixel<16>, pal_t>(0, &pal)));
    CHECK((copies_match<rgb_pixel<16>, pal_t::pixel_type, palette_none<rgb_pixel<16>>, pal_t>(0, nullptr, &pal)));
}

TEST(copy_alpha) {
    // blend: per pixel, through the fast paths (565: within a 565 step)
    CHECK(copies_match<rgb_pixel<16>, rgba_pixel<32>>(12));
    CHECK(copies_match<rgb_pixel<24>, rgba_pixel<32>>(2));
    CHECK(copies_match<gsc_pixel<8>, rgba_pixel<32>>(2));
    CHECK(copies_match<gsc_pixel<4>, rgba_pixel<32>>(18));  // generic path
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    CHECK((copies_match<pal_t::pixel_type, rgba_pixel<32>, pal_t>(255, &pal)));  // indexed: runs, values checked below
    // replace: alpha dropped onto rgb (written opaque), exact
    CHECK((copies_match<rgb_pixel<24>, rgba_pixel<32>, palette_none<rgb_pixel<24>>, palette_none<rgba_pixel<32>>>(0, nullptr, nullptr, copy_mode::replace)));
    CHECK((copies_match<rgb_pixel<16>, rgba_pixel<32>, palette_none<rgb_pixel<16>>, palette_none<rgba_pixel<32>>>(0, nullptr, nullptr, copy_mode::replace)));
    // a destination that can't be read gets the source opaque
    struct write_only {
        using pixel_type = rgb_pixel<24>;
        using palette_type = palette_none<pixel_type>;
        pixel_type px[4];
        size16 dimensions() const { return size16(2, 2); }
        rect16 bounds() const { return rect16(0, 0, 1, 1); }
        const palette_type* palette() const { return nullptr; }
        gfx_result point(point16 p, pixel_type v) {
            px[p.y * 2 + p.x] = v;
            return gfx_result::success;
        }
    } wo{};
    static_bitmap<rgba_pixel<32>, 2, 2> half;
    half.fill(rgba_pixel<32>(200, 100, 50, 128));
    CHECK(draw::copy(wo, spoint16(0, 0), half) == gfx_result::success);
    CHECK(wo.px[3] == rgb_pixel<24>(200, 100, 50));
    // indexed blend: transparent pixels leave the destination, opaque ones map exactly
    static_bitmap<pal_t::pixel_type, 4, 1, pal_t> e(&pal);
    e.fill(pal_t::pixel_type(uint8_t(1)));
    static_bitmap<rgba_pixel<32>, 4, 1> s4;
    s4.point(point16(0, 0), rgba_pixel<32>(255, 0, 0, 0));
    s4.point(point16(1, 0), rgba_pixel<32>(255, 85, 85, 255));  // EGA light red
    s4.point(point16(2, 0), rgba_pixel<32>(255, 0, 0, 0));
    s4.point(point16(3, 0), rgba_pixel<32>(255, 85, 85, 255));
    CHECK(draw::copy(e, spoint16(0, 0), s4) == gfx_result::success);
    CHECK(e.point(point16(0, 0)) == pal_t::pixel_type(uint8_t(1)) && e.point(point16(2, 0)) == pal_t::pixel_type(uint8_t(1)));
    CHECK(e.point(point16(1, 0)) == e.point(point16(3, 0)) && !(e.point(point16(1, 0)) == pal_t::pixel_type(uint8_t(1))));
}

TEST(copy_overlap) {
    // within one bitmap, in every direction, rows and columns overlapping
    const int moves[][2] = {{3, 2}, {-3, -2}, {4, -1}, {-4, 1}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (const auto& mv : moves) {
        static_bitmap<rgb_pixel<16>, 30, 20> b, want;
        pattern(b, 5);
        // the expected result: copy from an untouched snapshot
        static_bitmap<rgb_pixel<16>, 30, 20> snap;
        memcpy(snap.buffer().data, b.buffer().data, b.buffer().length);
        memcpy(want.buffer().data, b.buffer().data, b.buffer().length);
        const rect16 sr(5, 4, 22, 14);
        const spoint16 loc(int16_t(5 + mv[0]), int16_t(4 + mv[1]));
        reference_copy(want, loc, snap, sr, nullptr, copy_mode::blend);
        CHECK(draw::copy(b, loc, b, sr) == gfx_result::success);
        CHECK(close(b, want, 0));
        // the same through two surfaces over one bitmap (memory overlap)
        pattern(b, 5);
        surface<decltype(b)> from(b, srect16(0, 0, 29, 19)), to(b, srect16(int16_t(mv[0] > 0 ? mv[0] : 0), int16_t(mv[1] > 0 ? mv[1] : 0), 29, 19));
        const spoint16 loc2(int16_t(5 + mv[0] - (mv[0] > 0 ? mv[0] : 0)), int16_t(4 + mv[1] - (mv[1] > 0 ? mv[1] : 0)));
        CHECK(draw::copy(to, loc2, from, sr) == gfx_result::success);
        CHECK(close(b, want, 0));
    }
    // overlap with conversion isn't possible (one bitmap has one type), but a
    // blending copy within an rgba bitmap is
    static_bitmap<rgba_pixel<32>, 20, 10> a, want;
    pattern(a, 3, true);
    static_bitmap<rgba_pixel<32>, 20, 10> snap;
    memcpy(snap.buffer().data, a.buffer().data, a.buffer().length);
    memcpy(want.buffer().data, a.buffer().data, a.buffer().length);
    reference_copy(want, spoint16(4, 2), snap, rect16(1, 1, 14, 7), nullptr, copy_mode::blend);
    CHECK(draw::copy(a, spoint16(4, 2), a, rect16(1, 1, 14, 7)) == gfx_result::success);
    CHECK(close(a, want, 2));
}

TEST(copy_clipping) {
    static_bitmap<rgb_pixel<16>, 16, 16> s;
    pattern(s, 11);
    static_bitmap<rgb_pixel<16>, 20, 20> d;
    d.fill(rgb_pixel<16>(0, 0, 0));
    // wholly outside: nothing, success
    CHECK(draw::copy(d, spoint16(-30000, 5), s) == gfx_result::success);
    CHECK(draw::copy(d, spoint16(30000, 5), s) == gfx_result::success);
    CHECK(draw::copy(d, spoint16(0, 0), s, rect16(100, 100, 120, 120)) == gfx_result::success);
    bool untouched = true;
    for (uint16_t y = 0; y < 20; ++y)
        for (uint16_t x = 0; x < 20; ++x) untouched &= d.point(point16(x, y)) == rgb_pixel<16>(0, 0, 0);
    CHECK(untouched);
    // hanging off the top left: the source's lower right lands at the origin
    CHECK(draw::copy(d, spoint16(-10, -12), s) == gfx_result::success);
    CHECK(d.point(point16(0, 0)) == s.point(point16(10, 12)) && d.point(point16(5, 3)) == s.point(point16(15, 15)));
    CHECK(d.point(point16(6, 0)) == rgb_pixel<16>(0, 0, 0) && d.point(point16(0, 4)) == rgb_pixel<16>(0, 0, 0));
}

namespace {
// a destination with a copy_from() hook, like a display driver with DMA: it
// records each call and can decline (not_supported) or do the copy itself
struct dma_target {
    using pixel_type = rgb_pixel<16>;
    using palette_type = palette_none<pixel_type>;
    static_bitmap<pixel_type, 24, 16> fb;
    int calls = 0;
    bool decline = false;
    rect16 last_src;
    point16 last_loc;
    size16 dimensions() const { return fb.dimensions(); }
    rect16 bounds() const { return fb.bounds(); }
    const palette_type* palette() const { return nullptr; }
    gfx_result point(point16 p, pixel_type px) { return fb.point(p, px); }
    gfx_result point(point16 p, pixel_type* px) const { return fb.point(p, px); }
    template <typename S>
    gfx_result copy_from(const rect16& src_rect, const S& source, point16 location) {
        ++calls;
        last_src = src_rect;
        last_loc = location;
        if (decline) return gfx_result::not_supported;
        // "DMA": convert and write, as the hook's contract says
        for (uint16_t y = 0; y < src_rect.height(); ++y) {
            for (uint16_t x = 0; x < src_rect.width(); ++x) {
                typename S::pixel_type sp;
                source.point(point16(uint16_t(src_rect.x1 + x), uint16_t(src_rect.y1 + y)), &sp);
                fb.point(point16(uint16_t(location.x + x), uint16_t(location.y + y)), convert<pixel_type>(sp));
            }
        }
        return gfx_result::success;
    }
};
static_assert(has_copy_from_v<dma_target, bitmap<rgb_pixel<24>>>);
}  // namespace

TEST(copy_from_hook) {
    static_bitmap<rgb_pixel<24>, 10, 8> s;
    pattern(s, 21);
    static dma_target t;
    t.fb.fill(rgb_pixel<16>(0, 0, 0));
    // the hook gets the copy, already cropped: source and landing spot
    CHECK(draw::copy(t, spoint16(-3, 12), s) == gfx_result::success);
    CHECK_EQ(t.calls, 1);
    CHECK(t.last_src.x1 == 3 && t.last_src.y1 == 0 && t.last_src.width() == 7 && t.last_src.height() == 4);
    CHECK(t.last_loc.x == 0 && t.last_loc.y == 12);
    CHECK(t.fb.point(point16(0, 12)) == convert<rgb_pixel<16>>(s.point(point16(3, 0))));
    // declining hands the copy back to draw::copy, with the same result
    static dma_target u;
    u.fb.fill(rgb_pixel<16>(0, 0, 0));
    u.decline = true;
    CHECK(draw::copy(u, spoint16(-3, 12), s) == gfx_result::success);
    CHECK_EQ(u.calls, 1);
    bool same = true;
    for (uint16_t y = 0; y < 16; ++y)
        for (uint16_t x = 0; x < 24; ++x) same &= u.fb.point(point16(x, y)) == t.fb.point(point16(x, y));
    CHECK(same);
    // a copy that blends doesn't go to the hook
    static_bitmap<rgba_pixel<32>, 4, 4> a;
    a.fill(rgba_pixel<32>(255, 0, 0, 128));
    t.calls = 0;
    CHECK(draw::copy(t, spoint16(0, 0), a) == gfx_result::success);
    CHECK_EQ(t.calls, 0);
    // replace mode does (nothing to blend)
    CHECK(draw::copy(t, spoint16(0, 0), a, copy_mode::replace) == gfx_result::success);
    CHECK_EQ(t.calls, 1);
    // a surface over the target passes the hook through, cropped to the target
    surface<dma_target> sv(t, srect16(-4, 10, 15, 25));
    static_assert(has_copy_from_v<surface<dma_target>, bitmap<rgb_pixel<24>>>);
    t.calls = 0;
    CHECK(draw::copy(sv, spoint16(0, 0), s) == gfx_result::success);
    CHECK_EQ(t.calls, 1);
    CHECK(t.last_loc.x == 0 && t.last_loc.y == 10 && t.last_src.x1 == 4 && t.last_src.width() == 6 && t.last_src.height() == 6);
}

TEST(copy_sub_byte) {
    // 1-bit, unaligned rows and offsets, bit-level row copies
    for (int n = 0; n < 2; ++n) {
        static_bitmap<gsc_pixel<1>, 37, 11> src;
        static_bitmap<gsc_pixel<1>, 29, 13> got, want;
        pattern(src, uint32_t(41 + n));
        pattern(got, 7);
        memcpy(want.buffer().data, got.buffer().data, got.buffer().length);
        CHECK(draw::copy(got, spoint16(int16_t(3 + n), 2), src, rect16(5, 1, 30, 9)) == gfx_result::success);
        reference_copy(want, spoint16(int16_t(3 + n), 2), src, rect16(5, 1, 30, 9), nullptr, copy_mode::blend);
        CHECK(close(got, want, 0));
    }
    // overlapping within one 1-bit bitmap, every direction: pixel by pixel, the safe way round
    const int moves[][2] = {{3, 1}, {-3, -1}, {5, 0}, {-5, 0}, {0, 2}, {0, -2}};
    for (const auto& mv : moves) {
        static_bitmap<gsc_pixel<1>, 40, 12> b, snap, want;
        pattern(b, 13);
        memcpy(snap.buffer().data, b.buffer().data, b.buffer().length);
        memcpy(want.buffer().data, b.buffer().data, b.buffer().length);
        const rect16 sr(6, 3, 30, 8);
        const spoint16 loc(int16_t(6 + mv[0]), int16_t(3 + mv[1]));
        reference_copy(want, loc, snap, sr, nullptr, copy_mode::blend);
        CHECK(draw::copy(b, loc, b, sr) == gfx_result::success);
        CHECK(close(b, want, 0));
    }
}

TEST(copy_surface_off_target) {
    // a destination surface hanging off its bitmap's top left: only the part
    // on the bitmap is written, landing where it would have
    static_bitmap<rgb_pixel<16>, 20, 20> b;
    b.fill(rgb_pixel<16>(0, 0, 0));
    surface<decltype(b)> sv(b, srect16(-5, -4, 14, 15));
    CHECK(sv.visible_bounds() == rect16(5, 4, 19, 19));
    static_bitmap<rgb_pixel<16>, 10, 10> s;
    pattern(s, 77);
    CHECK(draw::copy(sv, spoint16(2, 1), s) == gfx_result::success);
    // surface (5,4) is bitmap (0,0) and holds source (3,3)
    CHECK(b.point(point16(0, 0)) == s.point(point16(3, 3)));
    CHECK(b.point(point16(6, 6)) == s.point(point16(9, 9)));
    CHECK(b.point(point16(7, 7)) == rgb_pixel<16>(0, 0, 0));
    // one wholly off the target: nothing, success
    surface<decltype(b)> gone(b, srect16(-30, -30, -21, -21));
    CHECK(draw::copy(gone, spoint16(0, 0), s) == gfx_result::success);
    CHECK(draw::copy(b, spoint16(0, 0), gone) == gfx_result::success);
}

TEST(copy_opacity) {
    using G = gsc_pixel<8>;
    static_bitmap<G, 16, 8> src, dst, ref;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 16; ++x) (void)src.point(point16(uint16_t(x), uint16_t(y)), G(uint8_t(x * 16 + y)));
    }
    auto bg = [](int x, int y) { return uint8_t(255 - x * 9 - y * 7); };
    auto reset = [&](static_bitmap<G, 16, 8>& b) {
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 16; ++x) (void)b.point(point16(uint16_t(x), uint16_t(y)), G(bg(x, y)));
        }
    };
    auto px = [](const static_bitmap<G, 16, 8>& b, int x, int y) {
        G p;
        (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
        return uint32_t(p.value);
    };
    // an opaque source at an opacity: each pixel the gray blend, exactly
    for (int o : {1, 64, 128, 200, 254}) {
        reset(dst);
        CHECK(draw::copy(dst, spoint16(0, 0), src, copy_mode::blend, uint8_t(o)) == gfx_result::success);
        bool ok = true;
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 16; ++x) ok &= px(dst, x, y) == helpers::blend_gray8_px(px(src, x, y), bg(x, y), uint32_t(o));
        }
        if (!ok) printf("    opacity %d: not the gray blend\n", o);
        CHECK(ok);
    }
    // 255 is a plain copy; 0 changes nothing; replace ignores it
    reset(dst);
    reset(ref);
    (void)draw::copy(dst, spoint16(0, 0), src, copy_mode::blend, uint8_t(255));
    (void)draw::copy(ref, spoint16(0, 0), src);
    CHECK(memcmp(dst.cbuffer().cdata, ref.cbuffer().cdata, 16 * 8) == 0);
    reset(dst);
    reset(ref);
    (void)draw::copy(dst, spoint16(0, 0), src, copy_mode::blend, uint8_t(0));
    CHECK(memcmp(dst.cbuffer().cdata, ref.cbuffer().cdata, 16 * 8) == 0);
    reset(dst);
    reset(ref);
    (void)draw::copy(dst, spoint16(0, 0), src, copy_mode::replace, uint8_t(40));
    (void)draw::copy(ref, spoint16(0, 0), src, copy_mode::replace);
    CHECK(memcmp(dst.cbuffer().cdata, ref.cbuffer().cdata, 16 * 8) == 0);
    // a source with alpha: its alpha times the opacity
    static_bitmap<rgba_pixel<32>, 4, 1> sa;
    for (int x = 0; x < 4; ++x) (void)sa.point(point16(uint16_t(x), 0), rgba_pixel<32>(250, 250, 250, uint8_t(60 + x * 60)));
    static_bitmap<G, 4, 1> d4;
    d4.fill(d4.bounds(), G(uint8_t(10)));
    CHECK(draw::copy(d4, spoint16(0, 0), sa, rect16(0, 0, 3, 0), copy_mode::blend, uint8_t(100)) == gfx_result::success);
    bool ok = true;
    for (int x = 0; x < 4; ++x) {
        G p;
        (void)d4.point(point16(uint16_t(x), 0), &p);
        G fg;
        convert(rgba_pixel<32>(250, 250, 250, 255), &fg);
        const uint32_t a = helpers::div255(uint32_t(60 + x * 60) * 100u);
        ok &= p.value == helpers::blend_gray8_px(fg.value, 10, a);
    }
    CHECK(ok);
    // unsigned location, and a clip
    reset(dst);
    reset(ref);
    const srect16 clip(2, 1, 9, 6);
    (void)draw::copy(dst, point16(1, 1), src, rect16(0, 0, 15, 7), copy_mode::blend, uint8_t(90), clip);
    (void)draw::copy(ref, spoint16(1, 1), src, rect16(0, 0, 15, 7), copy_mode::blend, uint8_t(90), clip);
    CHECK(memcmp(dst.cbuffer().cdata, ref.cbuffer().cdata, 16 * 8) == 0);
    CHECK(px(dst, 0, 0) == bg(0, 0) && px(dst, 10, 3) == bg(10, 3) && px(dst, 5, 3) != bg(5, 3));
    // a destination that can't be read: drawn at 128 or more, not below
    struct write_only {
        using pixel_type = G;
        using palette_type = palette_none<pixel_type>;
        pixel_type px[4];
        size16 dimensions() const { return size16(2, 2); }
        rect16 bounds() const { return rect16(0, 0, 1, 1); }
        const palette_type* palette() const { return nullptr; }
        gfx_result point(point16 p, pixel_type v) {
            px[p.y * 2 + p.x] = v;
            return gfx_result::success;
        }
    } wo{};
    static_bitmap<G, 2, 2> s2;
    s2.fill(s2.bounds(), G(uint8_t(77)));
    CHECK(draw::copy(wo, spoint16(0, 0), s2, copy_mode::blend, uint8_t(127)) == gfx_result::success);
    CHECK(wo.px[3].value == 0);
    CHECK(draw::copy(wo, spoint16(0, 0), s2, copy_mode::blend, uint8_t(128)) == gfx_result::success);
    CHECK(wo.px[3].value == 77);
}
