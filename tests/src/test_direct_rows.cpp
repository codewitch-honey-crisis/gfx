// The loops that work straight in a destination's memory (session 26): the
// rasterizer's rows, whole glyphs, easy gradient rows, and text drawn in strips.
// Each has a slower way to the same pixels, which is what they're checked against.
#include <gfx.hpp>
#include <string.h>

#include "../data/test_fonts.hpp"
#include "test_harness.hpp"
#include "test_near.hpp"
using namespace gfx;

namespace {
// a shape filled non-zero takes the direct rows, and even-odd doesn't: where nothing
// overlaps the two are the same picture
template <typename P, typename Color, typename Shape>
bool same_both_ways(const Shape& shape, Color ink, const srect16& clip) {
    static static_bitmap<P, 160, 90> a, b;
    for (uint16_t y = 0; y < 90; ++y)
        for (uint16_t x = 0; x < 160; ++x) {
            const P bg = convert<P>(rgb_pixel<24>(uint8_t(x / 9 * 14), uint8_t(y * 2), uint8_t((x + y) & 0xF0)));
            (void)a.point(point16(x, y), bg);
            (void)b.point(point16(x, y), bg);
        }
    draw_cache cache(default_allocator());
    if (draw::rasterize(a, shape, ink, fill_rule::non_zero, cache, clip) != gfx_result::success) return false;
    if (draw::rasterize(b, shape, ink, fill_rule::even_odd, cache, clip) != gfx_result::success) return false;
    return test::near_pixels(a, b, 2);
}
template <typename P>
bool rows_match() {
    const srect16 clips[] = {srect16(0, 0, 159, 89), srect16(20, 30, 90, 50), srect16(37, 11, 60, 80), srect16(5, 40, 158, 40)};
    const rgba_pixel<32> inks[] = {rgba_pixel<32>(200, 90, 30, 255), rgba_pixel<32>(20, 190, 230, 130)};
    for (const srect16& c : clips) {
        for (const auto& ink : inks) {
            // under and over the 32 columns that split the two kinds of row
            const srect16 boxes[] = {srect16(36, 28, 51, 43), srect16(30, 30, 61, 48), srect16(30, 30, 62, 48), srect16(3, 5, 150, 85), srect16(-20, -9, 40, 95)};
            for (const srect16& r : boxes) {
                if (!same_both_ways<P>(ellipse_edges(r), ink, c)) return false;
                if (!same_both_ways<P>(rounded_rectangle_edges(r, 7), ink, c)) return false;
            }
        }
    }
    return true;
}
template <typename P>
int picture_of(P* out, const text_info& info, const text_layout& layout, bool strips, int down) {
    bitmap<P> b(size16(200, 160), out);
    b.fill(convert<P>(color<rgb_pixel<24>>::white));
    font_glyph_cache glyphs;
    const P ink = convert<P>(color<rgb_pixel<24>>::dark_blue);
    const srect16 r(6, 4, 190, 152);
    if (!strips) return int(draw::fast_text(b, r, info, layout, ink, glyphs));
    for (int y = 0; y < 160; y += down) {
        for (int x = 0; x < 200; x += 67) {
            const gfx_result res = draw::fast_text(b, r, info, layout, ink, glyphs, srect16(int16_t(x), int16_t(y), int16_t(x + 66), int16_t(y + down - 1)));
            if (res != gfx_result::success) return int(res);
        }
    }
    return 0;
}
}  // namespace

TEST(direct_rows_match_the_sweep) {
    CHECK(rows_match<rgb_pixel<16>>());
    CHECK((rows_match<rgb_pixel<16, endian::big>>()));
    CHECK(rows_match<rgb_pixel<24>>());
    CHECK(rows_match<rgb666_pixel<>>());
    CHECK(rows_match<rgba_pixel<32>>());
    CHECK((rows_match<argb_pixel<32, endian::big>>()));
    CHECK(rows_match<gsc_pixel<8>>());
    CHECK(rows_match<gsc_pixel<4>>());
    CHECK(rows_match<gsc_pixel<1>>());
}

// drawn a tile at a time, as a back buffer is, text is the same as drawn whole
TEST(text_in_strips_matches_whole) {
    static rgb_pixel<16> whole[200 * 160], strips[200 * 160];
    const char* const words = "Lines, wrapped:\nT\xC3\xA9l\xC3\xA9vision & AVATAR (jgpqy) go on until the box is full, and a little more than that "
                              "so that some of it is cut off.\n\nThe end, after an empty line, goes here. And more. And more.";
    const_buffer_stream fs(test_fonts::fixed_fon, sizeof(test_fonts::fixed_fon)), ts(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf));
    win_font_decoder fd(fs);
    ttf_font_decoder td(ts);
    const bool opened = fd.initialize() == gfx_result::success && td.initialize() == gfx_result::success;
    CHECK(opened);
    if (!opened) return;
    raster_font fon(fd);
    vector_font ttf(td);
    const text_info infos[] = {text_info(words, fon, 13), text_info(words, ttf, ttf.em_size(15))};
    const text_justify places[] = {text_justify::top_left, text_justify::center, text_justify::bottom_right};
    for (const text_info& info : infos) {
        for (const text_justify j : places) {
            for (int rot = 0; rot < 8; ++rot) {
                for (const text_wrap w : {text_wrap::word, text_wrap::none}) {
                    const default_text_layout layout(j, w, rotation(rot));
                    CHECK(picture_of(whole, info, layout, false, 0) == 0);
                    CHECK(picture_of(strips, info, layout, true, 16) == 0);
                    CHECK(memcmp(whole, strips, sizeof(whole)) == 0);
                }
            }
        }
    }
}

// a gradient straight across or straight down takes shortcuts a slightly tilted one can't
TEST(gradient_rows_match_the_plain_way) {
    static const gradient_stop<rgba_pixel<32>> opaque[] = {{0, rgba_pixel<32>(250, 20, 0, 255)}, {1, rgba_pixel<32>(0, 60, 250, 255)}};
    static const gradient_stop<rgba_pixel<32>> clear[] = {{0, rgba_pixel<32>(250, 20, 0, 255)}, {1, rgba_pixel<32>(0, 60, 250, 30)}};
    using p = rgb_pixel<16>;
    static static_bitmap<p, 120, 80> a, b;
    for (int k = 0; k < 4; ++k) {
        const scalar_point to = k & 1 ? scalar_point(4, 76) : scalar_point(116, 4);
        const linear_gradient<rgba_pixel<32>> g = k & 2 ? linear_gradient<rgba_pixel<32>>(scalar_point(4, 4), to, clear) : linear_gradient<rgba_pixel<32>>(scalar_point(4, 4), to, opaque);
        a.fill(color<p>::gold);
        b.fill(color<p>::gold);
        draw_cache cache(default_allocator());
        CHECK(draw::filled_rounded_rectangle(a, srect16(4, 4, 116, 76), g, 12, cache) == gfx_result::success);
        // a column at a time: runs too short for the shortcuts
        for (int16_t x = 0; x < 120; ++x) (void)draw::filled_rounded_rectangle(b, srect16(4, 4, 116, 76), g, 12, cache, srect16(x, 0, x, 79));
        CHECK(test::near_pixels(a, b));
    }
}

// a cache is asked for what a shape's edges take, not for what a band of its cells would
TEST(cache_growth_is_modest) {
    static static_bitmap<rgb_pixel<16>, 320, 240> b;
    static spoint16 zig[101];
    for (int i = 0; i < 101; ++i) zig[i] = spoint16(int16_t(9 + i * 3), int16_t((i & 1) ? 20 : 220));
    draw_cache cache(default_allocator());
    CHECK(draw::polyline(b, const_spath16(zig), color<rgb_pixel<16>>::white, 4, line_cap::butt, line_join::bevel, 4, cache) == gfx_result::success);
    CHECK(cache.size() < 32768);
}
