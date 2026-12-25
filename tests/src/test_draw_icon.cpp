// phase 8 (start): icons. Packed 1/2/4/8-bit coverage blends, draw::fast_icon
// (eight quarter-turn rotations, invert, clip) and draw::icon (paints,
// transforms, clip shapes), plus the rotation enum.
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
using rgb24 = rgb_pixel<24>;
using rgba32 = rgba_pixel<32>;
constexpr int W = 96, H = 64;

struct lcg {
    uint32_t s;
    explicit lcg(uint32_t seed) : s(seed) {}
    uint32_t next() {
        s = s * 1664525u + 1013904223u;
        return s >> 8;
    }
};
// a value biased toward clear and solid, so rows have runs of both
uint32_t cov_value(lcg& r, uint32_t max) {
    const uint32_t k = r.next() & 7u;
    if (k < 3) return 0;
    if (k < 6) return max;
    return r.next() % (max + 1);
}
uint8_t expand(uint32_t v, unsigned bits) {
    switch (bits) {
        case 1: return v ? 255 : 0;
        case 2: return uint8_t(v * 85);
        case 4: return uint8_t(v * 17);
        default: return uint8_t(v);
    }
}
// packs values MSB first from bit offset off
void pack(uint8_t* out_coverage, size_t out_len, const uint32_t* v, int n, unsigned bits, unsigned off) {
    memset(out_coverage, 0, out_len);
    for (int i = 0; i < n; ++i) {
        const unsigned bp = off + unsigned(i) * bits;
        out_coverage[bp >> 3] = uint8_t(out_coverage[bp >> 3] | (v[i] << (8u - bits - (bp & 7u))));
    }
}
template <typename B>
void noise(B& b, uint32_t seed) {
    lcg r(seed);
    uint8_t* d = b.buffer().data;
    for (size_t i = 0; i < b.buffer().length; ++i) d[i] = uint8_t(r.next());
}
template <typename B>
bool same_bytes(const B& a, const B& b) {
    return memcmp(a.cbuffer().cdata, b.cbuffer().cdata, a.cbuffer().length) == 0;
}
// every channel within tol steps
template <typename B>
bool close_pixels(const B& a, const B& b, int tol) {
    using P = typename B::pixel_type;
    for (int y = 0; y < int(a.dimensions().height); ++y) {
        for (int x = 0; x < int(a.dimensions().width); ++x) {
            P p, q;
            (void)a.point(point16(uint16_t(x), uint16_t(y)), &p);
            (void)b.point(point16(uint16_t(x), uint16_t(y)), &q);
            const auto c = convert<rgba32>(p), d = convert<rgba32>(q);
            for (int k = 0; k < 4; ++k) {
                const int e = int((c.logical_value() >> (k * 8)) & 0xFF) - int((d.logical_value() >> (k * 8)) & 0xFF);
                if (e > tol * 8 || -e > tol * 8) return false;
            }
        }
    }
    return true;
}

// blend_row_cov<Bits> against blend_row over the same coverage expanded to
// 8 bits, on one destination type
template <unsigned Bits, typename B>
int check_cov_blend(uint32_t seed, int tol) {
    int bad = 0;
    using P = typename B::pixel_type;
    constexpr uint32_t mx = (1u << Bits) - 1u;
    lcg r(seed);
    for (int trial = 0; trial < 40; ++trial) {
        B a, b;
        noise(a, seed + uint32_t(trial));
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        const int n = 1 + int(r.next() % (W - 1));
        const int x = int(r.next() % uint32_t(W - n + 1));
        const int y = int(r.next() % H);
        const unsigned off = Bits == 8 ? 0u : unsigned(r.next() & 7u) & ~(Bits - 1u);  // pixels start on multiples of their width
        const bool inv = (r.next() & 1u) != 0;
        const uint8_t alpha = (trial & 1) ? uint8_t(255) : uint8_t(1 + r.next() % 254);
        uint32_t v[W];
        uint8_t c8[W];
        for (int i = 0; i < n; ++i) {
            v[i] = cov_value(r, mx);
            c8[i] = expand(inv ? mx - v[i] : v[i], Bits);
        }
        uint8_t packed[W + 2];
        pack(packed, sizeof(packed), v, n, Bits, off);
        P px;
        (void)convert_palette_from(a, rgb24(uint8_t(r.next()), uint8_t(r.next()), uint8_t(r.next())), &px);
        if (helpers::blend_row_cov<Bits>(a, x, y, n, px, packed, off, inv, alpha) != gfx_result::success) ++bad;
        if (helpers::blend_row(b, x, y, n, px, c8, alpha) != gfx_result::success) ++bad;
        if (tol == 0 ? !same_bytes(a, b) : !close_pixels(a, b, tol)) ++bad;
    }
    return bad;
}

// where source pixel (x, y) of a w by h icon lands after rot, by turning it
// forward (independent of the draw's inverse mapping)
void forward(rotation rot, int w, int h, int x, int y, int* u, int* v) {
    if (uint8_t(rot) & 4u) x = w - 1 - x;
    for (int k = 0; k < int(uint8_t(rot) & 3u); ++k) {
        const int nx = h - 1 - y, ny = x;
        x = nx;
        y = ny;
        const int t = w;
        w = h;
        h = t;
    }
    *u = x;
    *v = y;
}
// an asymmetric test icon ("F"-like with a gradient tail) in alpha_pixel<Bits>
template <unsigned Bits>
struct icon_src {
    static constexpr int w = 13, h = 9;
    static_bitmap<alpha_pixel<Bits>, w, h> bmp;
    uint8_t a8[w * h];
    explicit icon_src(uint32_t seed) {
        lcg r(seed);
        constexpr uint32_t mx = (1u << Bits) - 1u;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                uint32_t v = cov_value(r, mx);
                if (x == 0 || y == 0) v = mx;  // the "F"'s stem and bar: turns show
                if (x == w - 1 && y == h - 1) v = 0;
                (void)bmp.point(point16(uint16_t(x), uint16_t(y)), alpha_pixel<Bits>(typename alpha_pixel<Bits>::int_type(v)));
                a8[y * w + x] = expand(v, Bits);
            }
        }
    }
};
// the expected fast_icon: each source pixel blended alone with blend_row
template <typename B, typename Src>
void reference_icon(B& dst, spoint16 loc, const Src& s, rgb24 color, uint8_t alpha, rotation rot, bool invert, const srect16& clip) {
    typename B::pixel_type px;
    (void)convert_palette_from(dst, color, &px);
    for (int y = 0; y < Src::h; ++y) {
        for (int x = 0; x < Src::w; ++x) {
            int u, v;
            forward(rot, Src::w, Src::h, x, y, &u, &v);
            const int dx = loc.x + u, dy = loc.y + v;
            if (dx < 0 || dy < 0 || dx >= int(dst.dimensions().width) || dy >= int(dst.dimensions().height)) continue;
            if (dx < clip.x1 || dx > clip.x2 || dy < clip.y1 || dy > clip.y2) continue;
            uint8_t c = s.a8[y * Src::w + x];
            if (invert) c = uint8_t(255 - c);
            (void)helpers::blend_row(dst, dx, dy, 1, px, &c, alpha);
        }
    }
}
template <unsigned Bits, typename B>
int check_fast_icon_rotations(uint32_t seed, int tol) {
    int bad = 0;
    const icon_src<Bits> s(seed);
    const rgb24 colors[2] = {rgb24(uint8_t(250), uint8_t(40), uint8_t(90)), rgb24(uint8_t(10), uint8_t(200), uint8_t(120))};
    for (int ri = 0; ri < 8; ++ri) {
        const rotation rot = rotation(ri);
        for (int k = 0; k < 4; ++k) {
            const bool inv = (k & 1) != 0;
            const uint8_t alpha = (k & 2) ? uint8_t(160) : uint8_t(255);
            const spoint16 loc = k == 3 ? spoint16(-4, -3) : spoint16(int16_t(5 + ri * 9), int16_t(3 + k * 13));
            const srect16 clip = k == 2 ? srect16(int16_t(loc.x + 3), int16_t(loc.y + 2), int16_t(loc.x + 9), int16_t(loc.y + 7)) : srect16(0, 0, W - 1, H - 1);
            B a, b;
            noise(a, seed * 7 + uint32_t(ri * 4 + k));
            memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
            const rgba32 col = convert<rgba32>(colors[k & 1]).opacity8(alpha);
            if (draw::fast_icon(a, loc, s.bmp, col, rot, inv, clip) != gfx_result::success) ++bad;
            reference_icon(b, loc, s, colors[k & 1], alpha, rot, inv, clip);
            if (tol == 0 ? !same_bytes(a, b) : !close_pixels(a, b, tol)) {
                ++bad;
                printf("    fast_icon<%u> rotation %d case %d differs\n", Bits, ri, k);
            }
        }
    }
    return bad;
}
// a destination with only point() writes: no reading, no span
struct write_only {
    using pixel_type = gray;
    using palette_type = palette_none<gray>;
    uint8_t v[W * H];
    write_only() { memset(v, 7, sizeof(v)); }
    size16 dimensions() const { return size16(W, H); }
    rect16 bounds() const { return rect16(point16(0, 0), dimensions()); }
    gfx_result point(point16 p, pixel_type px) {
        if (p.x >= W || p.y >= H) return gfx_result::invalid_argument;
        v[p.y * W + p.x] = uint8_t(px.channel<0>());
        return gfx_result::success;
    }
};
template <typename B>
void save(const char* name, const B& b) {
    (void)test::write_bmp(name, int(b.dimensions().width), int(b.dimensions().height), [&](int x, int y) {
        typename B::pixel_type p;
        (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
        return 0xFF000000u | uint32_t(convert<rgb24>(p).logical_value());
    });
}
}  // namespace

TEST(icon_rotation_enum) {
    CHECK_EQ(uint8_t(rotation::none), 0);
    CHECK_EQ(uint8_t(rotation::mirror_rotate270), 7);
    CHECK(!rotation_swaps_axes(rotation::none));
    CHECK(rotation_swaps_axes(rotation::rotate90));
    CHECK(rotation_swaps_axes(rotation::mirror_rotate270));
    CHECK(!rotation_swaps_axes(rotation::mirror_rotate180));
    CHECK(rotate_size(size16(13, 9), rotation::rotate90) == size16(9, 13));
    CHECK(rotate_size(size16(13, 9), rotation::mirror_rotate180) == size16(13, 9));
    // r90 takes the top left corner to the top right; mirror_r0 to the top right too
    int u, v;
    forward(rotation::rotate90, 13, 9, 0, 0, &u, &v);
    CHECK(u == 8 && v == 0);
    forward(rotation::mirror, 13, 9, 0, 0, &u, &v);
    CHECK(u == 12 && v == 0);
    // the draw's inverse walk agrees with turning forward, for every pixel
    int bad = 0;
    for (int r = 0; r < 8; ++r) {
        const size16 t = rotate_size(size16(13, 9), rotation(r));
        for (int y = 0; y < 9; ++y) {
            for (int x = 0; x < 13; ++x) {
                forward(rotation(r), 13, 9, x, y, &u, &v);
                if (u < 0 || v < 0 || u >= int(t.width) || v >= int(t.height)) ++bad;
                const helpers::icon_walk wk = helpers::icon_locate(rotation(r), 13, 9, u, v);
                if (wk.sx != x || wk.sy != y) ++bad;
                // the step right is the next pixel's source
                if (u + 1 < int(t.width)) {
                    const helpers::icon_walk n = helpers::icon_locate(rotation(r), 13, 9, u + 1, v);
                    if (n.sx != wk.sx + wk.dx || n.sy != wk.sy + wk.dy) ++bad;
                }
            }
        }
    }
    CHECK_EQ(bad, 0);
}

TEST(icon_packed_coverage_blends) {
    using g8 = static_bitmap<gray, W, H>;
    using c565 = static_bitmap<rgb16, W, H>;
    using c565be = static_bitmap<rgb_pixel<16, endian::big>, W, H>;
    using c888 = static_bitmap<rgb24, W, H>;
    using c8888 = static_bitmap<rgba32, W, H>;
    using ega_t = ega_palette<rgb24>;
    CHECK_EQ((check_cov_blend<1, g8>(11, 0)), 0);
    CHECK_EQ((check_cov_blend<2, g8>(12, 0)), 0);
    CHECK_EQ((check_cov_blend<4, g8>(13, 0)), 0);
    CHECK_EQ((check_cov_blend<8, g8>(14, 0)), 0);
    CHECK_EQ((check_cov_blend<1, c888>(21, 0)), 0);
    CHECK_EQ((check_cov_blend<4, c888>(22, 0)), 0);
    CHECK_EQ((check_cov_blend<8, c888>(23, 0)), 0);
    CHECK_EQ((check_cov_blend<1, c8888>(31, 0)), 0);
    CHECK_EQ((check_cov_blend<4, c8888>(32, 0)), 0);
    CHECK_EQ((check_cov_blend<8, c8888>(33, 0)), 0);
    // 565 caches on 5-bit alpha steps: a chunk may start a fresh cache
    CHECK_EQ((check_cov_blend<1, c565>(41, 0)), 0);
    CHECK_EQ((check_cov_blend<4, c565>(42, 1)), 0);
    CHECK_EQ((check_cov_blend<8, c565>(43, 1)), 0);
    CHECK_EQ((check_cov_blend<4, c565be>(44, 1)), 0);
    // indexed (through rgba and the palette) and generic (point()) paths
    {
        ega_t pal;
        int bad = 0;
        lcg r(51);
        for (int t = 0; t < 20; ++t) {
            static_bitmap<ega_t::pixel_type, W, H, ega_t> a(&pal), b(&pal);
            noise(a, 60 + uint32_t(t));
            memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
            uint32_t v[W];
            uint8_t c8[W];
            for (int i = 0; i < W; ++i) {
                v[i] = cov_value(r, 15);
                c8[i] = uint8_t(v[i] * 17);
            }
            uint8_t packed[W];
            pack(packed, sizeof(packed), v, W, 4, 0);
            const auto px = ega_t::pixel_type(typename ega_t::pixel_type::int_type(r.next() & 15));
            if (helpers::blend_row_cov<4>(a, 0, t, W, px, packed, 0, false, 200) != gfx_result::success) ++bad;
            if (helpers::blend_row(b, 0, t, W, px, c8, 200) != gfx_result::success) ++bad;
            if (!same_bytes(a, b)) ++bad;
        }
        CHECK_EQ(bad, 0);
    }
    {
        // 1-bit destination: generic
        using m1 = static_bitmap<gsc_pixel<1>, W, H>;
        CHECK_EQ((check_cov_blend<4, m1>(71, 0)), 0);
    }
    // zero width, zero alpha: nothing
    g8 a, b;
    noise(a, 1);
    memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
    const uint8_t ones[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(helpers::blend_row_cov<1>(a, 0, 0, 0, gray(uint8_t(9)), ones, 0, false, 255) == gfx_result::success);
    CHECK(helpers::blend_row_cov<1>(a, 0, 0, 20, gray(uint8_t(9)), ones, 3, false, 0) == gfx_result::success);
    CHECK(same_bytes(a, b));
    // all set, inverted: nothing; not inverted: a solid run
    CHECK(helpers::blend_row_cov<1>(a, 0, 0, 20, gray(uint8_t(9)), ones, 3, true, 255) == gfx_result::success);
    CHECK(same_bytes(a, b));
    CHECK(helpers::blend_row_cov<1>(a, 2, 1, 20, gray(uint8_t(9)), ones, 5, false, 255) == gfx_result::success);
    int n9 = 0;
    for (int x = 0; x < W; ++x) n9 += a.cbuffer().cdata[W + x] == 9;
    CHECK(n9 >= 20);
    CHECK(a.cbuffer().cdata[W + 2] == 9 && a.cbuffer().cdata[W + 21] == 9);
}

TEST(icon_fast_icon_rotations) {
    using g8 = static_bitmap<gray, W, H>;
    using c888 = static_bitmap<rgb24, W, H>;
    using c565 = static_bitmap<rgb16, W, H>;
    CHECK_EQ((check_fast_icon_rotations<1, g8>(3, 0)), 0);
    CHECK_EQ((check_fast_icon_rotations<2, g8>(4, 0)), 0);
    CHECK_EQ((check_fast_icon_rotations<4, g8>(5, 0)), 0);
    CHECK_EQ((check_fast_icon_rotations<8, g8>(6, 0)), 0);
    CHECK_EQ((check_fast_icon_rotations<4, c888>(7, 0)), 0);
    CHECK_EQ((check_fast_icon_rotations<1, c565>(8, 1)), 0);
    CHECK_EQ((check_fast_icon_rotations<4, c565>(9, 1)), 0);
    // a sheet of the eight rotations, to look at
    using sheet_t = static_bitmap<rgb24, 160, 40>;
    sheet_t sheet;
    (void)sheet.fill(sheet.bounds(), rgb24(uint8_t(255), uint8_t(255), uint8_t(255)));
    const icon_src<4> s(5);
    for (int r = 0; r < 8; ++r) {
        CHECK(draw::fast_icon(sheet, spoint16(int16_t(4 + r * 19), 8), s.bmp, rgb24(uint8_t(20), uint8_t(40), uint8_t(160)), rotation(r)) ==
              gfx_result::success);
    }
    save("icon_rotations.bmp", sheet);
}

TEST(icon_fast_icon_sources_and_targets) {
    using g8 = static_bitmap<gray, W, H>;
    const icon_src<8> s(17);
    // any source with alpha: rgba with junk color channels draws as its alpha
    static_bitmap<rgba32, icon_src<8>::w, icon_src<8>::h> rgba;
    for (int y = 0; y < s.h; ++y) {
        for (int x = 0; x < s.w; ++x) {
            (void)rgba.point(point16(uint16_t(x), uint16_t(y)), rgba32(uint8_t(x * 9), uint8_t(y * 20), uint8_t(77), s.a8[y * s.w + x]));
        }
    }
    for (int r = 0; r < 8; ++r) {
        g8 a, b;
        noise(a, uint32_t(100 + r));
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        CHECK(draw::fast_icon(a, spoint16(10, 10), s.bmp, gray(uint8_t(200)), rotation(r), r == 3) == gfx_result::success);
        CHECK(draw::fast_icon(b, spoint16(10, 10), rgba, gray(uint8_t(200)), rotation(r), r == 3) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
    // invert is the inverted map
    {
        const icon_src<1> one(23);
        static_bitmap<alpha_pixel<1>, icon_src<1>::w, icon_src<1>::h> neg;
        for (int y = 0; y < one.h; ++y)
            for (int x = 0; x < one.w; ++x) (void)neg.point(point16(uint16_t(x), uint16_t(y)), alpha_pixel<1>(one.a8[y * one.w + x] ? 0 : 1));
        g8 a, b;
        noise(a, 5);
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        CHECK(draw::fast_icon(a, spoint16(3, 4), one.bmp, gray(uint8_t(1)), rotation::rotate90, true) == gfx_result::success);
        CHECK(draw::fast_icon(b, spoint16(3, 4), neg, gray(uint8_t(1)), rotation::rotate90) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
    // write-only: at least half covered, opaque; nothing else touched
    {
        write_only wo;
        CHECK(draw::fast_icon(wo, spoint16(2, 2), s.bmp, gray(uint8_t(99)), rotation::rotate270) == gfx_result::success);
        int bad = 0;
        for (int y = 0; y < s.h; ++y) {
            for (int x = 0; x < s.w; ++x) {
                int u, v;
                forward(rotation::rotate270, s.w, s.h, x, y, &u, &v);
                const uint8_t want = s.a8[y * s.w + x] >= 128 ? 99 : 7;
                if (wo.v[(2 + v) * W + 2 + u] != want) ++bad;
            }
        }
        int touched = 0;
        for (int i = 0; i < W * H; ++i) touched += wo.v[i] != 7;
        int want_touched = 0;
        for (int i = 0; i < s.w * s.h; ++i) want_touched += s.a8[i] >= 128;
        CHECK_EQ(bad, 0);
        CHECK_EQ(touched, want_touched);
    }
    // off every edge and fully clipped: nothing, and no error
    {
        g8 a, b;
        noise(a, 9);
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        CHECK(draw::fast_icon(a, spoint16(-100, 5), s.bmp, gray(uint8_t(1))) == gfx_result::success);
        CHECK(draw::fast_icon(a, spoint16(W, 5), s.bmp, gray(uint8_t(1))) == gfx_result::success);
        CHECK(draw::fast_icon(a, spoint16(5, 5), s.bmp, gray(uint8_t(1)), rotation::none, false, srect16(40, 40, 50, 50)) == gfx_result::success);
        CHECK(draw::fast_icon(a, spoint16(5, 5), s.bmp, rgba32(1, 2, 3, 0)) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
}

TEST(icon_draw_icon_identity) {
    using g8 = static_bitmap<gray, W, H>;
    const icon_src<4> s(31);
    // a color with no transform is fast_icon
    for (int k = 0; k < 2; ++k) {
        g8 a, b;
        noise(a, uint32_t(200 + k));
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        CHECK(draw::icon(a, spoint16(7, 9), s.bmp, rgba32(200, 100, 50, 180), k == 1) == gfx_result::success);
        CHECK(draw::fast_icon(b, spoint16(7, 9), s.bmp, rgba32(200, 100, 50, 180), rotation::none, k == 1) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
    // a gradient through an opaque icon is the gradient through its rectangle
    static_bitmap<alpha_pixel<8>, 40, 20> solid;
    (void)solid.fill(solid.bounds(), alpha_pixel<8>(255));
    const gradient_stop<gray> st[] = {{0, gray(uint8_t(0))}, {1, gray(uint8_t(255))}};
    const linear_gradient lg(spoint16(0, 0), spoint16(W, 0), st);
    {
        g8 a, b;
        noise(a, 3);
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        CHECK(draw::icon(a, spoint16(30, 20), solid, lg) == gfx_result::success);
        CHECK(draw::filled_rounded_rectangle(b, srect16(30, 20, 69, 39), lg, 0) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
    // glyph windows: two halves drawn apart are the whole icon (the paint
    // stays put while the icon moves over it)
    {
        g8 a, b;
        noise(a, 4);
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        const int hw = s.w / 2;
        CHECK(draw::icon(a, spoint16(20, 10), s.bmp, lg) == gfx_result::success);
        CHECK(helpers::icon_draw(b, spoint16(20, 10), s.bmp, rect16(0, 0, uint16_t(hw - 1), uint16_t(s.h - 1)), lg, identity_matrix(), resample_mode::nearest,
                                 false, nullptr, no_clip()) == gfx_result::success);
        CHECK(helpers::icon_draw(b, spoint16(int16_t(20 + hw), 10), s.bmp, rect16(uint16_t(hw), 0, uint16_t(s.w - 1), uint16_t(s.h - 1)), lg,
                                 identity_matrix(), resample_mode::nearest, false, nullptr, no_clip()) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
    // a clip rectangle with a paint
    {
        g8 a, b;
        noise(a, 5);
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        const srect16 c(33, 22, 50, 30);
        CHECK(draw::icon(a, spoint16(30, 20), solid, lg, false, c) == gfx_result::success);
        CHECK(draw::filled_rounded_rectangle(b, srect16(30, 20, 69, 39), lg, int16_t(0), c) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
}

TEST(icon_draw_icon_transforms) {
    using g8 = static_bitmap<gray, W, H>;
    const icon_src<4> s(41);
    static_draw_cache<4096> cache_mem;
    draw_cache& cache = cache_mem;
    // a whole-pixel move is the identity draw moved
    {
        g8 a, b;
        noise(a, 6);
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        CHECK(draw::icon(a, spoint16(2, 1), s.bmp, gray(uint8_t(250)), matrix::create_translate(int16_t(10), int16_t(7)), resample_mode::automatic, true,
                         cache) == gfx_result::success);
        CHECK(draw::fast_icon(b, spoint16(12, 8), s.bmp, gray(uint8_t(250)), rotation::none, true) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
    // the paint follows the matrix, like the other draws
    {
        const gradient_stop<gray> st[] = {{0, gray(uint8_t(10))}, {1, gray(uint8_t(240))}};
        const linear_gradient lg(spoint16(0, 0), spoint16(40, 0), st);
        static_bitmap<alpha_pixel<1>, 40, 20> solid;
        (void)solid.fill(solid.bounds(), alpha_pixel<1>(1));
        const matrix m = matrix::create_translate(int16_t(13), int16_t(9));
        g8 a, b;
        noise(a, 7);
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        CHECK(draw::icon(a, spoint16(0, 0), solid, lg, m, resample_mode::automatic, false, cache) == gfx_result::success);
        CHECK(draw::rasterize(b, rounded_rectangle_edges(srect16(0, 0, 39, 19), ssize16(0, 0)), lg, fill_rule::non_zero, m, cache) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
    // a 2x nearest stretch: each icon pixel is a 2x2 block
    {
        g8 a;
        (void)a.fill(a.bounds(), gray(uint8_t(0)));
        const matrix m = matrix::create_scale(fixed16_16(2), fixed16_16(2));
        CHECK(draw::icon(a, spoint16(3, 2), s.bmp, gray(uint8_t(255)), m, resample_mode::nearest, false, cache) == gfx_result::success);
        int bad = 0;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const int sx = x / 2 - 3, sy = y / 2 - 2;
                const uint8_t want = (sx >= 0 && sy >= 0 && sx < s.w && sy < s.h) ? s.a8[sy * s.w + sx] : 0;
                if (a.cbuffer().cdata[y * W + x] != want) ++bad;
            }
        }
        CHECK_EQ(bad, 0);
    }
    // a matrix quarter turn is fast_icon's r90
    {
        g8 a, b;
        noise(a, 8);
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        const matrix m = matrix::create_rotate(90) * matrix::create_translate(int16_t(20 + s.h), int16_t(15));
        CHECK(draw::icon(a, spoint16(0, 0), s.bmp, gray(uint8_t(255)), m, resample_mode::nearest, false, cache) == gfx_result::success);
        CHECK(draw::fast_icon(b, spoint16(20, 15), s.bmp, gray(uint8_t(255)), rotation::rotate90) == gfx_result::success);
        CHECK(close_pixels(a, b, 0));
    }
    // a clip shape: nothing outside it, the icon inside it
    {
        g8 full, a, b;
        noise(full, 9);
        memcpy(a.buffer().data, full.cbuffer().cdata, full.cbuffer().length);
        memcpy(b.buffer().data, full.cbuffer().cdata, full.cbuffer().length);
        static_bitmap<alpha_pixel<8>, 60, 40> solid;
        (void)solid.fill(solid.bounds(), alpha_pixel<8>(255));
        const srect16 eb(10, 5, 69, 44);
        CHECK(draw::icon(a, spoint16(10, 5), solid, gray(uint8_t(255)), false, cache, clip_to(ellipse_edges(eb))) == gfx_result::success);
        CHECK(draw::filled_ellipse(b, eb, gray(uint8_t(255))) == gfx_result::success);
        CHECK(test::near_pixels(a, b));
    }
    // a rotated, scaled icon in a gradient, bilinear: inside its box, drawn
    {
        using c888 = static_bitmap<rgb24, W, H>;
        c888 a;
        (void)a.fill(a.bounds(), rgb24(uint8_t(255), uint8_t(255), uint8_t(255)));
        const gradient_stop<rgb24> st[] = {{0, rgb24(uint8_t(200), uint8_t(0), uint8_t(60))}, {1, rgb24(uint8_t(0), uint8_t(60), uint8_t(200))}};
        const linear_gradient lg(spoint16(0, 0), spoint16(W, H), st);
        const matrix m = matrix::create_scale(fixed16_16(3), fixed16_16(3)) * matrix::create_rotate(30) * matrix::create_translate(int16_t(45), int16_t(4));
        CHECK(draw::icon(a, spoint16(0, 0), s.bmp, lg, m, resample_mode::bilinear, false, cache) == gfx_result::success);
        int drawn = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) drawn += a.point(point16(uint16_t(x), uint16_t(y))) != rgb24(uint8_t(255), uint8_t(255), uint8_t(255));
        CHECK(drawn > 200);
        save("icon_transformed.bmp", a);
    }
}

// an icon in flash: progmem_bitmap has no cbuffer(), so it reads through
// point() (in an emulated build, memcpy_P); it draws the same as in RAM
TEST(icon_progmem_source) {
    using g8 = static_bitmap<gray, W, H>;
    const icon_src<4> s(61);
    const progmem_bitmap<alpha_pixel<4>> pgm(s.bmp.dimensions(), s.bmp.cbuffer().cdata);
    for (int r = 0; r < 8; ++r) {
        g8 a, b;
        noise(a, uint32_t(300 + r));
        memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
        CHECK(draw::fast_icon(a, spoint16(9, 6), s.bmp, gray(uint8_t(222)), rotation(r)) == gfx_result::success);
        CHECK(draw::fast_icon(b, spoint16(9, 6), pgm, gray(uint8_t(222)), rotation(r)) == gfx_result::success);
        CHECK(same_bytes(a, b));
    }
    g8 a, b;
    noise(a, 400);
    memcpy(b.buffer().data, a.cbuffer().cdata, a.cbuffer().length);
    const matrix m = matrix::create_rotate(90) * matrix::create_translate(int16_t(40), int16_t(10));
    CHECK(draw::icon(a, spoint16(0, 0), s.bmp, gray(uint8_t(222)), m, resample_mode::nearest) == gfx_result::success);
    CHECK(draw::icon(b, spoint16(0, 0), pgm, gray(uint8_t(222)), m, resample_mode::nearest) == gfx_result::success);
    CHECK(same_bytes(a, b));
}
