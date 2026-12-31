// session 21: dither() in the anti-aliased draws and draw::copy
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "../data/test_photo.hpp"
#include "../data/test_fonts.hpp"
#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;

namespace {
using rgb24 = rgb_pixel<24>;
using ega = ega_palette<rgb24>;
constexpr int W = 96, H = 80;
const ega g_ega;
// a black, white and red e-paper's
struct epaper final {
    rgb24 colors[4];
    const_palette<indexed_pixel<2>, rgb24> pal;
    epaper() : colors{rgb24(0, 0, 0), rgb24(255, 255, 255), rgb24(200, 30, 30), rgb24(255, 255, 255)}, pal(colors) {}
};
template <typename B>
uint32_t rgb_at(const B& b, int x, int y) {
    typename B::pixel_type p;
    (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
    rgba_pixel<32> c;
    (void)convert_palette_to(b, p, &c);
    return uint32_t(c.logical_value()) >> 8;
}
int part(uint32_t c, int k) { return int((c >> (16 - 8 * k)) & 255u); }
template <typename A, typename B>
bool same(const A& a, const B& b, int w = W, int h = H) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (rgb_at(a, x, y) != rgb_at(b, x, y)) return false;
        }
    }
    return true;
}
template <typename B>
void save(const char* name, const B& b) {
    CHECK(test::write_bmp(name, b.dimensions().width, b.dimensions().height, [&](int x, int y) { return 0xFF000000u | rgb_at(b, x, y); }));
}
uint8_t g_1[W * H * 4], g_2[W * H * 4], g_cache[8192];

// a flat color over a whole number of the pattern's tiles averages to itself,
// a channel at a time (gray: its luminance)
template <typename P>
void flat_means(int slack) {
    bitmap<P> b(size16(64, 64), g_1);
    draw_cache cache(g_cache, sizeof(g_cache));
    const uint32_t colors[] = {0x000000, 0xFFFFFF, 0x808080, 0x0A0A0A, 0xF5F5F5, 0xC87828, 0x1E50C8, 0x40C060};
    for (uint32_t c : colors) {
        const rgb24 color(uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c));
        for (int fs = 0; fs < 2; ++fs) {
            b.fill(b.bounds(), P());
            CHECK((fs ? draw::filled_rectangle(b, srect16(0, 0, 63, 63), dither<dither_mode::floyd_steinberg>(color), cache)
                      : draw::filled_rectangle(b, srect16(0, 0, 63, 63), dither(color))) == gfx_result::success);
            long sum[3] = {0, 0, 0};
            for (int y = 0; y < 64; ++y) {
                for (int x = 0; x < 64; ++x) {
                    for (int k = 0; k < 3; ++k) sum[k] += part(rgb_at(b, x, y), k);
                }
            }
            uint32_t want = c;
            if constexpr (!P::template has_channel_names_v<channel_name::R>) want = uint32_t(convert<gsc_pixel<8>>(color).template channel<0>()) * 0x010101u;
            for (int k = 0; k < 3; ++k) {
                const int mean = int((sum[k] + 2048) / 4096);
                if (math::abs(mean - part(want, k)) > slack) printf("    %06x channel %d: %d (mode %d)\n", unsigned(c), k, mean, fs);
                CHECK(math::abs(mean - part(want, k)) <= slack);
            }
        }
    }
}
}  // namespace

TEST(dither_bayer_matrix) {
    // the recursive definition: M(2n) = [4M, 4M+2; 4M+3, 4M+1]
    bool ok = true;
    for (uint32_t y = 0; y < 16; ++y) {
        for (uint32_t x = 0; x < 16; ++x) {
            uint32_t want = 0;
            for (int bit = 0; bit < 3; ++bit) {
                static const uint32_t quad[2][2] = {{0, 2}, {3, 1}};
                want = want * 4 + quad[(y >> bit) & 1][(x >> bit) & 1];
            }
            ok = ok && helpers::bayer8(x, y) == want;
        }
    }
    CHECK(ok);
}

TEST(dither_flat_colors_average_out) {
    flat_means<gsc_pixel<1>>(2);
    flat_means<gsc_pixel<2>>(2);
    flat_means<gsc_pixel<4>>(2);
    flat_means<rgb_pixel<16>>(2);
    flat_means<pixel<endian::native, channel_traits<channel_name::R, 3>, channel_traits<channel_name::G, 3>, channel_traits<channel_name::B, 2>>>(2);
    // grays from a palette with only black and white to make them of
    epaper e;
    bitmap<indexed_pixel<2>, const_palette<indexed_pixel<2>, rgb24>> b(size16(64, 64), g_1, &e.pal);
    for (int v : {0, 9, 64, 128, 200, 250, 255}) {
        CHECK(draw::filled_rectangle(b, srect16(0, 0, 63, 63), dither(rgb24(uint8_t(v), uint8_t(v), uint8_t(v)))) == gfx_result::success);
        long sum = 0;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) sum += part(rgb_at(b, x, y), 1);
        }
        CHECK(math::abs(int(sum / 4096) - v) <= 8);  // (16 levels of a pair)
    }
    // colors within EGA's range come out as themselves, on average
    bitmap<ega::pixel_type, ega> ec(size16(64, 64), g_1, &g_ega);
    for (uint32_t c : {0x707070u, 0x4060A0u, 0x906040u, 0xA0B0A0u}) {
        CHECK(draw::filled_rectangle(ec, srect16(0, 0, 63, 63), dither(rgb24(uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)))) == gfx_result::success);
        for (int k = 0; k < 3; ++k) {
            long sum = 0;
            for (int y = 0; y < 64; ++y) {
                for (int x = 0; x < 64; ++x) sum += part(rgb_at(ec, x, y), k);
            }
            CHECK(math::abs(int(sum / 4096) - part(c, k)) <= 10);
        }
    }
    // a palette's own colors don't dither
    bitmap<ega::pixel_type, ega> eb(size16(W, H), g_1, &g_ega);
    for (int i = 0; i < 16; ++i) {
        rgb24 c;
        CHECK(g_ega.map(ega::pixel_type(uint8_t(i)), &c) == gfx_result::success);
        CHECK(draw::filled_rectangle(eb, srect16(0, 0, W - 1, H - 1), dither(c)) == gfx_result::success);
        bool ok = true;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) ok = ok && rgb_at(eb, x, y) == (uint32_t(c.channel<0>()) << 16 | uint32_t(c.channel<1>()) << 8 | c.channel<2>());
        }
        CHECK(ok);
    }
}

TEST(dither_redraws_and_paints) {
    bitmap<ega::pixel_type, ega> a(size16(W, H), g_1, &g_ega), b(size16(W, H), g_2, &g_ega);
    const auto reset = [&] {
        a.fill(a.bounds(), ega::white);
        b.fill(b.bounds(), ega::white);
    };
    const gradient_stop<rgb24> stops[] = {{0, rgb24(240, 200, 20)}, {1, rgb24(20, 60, 200)}};
    const linear_gradient ramp(srect16(0, 0, W, H), stops);
    draw_cache cache(g_cache, sizeof(g_cache));
    const srect16 all(3, 2, W - 4, H - 3);
    // bayer: drawn in quarters, it's as if drawn whole
    reset();
    CHECK(draw::filled_ellipse(a, all, dither(ramp)) == gfx_result::success);
    for (int k = 0; k < 4; ++k) {
        const srect16 q(int16_t(k & 1 ? 37 : 0), int16_t(k & 2 ? 29 : 0), int16_t(k & 1 ? W - 1 : 36), int16_t(k & 2 ? H - 1 : 28));
        CHECK(draw::filled_ellipse(b, all, dither(ramp), q) == gfx_result::success);
    }
    CHECK(same(a, b));
    // with a cache (and the gradient's table in it), and as an any_paint
    b.fill(b.bounds(), ega::white);
    CHECK(draw::filled_ellipse(b, all, dither(ramp), cache) == gfx_result::success);
    CHECK(same(a, b));
    b.fill(b.bounds(), ega::white);
    CHECK(draw::filled_ellipse(b, all, dither(any_paint<rgb24>(ramp))) == gfx_result::success);
    CHECK(same(a, b));
    CHECK(cache.front() == nullptr);
    // a texture filling a shape is the picture there, dithered as a copy is
    static uint8_t photo_mem[W * H * 3];
    bitmap<rgb24> photo(size16(W, H), photo_mem);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const uint32_t c = test_photo::photo_rgb(x * 3, y * 3);
            (void)photo.point(point16(uint16_t(x), uint16_t(y)), rgb24(uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)));
        }
    }
    reset();
    CHECK(draw::filled_rectangle(a, srect16(0, 0, W - 1, H - 1), dither(texture(photo))) == gfx_result::success);
    CHECK(draw::copy(b, spoint16(0, 0), dither(photo)) == gfx_result::success);
    CHECK(same(a, b));
    b.fill(b.bounds(), ega::white);
    CHECK(draw::copy(b, spoint16(0, 0), dither(photo), photo.bounds(), copy_mode::blend, matrix::identity, resample_mode::automatic, cache) == gfx_result::success);
    CHECK(same(a, b));
    // moved and clipped: the pattern stays with the destination
    reset();
    CHECK(draw::copy(a, spoint16(5, 7), dither(photo), copy_mode::blend, srect16(20, 20, 70, 60)) == gfx_result::success);
    CHECK(draw::filled_rectangle(b, srect16(20, 20, 70, 60), dither(texture(photo, spoint16(5, 7)))) == gfx_result::success);
    CHECK(same(a, b));
    // enough colors: exactly the paint
    bitmap<rgb24> c(size16(W, H), g_1), d(size16(W, H), g_2);
    c.fill(c.bounds(), rgb24(255, 255, 255));
    d.fill(d.bounds(), rgb24(255, 255, 255));
    CHECK(draw::filled_ellipse(c, all, ramp) == gfx_result::success);
    CHECK(draw::filled_ellipse(d, all, dither<dither_mode::floyd_steinberg>(ramp)) == gfx_result::success);  // (no cache needed)
    CHECK(same(c, d));
}

TEST(dither_floyd_steinberg) {
    // against Floyd-Steinberg done the plain way, over a whole picture of errors
    static uint8_t photo_mem[W * H * 3];
    bitmap<rgb24> photo(size16(W, H), photo_mem);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const uint32_t c = test_photo::photo_rgb(x * 3, y * 3);
            (void)photo.point(point16(uint16_t(x), uint16_t(y)), rgb24(uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)));
        }
    }
    const auto reference = [&](bitmap<ega::pixel_type, ega>& out, auto inside) {
        static int32_t err[H + 1][W + 2][3];
        memset(err, 0, sizeof(err));
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (!inside(x, y)) continue;
                const uint32_t c = rgb_at(photo, x, y);
                int v[3];
                for (int k = 0; k < 3; ++k) {
                    v[k] = part(c, k) + ((err[y][x + 1][k] + 8) >> 4);
                    v[k] = v[k] < 0 ? 0 : v[k] > 255 ? 255 : v[k];
                }
                ega::pixel_type p;
                (void)g_ega.nearest(rgb24(uint8_t(v[0]), uint8_t(v[1]), uint8_t(v[2])), &p);
                (void)out.point(point16(uint16_t(x), uint16_t(y)), p);
                const uint32_t got = rgb_at(out, x, y);
                for (int k = 0; k < 3; ++k) {
                    const int e = v[k] - part(got, k);
                    if (x + 1 < W && inside(x + 1, y)) err[y][x + 2][k] += e * 7;
                    err[y + 1][x][k] += e * 3;
                    err[y + 1][x + 1][k] += e * 5;
                    err[y + 1][x + 2][k] += e;
                }
            }
        }
    };
    bitmap<ega::pixel_type, ega> a(size16(W, H), g_1, &g_ega), b(size16(W, H), g_2, &g_ega);
    draw_cache cache(g_cache, sizeof(g_cache));
    reference(a, [](int, int) { return true; });
    CHECK(draw::copy(b, spoint16(0, 0), dither<dither_mode::floyd_steinberg>(photo), cache) == gfx_result::success);
    CHECK(same(a, b));
    // through a shape with holes and gaps in its rows: what's skipped passes nothing on
    const auto star = [](int x, int y) { return ((x / 7) + (y / 5)) % 3 != 0; };
    a.fill(a.bounds(), ega::white);
    b.fill(b.bounds(), ega::white);
    reference(a, star);
    geometry shape(default_allocator());
    for (int y = 0; y < H; y += 5) {
        for (int x = 0; x < W; x += 7) {
            if (star(x, y)) CHECK(shape.rectangle(x, y, x + 7 < W ? 7 : W - x, 5) == gfx_result::success);
        }
    }
    // however little memory there is past the row (bands, then tiles)
    for (size_t bytes : {size_t(W * 6 + 16), size_t(W * 6 + 700), size_t(2000), sizeof(g_cache)}) {
        draw_cache small(g_cache, bytes);
        b.fill(b.bounds(), ega::white);
        CHECK(draw::filled_path(b, shape, dither<dither_mode::floyd_steinberg>(photo), fill_rule::non_zero, small) == gfx_result::success);
        CHECK(same(a, b));
    }
    // and a cache that grows, moving the row
    draw_cache grows(default_allocator());
    b.fill(b.bounds(), ega::white);
    CHECK(draw::filled_path(b, shape, dither<dither_mode::floyd_steinberg>(photo), fill_rule::non_zero, grows) == gfx_result::success);
    CHECK(same(a, b));
    // no memory for the row
    CHECK(draw::copy(b, spoint16(0, 0), dither<dither_mode::floyd_steinberg>(photo), copy_mode::blend, no_clip(), no_allocator()) == gfx_result::out_of_memory);
    draw_cache tiny(g_cache, 100);
    CHECK(draw::copy(b, spoint16(0, 0), dither<dither_mode::floyd_steinberg>(photo), tiny) == gfx_result::out_of_memory);
    // with a gradient's table held as well
    const gradient_stop<rgb24> stops[] = {{0, rgb24(240, 200, 20)}, {1, rgb24(20, 60, 200)}};
    const linear_gradient ramp(srect16(0, 0, W, 0), stops);
    draw_cache just(g_cache, size_t(W * 6 + 64));
    CHECK(draw::filled_ellipse(a, srect16(0, 0, W - 1, H - 1), dither<dither_mode::floyd_steinberg>(ramp), cache) == gfx_result::success);
    b.fill(b.bounds(), ega::white);
    CHECK(draw::copy(b, spoint16(0, 0), a) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, srect16(0, 0, W - 1, H - 1), dither<dither_mode::floyd_steinberg>(ramp), just, srect16(-5, -5, -1, -1)) == gfx_result::success);
    CHECK(same(a, b));
    CHECK(cache.front() == nullptr && just.front() == nullptr);
}

TEST(dither_edges_and_text) {
    // threshold: pixels at least half covered, and nothing else
    bitmap<gsc_pixel<1>> a(size16(W, H), g_1);
    static uint8_t cov_mem[W * H];
    bitmap<gsc_pixel<8>> cov(size16(W, H), cov_mem);
    const_buffer_stream s(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf));
    ttf_font_decoder d(s);
    CHECK(d.initialize() == gfx_result::success);
    const vector_font f(d);
    const text_info t("Sharp type", f, f.em_size(17));
    const default_text_layout l;
    const srect16 r(2, 2, W - 3, H - 3);
    cov.fill(cov.bounds(), gsc_pixel<8>(uint8_t(0)));
    a.fill(a.bounds(), gsc_pixel<1>(uint8_t(1)));
    CHECK(draw::text(cov, r, t, l, gsc_pixel<8>(uint8_t(255))) == gfx_result::success);
    CHECK(draw::text(a, r, t, l, dither(rgb24(0, 0, 0), dither_edges::threshold)) == gfx_result::success);
    bool ok = true;
    int ink = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const bool black = rgb_at(a, x, y) == 0;
            ok = ok && black == (cov_mem[y * W + x] >= 128);
            ink += black;
        }
    }
    CHECK(ok && ink > 100);
    // blended, the ink adds up to the coverage
    long want = 0, got = 0;
    a.fill(a.bounds(), gsc_pixel<1>(uint8_t(1)));
    CHECK(draw::text(a, r, t, l, dither(rgb24(0, 0, 0))) == gfx_result::success);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            want += cov_mem[y * W + x];
            got += rgb_at(a, x, y) == 0 ? 255 : 0;
        }
    }
    CHECK(math::abs(want - got) < want / 10);
    // glyphs from a cache, a turned raster font, a stroke, and a surface
    font_glyph_cache glyphs;
    draw_cache cache(g_cache, sizeof(g_cache));
    CHECK(draw::text(a, r, t, l, dither(rgb24(90, 90, 90)), glyphs, cache) == gfx_result::success);
    const_buffer_stream s2(test_fonts::fixed_fon, sizeof(test_fonts::fixed_fon));
    win_font_decoder w(s2);
    CHECK(w.initialize() == gfx_result::success);
    const raster_font rf(w);
    CHECK(draw::text(a, r, text_info("turned", rf, 13), l, dither(rgb24(90, 90, 90)), matrix::create_rotate(20)) == gfx_result::success);
    CHECK(draw::ellipse(a, r, dither(rgb24(120, 120, 120)), 5) == gfx_result::success);
    surface sf(a, srect16(10, 10, 60, 60));
    CHECK(draw::filled_rectangle(sf, srect16(0, 0, 30, 30), dither(rgb24(120, 120, 120))) == gfx_result::success);
}

TEST(dither_output_images) {
    // out/dither_*.bmp: the same picture, gradients and text on several kinds of screen
    constexpr int PW = 320, PH = 240;
    static uint8_t photo_mem[PW * PH * 3], mem[PW * PH * 2];
    bitmap<rgb24> photo(size16(PW, PH), photo_mem);
    for (int y = 0; y < PH; ++y) {
        for (int x = 0; x < PW; ++x) {
            const uint32_t c = test_photo::photo_rgb(x, y);
            (void)photo.point(point16(uint16_t(x), uint16_t(y)), rgb24(uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)));
        }
    }
    save("out/dither_source.bmp", photo);
    draw_cache cache(default_allocator());
    const auto three = [&](auto& b, const char* none, const char* bayer, const char* fs) {
        CHECK(draw::copy(b, spoint16(0, 0), photo) == gfx_result::success);
        save(none, b);
        CHECK(draw::copy(b, spoint16(0, 0), dither(photo)) == gfx_result::success);
        save(bayer, b);
        CHECK(draw::copy(b, spoint16(0, 0), dither<dither_mode::floyd_steinberg>(photo), cache) == gfx_result::success);
        save(fs, b);
    };
    bitmap<gsc_pixel<1>> mono(size16(PW, PH), mem);
    three(mono, "out/dither_mono_none.bmp", "out/dither_mono_bayer.bmp", "out/dither_mono_fs.bmp");
    bitmap<gsc_pixel<2>> gray4(size16(PW, PH), mem);
    three(gray4, "out/dither_gray4_none.bmp", "out/dither_gray4_bayer.bmp", "out/dither_gray4_fs.bmp");
    bitmap<ega::pixel_type, ega> eb(size16(PW, PH), mem, &g_ega);
    three(eb, "out/dither_ega_none.bmp", "out/dither_ega_bayer.bmp", "out/dither_ega_fs.bmp");
    epaper e;
    bitmap<indexed_pixel<2>, const_palette<indexed_pixel<2>, rgb24>> ep(size16(PW, PH), mem, &e.pal);
    three(ep, "out/dither_epaper_none.bmp", "out/dither_epaper_bayer.bmp", "out/dither_epaper_fs.bmp");
    // shapes, gradients and text on the 1-bit screen: blended edges on the left,
    // threshold on the right
    const_buffer_stream s(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf));
    ttf_font_decoder d(s);
    CHECK(d.initialize() == gfx_result::success);
    const vector_font f(d);
    const gradient_stop<rgb24> stops[] = {{0, rgb24(0, 0, 0)}, {1, rgb24(255, 255, 255)}};
    mono.fill(mono.bounds(), gsc_pixel<1>(uint8_t(1)));
    for (int k = 0; k < 2; ++k) {
        const int16_t o = int16_t(k * 160);
        const dither_edges ed = k ? dither_edges::threshold : dither_edges::blend;
        CHECK(draw::filled_rounded_rectangle(mono, srect16(int16_t(o + 6), 6, int16_t(o + 153), 60), dither(linear_gradient(srect16(spoint16(o, 0), spoint16(int16_t(o + 160), 0)), stops), ed), 12,
                                             cache) == gfx_result::success);
        CHECK(draw::filled_ellipse(mono, srect16(int16_t(o + 6), 68, int16_t(o + 75), 137), dither(radial_gradient(spoint16(int16_t(o + 50), 90), 60, stops), ed), cache) == gfx_result::success);
        CHECK(draw::ellipse(mono, srect16(int16_t(o + 86), 72, int16_t(o + 149), 133), dither(rgb24(110, 110, 110), ed), 9) == gfx_result::success);
        int16_t y = 142;
        for (int em : {11, 14, 20, 28}) {
            CHECK(draw::text(mono, srect16(int16_t(o + 6), y, int16_t(o + 159), int16_t(y + em * 2)), text_info(em < 20 ? "Dithered edges 0123" : "Edges 012", f, f.em_size(em)),
                             default_text_layout(text_justify::top_left, text_wrap::none), dither(rgb24(0, 0, 0), ed), cache) == gfx_result::success);
            y = int16_t(y + em + em / 4 + 1);
        }
    }
    save("out/dither_mono_shapes.bmp", mono);
    // a gentle gradient on rgb565, plain above and dithered below
    bitmap<rgb_pixel<16>> hi(size16(PW, PH), mem);
    const gradient_stop<rgb24> gentle[] = {{0, rgb24(24, 32, 64)}, {1, rgb24(56, 72, 110)}};
    const linear_gradient sky(srect16(0, 0, PW, 0), gentle);
    CHECK(draw::filled_rectangle(hi, srect16(0, 0, PW - 1, 119), sky) == gfx_result::success);
    CHECK(draw::filled_rectangle(hi, srect16(0, 120, PW - 1, PH - 1), dither(sky)) == gfx_result::success);
    save("out/dither_rgb565_gradient.bmp", hi);
}
