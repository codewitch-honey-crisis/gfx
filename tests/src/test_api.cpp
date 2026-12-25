// session 29: what REVIEW.md asked of the API
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "../data/test_fonts.hpp"
#include "../data/test_images.hpp"
#include "test_harness.hpp"

using namespace gfx;
using namespace test_images;

namespace {
using rgb24 = rgb_pixel<24>;
using rgb16 = rgb_pixel<16>;
uint8_t g_1[320 * 240 * 4], g_2[320 * 240 * 4];

// ---- everything that can be drawn on says what its pixels and palette are ----
template <typename T, typename P, typename Pal = palette_none<P>>
constexpr bool typed = helpers::is_same_v<typename T::pixel_type, P> && helpers::is_same_v<typename T::palette_type, Pal> && is_draw_source_v<T>;
using ega = ega_palette<rgb24>;
using ega_px = indexed_pixel<4>;
static_assert(typed<bitmap<rgb16>, rgb16> && typed<const_bitmap<rgb16>, rgb16> && typed<static_bitmap<rgb16, 8, 8>, rgb16>);
static_assert(typed<static_bitmap<ega_px, 8, 8, ega>, ega_px, ega> && typed<surface<static_bitmap<ega_px, 8, 8, ega>>, ega_px, ega>);
static_assert(typed<erased_source<rgb16>, rgb16> && typed<progmem_bitmap<rgb16>, rgb16> && typed<linear_gradient<rgb16>, rgb16>);
static_assert(is_draw_destination_v<static_bitmap<rgb16, 8, 8>> && is_draw_destination_v<surface<static_bitmap<rgb16, 8, 8>>>);

// ---- traits and aliases ----
static_assert(rgb16::has_channel_names_v<channel_name::R, channel_name::B> && !rgb16::has_channel_names_v<channel_name::A>);
static_assert(rgb16::is_color_model_v<channel_name::R, channel_name::G, channel_name::B> && rgb16::channel_index_by_name_v<channel_name::G> == 1);
static_assert(rgb16::equals_v<rgb_pixel_be<16>> && rgb16::equals_v<rgb_pixel_le<16>> && !rgb_pixel_be<16>::equals_exact_v<rgb_pixel_le<16>>);
static_assert(helpers::is_same_v<rgba_pixel_be<32>, rgba_pixel<32, endian::big>> && helpers::is_same_v<rgb666_pixel_be, rgb666_pixel<endian::big>>);

// ---- colors of a target ----
#ifndef GFX_HAS_PROGMEM
using ega_bitmap = bitmap<ega_px, ega>;
static_assert(color<ega_bitmap>::black == ega::black && color<ega_bitmap>::white == ega::white && color<ega_bitmap>::red == ega::red);
static_assert(color<static_bitmap<indexed_pixel<2>, 4, 4, gsc_palette<2>>>::white == gsc_palette<2>::white);
constexpr rgb24 k_colors[] = {rgb24(0, 0, 0), rgb24(250, 10, 10), rgb24(10, 10, 250), rgb24(255, 255, 255)};
constexpr const_palette<indexed_pixel<2>, rgb24> k_palette(k_colors);
static_assert(color_for(k_palette, color<rgb24>::red) == indexed_pixel<2>(1));
#endif
static_assert(color<bitmap<rgb16>>::cornflower_blue == color<rgb16>::cornflower_blue);
static_assert(color<surface<bitmap<rgb16>>>::red == rgb16(31, 0, 0));
}  // namespace

TEST(color_of_a_target) {
    palette<indexed_pixel<2>, rgb24> p;
    (void)p.map(indexed_pixel<2>(0), rgb24(0, 0, 0));
    (void)p.map(indexed_pixel<2>(1), rgb24(0, 0, 200));
    (void)p.map(indexed_pixel<2>(2), rgb24(200, 0, 0));
    (void)p.map(indexed_pixel<2>(3), rgb24(255, 255, 255));
    static_bitmap<indexed_pixel<2>, 8, 8, palette<indexed_pixel<2>, rgb24>> b(&p);
    CHECK(color_for(b, color<rgb24>::red) == indexed_pixel<2>(2));
    CHECK(color_for(surface<decltype(b)>(b), color<rgb24>::blue) == indexed_pixel<2>(1));
    CHECK(color_for(b, color<hsv_pixel<24>>::white) == indexed_pixel<2>(3));
    CHECK(color_for(p, color<rgb24>::red) == indexed_pixel<2>(2));
    static_bitmap<rgb16, 4, 4> plain;
    CHECK(color_for(plain, color<rgb24>::red) == color<rgb16>::red);
    static_bitmap<ega_px, 4, 4, ega> e;  // no palette
    CHECK(color_for(e, color<rgb24>::white) == ega_px());
}

// a surface over pixels of under a byte draws what the bitmap does, through row memory
template <typename P>
static void surface_of_bits() {
    const size16 dim(61, 47);  // (no row starts on a byte)
    bitmap<P> a(dim, g_1), b(dim, g_2);
    surface<bitmap<P>> s(b, srect16(3, 2, 70, 60));  // (hangs off)
    CHECK(!s.span(point16(58, 0)));
    CHECK_EQ(s.span(point16(0, 0)).length, 58);
    const gfx_span one = a.span(point16(5, 3));
    CHECK_EQ(index_t(one.data - g_1) * 8 + one.bit_offset, a.bit_offset(point16(5, 3)));
    CHECK_EQ(one.length, 56);
    memset(g_1, 0x5A, a.size_bytes());
    memset(g_2, 0x5A, b.size_bytes());
    const srect16 k(3, 2, 60, 46);
    const rgba_pixel<32> c(255, 255, 255, 150);
    static uint8_t bits[64];
    for (size_t i = 0; i < sizeof(bits); ++i) bits[i] = uint8_t(i * 37 + 11);
    const const_bitmap<alpha_pixel<4>> icon(size16(9, 11), bits);
    const surface<const const_bitmap<alpha_pixel<4>>> part(icon, srect16(1, 1, 7, 9));
    bool ok = true;
    for (int i = 0; i < 2; ++i) {
        auto draws = [&](auto& to, int dx, int dy, auto... clip) {
            auto at = [&](int x, int y) { return spoint16(int16_t(x + dx), int16_t(y + dy)); };
            ok = ok && draw::fast_filled_rectangle(to, srect16(at(4, 4), at(44, 20)), c, clip...) == gfx_result::success;
            ok = ok && draw::filled_ellipse(to, srect16(at(9, 9), at(70, 60)), c, clip...) == gfx_result::success;
            ok = ok && draw::fast_icon(to, at(11, 13), icon, c, rotation(i * 2), false, clip...) == gfx_result::success;
            ok = ok && draw::fast_icon(to, at(30, 13), part, c, rotation(i), false, clip...) == gfx_result::success;
        };
        draws(a, 3, 2, k);
        draws(s, 0, 0);
    }
    CHECK(ok);
    CHECK(memcmp(g_1, g_2, a.size_bytes()) == 0);
    // rows copied between surfaces, apart and overlapping
    static uint8_t m1[4096], m2[4096];
    bitmap<P> x(dim, m1), y(dim, m2);
    memcpy(m1, g_1, a.size_bytes());
    memcpy(m2, g_1, a.size_bytes());
    surface<bitmap<P>> sx(x, srect16(1, 1, 60, 46)), sa(a, srect16(2, 0, 60, 46));
    CHECK(draw::copy(sx, spoint16(3, 5), sa, rect16(4, 6, 40, 30)) == gfx_result::success);
    for (int r = 6; r <= 30; ++r) {
        for (int q = 4; q <= 40; ++q) (void)y.point(point16(uint16_t(q + 0), uint16_t(r + 0)), a.point(point16(uint16_t(q + 2), uint16_t(r))));
    }
    CHECK(memcmp(m1, m2, a.size_bytes()) == 0);
    CHECK(draw::copy(sx, spoint16(8, 9), sx, rect16(4, 6, 40, 30)) == gfx_result::success);
    const bitmap<P> was(dim, m2);
    bool moved = true;
    for (int r = 6; r <= 30; ++r) {
        for (int q = 4; q <= 40; ++q) moved = moved && x.point(point16(uint16_t(q + 5), uint16_t(r + 4))) == was.point(point16(uint16_t(q + 1), uint16_t(r + 1)));
    }
    CHECK(moved);
}
TEST(span_of_pixels_under_a_byte) {
    surface_of_bits<gsc_pixel<1>>();
    surface_of_bits<gsc_pixel<2>>();
    surface_of_bits<gsc_pixel<4>>();
    surface_of_bits<gsc_pixel<8>>();
    surface_of_bits<rgb_pixel<3>>();
}

// dithered, a color averages out to itself whatever its model or the destination's
template <typename D, typename C>
static int dither_error(C c, rgb24 want, bool diffuse) {
    static_draw_cache<4096> cache;
    bitmap<D> b(size16(64, 64), g_1);
    b.fill(b.bounds(), D());
    const srect16 r(0, 0, 63, 63);
    const gfx_result ok = diffuse ? draw::filled_rectangle(b, r, dither<dither_mode::floyd_steinberg>(c), cache) : draw::filled_rectangle(b, r, dither(c), cache);
    CHECK(ok == gfx_result::success);
    int32_t sum[3] = {0, 0, 0};
    for (int i = 0; i < 4096; ++i) {
        const rgb24 p = convert<rgb24>(b.point(point16(uint16_t(i & 63), uint16_t(i >> 6))));
        sum[0] += p.template channel<0>();
        sum[1] += p.template channel<1>();
        sum[2] += p.template channel<2>();
    }
    const int d[3] = {math::abs(int(sum[0] >> 12) - want.template channel<0>()), math::abs(int(sum[1] >> 12) - want.template channel<1>()), math::abs(int(sum[2] >> 12) - want.template channel<2>())};
    return d[0] > d[1] ? (d[0] > d[2] ? d[0] : d[2]) : (d[1] > d[2] ? d[1] : d[2]);
}
template <typename D>
static int dither_colors() {
    const rgb24 w(200, 120, 40);
    int most = 0;
    for (int i = 0; i < 2; ++i) {
        for (int e : {dither_error<D>(w, w, i), dither_error<D>(convert<hsv_pixel<24>>(w), w, i), dither_error<D>(convert<cmyk_pixel<32>>(w), w, i), dither_error<D>(convert<ycbcr_pixel<24>>(w), w, i)}) most = e > most ? e : most;
    }
    return most;
}
TEST(dither_color_models) {
    CHECK(dither_colors<rgb_pixel<8>>() <= 3);
    CHECK(dither_colors<rgb_pixel<16>>() <= 3);
    CHECK(dither_colors<cmyk_pixel<8>>() <= 6);
    CHECK(dither_colors<rgbw_pixel<8>>() <= 6);
    CHECK(dither_colors<yuv_pixel<16>>() <= 6);
    // hsl has an L that isn't a gray
    static_assert(helpers::dither_mixes<hsl_pixel<8>> && !helpers::dither_mixes<gsc_pixel<4>> && !helpers::dither_applies<hsv_pixel<24>>);
    CHECK((dither_error<hsl_pixel<16>>(rgb24(200, 120, 40), rgb24(200, 120, 40), false) <= 6));
}

// images of any kind
template <size_t N>
static void open_any(const uint8_t (&file)[N], image_format format, image_decoder& own) {
    const_buffer_stream in(file, N);
    stats_allocator heap(default_allocator());
    {
        any_image img;
        CHECK(!img.is_open() && img.dimensions() == size16(0, 0));
        CHECK(image::open(in, &img, heap) == gfx_result::success);
        CHECK(img.is_open() && img.decoder() != nullptr && img.decoder()->file_format() == format);
        CHECK((img.raster() != nullptr) == (format == image_format::png || format == image_format::jpg));
        CHECK((img.decoder()->svg() != nullptr) == (format == image_format::svg));
        any_image same;
        CHECK(image::open(own, &same) == gfx_result::success);
        CHECK(same.decoder() == nullptr && same.dimensions() == img.dimensions());
        bitmap<rgb24> a(size16(100, 100), g_1), b(size16(100, 100), g_2);
        a.fill(a.bounds(), rgb24(9, 99, 199));
        b.fill(b.bounds(), rgb24(9, 99, 199));
        CHECK(draw::fast_image(a, spoint16(0, 0), img) == gfx_result::success);
        CHECK(draw::fast_image(b, spoint16(0, 0), same) == gfx_result::success);
        CHECK(memcmp(g_1, g_2, a.size_bytes()) == 0);
        b.fill(b.bounds(), rgb24(9, 99, 199));
        CHECK(memcmp(g_1, g_2, a.size_bytes()) != 0);
        // and again, over the last
        CHECK(image::open(in, &img, heap) == gfx_result::success);
        CHECK(heap.live() != 0);
    }
    CHECK_EQ(heap.live(), size_t(0));
}
TEST(image_open) {
    const_buffer_stream a(small_palette_png, sizeof(small_palette_png)), b(small_444_jpg, sizeof(small_444_jpg)), c(dial_svg, sizeof(dial_svg)), d(shield_16_tvg, sizeof(shield_16_tvg));
    png_image_decoder png(a);
    jpg_image_decoder jpg(b);
    svg_image_decoder svg(c);
    tvg_image_decoder tvg(d);
    open_any(small_palette_png, image_format::png, png);
    open_any(small_444_jpg, image_format::jpg, jpg);
    open_any(dial_svg, image_format::svg, svg);
    open_any(shield_16_tvg, image_format::tvg, tvg);
    // what can't be opened leaves nothing behind
    const uint8_t junk[] = "hello, world";
    const_buffer_stream bad(junk, sizeof(junk));
    stats_allocator heap(default_allocator());
    any_image img;
    CHECK(image::open(a, &img, heap) == gfx_result::success);
    CHECK(image::open(bad, &img, heap) == gfx_result::not_supported);
    CHECK(!img.is_open() && heap.live() == 0);
    CHECK(image::open(a, &img, no_allocator()) == gfx_result::out_of_memory);
    CHECK(image::open(a, nullptr) == gfx_result::invalid_argument);
    bitmap<rgb24> to(size16(10, 10), g_1);
    (void)draw::fast_image(to, spoint16(0, 0), img);  // (nothing to draw, and no harm)
}

TEST(svg_skip_unreadable) {
    const char text[] = "<svg xmlns='http://www.w3.org/2000/svg' width='40' height='20'><mask id='m'/><rect width='10' height='20' fill='red' stroke-width='?'/>"
                        "<rect x='20' width='10' height='20' transform='spin(3)' fill='blue'/></svg>";
    const_buffer_stream in(reinterpret_cast<const uint8_t*>(text), sizeof(text) - 1);
    bitmap<rgb24> b(size16(40, 20), g_1);
    for (int i = 0; i < 2; ++i) {
        b.fill(b.bounds(), color<rgb24>::white);
        svg_image_decoder d(in);
        d.skip_unreadable(i != 0);
        CHECK(d.initialize() == gfx_result::success);
        CHECK(draw::fast_image(b, spoint16(0, 0), vector_image(d)) == (i ? gfx_result::success : gfx_result::invalid_format));
        CHECK(d.has_error());
        CHECK_EQ(size_t(d.error_location().byte_position), size_t(strchr(text, '?') - text));
        CHECK(b.point(point16(5, 5)) == (i ? color<rgb24>::red : color<rgb24>::white));
        CHECK(b.point(point16(25, 5)) == (i ? color<rgb24>::blue : color<rgb24>::white));
    }
    // markup that's broken still stops it
    const char cut[] = "<svg width='40' height='20'><rect width='10' height='20'";
    const_buffer_stream half(reinterpret_cast<const uint8_t*>(cut), sizeof(cut) - 1);
    svg_image_decoder d(half);
    d.skip_unreadable(true);
    CHECK(d.initialize() == gfx_result::success);
    CHECK(draw::fast_image(b, spoint16(0, 0), vector_image(d)) == gfx_result::invalid_format);
}

TEST(geometry_points_and_clear) {
    stats_allocator heap(default_allocator());
    geometry a(heap), b(heap);
    CHECK(a.move_to(10, 10) == gfx_result::success && a.line_to(50, 12) == gfx_result::success && a.quad_to(60, 20, 50, 30) == gfx_result::success);
    CHECK(a.smooth_quad_to(5, 6, false) == gfx_result::success && a.cubic_to(40, 40, 30, 40, 20, 50) == gfx_result::success);
    CHECK(a.smooth_cubic_to(12, 40, 12, 30) == gfx_result::success && a.arc_to(9, 9, 0, false, true, 10, 14) == gfx_result::success && a.close() == gfx_result::success);
    CHECK(a.ellipse(30, 25, 9, 6) == gfx_result::success && a.circle(20, 20, 4) == gfx_result::success && a.line(3, 3, 9, 4) == gfx_result::success);
    CHECK(b.move_to({10, 10}) == gfx_result::success && b.line_to(spoint16(50, 12)) == gfx_result::success && b.quad_to({60, 20}, {50, 30}) == gfx_result::success);
    CHECK(b.smooth_quad_to({5, 6}, false) == gfx_result::success && b.cubic_to({40, 40}, {30, 40}, {20, 50}) == gfx_result::success);
    CHECK(b.smooth_cubic_to({12, 40}, pointfx(fixed24_8(12), fixed24_8(30))) == gfx_result::success && b.arc_to(9, 9, 0, false, true, {10, 14}) == gfx_result::success && b.close() == gfx_result::success);
    CHECK(b.ellipse({30, 25}, 9, 6) == gfx_result::success && b.circle({20, 20}, 4) == gfx_result::success && b.line({3, 3}, {9, 4}) == gfx_result::success);
    CHECK_EQ(a.size(), b.size());
    // filled_path() takes a geometry, and any other edge source
    static_bitmap<gsc_pixel<8>, 64, 64> x, y;
    const auto white = color<gsc_pixel<8>>::white;
    CHECK(draw::filled_path(x, a, white) == gfx_result::success);
    CHECK(draw::filled_path(y, transform(b, matrix::create_translate(spoint16(0, 0))), white) == gfx_result::success);
    CHECK(memcmp(x.cbuffer().cdata, y.cbuffer().cdata, x.size_bytes()) == 0);
    edge_list kept(heap);
    CHECK(kept.flatten(a) == gfx_result::success);
    y.clear();
    CHECK(draw::filled_path(y, kept, white, fill_rule::non_zero, matrix::identity) == gfx_result::success);
    CHECK(memcmp(x.cbuffer().cdata, y.cbuffer().cdata, x.size_bytes()) == 0);
    const size_t held = heap.live(), room = a.capacity();
    a.clear();
    kept.clear();
    CHECK(a.empty() && kept.empty() && a.capacity() == room && heap.live() == held);
    a.clear(true);
    b.clear(true);
    kept.clear(true);
    CHECK_EQ(heap.live(), size_t(0));
    CHECK(a.move_to({1, 2}) == gfx_result::success);
}

// a file in a zip is DEFLATE with no zlib wrapper
TEST(inflate_without_a_wrapper) {
    const uint8_t deflated[] = {0xCB, 0xC9, 0xCC, 0x4B, 0x55, 0x30, 0x50, 0xC8, 0x4F, 0x53, 0x48, 0x54, 0x48, 0xCB, 0xCC, 0x49, 0x55, 0xC8, 0xCC, 0x03, 0xB2, 0xAA, 0x32, 0x0B, 0xB8, 0x72, 0x40, 0x32, 0x86, 0x38, 0x65, 0x8C, 0x70, 0xCA, 0x18, 0xE3, 0x94, 0x31, 0xC1, 0x29, 0x63, 0x8A, 0x53, 0xC6, 0x0C, 0xA7, 0x8C, 0x39, 0x4E, 0x19, 0x0B, 0x9C, 0x32, 0x96, 0xB8, 0x7D, 0x8A, 0x27, 0x10, 0xB0, 0x86, 0x02, 0x00};
    struct input {
        const uint8_t* at;
        size_t left;
        static size_t more(void* s, const uint8_t** out_data) {
            input& i = *static_cast<input*>(s);
            const size_t n = i.left < 7 ? i.left : 7;
            *out_data = i.at;
            i.at += n;
            i.left -= n;
            return n;
        }
    } from{deflated, sizeof(deflated)};
    char want[512] = "", got[512] = "";
    for (int i = 0; i < 12; ++i) snprintf(want + strlen(want), sizeof(want) - strlen(want), "line %d of a file in a zip\n", i);
    helpers::inflate_reader r;
    CHECK(r.begin(&input::more, &from, default_allocator(), 0, false) == gfx_result::success);
    CHECK(r.read(reinterpret_cast<uint8_t*>(got), strlen(want)) == gfx_result::success);
    CHECK(strcmp(want, got) == 0);
}

// one font over files of different kinds: every size of each, and the best fit of them all
TEST(raster_font_of_several_files) {
    using namespace test_fonts;
    const_buffer_stream a(fixed_fon, sizeof(fixed_fon)), b(noto_sans_bold_15_vlw, sizeof(noto_sans_bold_15_vlw));
    win_font_decoder fon(a);
    vlw_font_decoder vlw(b);
    CHECK(fon.initialize() == gfx_result::success && vlw.initialize() == gfx_result::success);
    raster_font_decoder* const files[] = {&fon, &vlw};
    const raster_font both(files), counted(files, 2), first(files, 1);
    CHECK_EQ(both.sizes(), fon.strikes() + vlw.strikes());
    CHECK(counted.sizes() == both.sizes() && first.sizes() == fon.strikes());
    // each size comes from the file that has it
    raster_font one(fon), other(vlw);
    for (size_t i = 0; i < both.sizes(); ++i) {
        const raster_font& from = i < fon.strikes() ? one : other;
        CHECK(both.size_at(i) == from.size_at(i < fon.strikes() ? i : i - fon.strikes()));
    }
    const fixed24_8 size = other.size_at(0);
    font_glyph g, h;
    CHECK(both.glyph(size, 'g', 0, &g) == gfx_result::success && other.glyph(size, 'g', 0, &h) == gfx_result::success);
    CHECK(g.dimensions == h.dimensions && g.advance == h.advance && g.table == fon.strikes());
    uint8_t p[1024], q[1024];
    const size_t stride = helpers::coverage_stride(g.dimensions.width, g.depth);
    CHECK(both.render(g, g.dimensions.bounds(), p, stride) == gfx_result::success && other.render(h, h.dimensions.bounds(), q, stride) == gfx_result::success);
    CHECK(memcmp(p, q, stride * g.dimensions.height) == 0);
}

// one cache for everything an application draws
TEST(one_draw_cache) {
    static static_draw_cache<65536> cache;
    static_bitmap<rgb16, 100, 80> a, b;
    const gradient_stop<rgb16> stops[] = {{0, color<rgb16>::red}, {1, color<rgb16>::blue}};
    for (int i = 0; i < 2; ++i) {
        auto& to = i ? b : a;
        auto draws = [&](auto&&... with) {
            CHECK(draw::shadow(to, srect16(10, 10, 80, 60), rgba_pixel<32>(0, 0, 0, 90), 6, shadow_style({0, 3}, 8), with...) == gfx_result::success);
            CHECK(draw::filled_rounded_rectangle(to, srect16(10, 10, 80, 60), linear_gradient({10, 10}, {80, 60}, stops), 6, with...) == gfx_result::success);
            CHECK(draw::ellipse(to, srect16(20, 20, 70, 50), color<rgb16>::white, 3, with...) == gfx_result::success);
        };
        if (i) draws(cache);
        else draws();
    }
    CHECK(memcmp(a.cbuffer().cdata, b.cbuffer().cdata, a.size_bytes()) == 0);
}
