// session 25: the SVG decoder, and what a vector font's drop shadow looks like
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "../data/test_fonts.hpp"
#include "../data/test_images.hpp"
#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;

namespace {
using rgb24 = rgb_pixel<24, endian::big>;
using rgba = rgba_pixel<32>;
constexpr int W = 320, H = 240;
uint8_t g_1[W * H * 4], g_2[W * H * 4];

struct opened final {
    std::string text;
    const_buffer_stream in;
    stats_allocator heap, fonts;
    svg_image_decoder decoder;
    vector_image img;
    gfx_result result;
    explicit opened(const std::string& svg)
        : text(svg), in(reinterpret_cast<const uint8_t*>(text.data()), text.size()), heap(default_allocator()), fonts(default_allocator()), decoder(in, heap, fonts), img(decoder, heap),
          result(gfx_result::success) {
        decoder.enable_embedded_fonts();
        decoder.enable_embedded_raster_fonts();
        decoder.enable_embedded_images();
        result = decoder.initialize();
    }
};
std::string svg(const std::string& inside, const char* size = "width='100' height='80'") {
    return "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' " + std::string(size) + ">" + inside + "</svg>";
}
bitmap<rgb24> blank(uint8_t* memory, int w = 100, int h = 80) {
    bitmap<rgb24> b(size16(uint16_t(w), uint16_t(h)), memory);
    b.fill(b.bounds(), rgb24(255, 255, 255));
    return b;
}
uint32_t at(const uint8_t* m, int x, int y, int w = 100) {
    const uint8_t* const p = m + (y * w + x) * 3;
    return uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
}
gfx_result paint(const std::string& inside, uint8_t* memory = g_1) {
    opened f(svg(inside));
    CHECK(f.result == gfx_result::success);
    bitmap<rgb24> b = blank(memory);
    const gfx_result r = draw::fast_image(b, {0, 0}, f.img);
    f.decoder.deinitialize();
    CHECK_EQ(f.fonts.live(), size_t(0));
    CHECK_EQ(f.heap.live(), size_t(0));
    return r;
}
// most: the biggest difference allowed
bool same(int most, size_t bytes = 100 * 80 * 3) {
    for (size_t i = 0; i < bytes; ++i) {
        if (math::abs(int(g_1[i]) - int(g_2[i])) > most) return false;
    }
    return true;
}
bool alike(const std::string& a, const std::string& b, int most = 2) {
    return paint(a, g_1) == gfx_result::success && paint(b, g_2) == gfx_result::success && same(most);
}
std::string base64(const uint8_t* p, size_t n, size_t wrap = 0) {
    static const char set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    for (size_t i = 0; i < n; i += 3) {
        const uint32_t v = uint32_t(p[i]) << 16 | (i + 1 < n ? uint32_t(p[i + 1]) << 8 : 0u) | (i + 2 < n ? p[i + 2] : 0u);
        s += set[v >> 18];
        s += set[v >> 12 & 63];
        s += i + 1 < n ? set[v >> 6 & 63] : '=';
        s += i + 2 < n ? set[v & 63] : '=';
        if (wrap != 0 && (i / 3 + 1) % (wrap / 4) == 0) s += '\n';
    }
    return s;
}
std::string face(const char* name, const uint8_t* p, size_t n, size_t wrap = 0) {
    return std::string("@font-face{font-family:'") + name + "';src:url(\"data:font/ttf;base64," + base64(p, n, wrap) + "\") format('truetype')}";
}
template <typename Bmp>
void save(const char* path, const Bmp& b) {
    test::write_bmp(path, b.dimensions().width, b.dimensions().height, [&](int x, int y) {
        typename Bmp::pixel_type p;
        (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
        return uint32_t(convert<rgba>(p).logical_value()) >> 8 | 0xFF000000u;
    });
}
const char k_scene_text[] =
    "<?xml version='1.0'?><!DOCTYPE svg><!-- x --><svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 80' width='100'><defs>"
    "<linearGradient id='a'><stop offset='0' stop-color='red'/><stop offset='1' stop-color='#00f' stop-opacity='.5'/></linearGradient>"
    "<radialGradient id='r' xlink:href='#a' cx='.4' fx='30%' gradientTransform='rotate(20 .5 .5)' spreadMethod='reflect' r='.3'/></defs>"
    "<style>.k, #q{fill:url(#a);stroke:green} g rect{fill:red} text{font:12px X}</style>"
    "<g transform='translate(5,5) skewX(10) rotate(3)' opacity='.8'><rect class='k' width='40' height='30' rx='4'/>"
    "<path d='M50 10c10-10 20 10 30 0s5 20-10 20a8 4 20 1 0-9 7q-9 9-20-3t0-9z' fill='url(#r)' stroke='#123456' stroke-dasharray='4 2 1'/></g>"
    "<polygon id='q' points='10,50 40,55 20,75'/><ellipse cx='70' cy='60' rx='20' ry='10' style='fill:hsl(120,50%,50%);stroke:none'/>"
    "<line x1='1' y1='79' x2='99' y2='70' stroke='black' stroke-linecap='round'/><clipPath id='o'><circle cx='80' cy='20' r='12'/></clipPath><g clip-path='url(#o)'><use href='#z' x='60'/><image x='66' y='6' width='28' height='28' href='data:;base64,@'/></g><defs><symbol id='z' viewBox='0 0 9 9'><path d='M0 0h9v9z'/></symbol></defs>"
    "<text x='50' y='70' text-anchor='middle'>a<tspan dy='2'>b &lt;</tspan> c</text></svg>";
const std::string& scene() {
    static const std::string s = [] {
        std::string t = k_scene_text;
        t.replace(t.find('@'), 1, base64(test_images::small_palette_png, sizeof(test_images::small_palette_png)));
        return t;
    }();
    return s;
}
}  // namespace

TEST(svg_sizes) {
    auto size = [](const char* attributes) {
        const opened f(svg("", attributes));
        CHECK(f.result == gfx_result::success);
        CHECK_EQ(f.heap.live(), size_t(0));
        return f.img.dimensions();
    };
    CHECK(size("width='24' height='30px'") == size16(24, 30));
    CHECK(size("width='1in' height='1.5pc'") == size16(96, 24));
    CHECK(size("width='25.4mm' height='72pt'") == size16(96, 96));
    CHECK(size("viewBox='0 0 640 480'") == size16(640, 480));
    CHECK(size("viewBox='0,0,640,480' width='100%' height='100%'") == size16(640, 480));
    CHECK(size("viewBox='0 0 640 480' width='320'") == size16(320, 240));
    CHECK(size("viewBox='0 0 640 480' height='48'") == size16(64, 48));
    CHECK(size("") == size16(300, 150));
    CHECK(size("viewBox='0 0 100000 50000'") == size16(25000, 12500));
    CHECK(size("width='23.2' height='0.4'") == size16(24, 1));
    const std::string s = scene();
    const_buffer_stream in(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    CHECK(detect_image(in) == image_format::svg);
}

TEST(svg_shapes_against_draws) {
    // each element against the same shape drawn by hand
    const rgba red(200, 20, 30, 255), sheer(10, 90, 220, 128);
    struct {
        const char* element;
        void (*make)(geometry&);
    } shapes[] = {
        {"<rect x='10' y='12' width='60' height='41' ", [](geometry& g) { (void)g.rectangle(10, 12, 60, 41); }},
        {"<rect x='10' y='12' width='60' height='41' rx='9' ", [](geometry& g) { (void)g.rectangle(10, 12, 60, 41, 9, 9); }},
        {"<circle cx='50' cy='40' r='30' ", [](geometry& g) { (void)g.circle(50, 40, 30); }},
        {"<ellipse cx='50' cy='40' rx='30' ry='12' ", [](geometry& g) { (void)g.ellipse(50, 40, 30, 12); }},
        {"<polygon points='10,10 90 20-1e1,70' ", [](geometry& g) { (void)g.move_to(10, 10); (void)g.line_to(90, 20); (void)g.line_to(-10, 70); (void)g.close(); }},
        {"<path d='M10 10h50v20L20 60zm40 40l20,0 0 20' ", [](geometry& g) {
             (void)g.move_to(10, 10); (void)g.line_to(60, 10); (void)g.line_to(60, 30); (void)g.line_to(20, 60); (void)g.close();
             (void)g.move_to(50, 50); (void)g.line_to(70, 50); (void)g.line_to(70, 70);
         }},
        {"<path d='M10 40C20 0 40 80 50 40S70 0 80 40Q70 70 50 60T10 60' ", [](geometry& g) {
             (void)g.move_to(10, 40); (void)g.cubic_to(20, 0, 40, 80, 50, 40); (void)g.smooth_cubic_to(70, 0, 80, 40);
             (void)g.quad_to(70, 70, 50, 60); (void)g.smooth_quad_to(10, 60);
         }},
        {"<path d='m20 40a30 15 30 10 40 10A9 9 0 0 1 50 60' ", [](geometry& g) { (void)g.move_to(20, 40); (void)g.arc_to(30, 15, 30, true, false, 60, 50); (void)g.arc_to(9, 9, 0, false, true, 50, 60); }},
    };
    for (const auto& s : shapes) {
        CHECK(paint(std::string(s.element) + "fill='#c8141e' stroke='#0a5adc80' stroke-width='4' stroke-linejoin='round' stroke-linecap='round'/>") == gfx_result::success);
        geometry g(default_allocator());
        s.make(g);
        bitmap<rgb24> b = blank(g_2);
        CHECK(draw::rasterize(b, g, red) == gfx_result::success);
        CHECK(draw::rasterize(b, stroke(g, stroke_style(4, line_cap::round, line_join::round)), sheer) == gfx_result::success);
        // (its coordinates are finer, so its curves are cut in other places)
        CHECK(same(32));
    }
}

TEST(svg_numbers_and_transforms) {
    // the same thing said in different ways
    CHECK(alike("<path d='M10,10L90,10L50,70Z'/>", "<path d=' M 1e1 .1E2 90 10.000 +50+7e+1 '/>"));
    CHECK(alike("<rect x='10' y='10' width='30' height='20'/>", "<rect width='30' height='20' transform='translate(10 10)'/>"));
    CHECK(alike("<path d='M10,10L90,10L50,70Z'/>", "<path d='m10 10 80 0-40 60z'/>"));
    CHECK(alike("<rect x='10' y='10' width='30' height='20'/>", "<g transform='scale(.1)'><g transform='translate(100,100)'><rect width='300' height='200'/></g></g>"));
    CHECK(alike("<rect x='10' y='10' width='30' height='20'/>", "<g transform='translate(0 800) scale(.01 -.01)'><path d='M1000 79000h3000v-2000h-3000z'/></g>", 8));
    CHECK(alike("<rect x='10' y='10' width='30' height='20'/>", "<rect transform='matrix(0 1 -1 0 40 10)' width='20' height='30'/>"));
    CHECK(alike("<rect x='10' y='10' width='30' height='20'/>", "<rect transform='rotate(90 25,25),rotate(-90,25,25)' x='10' y='10' width='30' height='20'/>"));
    CHECK(alike("<path d='M10 10L30 10 50 30 30 30z'/>", "<rect transform='translate(10 10) skewX(45)' width='20' height='20'/>", 3));
    CHECK(alike("<rect x='10' y='8' width='50' height='40'/>", "<rect x='10%' y='10%' width='50%' height='.5e2%'/>", 1));
    // attributes come in any order
    CHECK(alike("<path transform='scale(40)' d='M.25.25h1v1h-1z'/>", "<path d='M.25.25h1v1h-1z' transform='scale(40)'/>", 1));
    // a stroke is stretched as its shape is
    CHECK(paint("<path transform='scale(10 1)' d='M5 0v80' stroke='black' stroke-width='2'/>") == gfx_result::success);
    CHECK_EQ(at(g_1, 41, 40), 0u);
    CHECK_EQ(at(g_1, 58, 40), 0u);
    CHECK_EQ(at(g_1, 38, 40), 0xFFFFFFu);
    CHECK_EQ(at(g_1, 61, 40), 0xFFFFFFu);
}

TEST(svg_colors) {
    struct {
        const char* text;
        uint32_t want;
    } colors[] = {{"#f80", 0xFF8800}, {"#12aBcD", 0x12ABCD}, {"red", 0xFF0000}, {"ReBeccaPurple", 0x663399}, {"yellowgreen", 0x9ACD32}, {"rgb(1,2,3)", 0x010203}, {"rgb(100%, 0%,50%)", 0xFF0080},
                  {"rgb(10 20 30 / 100%)", 0x0A141E}, {"rgba(0,0,0,0.5)", 0x7F7F7F}, {"#0008", 0x777777}, {"hsl(0,100%,50%)", 0xFF0000}, {"hsl(240, 100%, 50%)", 0x0000FF}, {"hsl(60,100%,25%)", 0x808000},
                  {"hsla(-120,100%,50%,1)", 0x0000FF}, {"transparent", 0xFFFFFF}, {"none", 0xFFFFFF}, {"context-fill", 0x000000}, {"url(#gone) lime", 0x00FF00}, {"url(#gone)", 0xFFFFFF}, {"currentColor", 0x008080}};
    for (const auto& c : colors) {
        CHECK(paint("<g color='teal'><rect width='100' height='80' fill='" + std::string(c.text) + "'/></g>") == gfx_result::success);
        for (int shift = 0; shift < 24; shift += 8) CHECK(math::abs(int(at(g_1, 50, 40) >> shift & 255u) - int(c.want >> shift & 255u)) <= 1);
    }
}

TEST(svg_style_sheets) {
    auto color = [](const std::string& sheet, const std::string& attributes) {
        CHECK(paint("<style>" + sheet + "</style><g><rect width='100' height='80' " + attributes + "/></g>") == gfx_result::success);
        return at(g_1, 50, 40);
    };
    CHECK_EQ(color("rect{fill:red}", "fill='blue'"), 0xFF0000u);
    CHECK_EQ(color(".a{fill:red}rect{fill:lime}", "class='b a'"), 0xFF0000u);
    CHECK_EQ(color("#i{fill:red}.a{fill:lime}", "class='a' id='i'"), 0xFF0000u);
    CHECK_EQ(color("#i{fill:lime}", "id='i' style='fill:red'"), 0xFF0000u);
    CHECK_EQ(color(".a{fill:lime}.a{fill:red}", "class='a'"), 0xFF0000u);
    CHECK_EQ(color(".a , .b{ fill : red ; }", "class='b'"), 0xFF0000u);
    CHECK_EQ(color("rect.a{fill:red}circle.a{fill:lime}", "class='a'"), 0xFF0000u);
    CHECK_EQ(color("g .a{fill:lime} g>rect{fill:lime} .a:hover{fill:lime} .c.a{fill:lime} *{fill:red}", "class='a'"), 0xFF0000u);
    CHECK_EQ(color("/* } */@charset 'x;y';@media print{rect{fill:lime}}<![CDATA[ rect{fill:/**/red} ]]>", ""), 0xFF0000u);
    // a bad declaration goes, the rest stay
    CHECK_EQ(color("rect{fill:#ggg;nonsense;stroke-width:wide;fill:red;fill:rgb(1,2}", ""), 0xFF0000u);
    // inherited, and shown again inside what's hidden
    CHECK(alike("<g fill='red' visibility='hidden'><rect width='9' height='9'/><rect visibility='visible' x='20' width='9' height='9'/><g display='none'><rect visibility='visible' width='50' height='50'/></g></g>",
                "<rect x='20' width='9' height='9' fill='red'/>", 0));
    // opacities multiply
    CHECK(alike("<g opacity='.5'><g opacity='50%'><rect width='50' height='50' fill-opacity='.5'/></g></g>", "<rect width='50' height='50' opacity='.125'/>", 1));
}

TEST(svg_gradients) {
    const std::string stops = "<stop offset='0' stop-color='red'/><stop offset='100%' stop-color='blue'/>";
    const std::string shape = "<rect x='10' y='10' width='80' height='30' fill='url(#g)'/>";
    // on the shape's box, and the same in its own units
    CHECK(alike("<linearGradient id='g'>" + stops + "</linearGradient>" + shape, "<linearGradient id='g' gradientUnits='userSpaceOnUse' x1='10' x2='90'>" + stops + "</linearGradient>" + shape));
    CHECK(alike("<linearGradient id='g' x2='1' y2='1'>" + stops + "</linearGradient>" + shape,
                "<linearGradient id='g' gradientUnits='userSpaceOnUse' x2='1' y2='1' gradientTransform='matrix(80 0 0 30 10 10)'>" + stops + "</linearGradient>" + shape, 4));
    CHECK(alike("<radialGradient id='g'>" + stops + "</radialGradient>" + shape,
                "<radialGradient id='g' gradientUnits='userSpaceOnUse' cx='50' cy='25' r='1' gradientTransform='translate(50 25) scale(40 15) translate(-50 -25)'>" + stops + "</radialGradient>" + shape, 4));
    // what isn't given comes from the one it refers to, whichever's first
    CHECK(alike("<linearGradient id='g' href='#h'/><linearGradient id='h' xlink:href='#i' spreadMethod='repeat'/><linearGradient id='i' x2='.5'>" + stops + "</linearGradient>" + shape,
                "<linearGradient id='g' x2='.5' spreadMethod='repeat'>" + stops + "</linearGradient>" + shape, 0));
    // one that refers to itself, or has no stops, or one
    CHECK(paint("<linearGradient id='g' href='#g'/>" + shape) == gfx_result::success);
    CHECK_EQ(at(g_1, 50, 25), 0xFFFFFFu);
    CHECK(paint("<linearGradient id='g'><stop stop-color='red'/></linearGradient>" + shape) == gfx_result::success);
    CHECK_EQ(at(g_1, 50, 25), 0xFF0000u);
    // the ends and the middle, with opacity from everywhere
    CHECK(paint("<style>.s{stop-color:#000;stop-opacity:.5}</style><linearGradient id='g'><stop class='s'/><stop offset='1'/></linearGradient>" + shape) == gfx_result::success);
    CHECK(math::abs(int(at(g_1, 11, 25) & 255u) - 127) < 6);
    CHECK(int(at(g_1, 88, 25) & 255u) < 6);
}

TEST(svg_nested_and_skipped) {
    CHECK(alike("<svg x='10' y='10' width='40' height='40' viewBox='0 0 10 20'><rect width='100%' height='20'/></svg>", "<rect x='20' y='10' width='20' height='40'/>", 1));
    CHECK(alike("<svg x='10' y='10' width='40' height='40' viewBox='0 0 10 20' preserveAspectRatio='none'><rect width='10' height='20'/></svg>", "<rect x='10' y='10' width='40' height='40'/>", 1));
    CHECK(alike("<svg width='40' height='40' viewBox='0 0 10 20' preserveAspectRatio='xMaxYMin meet'><rect width='10' height='20'/></svg>", "<rect x='20' width='20' height='40'/>", 1));
    CHECK(alike("<title>t</title><metadata><rdf:x a='b'><rect width='9' height='9'/></rdf:x></metadata><defs><rect id='u' width='9' height='9'/><g><path d='M0 0h9v9'/></g></defs>"
                "<clipPath id='c'><rect width='50' height='50'/></clipPath><image width='9' height='9'/><image width='9' height='9' href='x.png'/><use href='#gone'/><svg:rect x='20' width='9' height='9'></svg:rect>",
                "<rect x='20' width='9' height='9'/>", 0));
}

TEST(svg_error_locations) {
    struct {
        const char* text;
        unsigned line, column, byte;
        bool starts;  // it's past the size
    } bad[] = {
        {"<svg>\n <path d='M10 10\n  L20 x'/></svg>", 3, 7, 29, true},
        {"<svg><path d='L10 10'/></svg>", 1, 15, 14, true},
        {"<svg><path d='M10 10 h5 k5'/></svg>", 1, 25, 24, true},
        {"<svg><path d='M10 10 a5 5 0 2 0 9 9'/></svg>", 1, 30, 29, true},
        {"<svg><g transform='translate(4) spin(3)'/></svg>", 1, 37, 36, true},
        {"<svg><rect width='1.2.3'/></svg>", 1, 22, 21, true},
        {"<svg><rect fill='#12345'/></svg>", 1, 24, 23, true},
        {"<svg>\n<g>\n</svg>", 3, 1, 10, true},
        {"<svg>\n<rect width=\"4\"", 2, 16, 21, true},
        {"<svg>", 1, 6, 5, false},
        {"<svg viewBox='0 0 10'></svg>", 1, 21, 20, false},
        {"\n<html></html>", 2, 1, 1, false},
        {"hello", 1, 6, 5, false},
    };
    for (const auto& b : bad) {
        const opened f(b.text);
        CHECK(!b.starts || f.result == gfx_result::success);
        gfx_result r = f.result;
        if (b.starts) {
            CHECK(!f.decoder.has_error());
            bitmap<rgb24> to = blank(g_1);
            r = draw::fast_image(to, {0, 0}, f.img);
        }
        CHECK(r == gfx_result::invalid_format);
        CHECK(f.decoder.has_error());
        const text_location& l = f.decoder.error_location();
        if (l.line != b.line || l.column != b.column || l.byte_position != b.byte) printf("  %s: %lu:%lu, byte %llu\n", b.text, l.line, l.column, l.byte_position);
        CHECK_EQ(l.line, (unsigned long)(b.line));
        CHECK_EQ(l.column, (unsigned long)(b.column));
        CHECK_EQ(l.byte_position, (unsigned long long)(b.byte));
        CHECK_EQ(f.heap.live(), size_t(0));
    }
    // a long value comes in pieces: the place is still right
    std::string path = "M0 0";
    while (path.size() < 500) path += " l1 1";
    const opened f("<svg><path d='" + path + "!'/></svg>");
    bitmap<rgb24> to = blank(g_1);
    CHECK(draw::fast_image(to, {0, 0}, f.img) == gfx_result::invalid_format);
    CHECK_EQ(f.decoder.error_location().byte_position, (unsigned long long)(14 + path.size()));
}

TEST(svg_text_and_embedded_fonts) {
    using namespace test_fonts;
    const std::string sheet = "<style>" + face("One", poppins_ttf, sizeof(poppins_ttf), 76) + "\n" + face("Two Words", inter_otf, sizeof(inter_otf)) + "\ntext{font-size:20px}</style>";
    const opened f(svg(sheet + "<text x='4' y='24' font-family=\"One\">Ag</text><text x='4' y='54' style=\"font-family:Gone,'two  words'\">Ag</text><rect x='90' width='10' height='10' fill='red'/>"));
    CHECK(f.result == gfx_result::success);
    CHECK_EQ(f.fonts.live(), size_t(0));  // its size doesn't take its fonts
    bitmap<rgb24> a = blank(g_1), b = blank(g_2);
    CHECK(draw::fast_image(a, {0, 0}, f.img) == gfx_result::success);
    CHECK_EQ(at(g_1, 95, 5), 0xFF0000u);  // what comes after them is still read
    const size_t held = f.fonts.live(), taken = f.fonts.allocations();
    CHECK(held >= sizeof(poppins_ttf) + sizeof(inter_otf));
    CHECK(held < sizeof(poppins_ttf) + sizeof(inter_otf) + 4096);
    CHECK_EQ(f.heap.live(), size_t(0));
    // again, without unpacking them again
    CHECK(draw::fast_image(b, {0, 0}, f.img) == gfx_result::success);
    CHECK(same(0));
    CHECK_EQ(f.fonts.live(), held);
    CHECK_EQ(f.fonts.allocations(), taken);
    // the same letters as text_edges draws
    const_buffer_stream in(poppins_ttf, sizeof(poppins_ttf));
    ttf_font_decoder decoder(in);
    CHECK(decoder.initialize() == gfx_result::success);
    const vector_font font(decoder);
    const fixed24_8 size = font.em_size(20);
    font_metrics m;
    CHECK(font.metrics(size, &m) == gfx_result::success);
    b = blank(g_2);
    text_info info("Ag", font, size);
    const default_text_layout layout(text_justify::top_left, text_wrap::none);
    CHECK(draw::rasterize(b, transform(text_edges(srect16(0, 0, 200, 60), info, layout), matrix::create_translate(4, fixed24_8(24) - m.ascent)), rgba(0, 0, 0, 255)) == gfx_result::success);
    b.fill(rect16(90, 0, 99, 9), rgb24(255, 0, 0));
    CHECK(same(48, 32 * 100 * 3));
    // anchors, and a font from outside
    auto extent = [&](const char* text, int* left, int* right) {
        opened t(svg(text));
        t.decoder.fallback_font(decoder);
        bitmap<rgb24> c = blank(g_1);
        CHECK(draw::fast_image(c, {0, 0}, t.img) == gfx_result::success);
        CHECK_EQ(t.heap.live(), size_t(0));
        *left = 100;
        *right = -1;
        for (int i = 0; i < 100 * 80; ++i) {
            if (g_1[i * 3 + 1] > 128) continue;
            if (i % 100 < *left) *left = i % 100;
            if (i % 100 > *right) *right = i % 100;
        }
    };
    int l1, r1, l2, r2, l3, r3;
    extent("<text x='0' y='40' font-size='20'>HHH</text>", &l1, &r1);
    extent("<text x='50' y='40' font-size='20' text-anchor='middle'>H<tspan>H</tspan>H</text>", &l2, &r2);
    extent("<text x='100' y='40' font-size='20' text-anchor='end'>  HHH\n </text>", &l3, &r3);
    CHECK(math::abs((r1 - l1) - (r2 - l2)) <= 1);
    CHECK(math::abs(l2 + r2 - 99) <= 1);
    CHECK(math::abs((99 - r3) - l1) <= 1);
    // no font at all: nothing, and no error
    CHECK(paint("<text y='40' font-size='20'>HHH</text>") == gfx_result::success);
    CHECK_EQ(at(g_1, 3, 35), 0xFFFFFFu);
    // one that isn't a font, and one that's cut short
    CHECK(paint("<style>@font-face{font-family:x;src:url(data:;base64,AAAAAAAAAAAAAAAA),url(x.ttf),local('y')}</style><text font-family='x' y='40'>H</text>") == gfx_result::success);
    CHECK(paint("<style>" + face("x", poppins_ttf, 3000) + "</style><rect width='9' height='9'/><text font-family='x' y='40'>H</text>") == gfx_result::success);
    CHECK_EQ(at(g_1, 3, 3), 0u);
}

TEST(svg_raster_fonts) {
    using namespace test_fonts;
    const_buffer_stream in(noto_sans_bold_15_vlw, sizeof(noto_sans_bold_15_vlw)), fon_in(fixed_fon, sizeof(fixed_fon));
    vlw_font_decoder vlw(in);
    win_font_decoder win(fon_in);
    CHECK(vlw.initialize() == gfx_result::success);
    CHECK(win.initialize() == gfx_result::success);
    const raster_font noto(vlw), fixed(win);
    auto with = [&](const font& f, const std::string& inside, uint8_t* memory) {
        opened o(svg(inside));
        o.decoder.fallback_font(f);
        bitmap<rgb24> b = blank(memory);
        CHECK(draw::fast_image(b, {0, 0}, o.img) == gfx_result::success);
        CHECK_EQ(o.heap.live(), size_t(0));
    };
    // at a size of its own, pixel for pixel what draw::text() draws
    for (const font* f : {static_cast<const font*>(&noto), static_cast<const font*>(&fixed)}) {
        const fixed24_8 size = f->size_at(0);
        font_metrics m;
        CHECK(f->metrics(size, &m) == gfx_result::success);
        const int px = int(size.raw / 256), base = int(m.ascent.raw / 256);
        with(*f, "<text x='3' y='" + std::to_string(10 + base) + "' fill='red' font-size='" + std::to_string(px) + "'>Hag 12</text>", g_1);
        bitmap<rgb24> b = blank(g_2);
        CHECK(draw::text(b, srect16(3, 10, 99, 79), text_info("Hag 12", *f, size), default_text_layout(text_justify::top_left, text_wrap::none), rgb24(255, 0, 0)) == gfx_result::success);
        CHECK(same(1));
        int ink = 0;
        for (int i = 0; i < 100 * 80; ++i) ink += g_1[i * 3 + 1] < 128;
        CHECK(ink > 60);
    }
    const std::string h = std::to_string(noto.size_at(0).raw / 256);
    // bigger, turned, through a clip and in a gradient; a stroke does nothing
    with(noto, "<linearGradient id='g'><stop stop-color='red'/><stop offset='1' stop-color='blue'/></linearGradient><text x='2' y='50' stroke='lime' stroke-width='9' fill='url(#g)' font-size='40'>HHH</text>", g_1);
    int red = 0, blue = 0, green = 0, lit = 0;
    for (int i = 0; i < 100 * 80; ++i) {
        const uint8_t* const p = g_1 + i * 3;
        red += i % 100 < 30 && p[0] > p[2] + 40;
        blue += i % 100 > 55 && p[2] > p[0] + 40;
        green += p[1] > p[0] + 20 && p[1] > p[2] + 20;
    }
    CHECK(red > 100);
    CHECK(blue > 100);
    CHECK_EQ(green, 0);
    with(noto, "<clipPath id='c'><circle cx='50' cy='40' r='20'/></clipPath><g clip-path='url(#c)'><text x='50' y='50' text-anchor='middle' transform='rotate(30 50 40)' font-size='30'>HHHH</text></g>", g_1);
    for (int i = 0; i < 100 * 80; ++i) {
        const int dx = i % 100 - 50, dy = i / 100 - 40;
        if (g_1[i * 3] < 200) ++lit;
        if (dx * dx + dy * dy > 23 * 23) CHECK_EQ(int(g_1[i * 3]), 255);
    }
    CHECK(lit > 150);
    // a quarter turn, against the upright one
    with(noto, "<text x='10' y='30' font-size='" + h + "'>Hag</text>", g_1);
    with(noto, "<text transform='translate(70 10) rotate(90)' y='0' font-size='" + h + "'>Hag</text>", g_2);
    int one = 0, two = 0;
    for (int y = 10; y < 40; ++y) {
        for (int x = 10; x < 60; ++x) {
            const int u = g_1[(y * 100 + x) * 3], v = g_2[(x * 100 + (99 - y)) * 3];
            one += u < 128;
            two += v < 128;
        }
    }
    CHECK(one > 60);
    CHECK(two > one / 2);
    // embedded, next to one with outlines, and in strips
    const opened both(svg("<style>" + face("R", noto_sans_bold_15_vlw, sizeof(noto_sans_bold_15_vlw)) + face("F", fixed_fon, sizeof(fixed_fon)) + face("V", poppins_ttf, sizeof(poppins_ttf)) +
                          "</style><text x='4' y='20' font-family='R' font-size='" + h + "'>Hag</text><text x='4' y='44' font-family='F' font-size='16'>Hag</text><text x='4' y='70' font-family='V' font-size='20'>Hag</text>"));
    bitmap<rgb24> a = blank(g_1), b = blank(g_2);
    CHECK(draw::fast_image(a, {0, 0}, both.img) == gfx_result::success);
    for (int y = 0; y < 80; y += 10) CHECK(draw::fast_image(b, {0, 0}, both.img, 1, rotation::none, srect16(0, int16_t(y), 99, int16_t(y + 9))) == gfx_result::success);
    CHECK(same(0));
    for (int top : {0, 26, 50}) {
        int dark = 0;
        for (int i = top * 100; i < (top + 25) * 100; ++i) dark += g_1[i * 3] < 128;
        CHECK(dark > 40);
    }
    // for looking at
    opened show(svg("<rect width='320' height='240' fill='#f4f4fa'/><linearGradient id='g'><stop stop-color='#d33'/><stop offset='1' stop-color='#33d'/></linearGradient><clipPath id='c'><path d='M160 150l60 40-60 45-60-45z'/></clipPath>"
                    "<text x='10' y='24' font-size='" + h + "'>Its own size: crisp</text><text x='10' y='70' font-size='44' fill='url(#g)'>Gradient</text><text transform='translate(20 150) rotate(-20)' font-size='30' fill='teal'>Turned</text>"
                    "<g clip-path='url(#c)'><rect width='320' height='240' fill='#223'/><text x='160' y='205' text-anchor='middle' font-size='50' fill='gold'>Clipped</text></g>", "width='320' height='240'"));
    show.decoder.fallback_font(noto);
    bitmap<rgb24> s = blank(g_1, W, H);
    CHECK(draw::fast_image(s, {0, 0}, show.img) == gfx_result::success);
    save("out/svg_raster_font.bmp", s);
}

TEST(font_formats) {
    using namespace test_fonts;
    auto is = [](const uint8_t* p, size_t n) {
        const_buffer_stream in(p, n);
        return detect_font(in);
    };
    CHECK(is(poppins_ttf, sizeof(poppins_ttf)) == font_format::ttf);
    CHECK(is(inter_otf, sizeof(inter_otf)) == font_format::ttf);
    CHECK(is(fixed_fon, sizeof(fixed_fon)) == font_format::win);
    CHECK(is(noto_sans_bold_15_vlw, sizeof(noto_sans_bold_15_vlw)) == font_format::vlw);
    CHECK(is(reinterpret_cast<const uint8_t*>("wOFFwOFF"), 8) == font_format::woff);
    CHECK(is(reinterpret_cast<const uint8_t*>("wOF2wOF2"), 8) == font_format::woff2);
    CHECK(is(reinterpret_cast<const uint8_t*>("hello hello"), 11) == font_format::unknown);
}

TEST(svg_strips) {
    const std::string s = scene();
    opened f(s);
    const_buffer_stream in(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf));
    ttf_font_decoder font(in);
    CHECK(font.initialize() == gfx_result::success);
    f.decoder.fallback_font(font);
    bitmap<rgb24> a = blank(g_1, W, H), b = blank(g_2, W, H);
    CHECK(draw::fast_image(a, {0, 0}, f.img, 3) == gfx_result::success);
    for (int y = 0; y < H; y += 30) CHECK(draw::fast_image(b, {0, 0}, f.img, 3, rotation::none, srect16(0, int16_t(y), W - 1, int16_t(y + 29))) == gfx_result::success);
    CHECK(same(0, W * H * 3));
    save("out/svg.bmp", a);
}

namespace {
struct failing final {
    int left;
    long live;
    allocator alloc;
    static void* get(void* s, size_t n, size_t a) {
        failing& f = *static_cast<failing*>(s);
        if (f.left-- <= 0) return nullptr;
        void* const p = default_allocator().allocate(default_allocator().state, n, a);
        if (p != nullptr) f.live += long(n);
        return p;
    }
    static void put(void* s, void* p, size_t n) {
        static_cast<failing*>(s)->live -= long(n);
        default_allocator().deallocate(default_allocator().state, p, n);
    }
    explicit failing(int n) : left(n), live(0), alloc{get, nullptr, put, this, allocator_caps::heap()} {}
};
}  // namespace
TEST(svg_out_of_memory) {
    std::string s = scene();
    s.insert(s.find("<style>") + 7, face("X", test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf)));
    int worked = 0;
    for (int n = 0; n < 160; ++n) {
        failing f(n);
        {
            const_buffer_stream in(reinterpret_cast<const uint8_t*>(s.data()), s.size());
            svg_image_decoder d(in, f.alloc);
            d.enable_embedded_fonts();
            d.enable_embedded_raster_fonts();
            d.enable_embedded_images();
            gfx_result r = d.initialize();
            if (r == gfx_result::success) {
                bitmap<rgb24> b = blank(g_1);
                r = draw::fast_image(b, {0, 0}, vector_image(d, f.alloc));
            }
            CHECK(r == gfx_result::success || r == gfx_result::out_of_memory);
            CHECK(!d.has_error());
            worked += r == gfx_result::success;
            // and then with enough
            f.left = 1 << 20;
            CHECK(d.initialize() == gfx_result::success);
            bitmap<rgb24> b = blank(n == 0 ? g_2 : g_1);
            CHECK(draw::fast_image(b, {0, 0}, vector_image(d, f.alloc)) == gfx_result::success);
            CHECK(n == 0 || same(0));
        }
        CHECK_EQ(f.live, 0L);
    }
    CHECK(worked > 0 && worked < 160);
}

TEST(svg_damaged_files) {
    uint32_t seed = 7;
    auto next = [&] { return (seed = seed * 1103515245u + 12345u) >> 16; };
    static const char* const bits[] = {"<use href='#z'/>", "<use href='#q' width='5'/>", "<clipPath id='o'>", "</clipPath>", "clip-path='url(#o)'", "id='z'", "<", ">", "/>", "'", "&", "&#x0;", "1e99", "-1e-99", "9999999999", "-", ".", "%", "em", "url(#", ")", "{", "}", "@font-face{src:url(data:;base64,", "/*", ";", "<svg>", "<g>", "</g>",
                                       "<text>", "<![CDATA[", "]]>", "scale(0)", "scale(1e6)", "0", "stroke-width='1e6'", "stroke-dasharray='.001'"};
    const_buffer_stream in(test_fonts::inter_otf, sizeof(test_fonts::inter_otf));
    ttf_font_decoder font(in);
    CHECK(font.initialize() == gfx_result::success);
    const_buffer_stream raster_in(test_fonts::noto_sans_bold_15_vlw, sizeof(test_fonts::noto_sans_bold_15_vlw));
    vlw_font_decoder raster_decoder(raster_in);
    CHECK(raster_decoder.initialize() == gfx_result::success);
    const raster_font raster(raster_decoder);
    int drawn = 0, located = 0;
    for (int i = 0; i < 4000; ++i) {
        std::string s = scene();
        if (i < 400) {
            s.resize(s.size() * size_t(i) / 400);
        } else {
            for (unsigned k = 0; k < 1u + unsigned(i) % 4u; ++k) {
                const size_t where = next() % s.size();
                if (i % 3 == 0) s[where] = char(next()); else if (i % 3 == 1) s.insert(where, bits[next() % (sizeof(bits) / sizeof(bits[0]))]); else s.erase(where, 1 + next() % 20);
            }
        }
        opened f(s);
        if (i % 2 == 0) f.decoder.fallback_font(font); else f.decoder.fallback_font(raster);
        gfx_result r = f.result;
        if (r == gfx_result::success) {
            bitmap<rgb24> b = blank(g_1);
            r = draw::fast_image(b, {0, 0}, f.img, 0);
        }
        if (i < 400) CHECK(r == gfx_result::invalid_format);
        CHECK(r == gfx_result::success || f.decoder.has_error());
        CHECK(!f.decoder.has_error() || f.decoder.error_location().byte_position <= s.size());
        drawn += r == gfx_result::success;
        located += f.decoder.has_error();
        f.decoder.deinitialize();
        CHECK_EQ(f.fonts.live(), size_t(0));
        CHECK_EQ(f.heap.live(), size_t(0));
    }
    CHECK(drawn > 100);
    CHECK(located > 100);
}

TEST(svg_clips) {
    const std::string big = "<rect width='100' height='80' fill='red'/>";
    // on whole pixels an upright rectangle is as if the shape were cut
    CHECK(alike("<clipPath id='c'><rect x='10' y='20' width='30' height='40'/></clipPath><g clip-path='url(#c)'>" + big + "</g>", "<rect x='10' y='20' width='30' height='40' fill='red'/>", 0));
    CHECK(alike("<clipPath id='c'><path d='M10 20h30v40h-30z'/></clipPath><circle cx='30' cy='30' r='25' clip-path='url(#c)'/><rect width='5' height='5'/>",
                "<svg/><clipPath id='c'><rect width='300' height='400' x='100' y='200' transform='scale(.1)'/></clipPath><g style='clip-path:url(#c)'><circle cx='30' cy='30' r='25'/></g><rect width='5' height='5'/>", 0));
    // any other shape, where what names it is
    const std::string star = "<path d='M20 5L30 60 5 25h40L10 60z' ";
    CHECK(alike("<clipPath id='c'>" + star + "/></clipPath><g transform='translate(30 5)' clip-path='url(#c)'><rect x='-50' y='-50' width='200' height='200' fill='red'/></g>", star + "fill='red' transform='translate(30 5)'/>", 3));
    CHECK(alike("<clipPath id='c'>" + star + "clip-rule='evenodd'/></clipPath><g clip-path='url(#c)'>" + big + "</g>", star + "fill='red' fill-rule='evenodd'/>", 3));
    // several shapes are one clip, and a gradient's cut too
    CHECK(alike("<linearGradient id='g'><stop stop-color='red'/></linearGradient><clipPath id='c'><circle cx='20' cy='20' r='15'/><rect x='50' y='30' width='20' height='20' rx='4'/></clipPath><rect width='100' height='80' fill='url(#g)' clip-path='url(#c)'/>",
                "<path fill='none' d=''/><circle cx='20' cy='20' r='15' fill='red'/><rect x='50' y='30' width='20' height='20' rx='4' fill='red'/>", 3));
    // the innermost counts; an empty one hides all; one that isn't there does nothing
    CHECK(alike("<clipPath id='a'><circle cx='10' cy='10' r='9'/></clipPath><clipPath id='b'><rect x='50' width='20' height='20'/></clipPath><g clip-path='url(#a)'><g clip-path='url(#b)'>" + big + "</g></g>", "<rect x='50' width='20' height='20' fill='red'/>", 0));
    CHECK(alike("<clipPath id='a'/><g clip-path='url(#a)'>" + big + "</g><rect width='9' height='9' clip-path='url(#gone)'/>", "<rect width='9' height='9'/>", 0));
    // through a shape already: a rectangle's all right
    const opened box(svg("<clipPath id='c'><rect width='50' height='80'/></clipPath><g clip-path='url(#c)'>" + big + "</g>")), round(svg("<clipPath id='c'><circle cx='50' cy='40' r='30'/></clipPath><g clip-path='url(#c)'>" + big + "</g>"));
    bitmap<rgb24> b = blank(g_1);
    draw_cache cache(default_allocator());
    auto through = [&](const image& i) { return draw::image(b, spoint16(0, 0), i, matrix::create_translate(0, 0), resample_mode::automatic, cache, clip_to(ellipse_edges(srect16(10, 10, 89, 69)))); };
    CHECK(through(box.img) == gfx_result::success);
    CHECK_EQ(at(g_1, 40, 40), 0xFF0000u);
    CHECK_EQ(at(g_1, 60, 40), 0xFFFFFFu);
    CHECK_EQ(at(g_1, 1, 1), 0xFFFFFFu);
    CHECK(through(round.img) == gfx_result::not_supported);
}

TEST(svg_use) {
    const std::string twice = "<rect x='5' y='5' width='10' height='10' fill='red'/><rect x='45' y='25' width='10' height='10' fill='red'/>";
    CHECK(alike("<rect id='r' x='5' y='5' width='10' height='10' fill='red'/><use href='#r' x='40' y='20'/>", twice, 0));
    // what it names can come later, or not be drawn itself, and have more in it
    CHECK(alike("<use xlink:href='#r' fill='red'/><use xlink:href='#r' transform='translate(40 20)' fill='red'/><defs><g><g id='r'><g><path d='M5 5h10v10h-10z'/></g></g></g></defs>", twice, 0));
    // what it says is inherited, but what's there comes first
    CHECK(alike("<defs><rect id='r' x='5' y='5' width='10' height='10' fill='red'/></defs><use href='#r' fill='blue'/><use href='#r' x='40' y='20' stroke='none'/>", twice, 0));
    // a symbol, in a box
    CHECK(alike("<symbol id='s' viewBox='0 0 2 2'><rect width='2' height='2' fill='red'/></symbol><use href='#s' x='5' y='5' width='10' height='10'/><use href='#s' x='45' y='25' width='10' height='10'/>", twice, 1));
    // one that uses another, and gradients inside
    CHECK(alike("<defs><g id='a'><linearGradient id='g'><stop stop-color='red'/></linearGradient><rect id='b' x='5' y='5' width='10' height='10' fill='url(#g)'/></g><g id='c'><use href='#a'/><use href='#a' x='40' y='20'/></g></defs><use href='#c'/>", twice, 0));
    // round and round, and a great many
    CHECK(paint("<g id='a'><rect width='9' height='9'/><use href='#a' x='10'/></g><use id='u' href='#u'/>") == gfx_result::success);
    std::string many;
    for (char c = 'a'; c < 'h'; ++c) {
        many += "<g id='" + std::string(1, c) + "'>";
        for (int i = 0; i < 10; ++i) many += "<use href='#" + std::string(1, char(c + 1)) + "'/>";
        many += "</g>";
    }
    CHECK(paint("<defs>" + many + "</defs><use href='#a'/>") == gfx_result::not_supported);
    // the second draw is the same, and an error in what's used is where it is in the file
    const opened f(svg("<use href='#z'/><symbol id='z'>\n <path d='M0 0 L5 q'/></symbol>"));
    bitmap<rgb24> b = blank(g_1);
    for (int i = 0; i < 2; ++i) {
        CHECK(draw::fast_image(b, {0, 0}, f.img) == gfx_result::invalid_format);
        CHECK_EQ(f.decoder.error_location().line, 2ul);
        CHECK_EQ(f.decoder.error_location().column, 19ul);
        CHECK_EQ(f.text[size_t(f.decoder.error_location().byte_position)], 'q');
    }
}

TEST(svg_embedded_images) {
    using namespace test_images;
    auto href = [](const uint8_t* p, size_t n, const char* type) { return " href='data:" + std::string(type) + ";base64," + base64(p, n, 76) + "'/>"; };
    const std::string png = href(small_palette_png, sizeof(small_palette_png), "image/png"), jpg = href(photo_jpg, sizeof(photo_jpg), "image/jpeg"), sprite = href(sprite_png, sizeof(sprite_png), "");
    // against the same image drawn as an image: 48x36
    const_buffer_stream in(small_palette_png, sizeof(small_palette_png));
    png_image_decoder d(in);
    CHECK(d.initialize() == gfx_result::success);
    const raster_image img(d);
    struct {
        const char* how;
        spoint16 at;
        size16 size;
        rotation turned;
    } ways[] = {{"x='10' y='5'", {10, 5}, {48, 36}, rotation::none},
                {"x='10' y='5' width='72' height='54'", {10, 5}, {72, 54}, rotation::none},
                {"x='10' width='24'", {10, 0}, {24, 18}, rotation::none},
                {"x='10' width='48' height='70'", {10, 17}, {48, 36}, rotation::none},
                {"preserveAspectRatio='none' width='30' height='70'", {0, 0}, {30, 70}, rotation::none},
                {"transform='translate(50 10) rotate(90)'", {14, 10}, {48, 36}, rotation::rotate90},
                {"transform='translate(60 50) scale(-1)'", {12, 14}, {48, 36}, rotation::rotate180}};
    for (const auto& w : ways) {
        CHECK(paint("<image " + std::string(w.how) + png) == gfx_result::success);
        bitmap<rgb24> b = blank(g_2);
        CHECK(helpers::image_put_all(b, w.at, img, w.size, w.turned, 255, nullptr, resample_mode::automatic) == gfx_result::success);
        CHECK(same(2));
    }
    // sliced: the middle of it fills the box and nothing's outside
    CHECK(paint("<image x='20' y='10' width='36' height='36' preserveAspectRatio='xMidYMid slice'" + png) == gfx_result::success);
    CHECK_EQ(at(g_1, 19, 20), 0xFFFFFFu);
    CHECK(at(g_1, 20, 20) != 0xFFFFFFu);
    CHECK(at(g_1, 55, 20) != 0xFFFFFFu);
    CHECK_EQ(at(g_1, 56, 20), 0xFFFFFFu);
    CHECK(paint("<image x='20' y='10' width='15' height='70' preserveAspectRatio='xMidYMid slice'" + png) == gfx_result::success);
    CHECK_EQ(at(g_1, 19, 40), 0xFFFFFFu);
    CHECK(at(g_1, 20, 40) != 0xFFFFFFu);
    CHECK(at(g_1, 34, 40) != 0xFFFFFFu);
    CHECK_EQ(at(g_1, 35, 40), 0xFFFFFFu);
    // tilted and skewed, as draw::image does it
    const struct {
        const char* text;
        matrix m;
    } tilts[] = {{"0.9397 0.342 -0.342 0.9397 30 5", matrix::from_raw(61584, 22413, -22413, 61584, 30 * 65536, 5 * 65536)}, {"1.25 0 .5 .75 5 10", matrix::from_raw(81920, 0, 32768, 49152, 5 * 65536, 10 * 65536)}};
    for (const auto& t : tilts) {
        const matrix& m = t.m;
        CHECK(paint("<image transform='matrix(" + std::string(t.text) + ")'" + png) == gfx_result::success);
        bitmap<rgb24> b = blank(g_2);
        CHECK(draw::image(b, spoint16(0, 0), img, m) == gfx_result::success);
        CHECK(same(12));
        CHECK(at(g_1, 45, 30) != 0xFFFFFFu);
    }
    // tilted through a clip that isn't
    CHECK(paint("<clipPath id='c'><path d='M10 10h30l10 40z'/></clipPath><g clip-path='url(#c)'><image width='90' height='70' transform='rotate(10)'" + jpg + "</g>") == gfx_result::success);
    CHECK(at(g_1, 40, 25) != 0xFFFFFFu);
    CHECK_EQ(at(g_1, 12, 40), 0xFFFFFFu);
    CHECK_EQ(at(g_1, 60, 25), 0xFFFFFFu);
    // round, in strips, and kept from one draw to the next
    const opened f(svg("<clipPath id='c'><circle cx='50' cy='40' r='30'/></clipPath><g clip-path='url(#c)'><image id='i' width='110' height='80'" + jpg + "</g><image x='70' y='10' width='30' height='30' opacity='.5'" + sprite + "<use href='#i' x='-60' y='50'/>"));
    CHECK(f.result == gfx_result::success);
    bitmap<rgb24> a = blank(g_1), b = blank(g_2);
    CHECK(draw::fast_image(a, {0, 0}, f.img) == gfx_result::success);
    const size_t held = f.fonts.live(), taken = f.fonts.allocations();
    CHECK(held >= sizeof(photo_jpg) + sizeof(sprite_png));
    CHECK(held < sizeof(photo_jpg) + sizeof(sprite_png) + 2048);
    for (int y = 0; y < 80; y += 16) CHECK(draw::fast_image(b, {0, 0}, f.img, 1, rotation::none, srect16(0, int16_t(y), 99, int16_t(y + 15))) == gfx_result::success);
    CHECK(same(0));
    CHECK_EQ(f.fonts.live(), held);
    CHECK_EQ(f.fonts.allocations(), taken);
    CHECK_EQ(at(g_1, 22, 12), 0xFFFFFFu);
    CHECK(at(g_1, 50, 20) != 0xFFFFFFu);
    save("out/svg_images.bmp", a);
    // not asked for: passed over
    const std::string s = svg("<style>" + face("x", test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf)) + "</style><image" + png + "<text font-family='x' y='40'>H</text><rect x='90' width='9' height='9'/>");
    const_buffer_stream plain_in(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    stats_allocator heap(default_allocator());
    svg_image_decoder plain(plain_in, heap);
    CHECK(plain.initialize() == gfx_result::success);
    a = blank(g_1);
    CHECK(draw::fast_image(a, {0, 0}, vector_image(plain, heap)) == gfx_result::success);
    CHECK_EQ(at(g_1, 5, 5), 0xFFFFFFu);
    CHECK_EQ(at(g_1, 94, 5), 0u);
    CHECK_EQ(heap.live(), size_t(0));
    // damaged ones: an empty space, or what could be read of it, and no crash
    CHECK(paint("<image" + href(small_palette_png, 20, "image/png") + "<image" + href(test_fonts::poppins_ttf, 64, "image/png") + "<rect x='90' width='9' height='9'/>") == gfx_result::success);
    CHECK_EQ(at(g_1, 94, 5), 0u);
}

TEST(vector_font_drop_shadow) {
    // asked for to look at: out/font_shadow.bmp
    const_buffer_stream in(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf));
    ttf_font_decoder decoder(in);
    CHECK(decoder.initialize() == gfx_result::success);
    const vector_font font(decoder);
    const default_text_layout layout(text_justify::center, text_wrap::none);
    bitmap<rgb24> b(size16(W, H), g_1);
    b.fill(b.bounds(), rgb24(240, 240, 245));
    draw_cache cache(default_allocator());
    struct {
        int y, size, blur;
        spoint16 offset;
        rgba ink, shade;
    } lines[] = {{0, 64, 6, {3, 4}, rgba(30, 60, 140, 255), rgba(0, 0, 0, 140)}, {80, 48, 2, {2, 2}, rgba(255, 255, 255, 255), rgba(0, 0, 0, 200)}, {150, 56, 14, {0, 8}, rgba(210, 60, 40, 255), rgba(120, 0, 0, 180)}};
    for (const auto& l : lines) {
        const text_info info("Shadow", font, l.size);
        const text_edges text(srect16(0, int16_t(l.y), W - 1, int16_t(l.y + 79)), info, layout);
        CHECK(draw::shadow(b, text, l.shade, shadow_style(l.offset, l.blur), cache) == gfx_result::success);
        CHECK(draw::rasterize(b, text, l.ink, fill_rule::non_zero, cache) == gfx_result::success);
    }
    int dark = 0;
    for (int i = 0; i < W * H; ++i) dark += g_1[i * 3] < 230;
    CHECK(dark > 5000);
    save("out/font_shadow.bmp", b);
}
