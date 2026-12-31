// Every draw:: function takes the same kinds of argument in the same places: points, rectangles and
// paths of any coordinate type, clips of any kind, and either a cache or an allocator. A draw that
// refuses one doesn't compile here, and one that treats it differently doesn't match.
#include <gfx.hpp>
#include <string.h>

#include "../data/test_fonts.hpp"
#include "../data/test_images.hpp"
#include "test_harness.hpp"

using namespace gfx;
using namespace test_images;

namespace {
using px = rgb_pixel<16>;
using ink = color<px>;
// floats, or without them another type that holds fractions
#ifndef GFX_NO_FLOATING_POINT
using real_point = pointr;
using real_rect = rectr;
#else
using real_point = pointfx;
using real_rect = rectfx;
#endif
constexpr size16 k_size(96, 80);
uint8_t g_want[96 * 80 * 2], g_got[96 * 80 * 2];
bool g_drew;

// draws with srect16 and spoint16, and then with something else that should come to the same
template <typename Draw>
void as_expected(const Draw& draw) {
    bitmap<px> b(k_size, g_want);
    b.fill(b.bounds(), ink::black);
    CHECK(draw(b) == gfx_result::success);
}
template <typename Draw>
bool same(const Draw& draw) {
    bitmap<px> b(k_size, g_got);
    b.fill(b.bounds(), ink::black);
    if (draw(b) != gfx_result::success) return false;
    g_drew = false;
    for (size_t i = 0; i < sizeof(g_got); ++i) g_drew = g_drew || g_got[i] != 0;
    return g_drew && memcmp(g_want, g_got, sizeof(g_got)) == 0;
}

// draw(destination, rectangle, anything that ends the call...)
template <typename Draw>
void every_clip(const Draw& draw, bool shapes = true) {
    (void)shapes;
    static static_draw_cache<16384> cache;
    const srect16 r(8, 6, 71, 59), k(4, 3, 60, 50);
    as_expected([&](auto& b) { return draw(b, r, k); });
    CHECK(same([&](auto& b) { return draw(b, r, (rect16)k); }));
    CHECK(same([&](auto& b) { return draw(b, r, (srect32)k); }));
    CHECK(same([&](auto& b) { return draw(b, r, (real_rect)k); }));
    CHECK(same([&](auto& b) { return draw(b, r, (rectfx)k); }));
    CHECK(same([&](auto& b) { return draw(b, r, coord_rect(k)); }));
}
template <typename Draw>
void every_rect(const Draw& draw) {
    const srect16 r(8, 6, 71, 59);
    as_expected([&](auto& b) { return draw(b, r); });
    CHECK(same([&](auto& b) { return draw(b, (rect16)r); }));
    CHECK(same([&](auto& b) { return draw(b, (srect32)r); }));
    CHECK(same([&](auto& b) { return draw(b, (rect32)r); }));
    CHECK(same([&](auto& b) { return draw(b, (real_rect)r); }));
    CHECK(same([&](auto& b) { return draw(b, (rectfx)r); }));
    CHECK(same([&](auto& b) { return draw(b, coord_rect(r)); }));
    every_clip(draw);
}
// and with a cache or an allocator at the end, alone or with any clip
template <typename Draw>
void every_tail(const Draw& draw) {
    static static_draw_cache<16384> cache;
    const srect16 r(8, 6, 71, 59), k(4, 3, 60, 50);
    as_expected([&](auto& b) { return draw(b, r); });
    CHECK(same([&](auto& b) { return draw(b, r, cache); }));
    CHECK(same([&](auto& b) { return draw(b, r, draw_cache_none); }));
    CHECK(same([&](auto& b) { return draw(b, r, no_clip()); }));
    CHECK(same([&](auto& b) { return draw(b, r, no_clip(), no_allocator()); }));
    as_expected([&](auto& b) { return draw(b, r, k); });
    CHECK(same([&](auto& b) { return draw(b, r, cache, k); }));
    CHECK(same([&](auto& b) { return draw(b, r, cache, (rect16)k); }));
    CHECK(same([&](auto& b) { return draw(b, r, cache, coord_rect(k)); }));
    CHECK(same([&](auto& b) { return draw(b, r, k, default_allocator()); }));
    CHECK(same([&](auto& b) { return draw(b, r, (real_rect)k, no_allocator()); }));
    const auto shape = clip_to(ellipse_edges(srect16(20, 10, 90, 75)), fill_rule::non_zero, rect16(4, 3, 90, 75));
    as_expected([&](auto& b) { return draw(b, r, shape); });
    CHECK(same([&](auto& b) { return draw(b, r, cache, shape); }));
    CHECK(same([&](auto& b) { return draw(b, r, shape, no_allocator()); }));
}
template <typename Draw>
void smooth(const Draw& draw) {
    every_rect(draw);
    every_tail(draw);
}
// the same for a draw that's given a point: the rectangle's first corner, in its own type
template <typename T>
pointx<T> corner(const rectx<T>& r) { return pointx<T>(r.x1, r.y1); }
coord_point corner(const coord_rect& r) { return coord_point(r.x1, r.y1); }

const matrix k_turn = matrix::create_rotate(10, scalar_point(40, 32));
const spoint16 k_star[] = {{40, 8}, {60, 56}, {10, 26}, {70, 26}, {20, 56}};
const point16 k_star_u[] = {{40, 8}, {60, 56}, {10, 26}, {70, 26}, {20, 56}};
const spoint32 k_star_32[] = {{40, 8}, {60, 56}, {10, 26}, {70, 26}, {20, 56}};
const real_point k_star_r[] = {(real_point)k_star[0], (real_point)k_star[1], (real_point)k_star[2], (real_point)k_star[3], (real_point)k_star[4]};
template <typename Draw>
void every_path(const Draw& draw) {
    as_expected([&](auto& b) { return draw(b, const_spath16(k_star)); });
    CHECK(same([&](auto& b) { return draw(b, k_star); }));
    CHECK(same([&](auto& b) { return draw(b, k_star_u); }));
    CHECK(same([&](auto& b) { return draw(b, k_star_r); }));
    CHECK(same([&](auto& b) { return draw(b, const_path16(k_star_u)); }));
    CHECK(same([&](auto& b) { return draw(b, const_spath32(k_star_32)); }));
    CHECK(same([&](auto& b) { return draw(b, coord_path(k_star)); }));
    spoint16 mine[5];
    for (int i = 0; i < 5; ++i) mine[i] = k_star[i];
    CHECK(same([&](auto& b) { return draw(b, spath16(mine)); }));
}
}  // namespace

TEST(arguments_fast_shapes) {
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_line(b, r, ink::red, t...); });
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_rectangle(b, r, ink::red, t...); });
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_filled_rectangle(b, r, ink::red, t...); });
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_ellipse(b, r, ink::red, t...); });
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_filled_ellipse(b, r, ink::red, t...); });
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_arc(b, r, ink::red, 20, 300, t...); });
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_filled_arc(b, r, ink::red, fixed16_16::from_raw(20 * 65536 + 13107), fixed16_16(300), t...); });
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_rounded_rectangle(b, r, ink::red, 9, t...); });
    every_rect([](auto& b, const auto& r, const auto&... t) { return draw::fast_filled_rounded_rectangle(b, r, ink::red, size16(9, 7), t...); });
    every_clip([](auto& b, const auto&, const auto&... t) { return draw::fast_point(b, point16(20, 20), ink::red, t...); });
}
TEST(arguments_fast_radii) {
    const srect16 r(8, 6, 71, 59);
    as_expected([&](auto& b) { return draw::fast_filled_rounded_rectangle(b, r, ink::red, 9); });
#ifndef GFX_NO_FLOATING_POINT
    CHECK(same([&](auto& b) { return draw::fast_filled_rounded_rectangle(b, r, ink::red, 9.0f); }));
#endif
    CHECK(same([&](auto& b) { return draw::fast_filled_rounded_rectangle(b, r, ink::red, ssize16(9, 9)); }));
    CHECK(same([&](auto& b) { return draw::fast_filled_rounded_rectangle(b, r, ink::red, size16(9, 9)); }));
    CHECK(same([&](auto& b) { return draw::fast_filled_rounded_rectangle(b, r, ink::red, {9, 9}); }));
    CHECK(same([&](auto& b) { return draw::fast_filled_rounded_rectangle(b, {8, 6, 71, 59}, ink::red, uint8_t(9)); }));
}
TEST(arguments_braces) {
    // (these were ambiguous between the signed and unsigned overloads)
    as_expected([](auto& b) { return draw::fast_filled_rectangle(b, srect16(8, 6, 71, 59), ink::red); });
    CHECK(same([](auto& b) { return draw::fast_filled_rectangle(b, {8, 6, 71, 59}, ink::red); }));
    CHECK(same([](auto& b) { return draw::filled_rectangle(b, {8, 6, 71, 59}, ink::red); }));
    const const_bitmap<px> from(k_size, g_want);
    static uint8_t copy_of[sizeof(g_want)];
    memcpy(copy_of, g_want, sizeof(copy_of));
    const const_bitmap<px> source(k_size, copy_of);
    CHECK(same([&](auto& b) { return draw::copy(b, {0, 0}, source); }));
    CHECK(same([&](auto& b) { return draw::copy(b, {8, 6}, source, {8, 6, 71, 59}); }));
    (void)from;
}
TEST(arguments_paths) {
    every_path([](auto& b, const auto& p) { return draw::fast_polyline(b, p, ink::red); });
    every_path([](auto& b, const auto& p) { return draw::fast_polygon(b, p, ink::red); });
    every_path([](auto& b, const auto& p) { return draw::fast_filled_polygon(b, p, ink::red); });
    every_path([](auto& b, const auto& p) { return draw::fast_filled_polygon(b, p, ink::red, fill_rule::even_odd, rect16(10, 10, 60, 60)); });
    every_path([](auto& b, const auto& p) { return draw::polyline(b, p, ink::red, 3); });
    every_path([](auto& b, const auto& p) { return draw::polygon(b, p, ink::red, 3); });
    every_path([](auto& b, const auto& p) { return draw::filled_polygon(b, p, ink::red); });
}
TEST(arguments_filled_shapes) {
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::filled_rectangle(b, r, ink::red, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::filled_ellipse(b, r, ink::red, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::filled_arc(b, r, ink::red, 0, 89, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::filled_rounded_rectangle(b, r, ink::red, 9, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::filled_rectangle(b, r, ink::red, k_turn, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::filled_ellipse(b, r, ink::red, k_turn, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::filled_arc(b, r, ink::red, 0, 200, k_turn, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::filled_rounded_rectangle(b, r, ink::red, 9, k_turn, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::shadow(b, r, ink::red, shadow_style({3, 3}, 6), t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::shadow(b, r, ink::red, 9, shadow_style({3, 3}, 6), t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::shadow(b, ellipse_edges(r), ink::red, shadow_style({3, 3}, 6), t...); });
    smooth([](auto& b, const auto&, auto&&... t) { return draw::filled_polygon(b, k_star, ink::red, fill_rule::non_zero, t...); });
    smooth([](auto& b, const auto&, auto&&... t) { return draw::filled_polygon(b, k_star, ink::red, fill_rule::non_zero, k_turn, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::rasterize(b, ellipse_edges(r), ink::red, fill_rule::non_zero, t...); });
    smooth([](auto& b, const auto& r, auto&&... t) { return draw::rasterize(b, ellipse_edges(r), ink::red, fill_rule::non_zero, k_turn, t...); });
}
TEST(arguments_strokes) {
    const stroke_style s(3);
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::line(b, r, ink::red, 3, line_cap::butt, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::line(b, r, ink::red, s, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::line(b, r, ink::red, 3, line_cap::butt, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::line(b, r, ink::red, s, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::rectangle(b, r, ink::red, 3, line_join::miter, 4, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::rectangle(b, r, ink::red, s, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::rectangle(b, r, ink::red, 3, line_join::miter, 4, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::rectangle(b, r, ink::red, s, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::ellipse(b, r, ink::red, 3, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::ellipse(b, r, ink::red, s, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::ellipse(b, r, ink::red, 3, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::ellipse(b, r, ink::red, s, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::arc(b, r, ink::red, 20, 300, 3, line_cap::butt, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::arc(b, r, ink::red, 20, 300, s, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::arc(b, r, ink::red, 20, 300, 3, line_cap::butt, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::arc(b, r, ink::red, 20, 300, s, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::rounded_rectangle(b, r, ink::red, 9, 3, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::rounded_rectangle(b, r, ink::red, 9, s, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::rounded_rectangle(b, r, ink::red, 9, 3, k_turn, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::rounded_rectangle(b, r, ink::red, 9, s, k_turn, t...); });
}
TEST(arguments_strokes_of_paths) {
    const stroke_style s(3);
    geometry g(default_allocator());
    CHECK(g.ellipse(35, 30, 25, 20) == gfx_result::success);
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::polyline(b, k_star, ink::red, 3, line_cap::butt, line_join::miter, 4, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::polyline(b, k_star, ink::red, s, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::polyline(b, k_star, ink::red, 3, line_cap::butt, line_join::miter, 4, k_turn, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::polyline(b, k_star, ink::red, s, k_turn, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::polygon(b, k_star, ink::red, 3, line_join::miter, 4, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::polygon(b, k_star, ink::red, s, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::polygon(b, k_star, ink::red, 3, line_join::miter, 4, k_turn, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::polygon(b, k_star, ink::red, s, k_turn, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::path(b, g, ink::red, 3, line_cap::butt, line_join::miter, 4, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::path(b, g, ink::red, s, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::path(b, g, ink::red, 3, line_cap::butt, line_join::miter, 4, k_turn, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::path(b, g, ink::red, s, k_turn, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::filled_path(b, g, ink::red, fill_rule::non_zero, t...); });
    smooth([&](auto& b, const auto&, auto&&... t) { return draw::filled_path(b, g, ink::red, fill_rule::non_zero, k_turn, t...); });
}
TEST(arguments_copy) {
    static uint8_t bits[40 * 30 * 2];
    bitmap<px> source(size16(40, 30), bits);
    source.fill(source.bounds(), ink::teal);
    CHECK(draw::fast_filled_ellipse(source, source.bounds(), ink::orange) == gfx_result::success);
    const srect16 part(5, 4, 34, 25);
    const auto all = [&](const auto& from) {
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, copy_mode::blend, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, copy_mode::replace, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, part, copy_mode::blend, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, copy_mode::blend, 150, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, part, copy_mode::blend, 150, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, copy_mode::blend, k_turn, resample_mode::bilinear, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, part, copy_mode::blend, k_turn, resample_mode::bilinear, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, copy_mode::blend, 150, k_turn, resample_mode::bilinear, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::copy(b, corner(r), from, part, copy_mode::blend, 150, k_turn, resample_mode::bilinear, t...); });
    };
    all(source);
    all(dither(source));
    // the part of the source, in any type
    as_expected([&](auto& b) { return draw::copy(b, spoint16(9, 8), source, (rect16)part); });
    CHECK(same([&](auto& b) { return draw::copy(b, spoint16(9, 8), source, part); }));
    CHECK(same([&](auto& b) { return draw::copy(b, spoint16(9, 8), source, (real_rect)part); }));
    CHECK(same([&](auto& b) { return draw::copy(b, spoint16(9, 8), source, coord_rect(part)); }));
    // and past its edges: what's there lands where it would have
    as_expected([&](auto& b) { return draw::copy(b, spoint16(9, 8), source); });
    CHECK(same([&](auto& b) { return draw::copy(b, spoint16(6, 4), source, srect16(-3, -4, 60, 60)); }));
    CHECK(same([&](auto& b) { return draw::copy(b, spoint16(6, 4), source, srect16(-3, -4, 60, 60), copy_mode::blend, matrix::create_translate(0, 0)); }));
    // a location in floats that has no fraction is a plain copy, alpha and all
    static uint8_t a_bits[4 * 4 * 4], one[4 * 4 * 4], two[4 * 4 * 4];
    bitmap<rgba_pixel<32>> clear(size16(4, 4), a_bits), to1(size16(4, 4), one), to2(size16(4, 4), two);
    clear.fill(clear.bounds(), rgba_pixel<32>(10, 20, 30, 40));
    CHECK(draw::copy(to1, spoint16(0, 0), clear, copy_mode::replace) == gfx_result::success);
    CHECK(draw::copy(to2, (real_point)spoint16(0, 0), clear, copy_mode::replace) == gfx_result::success);
    CHECK(memcmp(one, two, sizeof(one)) == 0 && memcmp(one, a_bits, sizeof(one)) == 0);
}
TEST(arguments_icon) {
    static uint8_t bits[30 * 30];
    bitmap<alpha_pixel<8>> icon(size16(30, 30), bits);
    CHECK(draw::fast_filled_ellipse(icon, icon.bounds(), alpha_pixel<8>(255)) == gfx_result::success);
    every_rect([&](auto& b, const auto& r, const auto&... t) { return draw::fast_icon(b, corner(r), icon, ink::red, rotation::rotate90, false, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::icon(b, corner(r), icon, ink::red, false, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::icon(b, corner(r), icon, ink::red, k_turn, resample_mode::bilinear, false, t...); });
}
TEST(arguments_image) {
    const_buffer_stream in(photo_png, sizeof(photo_png)), in2(shield_32_tvg, sizeof(shield_32_tvg));
    auto_raster_image_decoder d(in);
    CHECK(d.initialize() == gfx_result::success);
    raster_image photo(d);
    tvg_image_decoder d2(in2);
    CHECK(d2.initialize() == gfx_result::success);
    vector_image shield(d2);
    const auto all = [&](const auto& from) {
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::image(b, corner(r), from, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::image(b, corner(r), from, 150, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::image(b, corner(r), from, k_turn, resample_mode::bilinear, t...); });
        smooth([&](auto& b, const auto& r, auto&&... t) { return draw::image(b, corner(r), from, 150, k_turn, resample_mode::bilinear, t...); });
    };
    all(photo);
    all(shield);
    all(dither(photo));
    every_rect([&](auto& b, const auto& r, const auto&... t) { return draw::fast_image(b, corner(r), photo, fixed16_16::from_raw(32768), rotation::none, t...); });
}
template <typename Font>
static void every_text(const Font& face) {
    const text_info info("Hi there, you", face, 14);
    const default_text_layout layout(text_justify::center);
    font_glyph_cache glyphs;
    const gradient_stop<px> stops[] = {{0, ink::white}, {1, ink::orange}};
    // (a color for fast_text(), and a gradient for text(), as they take)
    const auto fast = [&](const auto& draw) {
        every_rect(draw);
        static static_draw_cache<16384> cache;
        const srect16 r(8, 6, 71, 59), k(4, 3, 60, 50);
        as_expected([&](auto& b) { return draw(b, r, k); });
        CHECK(same([&](auto& b) { return draw(b, r, cache, k); }));
        CHECK(same([&](auto& b) { return draw(b, r, cache, (real_rect)k); }));
        CHECK(same([&](auto& b) { return draw(b, r, k, no_allocator()); }));
    };
    fast([&](auto& b, const auto& r, auto&&... t) { return draw::fast_text(b, r, info, ink::red, t...); });
    fast([&](auto& b, const auto& r, auto&&... t) { return draw::fast_text(b, r, info, layout, ink::red, t...); });
    fast([&](auto& b, const auto& r, auto&&... t) { return draw::fast_text(b, r, info, ink::red, glyphs, t...); });
    fast([&](auto& b, const auto& r, auto&&... t) { return draw::fast_text(b, r, info, layout, ink::red, glyphs, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::text(b, r, info, linear_gradient({0, 0, 80, 60}, stops), t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::text(b, r, info, layout, ink::red, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::text(b, r, info, ink::red, glyphs, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::text(b, r, info, layout, ink::red, glyphs, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::text(b, r, info, ink::red, k_turn, resample_mode::bilinear, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::text(b, r, info, layout, ink::red, k_turn, resample_mode::bilinear, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::text(b, r, info, ink::red, k_turn, resample_mode::bilinear, glyphs, t...); });
    smooth([&](auto& b, const auto& r, auto&&... t) { return draw::text(b, r, info, layout, ink::red, k_turn, resample_mode::bilinear, glyphs, t...); });
}
TEST(arguments_text) {
    const_buffer_stream s1(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf)), s2(test_fonts::noto_sans_bold_15_vlw, sizeof(test_fonts::noto_sans_bold_15_vlw));
    ttf_font_decoder outlines(s1);
    vlw_font_decoder pixels(s2);
    CHECK(outlines.initialize() == gfx_result::success && pixels.initialize() == gfx_result::success);
    every_text(vector_font(outlines));
    every_text(raster_font(pixels));
}
