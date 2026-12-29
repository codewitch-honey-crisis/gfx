// session 20: TrueType and OpenType fonts (ttf_font_decoder, vector_font),
// their outlines as edge sources, and draws through them. The values expected
// of the files are fontTools' and HarfBuzz's.
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "../data/test_fonts.hpp"
#include "../data/test_images.hpp"
#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;

namespace {
using gray = gsc_pixel<8>;
const gray white(uint8_t(255));
constexpr int W = 200, H = 120;
using gbmp = static_bitmap<gray, W, H>;
gbmp g_a, g_b;
void clear(gbmp& b) { b.fill(b.bounds(), gray(uint8_t(0))); }
int at(const gbmp& b, int x, int y) { return b.cbuffer().cdata[y * W + x]; }
long total(const gbmp& b) {
    long t = 0;
    for (int i = 0; i < W * H; ++i) t += b.cbuffer().cdata[i];
    return t;
}
// the most any pixel differs
int worst() {
    int w = 0;
    for (int i = 0; i < W * H; ++i) {
        const int d = math::abs(int(g_a.cbuffer().cdata[i]) - int(g_b.cbuffer().cdata[i]));
        if (d > w) w = d;
    }
    return w;
}
// both files, opened
struct fonts final {
    const_buffer_stream s1, s2;
    ttf_font_decoder d1, d2;
    vector_font ttf, otf;
    fonts()
        : s1(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf)), s2(test_fonts::inter_otf, sizeof(test_fonts::inter_otf)), d1(s1), d2(s2), ttf(d1), otf(d2) {
        CHECK(d1.initialize() == gfx_result::success && d2.initialize() == gfx_result::success);
    }
};
}  // namespace

TEST(ttf_decoder_values) {
    fonts f;
    const vector_font_metrics a = f.d1.metrics(), b = f.d2.metrics();
    CHECK(a.units_per_em == 1000 && a.ascent == 1050 && a.descent == 350 && a.line_gap == 100 && !a.kerning && !a.monospace && f.d1.glyphs() == 100);
    CHECK(b.units_per_em == 2048 && b.ascent == 1984 && b.descent == 494 && b.line_gap == 0 && b.kerning && f.d2.glyphs() == 98);
    const struct { const ttf_font_decoder* d; int cp; uint32_t index; vector_glyph g; } glyphs[] = {
        {&f.d1, 'A', 34, {674, 33, 0, 641, 693}},     {&f.d1, 'g', 72, {676, 43, -270, 599, 557}},    {&f.d1, 0xE9, 98, {620, 43, -9, 577, 782}},
        {&f.d2, 'A', 1, {1413, 52, 0, 1361, 1490}},   {&f.d2, 'g', 34, {1256, 104, -442, 1098, 1132}}, {&f.d2, 0xE9, 32, {1194, 104, -24, 1094, 1558}},
    };
    for (const auto& k : glyphs) {
        vector_glyph g;
        CHECK_EQ(k.d->index(k.cp), k.index);
        CHECK(k.d->glyph(k.index, &g) == gfx_result::success);
        CHECK(g.advance == k.g.advance && g.x_min == k.g.x_min && g.y_min == k.g.y_min && g.x_max == k.g.x_max && g.y_max == k.g.y_max);
    }
    const struct { char l, r; int k; } pairs[] = {{'A', 'V', -140}, {'T', 'o', -160}, {'L', 'T', -197}, {'a', 'b', 0}, {'P', '.', -69}};
    for (const auto& p : pairs) CHECK_EQ(int(f.d2.kern(f.d2.index(p.l), f.d2.index(p.r))), p.k);
    CHECK(f.d1.index(0x4E00) == 0 && f.d1.index(-1) == 0 && f.d2.index(0x7FFFFFFF) == 0);
    // sizes: a size is the cell, em_size() the em
    font_metrics m;
    CHECK(f.ttf.metrics(f.ttf.em_size(20), &m) == gfx_result::success);
    CHECK(m.ascent == fixed24_8(21) && m.descent == fixed24_8(7) && m.line_advance == fixed24_8(30));
    font_glyph g, h;
    CHECK(f.otf.glyph(f.otf.em_size(32), 'A', 0, &g) == gfx_result::success && f.otf.glyph(f.otf.em_size(32), 'A', 'V', &h) == gfx_result::success);
    CHECK(math::abs(g.advance.raw - 1413 * 32 * 256 / 2048) <= 1 && math::abs(h.advance.raw - (1413 - 140) * 32 * 256 / 2048) <= 1);
    // not a font, and not an index it has
    const_buffer_stream bad(test_fonts::fixed_fon, sizeof(test_fonts::fixed_fon));
    ttf_font_decoder d(bad), second(f.s1, 1);
    CHECK(d.initialize() == gfx_result::not_supported && !d.initialized());
    CHECK(second.initialize() == gfx_result::invalid_argument);
}

TEST(vector_font_renders) {
    fonts f;
    static uint8_t whole[200 * 200], part[200 * 200];
    static uint8_t mem[16384];
    draw_cache scratch(mem, sizeof(mem));
    vector_font eased(f.d2);
    eased.scratch(scratch);
    const vector_font* const all[] = {&f.ttf, &f.otf};
    for (const vector_font* v : all) {
        for (int size : {9, 24, 150}) {
            for (int cp : {int('A'), int('g'), int('%'), int('@'), 0xE9}) {
                font_glyph g;
                CHECK(v->glyph(fixed24_8(size), cp, 0, &g) == gfx_result::success && g.depth == 8);
                const int w = g.dimensions.width, h = g.dimensions.height;
                CHECK(w > 0 && h > 0 && w <= 200 && h <= 200);
                CHECK(v->render(g, g.dimensions.bounds(), whole, 200) == gfx_result::success);
                // the box fits: there's ink along every side (or a hair inside it)
                int l = 0, r = 0, t = 0, b = 0;
                for (int y = 0; y < h; ++y) {
                    l += whole[y * 200] + whole[y * 200 + (w > 1)];
                    r += whole[y * 200 + w - 1] + whole[y * 200 + w - 1 - (w > 1)];
                }
                for (int x = 0; x < w; ++x) {
                    t += whole[x] + whole[x + 200 * (h > 1)];
                    b += whole[(h - 1) * 200 + x] + whole[(h - 1 - (h > 1)) * 200 + x];
                }
                CHECK(l > 0 && r > 0 && t > 0 && b > 0);
                // in pieces, the same pixels
                bool ok = true;
                for (int y = 0; y < h; y += 7) {
                    for (int x = 0; x < w; x += 16) {
                        const rect16 win(uint16_t(x), uint16_t(y), uint16_t(x + 15 < w ? x + 15 : w - 1), uint16_t(y + 6 < h ? y + 6 : h - 1));
                        ok = ok && v->render(g, win, part + y * 200 + x, 200) == gfx_result::success;
                    }
                }
                for (int y = 0; y < h; ++y) ok = ok && memcmp(whole + y * 200, part + y * 200, size_t(w)) == 0;
                CHECK(ok);
                if (v == &f.otf) {  // and with memory to work in
                    CHECK(eased.render(g, g.dimensions.bounds(), part, 200) == gfx_result::success);
                    for (int y = 0; y < h; ++y) ok = ok && memcmp(whole + y * 200, part + y * 200, size_t(w)) == 0;
                    CHECK(ok);
                }
            }
        }
    }
    // 4 and 1 bits
    font_glyph g, n;
    CHECK(f.otf.glyph(fixed24_8(40), '&', 0, &g) == gfx_result::success && f.otf.render(g, g.dimensions.bounds(), whole, 200) == gfx_result::success);
    for (font_bit_depth depth : {font_bit_depth::alpha4, font_bit_depth::alpha1}) {
        f.otf.depth(depth);
        CHECK(f.otf.glyph(fixed24_8(40), '&', 0, &n) == gfx_result::success && n.depth == uint8_t(depth) && n.dimensions == g.dimensions);
        CHECK(f.otf.render(n, n.dimensions.bounds(), part, 100) == gfx_result::success);
        bool ok = true;
        for (int y = 0; y < g.dimensions.height; ++y) {
            for (int x = 0; x < g.dimensions.width; ++x) {
                const int want = whole[y * 200 + x], got = helpers::coverage_at(part + y * 100, x, unsigned(depth));
                ok = ok && (depth == font_bit_depth::alpha1 ? got == (want >= 128 ? 255 : 0) : math::abs(got - want) <= 9);
            }
        }
        CHECK(ok);
    }
}

TEST(vector_text_draws_agree) {
    fonts f;
    font_glyph_cache pre, upright;
    upright.prerotate(false);
    static uint8_t mem[32768];
    draw_cache scratch(mem, sizeof(mem));
    const srect16 r(7, 5, 190, 112);
    const struct { const font* f; int size; } cases[] = {{&f.ttf, 17}, {&f.otf, 15}, {&f.otf, 46}};
    for (const auto& k : cases) {
        for (int rot = 0; rot < 8; ++rot) {
            const default_text_layout l(text_justify::center, text_wrap::word, rotation(rot));
            const text_info t("Any way up, OK", *k.f, k.size);
            clear(g_a);
            CHECK(draw::fast_text(g_a, r, t, l, white) == gfx_result::success);
            CHECK(total(g_a) > 0);
            for (font_glyph_cache* c : {&pre, &pre, &upright, &upright}) {
                clear(g_b);
                CHECK(draw::fast_text(g_b, r, t, l, white, *c) == gfx_result::success);
                CHECK_EQ(worst(), 0);
            }
            // draw::text with a glyph cache is the same picture
            clear(g_b);
            CHECK(draw::text(g_b, r, t, l, white, pre, draw_cache_none, r) == gfx_result::success);
            CHECK_EQ(worst(), 0);
            // outlines: with and without memory, through the identity, and moved by whole pixels
            clear(g_a);
            CHECK(draw::text(g_a, r, t, l, white, r) == gfx_result::success);
            CHECK(total(g_a) > 0);
            clear(g_b);
            CHECK(draw::text(g_b, r, t, l, white, scratch, r) == gfx_result::success);
            CHECK_EQ(worst(), 0);
            clear(g_b);
            CHECK(draw::text(g_b, r.offset(-3, -2), t, l, white, matrix::create_translate(3, 2), resample_mode::automatic, pre, scratch, r) == gfx_result::success);
            CHECK_EQ(worst(), 0);
            // and text_edges, as one shape (glyphs that overlap would differ)
            clear(g_b);
            const text_edges e(r, t, l);
            CHECK(e.status() == gfx_result::success);
            CHECK(draw::rasterize(g_b, e, white, fill_rule::non_zero, scratch, r) == gfx_result::success);
            CHECK(worst() <= 16);
        }
    }
    // a layout cache places kerned text the same, even one far too small for it
    for (size_t slots : {size_t(4), size_t(128)}) {
        text_layout_cache lc(slots);
        default_text_layout l(text_justify::center);
        const text_info t("AV To. LT AVATAR, Ty PA. Wave AV To.", f.otf, 30);
        clear(g_a);
        CHECK(draw::text(g_a, r, t, l, white, scratch) == gfx_result::success);
        l.cache = &lc;
        for (int i = 0; i < 2; ++i) {
            clear(g_b);
            CHECK(draw::text(g_b, r, t, l, white, scratch) == gfx_result::success);
            CHECK_EQ(worst(), 0);
        }
    }
    // turning the layout by a quarter is the same as a matrix that does
    clear(g_a);
    clear(g_b);
    const text_info t("Rg&", f.otf, 40);
    const default_text_layout down(text_justify::top_left, text_wrap::none, rotation::rotate90);
    CHECK(draw::text(g_a, srect16(20, 10, 79, 109), t, down, white, scratch) == gfx_result::success);
    // (x, y) goes to (80 - y, 10 + x)
    CHECK(draw::text(g_b, srect16(0, 0, 99, 59), t, default_text_layout(text_justify::top_left, text_wrap::none), white, matrix(0, 1, -1, 0, 80, 10),
                     resample_mode::automatic, scratch) == gfx_result::success);
    CHECK(worst() <= 3);
}

TEST(text_edges_uses) {
    fonts f;
    static uint8_t mem[32768];
    draw_cache scratch(mem, sizeof(mem));
    const srect16 r(5, 5, 194, 114);
    const default_text_layout l;
    const text_info t("Clip & stroke", f.otf, 44);
    const text_edges e(r, t, l);
    // kept lines draw the same
    edge_list lines(default_allocator());
    const auto kept = flatten_edges(e, lines);
    CHECK(kept.kept());
    clear(g_a);
    clear(g_b);
    CHECK(draw::rasterize(g_a, e, white, fill_rule::non_zero, scratch) == gfx_result::success);
    CHECK(draw::rasterize(g_b, kept, white, fill_rule::non_zero, scratch) == gfx_result::success);
    CHECK(total(g_a) > 0);
    CHECK_EQ(worst(), 0);
    // no memory at all: bands, and the same pixels
    clear(g_b);
    CHECK(draw::rasterize(g_b, e, white) == gfx_result::success);
    CHECK_EQ(worst(), 0);
    // all its ink is inside its bounds
    srect16 b;
    CHECK(e.bounds(&b));
    long outside = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) outside += x < b.x1 || x > b.x2 || y < b.y1 || y > b.y2 ? at(g_a, x, y) : 0;
    }
    CHECK_EQ(outside, 0L);
    // clipping a full rectangle to text is the text
    clear(g_b);
    CHECK(draw::filled_ellipse(g_b, srect16(-400, -400, 600, 600), white, scratch, clip_to(e)) == gfx_result::success);
    CHECK(worst() <= 1);
    // a copy through text as its clip, and a rectangle filled the same way
    clear(g_b);
    CHECK(draw::filled_rectangle(g_b, r, white, scratch, clip_to(e)) == gfx_result::success);
    CHECK(worst() <= 1);
    clear(g_b);
    static uint8_t photo_mem[W * H];
    bitmap<gray> photo(size16(W, H), photo_mem);
    photo.fill(photo.bounds(), white);
    CHECK(draw::copy(g_b, spoint16(0, 0), photo, copy_mode::blend, clip_to(e)) == gfx_result::success);
    CHECK(worst() <= 1);
    // stroked: the same as its outlines recorded in a geometry and stroked
    {
        const text_info o("Oa&", f.otf, 60);
        const text_edges oe(r, o, l);
        struct recorder final : vector_outline_sink {
            geometry& g;
            float s, x, y;
            recorder(geometry& g_) : g(g_), s(0), x(0), y(0) {}
            fixed24_8 px(int32_t v) const { return fixed24_8::from_raw(int32_t(x + float(v) * s + 0.5f)); }
            fixed24_8 py(int32_t v) const { return fixed24_8::from_raw(int32_t(y - float(v) * s + 0.5f)); }
            bool open = false;
            bool move(int32_t a, int32_t b) override {
                if (open) (void)g.close();
                open = true;
                return g.move_to(px(a), py(b)) == gfx_result::success;
            }
            bool line(int32_t a, int32_t b) override { return g.line_to(px(a), py(b)) == gfx_result::success; }
            bool quad(int32_t a, int32_t b, int32_t c, int32_t d) override { return g.quad_to(px(a), py(b), px(c), py(d)) == gfx_result::success; }
            bool cubic(int32_t a, int32_t b, int32_t c, int32_t d, int32_t p, int32_t q) override {
                return g.cubic_to(px(a), py(b), px(c), py(d), px(p), py(q)) == gfx_result::success;
            }
        };
        struct state final {
            recorder* r;
            const ttf_font_decoder* d;
            static gfx_result add(const text_glyph& g, void* v) {
                state& s = *static_cast<state*>(v);
                s.r->x = float(g.pen.x.raw);
                s.r->y = float(g.pen.y.raw);
                return s.d->decode(g.glyph.source.data, *s.r);
            }
        };
        geometry g(default_allocator());
        (void)g.tolerance(fixed24_8::from_raw(16));
        recorder rec(g);
        rec.s = 60.0f / (1984 + 494);
        state st{&rec, &f.d2};
        CHECK(l.layout(o, r, &state::add, &st) == gfx_result::success);
        (void)g.close();
        const int16_t dashes[] = {9, 5};
        for (int k = 0; k < 2; ++k) {
            const stroke_style whole(3, line_cap::round, line_join::round), style = k ? whole.dashed(dashes) : whole;
            clear(g_a);
            clear(g_b);
            CHECK(draw::rasterize(g_a, stroke(oe, style), white, fill_rule::non_zero, scratch) == gfx_result::success);
            CHECK(draw::rasterize(g_b, stroke(g, style), white, fill_rule::non_zero, scratch) == gfx_result::success);
            CHECK(total(g_a) > 0);
            CHECK(worst() <= 12);
            // in bands, the same pixels
            clear(g_b);
            CHECK(draw::rasterize(g_b, stroke(oe, style), white) == gfx_result::success);
            CHECK_EQ(worst(), 0);
        }
    }
    // a raster font has none
    const_buffer_stream s(test_fonts::fixed_fon, sizeof(test_fonts::fixed_fon));
    win_font_decoder w(s);
    CHECK(w.initialize() == gfx_result::success);
    raster_font rf(w);
    const text_edges none(r, text_info("no", rf, 13), l);
    CHECK(none.status() == gfx_result::not_supported && !none.bounds(&b));
    CHECK(text_edges(r, text_info(), l).status() == gfx_result::invalid_argument);
    clear(g_b);
    CHECK(draw::rasterize(g_b, none, white) == gfx_result::not_supported && total(g_b) == 0);
    // blank text has an outline with nothing in it
    const text_edges blank(r, text_info("   ", f.ttf, 20), l);
    CHECK(blank.status() == gfx_result::success && !blank.bounds(&b));
    CHECK(draw::rasterize(g_b, blank, white) == gfx_result::success && total(g_b) == 0);
}

TEST(text_edges_before_the_font_is_ready) {
    // as a global one is, made before main() can initialize the decoder
    const_buffer_stream s(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf));
    ttf_font_decoder d(s);
    const vector_font face(d);
    const srect16 r(5, 5, 194, 114);
    const default_text_layout l;
    const text_info t("early", face, 32);
    const text_edges early(r, t, l);
    CHECK(d.initialize() == gfx_result::success);
    const matrix m = matrix::create_rotate(10);
    clear(g_b);
    // everything it goes through says why there's nothing
    CHECK(early.status() == gfx_result::invalid_state);
    CHECK(draw::rasterize(g_b, early, white) == gfx_result::invalid_state);
    CHECK(draw::rasterize(g_b, early, white, fill_rule::non_zero, m) == gfx_result::invalid_state);
    CHECK(draw::rasterize(g_b, transform(early, m), white) == gfx_result::invalid_state);
    CHECK(draw::rasterize(g_b, stroke(early, stroke_style(2)), white) == gfx_result::invalid_state);
    CHECK(draw::shadow(g_b, early, white, shadow_style({2, 2}, 4)) == gfx_result::invalid_state);
    edge_list lines(default_allocator());
    CHECK(lines.flatten(early) == gfx_result::invalid_state && lines.empty());
    CHECK(lines.flatten(stroke(early, stroke_style(2))) == gfx_result::invalid_state);
    const auto kept = flatten_edges(early, lines);
    CHECK(!kept.kept() && draw::rasterize(g_b, kept, white) == gfx_result::invalid_state);
    CHECK(total(g_b) == 0);
    // made now, it's fine
    const text_edges ready(r, t, l);
    CHECK(draw::rasterize(g_b, flatten_edges(ready, lines), white) == gfx_result::success && total(g_b) > 0);
}

namespace {
// every kind of draw that takes a clip shape, through one. Each should give want, and
// draw something only if drawn is set
template <typename Clip>
void check_clip(const Clip& clip, const font& face, const image& photo, const image& picture, gfx_result want, bool drawn) {
    static uint8_t map_mem[W * H];
    bitmap<alpha_pixel<8>> map(size16(W, H), map_mem);
    map.fill(map.bounds(), alpha_pixel<8>(uint8_t(255)));
    static uint8_t photo_mem[W * H];
    bitmap<gray> flat(size16(W, H), photo_mem);
    flat.fill(flat.bounds(), white);
    const srect16 all(0, 0, W - 1, H - 1);
    const matrix m = matrix::create_rotate(3, spoint16(W / 2, H / 2));
    const default_text_layout l;
    const text_info t("MMMMMMMM MMMMMMMM", face, 60);
    const auto check = [&](gfx_result r) {
        CHECK_EQ(int(r), int(want));
        CHECK_EQ(total(g_b) > 0, drawn);
        clear(g_b);
    };
    clear(g_b);
    check(draw::filled_rectangle(g_b, all, white, clip));
    check(draw::filled_rectangle(g_b, all, white, m, clip));
    check(draw::filled_ellipse(g_b, all, white, draw_cache_none, clip));
    check(draw::line(g_b, srect16(0, 60, W - 1, 60), white, 60, line_cap::butt, clip));
    check(draw::shadow(g_b, ellipse_edges(srect16(50, 40, 60, 60)), white, shadow_style({8, 0}, 20), clip));
    check(draw::copy(g_b, spoint16(0, 0), flat, copy_mode::blend, clip));
    check(draw::copy(g_b, spoint16(0, 0), flat, copy_mode::blend, m, resample_mode::automatic, clip));
    check(draw::icon(g_b, spoint16(0, 0), map, white, false, clip));
    check(draw::text(g_b, all, t, l, white, clip));
    check(draw::image(g_b, spoint16(0, 0), photo, matrix::create_scale(4, 4), resample_mode::automatic, clip));
    check(draw::image(g_b, spoint16(0, 0), picture, matrix::create_scale(.5f, .5f), resample_mode::automatic, clip));
}
}  // namespace

TEST(clips_that_could_not_be_made) {
    const_buffer_stream ps(test_images::photo_png, sizeof(test_images::photo_png)), vs(test_images::everything_tvg, sizeof(test_images::everything_tvg));
    png_image_decoder pd(ps);
    tvg_image_decoder vd(vs);
    CHECK(pd.initialize() == gfx_result::success && vd.initialize() == gfx_result::success);
    const raster_image photo(pd);
    const vector_image picture(vd);

    const_buffer_stream s(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf));
    ttf_font_decoder d(s);
    const vector_font face(d);
    const srect16 r(5, 5, 194, 114);
    const default_text_layout l;
    const text_info t("clip", face, 90);
    const text_edges early(r, t, l);
    CHECK(d.initialize() == gfx_result::success);
    const text_edges ready(r, t, l), blank(r, text_info("  ", face, 90), l);
    const matrix m = matrix::create_rotate(5);
    const gfx_result ok = gfx_result::success, bad = gfx_result::invalid_state;
    edge_list lines(default_allocator());
    // made too early: nothing is drawn, and it says so, whatever the shape goes through
    check_clip(clip_to(early), face, photo, picture, bad, false);
    check_clip(clip_to(early, fill_rule::non_zero, r), face, photo, picture, bad, false);
    check_clip(clip_to(transform(early, m)), face, photo, picture, bad, false);
    check_clip(clip_to(stroke(early, stroke_style(4))), face, photo, picture, bad, false);
    check_clip(clip_to(flatten_edges(early, lines)), face, photo, picture, bad, false);
    // one with nothing in it isn't an error
    check_clip(clip_to(blank), face, photo, picture, ok, false);
    // and one that's fine draws
    check_clip(clip_to(ready), face, photo, picture, ok, true);
    check_clip(clip_to(flatten_edges(ready, lines)), face, photo, picture, ok, true);
    // if the shape and the clip both failed, it's the shape's
    const text_edges none(r, text_info(), l);
    CHECK(none.status() == gfx_result::invalid_argument);
    CHECK(draw::rasterize(g_b, none, white, fill_rule::non_zero, clip_to(early)) == gfx_result::invalid_argument);
    CHECK(draw::rasterize(g_b, ready, white, fill_rule::non_zero, clip_to(early)) == bad);
    CHECK_EQ(total(g_b), 0L);
}

TEST(ttf_damaged_files) {
    // files cut short or scribbled on fail, or draw something wrong, but don't
    // hang or touch what they shouldn't (run this under ASan)
    uint32_t seed = 77;
    const auto rnd = [&seed](uint32_t n) {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 8) % n;
    };
    static uint8_t copy[20000];
    int opened = 0;
    for (int it = 0; it < 600; ++it) {
        const uint8_t* const from = (it & 1) ? test_fonts::inter_otf : test_fonts::poppins_ttf;
        const uint32_t full = (it & 1) ? uint32_t(sizeof(test_fonts::inter_otf)) : uint32_t(sizeof(test_fonts::poppins_ttf));
        memcpy(copy, from, full);
        const uint32_t size = it % 7 == 0 ? rnd(full) : full;
        for (uint32_t k = 0, n = rnd(it % 3 == 0 ? 4 : 60); k < n; ++k) copy[300 + rnd(full - 300)] = uint8_t(rnd(256));
        const_buffer_stream s(copy, size);
        ttf_font_decoder d(s);
        if (d.initialize() != gfx_result::success) continue;
        ++opened;
        vector_font f(d);
        font_glyph_cache c(default_allocator(), 20000);
        const srect16 r(0, 0, W - 1, H - 1);
        const text_info t("Damaged goods, AV & 123%", f, 30);
        (void)draw::fast_text(g_a, r, t, white, c);
        (void)draw::text(g_a, r, t, default_text_layout(), white);
        (void)draw::rasterize(g_a, text_edges(r, t, default_text_layout()), white);
    }
    CHECK(opened > 200);
    clear(g_a);
}

TEST(vector_text_output_images) {
    // out/text_ttf_*.bmp, to look at
    using rgb = rgb_pixel<24>;
    static uint8_t mem[320 * 240 * 3];
    bitmap<rgb> b(size16(320, 240), mem);
    const rgb ink(20, 40, 90), paper(255, 255, 255);
    const auto save = [&](const char* name) {
        CHECK(test::write_bmp(name, 320, 240, [&](int x, int y) {
            rgb p;
            (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
            return 0xFF000000u | uint32_t(p.channel<0>()) << 16 | uint32_t(p.channel<1>()) << 8 | p.channel<2>();
        }));
        b.fill(b.bounds(), paper);
    };
    b.fill(b.bounds(), paper);
    fonts f;
    draw_cache scratch(default_allocator());
    const default_text_layout line(text_justify::top_left, text_wrap::none);
    // whole pixels on the left, fractions on the right
    int y = 4;
    for (int em : {8, 10, 12, 14, 18, 24, 32}) {
        const vector_font* const v[] = {&f.ttf, &f.otf};
        for (const vector_font* k : v) {
            const fixed24_8 size = k->em_size(em);
            const text_info t(em < 20 ? "illicit WAVE To. fjord 0123" : "WAVE To.", *k, size);
            const int16_t h = int16_t(size.raw >> 8);
            CHECK(draw::fast_text(b, srect16(4, int16_t(y), 158, int16_t(y + h)), t, line, ink) == gfx_result::success);
            CHECK(draw::text(b, srect16(164, int16_t(y), 319, int16_t(y + h)), t, line, ink, scratch) == gfx_result::success);
            y += em + 1 + em / 8;
        }
    }
    save("out/text_ttf_sizes.bmp");
    // painted, stroked, through a matrix, and as a clip
    const gradient_stop<rgb> stops[] = {{ufixed16_16(0), rgb(220, 30, 60)}, {ufixed16_16(1), rgb(30, 60, 220)}};
    const linear_gradient ramp(spoint16(0, 0), spoint16(319, 0), stops);
    CHECK(draw::text(b, srect16(8, 0, 319, 60), text_info("Gradient", f.ttf, f.ttf.em_size(36)), line, ramp, scratch) == gfx_result::success);
    CHECK(draw::text(b, srect16(40, 100, 319, 150), text_info("Rotated text", f.otf, f.otf.em_size(30)), line, ink, matrix::create_rotate(-9, spoint16(160, 110)),
                     resample_mode::automatic, scratch) == gfx_result::success);
    const text_edges big(srect16(4, 150, 319, 239), text_info("Stripes", f.otf, f.otf.em_size(72)), line);
    for (int x = 0; x < 320; x += 12) {
        CHECK(draw::line(b, srect16(int16_t(x - 40), 240, int16_t(x + 50), 140), (x / 12) & 1 ? rgb(230, 120, 20) : rgb(20, 130, 120), 7, line_cap::butt, scratch,
                         clip_to(big)) == gfx_result::success);
    }
    const text_edges outlined(srect16(176, 0, 319, 90), text_info("Stroke", f.ttf, f.ttf.em_size(36)), line);
    CHECK(draw::rasterize(b, stroke(outlined, stroke_style(fixed24_8(4), line_cap::butt, line_join::round)), rgb(20, 40, 90), fill_rule::non_zero, scratch) == gfx_result::success);
    CHECK(draw::rasterize(b, outlined, rgb(255, 210, 60), fill_rule::non_zero, scratch) == gfx_result::success);
    save("out/text_ttf_paint_clip.bmp");
}
