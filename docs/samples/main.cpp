// Draws the pictures in docs/images. Each function here is one picture, named as its file is.
//
//   gfx3_doc_samples [name]      all of them, or just one
#include <stdio.h>
#include <string.h>

#include <gfx.hpp>

#include "png_out.hpp"

using namespace gfx;

#define FONT_FILE(name) GFX3_DOC_ASSETS "/test_fonts/" name
#define IMAGE_FILE(name) GFX3_DOC_ASSETS "/test_images/" name

using pixel_t = rgb_pixel<24>;
using rgba = rgba_pixel<32>;
using canvas_t = bitmap<pixel_t>;
using ink = color<pixel_t>;

static const pixel_t paper(250, 250, 252), panel(236, 239, 245), rule(205, 211, 222), dark(38, 44, 58), blue(48, 104, 216), red(214, 66, 72), green(40, 150, 110), gold(236, 170, 40);

static int failures = 0;
static void check(gfx_result r, const char* what) {
    if (r != gfx_result::success) {
        printf("  %s: failed (%d)\n", what, int(r));
        ++failures;
    }
}
#define DRAW(...) check(__VA_ARGS__, #__VA_ARGS__)

// the label font, and a cache for its glyphs
struct face final {
    file_stream file;
    ttf_font_decoder decoder;
    vector_font font;
    explicit face(const char* path, size_t index = 0) : file(path), decoder(file, index), font(decoder) { DRAW(decoder.initialize()); }
};
static face& regular() {
    static face f(FONT_FILE("Poppins.ttc"), 0);
    return f;
}
static face& bold() {
    static face f(FONT_FILE("Poppins.ttc"), 1);
    return f;
}
static font_glyph_cache glyphs;
static draw_cache cache(default_allocator());

template <typename Destination>
static void label(Destination& dst, const char* text, const srect16& r, text_justify justify = text_justify::center, coord size = 18, pixel_t color = dark) {
    DRAW(draw::fast_text(dst, r, text_info(text, regular().font, size), default_text_layout(justify), color, glyphs));
}

// ---- pictures ----

static void hello(canvas_t& dst) {
    const srect16 all(dst.bounds());
    const gradient_stop<pixel_t> sky[] = {{0.0f, ink::midnight_blue}, {1.0f, ink::dark_slate_blue}};
    DRAW(draw::filled_rectangle(dst, all, linear_gradient(point16(0, 0), point16(0, all.height()), sky)));
    const srect16 card = srect16(0, 0, 259, 109).center(all);
    DRAW(draw::shadow(dst, card, rgba(0, 0, 0, 140), 18, shadow_style({0, 6}, 18)));
    DRAW(draw::filled_rounded_rectangle(dst, card, ink::white, 18));
    DRAW(draw::text(dst, card, text_info("hello, gfx", regular().font, 48), default_text_layout(text_justify::center), ink::royal_blue));
}

static void shapes(canvas_t& dst) {
    const spoint16 star[] = {{45, 4}, {56, 34}, {88, 34}, {62, 53}, {72, 84}, {45, 65}, {18, 84}, {28, 53}, {2, 34}, {34, 34}};
    static const char* const names[] = {"rectangle", "rounded_rectangle", "ellipse", "arc", "polygon"};
    for (int i = 0; i < 5; ++i) {
        const int16_t x = int16_t(20 + i * 124);
        const srect16 top(x, 12, int16_t(x + 89), 101), bottom = top.offset(0, 104);
        const matrix at_top = matrix::create_translate(x, 12), at_bottom = matrix::create_translate(x, 116);
        const stroke_style pen(5, line_cap::round, line_join::round);
        switch (i) {
            case 0:
                DRAW(draw::filled_rectangle(dst, top.inflate(-2, -10), blue));
                DRAW(draw::rectangle(dst, bottom.inflate(-2, -10), blue, 5));
                break;
            case 1:
                DRAW(draw::filled_rounded_rectangle(dst, top.inflate(-2, -10), green, 18));
                DRAW(draw::rounded_rectangle(dst, bottom.inflate(-2, -10), green, 18, 5));
                break;
            case 2:
                DRAW(draw::filled_ellipse(dst, top.inflate(-2, -10), red));
                DRAW(draw::ellipse(dst, bottom.inflate(-2, -10), red, 5));
                break;
            case 3:
                DRAW(draw::filled_arc(dst, top.inflate(-4, -4), gold, -210, 30));
                DRAW(draw::arc(dst, bottom.inflate(-4, -4), gold, -210, 30, 10, line_cap::round));
                break;
            default:
                DRAW(draw::filled_polygon(dst, star, dark, fill_rule::non_zero, at_top));
                DRAW(draw::polygon(dst, star, dark, pen, at_bottom));
                break;
        }
        label(dst, names[i], srect16(int16_t(x - 17), 212, int16_t(x + 107), 235), text_justify::center, 17);
    }
}

// draws small, then enlarges it so that the pixels show
template <typename Fn>
static void enlarged(canvas_t& dst, const srect16& to, size16 size, Fn draw_it) {
    canvas_t small = create_bitmap<pixel_t>(size);
    small.fill(ink::white);
    draw_it(small);
    DRAW(draw::copy(dst, spoint16(0, 0), small, copy_mode::blend, matrix::create_fit_to(ssize16(size), to), resample_mode::nearest));
    free_bitmap(small);
}

static void fast_and_smooth(canvas_t& dst) {
    for (int i = 0; i < 2; ++i) {
        const srect16 to(int16_t(16 + i * 312), 12, int16_t(16 + i * 312 + 295), 175);
        enlarged(dst, to, size16(74, 41), [&](canvas_t& s) {
            const srect16 circle(2, 3, 34, 35), box(56, 6, 70, 34);
            const srect16 line(37, 34, 53, 5);
            if (i == 0) {
                DRAW(draw::fast_filled_ellipse(s, circle, blue));
                DRAW(draw::fast_line(s, line, dark));
                DRAW(draw::fast_rounded_rectangle(s, box, red, 6));
            } else {
                DRAW(draw::filled_ellipse(s, circle, blue));
                DRAW(draw::line(s, line, dark));
                DRAW(draw::rounded_rectangle(s, box, red, 6));
            }
        });
        DRAW(draw::fast_rectangle(dst, to, rule));
        label(dst, i ? "draw::filled_ellipse, line, ..." : "draw::fast_filled_ellipse, fast_line, ...", srect16(to.x1, 180, to.x2, 204));
    }
}

static void strokes(canvas_t& dst) {
    static const char* const caps[] = {"line_cap::butt", "line_cap::square", "line_cap::round"};
    static const char* const joins[] = {"line_join::miter", "line_join::bevel", "line_join::round"};
    static const line_cap cap[] = {line_cap::butt, line_cap::square, line_cap::round};
    static const line_join join[] = {line_join::miter, line_join::bevel, line_join::round};
    for (int i = 0; i < 3; ++i) {
        const int16_t x = int16_t(20 + i * 208);
        const spoint16 bend[] = {{int16_t(x + 30), 140}, {int16_t(x + 92), 88}, {int16_t(x + 154), 140}};
        const srect16 line(int16_t(x + 30), 24, int16_t(x + 154), 24);
        DRAW(draw::line(dst, line, blue, 20, cap[i]));
        DRAW(draw::line(dst, line, ink::white));
        label(dst, caps[i], srect16(x, 36, int16_t(x + 184), 56), text_justify::center, 16);
        DRAW(draw::polyline(dst, bend, green, 20, cap[i], join[i]));
        DRAW(draw::polyline(dst, bend, ink::white));
        label(dst, joins[i], srect16(x, 156, int16_t(x + 184), 176), text_justify::center, 16);
    }
    static const int16_t dashes[] = {18, 10}, dots[] = {0, 12}, mixed[] = {24, 8, 4, 8};
    DRAW(draw::line(dst, srect16(30, 200, 210, 200), red, stroke_style(5).dashed(dashes)));
    DRAW(draw::line(dst, srect16(30, 218, 210, 218), red, stroke_style(6, line_cap::round).dashed(dots)));
    DRAW(draw::rounded_rectangle(dst, srect16(240, 194, 400, 224), red, 12, stroke_style(3).dashed(mixed)));
    label(dst, "stroke_style(5).dashed(...)", srect16(410, 196, 630, 222), text_justify::center_left, 16);
}

static void paints(canvas_t& dst) {
    static const gradient_stop<pixel_t> stops[] = {{0.0f, blue}, {0.5f, pixel_t(240, 200, 90)}, {1.0f, red}};
    static const char* const names[] = {"linear_gradient", "radial_gradient", "conic_gradient", "texture"};
    file_stream file(IMAGE_FILE("photo.jpg"));
    jpg_image_decoder decoder(file);
    DRAW(decoder.initialize());
    canvas_t photo = create_bitmap<pixel_t>(size16(160, 120));
    DRAW(draw::fast_image(photo, spoint16(0, 0), raster_image(decoder), 0.5f));
    for (int i = 0; i < 4; ++i) {
        const int16_t x = int16_t(16 + i * 156);
        const srect16 r(x, 12, int16_t(x + 139), 131);
        const spoint16 center(int16_t(x + 70), 72);
        switch (i) {
            case 0: DRAW(draw::filled_rounded_rectangle(dst, r, linear_gradient(r.top_left(), r.bottom_right(), stops), 20)); break;
            case 1: DRAW(draw::filled_rounded_rectangle(dst, r, radial_gradient(center, 75, stops), 20)); break;
            case 2: DRAW(draw::arc(dst, r.inflate(-22, -12), conic_gradient(center, 135, stops), 135, 405, 22)); break;
            default: DRAW(draw::filled_rounded_rectangle(dst, r, texture(photo, r.top_left()), 20)); break;
        }
        label(dst, names[i], srect16(x, 136, r.x2, 158), text_justify::center, 17);
    }
    static const spread_method spreads[] = {spread_method::pad, spread_method::repeat, spread_method::reflect, spread_method::none};
    static const char* const spread_names[] = {"spread_method::pad", "::repeat", "::reflect", "::none"};
    for (int i = 0; i < 4; ++i) {
        const int16_t x = int16_t(16 + i * 156);
        const srect16 r(x, 172, int16_t(x + 139), 211);
        DRAW(draw::filled_rectangle(dst, r, linear_gradient(spoint16(int16_t(x + 50), 0), spoint16(int16_t(x + 90), 0), stops, spreads[i])));
        DRAW(draw::fast_rectangle(dst, r, rule));
        label(dst, spread_names[i], srect16(x, 214, r.x2, 236), text_justify::center, 17);
    }
    free_bitmap(photo);
}

static void shadows(canvas_t& dst) {
    dst.fill(panel);
    static const char* const names[] = {"blur 6", "blur 20", "spread 6", "as_inset()", "any shape"};
    const rgba shade(20, 30, 60, 130);
    for (int i = 0; i < 5; ++i) {
        const int16_t x = int16_t(26 + i * 124);
        const srect16 r(x, 22, int16_t(x + 87), 99);
        if (i < 4) {
            shadow_style style({0, 4}, i == 1 ? 20 : i == 2 ? 10 : 6, i == 2 ? 6 : 0);
            if (i == 3) {
                DRAW(draw::filled_rounded_rectangle(dst, r, paper, 14));
                DRAW(draw::shadow(dst, r, shade, 14, shadow_style({0, 4}, 10).as_inset()));
            } else {
                DRAW(draw::shadow(dst, r, shade, 14, style));
                DRAW(draw::filled_rounded_rectangle(dst, r, paper, 14));
            }
        } else {
            geometry heart(default_allocator());
            DRAW(heart.move_to(44, 80));
            DRAW(heart.cubic_to(-30, 30, 14, -20, 44, 18));
            DRAW(heart.cubic_to(74, -20, 118, 30, 44, 80));
            const matrix at = matrix::create_translate(r.x1, r.y1);
            DRAW(draw::shadow(dst, transform(heart, at), shade, shadow_style({0, 5}, 10)));
            DRAW(draw::filled_path(dst, heart, red, fill_rule::non_zero, at));
        }
        label(dst, names[i], srect16(int16_t(x - 16), 122, int16_t(x + 104), 146), text_justify::center, 17);
    }
}

static void dithering(canvas_t& dst) {
    using epd_palette = ega_palette<rgb_pixel<24>>;
    static const epd_palette palette;
    file_stream file(IMAGE_FILE("photo.jpg"));
    jpg_image_decoder decoder(file);
    DRAW(decoder.initialize());
    const raster_image photo(decoder);
    static const char* const names[] = {"nearest color", "dither(photo)", "floyd_steinberg"};
    for (int row = 0; row < 2; ++row) {
        for (int i = 0; i < 3; ++i) {
            const spoint16 at(int16_t(16 + i * 208), int16_t(12 + row * 156));
            const matrix half = matrix::create_scale(0.6f, 0.6f);
            auto draw_on = [&](auto& epd) {
                if (i == 0) DRAW(draw::image(epd, spoint16(0, 0), photo, half));
                if (i == 1) DRAW(draw::image(epd, spoint16(0, 0), dither(photo), half));
                if (i == 2) DRAW(draw::image(epd, spoint16(0, 0), dither<dither_mode::floyd_steinberg>(photo), half, resample_mode::automatic, cache));
                DRAW(draw::copy(dst, at, epd));
            };
            if (row == 0) {
                auto epd = create_bitmap<indexed_pixel<4>, epd_palette>(size16(192, 144), default_allocator(), &palette);
                draw_on(epd);
                free_bitmap(epd);
            } else {
                auto epd = create_bitmap<gsc_pixel<1>>(size16(192, 144));
                draw_on(epd);
                free_bitmap(epd);
            }
            if (row) label(dst, names[i], srect16(at.x, 316, int16_t(at.x + 191), 340));
        }
    }
}

static void transforms(canvas_t& dst) {
    static const int16_t dashes[] = {3, 3};
    static const char* const names[] = {"identity", "create_rotate(20, c)", "create_scale(1.3, 0.7)", "create_skew_x(-20)", "one matrix, whole card"};
    static const gradient_stop<pixel_t> stops[] = {{0.0f, blue}, {1.0f, pixel_t(140, 90, 220)}};
    for (int i = 0; i < 5; ++i) {
        const int16_t x = int16_t(i * 128);
        surface<canvas_t> cell(dst, srect16(x, 0, int16_t(x + 127), 149));
        const srect16 r(24, 44, 103, 103);
        const spoint16 c(64, 74);
        // about the center: move it to the origin, transform, and move back
        const matrix to_origin = matrix::create_translate(-64, -74), back = matrix::create_translate(64, 74);
        matrix m;
        if (i == 1) m = matrix::create_rotate(20, c);
        if (i == 2) m = to_origin * matrix::create_scale(1.3f, 0.7f) * back;
        if (i == 3) m = to_origin * matrix::create_skew_x(-20) * back;
        if (i == 4) m = to_origin * matrix::create_scale(1.1f, 1.1f) * matrix::create_rotate(-25) * back;
        DRAW(draw::filled_rounded_rectangle(cell, r, linear_gradient(r.top_left(), r.bottom_left(), stops), 10, m));
        DRAW(draw::rounded_rectangle(cell, r, dark, 10, 2, m));
        DRAW(draw::text(cell, r, text_info("Aa", bold().font, 44), default_text_layout(text_justify::center), ink::white, m));
        if (i) DRAW(draw::rounded_rectangle(cell, r, rule, 10, stroke_style(1).dashed(dashes)));
    }
    for (int i = 0; i < 5; ++i) label(dst, names[i], srect16(int16_t(i * 128), 150, int16_t(i * 128 + 127), 190), text_justify::top_center, 15);
}

static void surfaces(canvas_t& dst) {
    static const char* const names[] = {"a surface in a panel", "scrolled, with no clip", "scrolled, clipped to the panel"};
    for (int i = 0; i < 3; ++i) {
        const int16_t x = int16_t(20 + i * 210);
        const srect16 box(x, 14, int16_t(x + 179), 113);
        DRAW(draw::filled_rectangle(dst, box, panel));
        DRAW(draw::rectangle(dst, box, rule));
        const srect16 at = srect16(0, 0, 119, 43).offset(int16_t(x + 30), int16_t(i == 0 ? 42 : 91));
        // the same drawing each time: only where the surface is, and its clip, are different
        surface<canvas_t> button = i == 2 ? surface<canvas_t>(dst, at, box) : surface<canvas_t>(dst, at);
        DRAW(draw::filled_rounded_rectangle(button, button.bounds(), blue, 10));
        DRAW(draw::text(button, srect16(button.bounds()), text_info("Button", bold().font, 22), default_text_layout(text_justify::center), ink::white));
        label(dst, names[i], srect16(int16_t(x - 15), 142, int16_t(x + 194), 164), text_justify::center, 16);
    }
}

static void clips(canvas_t& dst) {
    file_stream file(IMAGE_FILE("photo.jpg"));
    jpg_image_decoder decoder(file);
    DRAW(decoder.initialize());
    const raster_image photo(decoder);
    static const char* const names[] = {"srect16", "rounded_rectangle_edges", "a path", "text_edges", "transform(shape, m)"};
    for (int i = 0; i < 5; ++i) {
        const int16_t x = int16_t(i * 128);
        surface<canvas_t> cell(dst, srect16(x, 0, int16_t(x + 127), 107));
        const spoint16 at(-16, -6);
        const matrix half = matrix::create_scale(0.5f, 0.5f);
        const resample_mode how = resample_mode::automatic;
        const srect16 r(12, 12, 115, 95);
        // where the picture would be without the clip
        DRAW(draw::image(cell, at, photo, uint8_t(40), half));
        if (i == 0) DRAW(draw::image(cell, at, photo, half, how, r));
        if (i == 1) DRAW(draw::image(cell, at, photo, half, how, clip_to(rounded_rectangle_edges(r, 24))));
        if (i == 2) {
            const spoint16 star[] = {{64, 4}, {80, 38}, {118, 42}, {90, 68}, {98, 104}, {64, 86}, {30, 104}, {38, 68}, {10, 42}, {48, 38}};
            DRAW(draw::image(cell, at, photo, half, how, clip_to(const_spath16(star))));
        }
        if (i == 3) {
            const text_info info("gfx", bold().font, 86);
            const default_text_layout layout(text_justify::center, text_wrap::none);
            DRAW(draw::image(cell, at, photo, half, how, clip_to(text_edges(srect16(0, 0, 127, 107), info, layout))));
        }
        if (i == 4) DRAW(draw::image(cell, at, photo, half, how, clip_to(transform(ellipse_edges(srect16(14, 30, 113, 77)), matrix::create_rotate(-35, spoint16(64, 54))))));
    }
    for (int i = 0; i < 5; ++i) label(dst, names[i], srect16(int16_t(i * 128 - 6), 110, int16_t(i * 128 + 133), 150), text_justify::top_center, 14);
}

// counts and marks an edge source's lines
struct edge_marks final {
    canvas_t& dst;
    const matrix& m;
    int count;
    bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        (void)x0;
        (void)y0;
        fixed16_16 x, y;
        m.map(fixed16_16::from_raw(x1 * 256), fixed16_16::from_raw(y1 * 256), &x, &y);
        const float fx = x.to_float(), fy = y.to_float();
        DRAW(draw::filled_ellipse(dst, rectr(fx - 3, fy - 3, fx + 2, fy + 2), red));
        ++count;
        return true;
    }
};

static void flattening(canvas_t& dst) {
    geometry blob(default_allocator());
    DRAW(blob.move_to(0.5f, 3));
    DRAW(blob.cubic_to(0.5f, 0, 5.5f, 0, 5.5f, 2.5f));
    DRAW(blob.cubic_to(5.5f, 4, 7.5f, 4, 7.5f, 2.5f));
    DRAW(blob.cubic_to(8.5f, 6.5f, 0.5f, 7, 0.5f, 3));
    DRAW(blob.close());
    const char* names[] = {"flattened for 1x, drawn at 24x", "flattened for 24x, drawn at 24x", "flatten_edges() for 1x, drawn at 24x"};
    for (int i = 0; i < 3; ++i) {
        const matrix m = matrix::create_scale(24, 24) * matrix::create_translate(10 + i * 213, 6);
        edge_list lines(default_allocator());
        if (i < 2) {
            DRAW(lines.flatten(blob, i ? 24 : 1));
            DRAW(draw::rasterize(dst, lines, pixel_t(150, 180, 235), fill_rule::non_zero, m));
            edge_marks marks{dst, m, 0};
            lines.edges(marks);
            char text[40];
            snprintf(text, sizeof(text), "%d lines, %d bytes", marks.count, int(lines.size_bytes()));
            label(dst, text, srect16(int16_t(i * 213), 184, int16_t(i * 213 + 212), 204), text_justify::center, 16);
        } else {
            const auto shape = flatten_edges(blob, lines);
            DRAW(draw::rasterize(dst, shape, pixel_t(150, 180, 235), fill_rule::non_zero, m));
            label(dst, "streams the curves again", srect16(426, 184, 638, 204), text_justify::center, 16);
        }
        label(dst, names[i], srect16(int16_t(i * 213), 162, int16_t(i * 213 + 212), 182), text_justify::center, 14);
    }
}

static void raster_and_vector_fonts(canvas_t& dst) {
    file_stream fon(FONT_FILE("fixed.fon")), vlw(FONT_FILE("NotoSansBold15.vlw"));
    win_font_decoder fon_decoder(fon);
    vlw_font_decoder vlw_decoder(vlw);
    DRAW(fon_decoder.initialize());
    DRAW(vlw_decoder.initialize());
    raster_font fixed(fon_decoder), noto(vlw_decoder);
    fixed.interpolation(resample_mode::nearest);
    const font* const fonts[] = {&fixed, &noto, &regular().font};
    static const char* const names[] = {".fon: 1 bit, 13 pixels", ".vlw: 8 bits, 1 size", ".ttf / .otf: outlines"};
    for (int i = 0; i < 3; ++i) {
        const int16_t x = int16_t(12 + i * 212);
        const fixed24_8 own = i < 2 ? fonts[i]->size_at(0) : fixed24_8(20);
        const default_text_layout layout(text_justify::center_left, text_wrap::none);
        DRAW(draw::fast_text(dst, srect16(x, 8, int16_t(x + 195), 33), text_info("Its own size, 123", *fonts[i], own), layout, dark));
        DRAW(draw::fast_text(dst, srect16(x, 32, int16_t(x + 195), 117), text_info("Rag", *fonts[i], 78), layout, blue));
        const matrix turn = matrix::create_rotate(-8, spoint16(int16_t(x + 98), 150));
        DRAW(draw::text(dst, srect16(x, 130, int16_t(x + 195), 165), text_info("Turned text", *fonts[i], 26), layout, green, turn));
        label(dst, names[i], srect16(x, 186, int16_t(x + 195), 208), text_justify::center_left, 16);
    }
}

static void text_layouts(canvas_t& dst) {
    const text_info info("Words wrap where they have to.", regular().font, 19);
    static const text_justify justify[] = {text_justify::top_left, text_justify::center, text_justify::bottom_right};
    static const char* const names[] = {"top_left", "center", "bottom_right"};
    for (int i = 0; i < 3; ++i) {
        const srect16 r(int16_t(12 + i * 142), 10, int16_t(12 + i * 142 + 129), 99);
        DRAW(draw::fast_filled_rectangle(dst, r, panel));
        DRAW(draw::fast_text(dst, r, info, default_text_layout(justify[i]), dark, glyphs));
        label(dst, names[i], srect16(r.x1, 102, r.x2, 122), text_justify::center, 16);
    }
    const rotation turns[] = {rotation::rotate90, rotation::rotate270};
    for (int i = 0; i < 2; ++i) {
        const srect16 r(int16_t(440 + i * 46), 10, int16_t(440 + i * 46 + 37), 99);
        DRAW(draw::fast_filled_rectangle(dst, r, panel));
        DRAW(draw::fast_text(dst, r, text_info("Turned", regular().font, 22), default_text_layout(text_justify::center, text_wrap::word, turns[i]), dark, glyphs));
    }
    label(dst, "rotate90, 270", srect16(430, 102, 536, 122), text_justify::center, 15);
    const srect16 fit(540, 10, 629, 99);
    DRAW(draw::fast_filled_rectangle(dst, fit, panel));
    DRAW(draw::fast_text(dst, fit, text_info("Fits", regular().font), default_text_layout(text_justify::center), dark, glyphs));
    label(dst, "font_size 0", srect16(540, 102, 629, 122), text_justify::center, 16);
}

static void text_effects(canvas_t& dst) {
    static const gradient_stop<pixel_t> stops[] = {{0.0f, red}, {0.5f, gold}, {1.0f, green}};
    static const char* const names[] = {"a gradient paint", "stroke(text_edges(...))", "draw::shadow()"};
    const default_text_layout layout(text_justify::center, text_wrap::none);
    for (int i = 0; i < 3; ++i) {
        const srect16 r(int16_t(8 + i * 212), 4, int16_t(8 + i * 212 + 199), 93);
        const text_info info("Quick", bold().font, 74);
        const text_edges edges(r, info, layout);
        if (i == 0) DRAW(draw::text(dst, r, info, layout, linear_gradient(r.top_left(), r.top_right(), stops)));
        if (i == 1) DRAW(draw::rasterize(dst, stroke(edges, stroke_style(2, line_cap::butt, line_join::round)), blue));
        if (i == 2) {
            DRAW(draw::shadow(dst, edges, rgba(20, 30, 60, 170), shadow_style({3, 5}, 7)));
            DRAW(draw::text(dst, r, info, layout, blue));
        }
        label(dst, names[i], srect16(r.x1, 96, r.x2, 120), text_justify::center, 17);
    }
}

static void raster_and_vector_images(canvas_t& dst) {
    // the same picture both ways: the svg drawn once into 24x24 pixels, and as it is
    file_stream file(IMAGE_FILE("dial.svg"));
    svg_image_decoder decoder(file);
    DRAW(decoder.initialize());
    const vector_image dial(decoder);
    canvas_t small = create_bitmap<pixel_t>(dial.dimensions());
    small.fill(paper);
    DRAW(draw::fast_image(small, spoint16(0, 0), dial));
    const srect16 at[] = {srect16(20, 18, 187, 185), srect16(226, 18, 393, 185), srect16(432, 18, 599, 185)};
    DRAW(draw::copy(dst, spoint16(0, 0), small, copy_mode::blend, matrix::create_fit_to(ssize16(24, 24), at[0]), resample_mode::nearest));
    DRAW(draw::copy(dst, spoint16(0, 0), small, copy_mode::blend, matrix::create_fit_to(ssize16(24, 24), at[1]), resample_mode::bicubic));
    DRAW(draw::fast_image(dst, at[2].top_left(), dial, 7));
    label(dst, "pixels, nearest", srect16(20, 192, 187, 214), text_justify::center, 17);
    label(dst, "pixels, bicubic", srect16(226, 192, 393, 214), text_justify::center, 17);
    label(dst, "vector_image, scale 7", srect16(422, 192, 609, 214), text_justify::center, 17);
    free_bitmap(small);
}

static void icons(canvas_t& dst) {
    // an 8-bit alpha map, drawn here rather than loaded
    static static_bitmap<alpha_pixel<8>, 72, 72> bell;
    geometry g(default_allocator());
    DRAW(g.move_to(12, 54));
    DRAW(g.cubic_to(20, 46, 16, 14, 36, 12));
    DRAW(g.cubic_to(56, 14, 52, 46, 60, 54));
    DRAW(g.close());
    DRAW(g.circle(36, 10, 5));
    DRAW(g.rectangle(28, 58, 16, 8, 6, 6));
    DRAW(draw::filled_path(bell, g, alpha_pixel<8>(255)));
    static const gradient_stop<pixel_t> stops[] = {{0.0f, red}, {1.0f, gold}};
    static const char* const names[] = {"fast_icon", "rotation::rotate90", "a gradient", "a matrix", "invert"};
    for (int i = 0; i < 5; ++i) {
        const int16_t x = int16_t(28 + i * 124);
        const spoint16 at(x, 12);
        if (i == 0) DRAW(draw::fast_icon(dst, at, bell, blue));
        if (i == 1) DRAW(draw::fast_icon(dst, at, bell, green, rotation::rotate90));
        if (i == 2) DRAW(draw::icon(dst, at, bell, linear_gradient(spoint16(0, 20), spoint16(0, 80), stops)));
        if (i == 3) DRAW(draw::icon(dst, at, bell, dark, matrix::create_rotate(25, spoint16(int16_t(x + 36), 48))));
        if (i == 4) DRAW(draw::fast_icon(dst, at, bell, blue, rotation::none, true));
        label(dst, names[i], srect16(int16_t(x - 24), 90, int16_t(x + 95), 112), text_justify::center, 15);
    }
}

static void resampling(canvas_t& dst) {
    file_stream file(IMAGE_FILE("photo.jpg"));
    jpg_image_decoder decoder(file);
    DRAW(decoder.initialize());
    canvas_t small = create_bitmap<pixel_t>(size16(40, 30));
    DRAW(draw::fast_image(small, spoint16(0, 0), raster_image(decoder), 0.125f));
    static const resample_mode modes[] = {resample_mode::nearest, resample_mode::bilinear, resample_mode::bicubic};
    static const char* const names[] = {"nearest", "bilinear", "bicubic"};
    for (int i = 0; i < 3; ++i) {
        const srect16 to(int16_t(12 + i * 210), 12, int16_t(12 + i * 210 + 195), 158);
        DRAW(draw::copy(dst, spoint16(0, 0), small, copy_mode::blend, matrix::create_fit_to(ssize16(40, 30), to), modes[i]));
        label(dst, names[i], srect16(to.x1, 162, to.x2, 184), text_justify::center, 17);
    }
    free_bitmap(small);
}

struct picture final {
    const char* name;
    uint16_t width, height;
    void (*draw)(canvas_t&);
};
static const picture pictures[] = {{"hello", 320, 180, hello},
                                   {"shapes", 640, 240, shapes},
                                   {"fast_and_smooth", 640, 210, fast_and_smooth},
                                   {"strokes", 640, 236, strokes},
                                   {"paints", 640, 244, paints},
                                   {"shadows", 640, 154, shadows},
                                   {"dithering", 640, 344, dithering},
                                   {"transforms", 640, 192, transforms},
                                   {"surfaces", 640, 172, surfaces},
                                   {"clips", 640, 146, clips},
                                   {"flattening", 640, 210, flattening},
                                   {"raster_and_vector_fonts", 640, 214, raster_and_vector_fonts},
                                   {"text_layouts", 640, 128, text_layouts},
                                   {"text_effects", 640, 126, text_effects},
                                   {"raster_and_vector_images", 640, 220, raster_and_vector_images},
                                   {"icons", 640, 118, icons},
                                   {"resampling", 640, 190, resampling}};

int main(int argc, char** argv) {
    for (const picture& p : pictures) {
        if (argc > 1 && strcmp(argv[1], p.name) != 0) continue;
        canvas_t dst = create_bitmap<pixel_t>(size16(p.width, p.height));
        if (!dst.initialized()) return 1;
        dst.fill(paper);
        p.draw(dst);
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s.png", GFX3_DOC_IMAGES, p.name);
        const bool ok = docs::png_writer::write(path, p.width, p.height, [&](int x, int y) {
            const pixel_t px = dst.point(point16(uint16_t(x), uint16_t(y)));
            return uint32_t(px.logical_value());
        });
        printf("%s: %s\n", p.name, ok ? "ok" : "couldn't write it");
        if (!ok) ++failures;
        free_bitmap(dst);
    }
    return failures ? 1 : 0;
}
