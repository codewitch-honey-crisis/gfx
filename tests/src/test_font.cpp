// session 18: raster fonts (win and vlw decoders, raster_font), the glyph
// cache, text layout, and draw::fast_text / draw::text. The font files are
// made here, so none are needed.
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <thread>
#include <vector>

#include "../data/test_fonts.hpp"
#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;

namespace {
using gray = gsc_pixel<8>;
const gray white(uint8_t(255));
constexpr int W = 160, H = 100;
using gbmp = static_bitmap<gray, W, H>;
gbmp g_a, g_b;
void clear(gbmp& b) { b.fill(b.bounds(), gray(uint8_t(0))); }
int at(const gbmp& b, int x, int y) { return b.cbuffer().cdata[y * W + x]; }
bool same() { return memcmp(g_a.cbuffer().cdata, g_b.cbuffer().cdata, size_t(W * H)) == 0; }
long total(const gbmp& b) {
    long t = 0;
    for (int i = 0; i < W * H; ++i) t += b.cbuffer().cdata[i];
    return t;
}

// ---- font files ----
struct file final {
    uint8_t data[24000];
    size_t size;
    void p8(uint32_t v) { data[size++] = uint8_t(v); }
    void p16(uint32_t v) { p8(v); p8(v >> 8); }
    void p32(uint32_t v) { p16(v); p16(v >> 16); }
    void b32(uint32_t v) { p8(v >> 24); p8(v >> 16); p8(v >> 8); p8(v); }
    void zero(size_t to) { while (size < to) p8(0); }
    void set16(size_t at, uint32_t v) { data[at] = uint8_t(v); data[at + 1] = uint8_t(v >> 8); }
};
file g_fon, g_vlw;
// the pixels of the made-up fonts
int fon_width(int ch, int height) { return ch == ' ' ? height / 2 : height / 2 + ch % 5; }
bool fon_pixel(int ch, int height, int x, int y) { return ch > ' ' && ((x * 7 + y * 13 + ch * 5 + height) % 11) < 5; }
constexpr int k_first = 32, k_last = 255;
void put_fnt(file& f, int version, int height, int charset, bool vector = false) {
    const size_t start = f.size, table = version == 3 ? 0x94 : 0x76, entry = version == 3 ? 6 : 4;
    f.p16(version == 3 ? 0x300 : 0x200);
    f.zero(start + table);
    f.set16(start + 0x42, vector ? 1 : 0);
    f.set16(start + 0x4A, uint32_t(height * 3 / 4));
    f.set16(start + 0x4E, 1);
    f.data[start + 0x55] = uint8_t(charset);
    f.set16(start + 0x58, uint32_t(height));
    f.data[start + 0x5F] = uint8_t(k_first);
    f.data[start + 0x60] = uint8_t(k_last);
    f.data[start + 0x61] = uint8_t('?' - k_first);
    uint32_t at = uint32_t(table + entry * (k_last - k_first + 2));
    for (int ch = k_first; ch <= k_last + 1; ++ch) {
        const int w = ch > k_last ? 8 : fon_width(ch, height);
        f.p16(uint32_t(w));
        if (version == 3) f.p32(at); else f.p16(at);
        if (ch <= k_last) at += uint32_t((w + 7) / 8 * height);
    }
    for (int ch = k_first; ch <= k_last; ++ch) {
        const int w = fon_width(ch, height);
        for (int c = 0; c < (w + 7) / 8; ++c) {
            for (int y = 0; y < height; ++y) {
                uint32_t b = 0;
                for (int i = 0; i < 8; ++i) b = b << 1 | (c * 8 + i < w && fon_pixel(ch, height, c * 8 + i, y) ? 1u : 0u);
                f.p8(b);
            }
        }
    }
}
// a .fon with 8 and 20 pixel sizes (and a vector font between them)
void make_fon(int charset) {
    file& f = g_fon;
    f.size = 0;
    f.p8('M'); f.p8('Z');
    f.zero(0x3C);
    f.p32(0x80);
    f.zero(0x80);
    f.p8('N'); f.p8('E');
    f.zero(0x80 + 0x24);
    f.p16(0x40);
    f.zero(0x80 + 0x40);
    f.p16(4);
    f.p16(0x8007); f.p16(1); f.p32(0);  // a font directory, skipped
    f.zero(f.size + 12);
    f.p16(0x8008); f.p16(3); f.p32(0);
    const size_t entries = f.size;
    f.zero(f.size + 36);
    f.p16(0);
    for (int i = 0; i < 3; ++i) {
        f.zero((f.size + 15) / 16 * 16);
        f.set16(entries + size_t(i) * 12, uint32_t(f.size / 16));
        put_fnt(f, i == 2 ? 3 : 2, i == 2 ? 20 : 8, charset, i == 1);
    }
}
int vlw_alpha(int cp, int x, int y) { return (cp * 31 + x * 57 + y * 91) & 255; }
const int k_vlw_height = 14;
void make_vlw(bool sorted) {
    file& f = g_vlw;
    f.size = 0;
    const int count = 95;
    f.b32(uint32_t(count)); f.b32(11); f.b32(16); f.b32(0); f.b32(12); f.b32(4);
    for (int i = 0; i < count; ++i) {
        const int cp = '!' + (sorted ? i : count - 1 - i);
        f.b32(uint32_t(cp)); f.b32(k_vlw_height); f.b32(uint32_t(4 + cp % 6)); f.b32(uint32_t(6 + cp % 6)); f.b32(11); f.b32(uint32_t(cp % 3 - 1)); f.b32(0);
    }
    for (int i = 0; i < count; ++i) {
        const int cp = '!' + (sorted ? i : count - 1 - i);
        for (int y = 0; y < k_vlw_height; ++y) {
            for (int x = 0; x < 4 + cp % 6; ++x) f.p8(uint32_t(vlw_alpha(cp, x, y)));
        }
    }
}
// a layout that records what another places
struct placed final {
    text_glyph glyphs[64];
    int count;
    static gfx_result add(const text_glyph& g, void* s) {
        placed& p = *static_cast<placed*>(s);
        if (p.count < 64) p.glyphs[p.count++] = g;
        return gfx_result::success;
    }
};
placed g_placed;
void place(const text_layout& l, const text_info& i, const srect16& r) {
    g_placed.count = 0;
    CHECK(l.layout(i, r, &placed::add, &g_placed) == gfx_result::success);
}
}  // namespace

TEST(font_code_pages) {
    // every byte from 32 up goes to Unicode and back
    const text_encoder* const pages[] = {&text_encoding::cp437, &text_encoding::cp1252};
    for (const text_encoder* e : pages) {
        for (int b = 32; b < 256; ++b) {
            const uint8_t in = uint8_t(b);
            int32_t cp = 0;
            size_t n = 1;
            CHECK(e->to_utf32(&in, &cp, &n) == text_result::success && n == 1);
            uint8_t out = 0;
            CHECK(e->from_utf32(cp, &out, &n) == text_result::success && n == 1);
            CHECK_EQ(int(out), b);
        }
        uint8_t out;
        size_t n = 1;
        CHECK(e->from_utf32(0x4E00, &out, &n) == text_result::invalid_format);
        n = 0;
        CHECK(e->from_utf32('A', &out, &n) == text_result::out_of_space && n == 1);
    }
    uint8_t out = 0;
    size_t n = 1;
    CHECK(text_encoding::cp437.from_utf32(0xE9, &out, &n) == text_result::success && out == 0x82);
    CHECK(text_encoding::cp437.from_utf32(0x263A, &out, &n) == text_result::success && out == 1);
    CHECK(text_encoding::cp1252.from_utf32(0x20AC, &out, &n) == text_result::success && out == 0x80);
}

TEST(font_win_decoder) {
    make_fon(255);
    const_buffer_stream s(g_fon.data, g_fon.size);
    win_font_decoder d(s);
    CHECK(!d.initialized());
    CHECK(d.initialize() == gfx_result::success);
    CHECK_EQ(int(d.strikes()), 2);  // (not the vector one)
    CHECK_EQ(int(d.strike(0).height), 8);
    CHECK_EQ(int(d.strike(1).height), 20);
    CHECK_EQ(int(d.strike(1).ascent), 15);
    CHECK_EQ(int(d.strike(1).leading), 1);
    for (size_t k = 0; k < 2; ++k) {
        const int h = d.strike(k).height;
        for (int ch = k_first; ch < 127; ++ch) {
            raster_glyph g;
            CHECK(d.glyph(k, ch, &g) == gfx_result::success);
            CHECK_EQ(int(g.dimensions.width), fon_width(ch, h));
            uint8_t rows[20 * 2];
            CHECK(d.decode(k, g, g.dimensions.bounds(), rows, size_t(g.dimensions.width + 7) / 8) == gfx_result::success);
            bool ok = true;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < g.dimensions.width; ++x) {
                    ok = ok && (helpers::coverage_at(rows + y * ((g.dimensions.width + 7) / 8), x, 1) != 0) == fon_pixel(ch, h, x, y);
                }
            }
            CHECK(ok);
        }
    }
    // the character set maps codepoints: U+00E9 is 0x82 in code page 437
    raster_glyph a, b;
    CHECK(d.glyph(0, 0xE9, &a) == gfx_result::success);
    win_font_decoder raw(s, &text_encoding::latin1);
    CHECK(raw.initialize() == gfx_result::success);
    CHECK(raw.glyph(0, 0x82, &b) == gfx_result::success);
    CHECK_EQ(a.data, b.data);
    // what it doesn't have
    CHECK(d.glyph(0, 0x4E00, &a) == gfx_result::invalid_argument);
    CHECK(d.default_glyph(0, &a) == gfx_result::success && d.glyph(0, '?', &b) == gfx_result::success);
    CHECK_EQ(a.data, b.data);
    // a bare .fnt
    g_fon.size = 0;
    put_fnt(g_fon, 2, 12, 0);
    const_buffer_stream s2(g_fon.data, g_fon.size);
    win_font_decoder f(s2);
    CHECK(f.initialize() == gfx_result::success && f.strikes() == 1 && f.strike(0).height == 12);
}

TEST(font_vlw_decoder) {
    for (int sorted = 0; sorted < 2; ++sorted) {
        make_vlw(sorted != 0);
        const_buffer_stream s(g_vlw.data, g_vlw.size);
        vlw_font_decoder d(s);
        CHECK(d.initialize() == gfx_result::success);
        CHECK(d.strike(0).height == 16 && d.strike(0).ascent == 12 && d.strike(0).depth == 8 && !d.strike(0).monospace);
        for (int cp = '!'; cp < '!' + 95; ++cp) {
            raster_glyph g;
            CHECK(d.glyph(0, cp, &g) == gfx_result::success);
            CHECK(g.dimensions == size16(uint16_t(4 + cp % 6), uint16_t(k_vlw_height)) && g.offset == spoint16(int16_t(cp % 3 - 1), -11) && g.advance == 6 + cp % 6);
            uint8_t rows[16 * 16];
            CHECK(d.decode(0, g, g.dimensions.bounds(), rows, 16) == gfx_result::success);
            bool ok = true;
            for (int y = 0; y < k_vlw_height; ++y) {
                for (int x = 0; x < g.dimensions.width; ++x) ok = ok && rows[y * 16 + x] == vlw_alpha(cp, x, y);
            }
            CHECK(ok);
        }
        raster_glyph g;
        CHECK(d.glyph(0, ' ', &g) == gfx_result::success && g.advance == 4 && g.dimensions.width == 0);
        CHECK(d.glyph(0, 0x3B1, &g) == gfx_result::invalid_argument);
    }
}

TEST(font_damaged_files) {
    // files cut short or scribbled on fail, or give wrong pictures, but don't
    // read or write where they shouldn't (run this under ASan)
    uint32_t seed = 12;
    const auto rnd = [&seed](uint32_t n) {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 8) % n;
    };
    static uint8_t copy[24000];
    static gbmp dst;
    for (int it = 0; it < 400; ++it) {
        make_fon(255);
        make_vlw(true);
        file& f = (it & 1) ? g_vlw : g_fon;
        memcpy(copy, f.data, f.size);
        const size_t size = it % 3 == 0 ? rnd(uint32_t(f.size)) : f.size;
        for (int k = 0; k < int(rnd(12)); ++k) copy[rnd(it % 5 == 0 ? uint32_t(f.size) : 700u)] = uint8_t(rnd(256));
        const_buffer_stream s(copy, size);
        win_font_decoder w(s);
        vlw_font_decoder v(s);
        const gfx_result r = (it & 1) ? v.initialize() : w.initialize();
        if (r != gfx_result::success) continue;
        raster_font fw(w), fv(v);
        const font& fo = (it & 1) ? static_cast<const font&>(fv) : fw;
        font_glyph_cache c(default_allocator(), 4000);
        (void)draw::fast_text(dst, srect16(0, 0, 159, 99), text_info("Damaged goods, 123", fo, 15), white, c);
        (void)draw::fast_text(dst, srect16(0, 0, 159, 99), text_info("Damaged goods, 123", fo), white);
    }
}

TEST(font_sizes_and_resampling) {
    make_fon(0);
    make_vlw(true);
    const_buffer_stream s1(g_fon.data, g_fon.size), s2(g_vlw.data, g_vlw.size);
    win_font_decoder w(s1);
    vlw_font_decoder v(s2);
    CHECK(w.initialize() == gfx_result::success && v.initialize() == gfx_result::success);
    raster_font_decoder* const both[] = {&w, &v};
    raster_font f(both);
    CHECK_EQ(int(f.sizes()), 3);
    CHECK(f.size_at(2) == fixed24_8(16));
    // the size asked for, from the next one up
    const int asked[] = {5, 8, 9, 16, 17, 20, 33}, from[] = {0, 0, 2, 2, 1, 1, 1};
    for (int i = 0; i < 7; ++i) {
        font_glyph g;
        font_metrics m;
        CHECK(f.glyph(fixed24_8(asked[i]), 'A', 0, &g) == gfx_result::success);
        CHECK(f.metrics(fixed24_8(asked[i]), &m) == gfx_result::success);
        CHECK_EQ(int(g.table), from[i]);
        CHECK(g.size == fixed24_8(asked[i]) && m.ascent + m.descent == fixed24_8(asked[i]));
    }
    // resizing keeps the ink: its area scales by the square of the size
    for (int cp = 'A'; cp < 'K'; ++cp) {
        font_glyph g;
        long native = 0;
        uint8_t rows[48 * 48];
        CHECK(f.glyph(fixed24_8(20), cp, 0, &g) == gfx_result::success && g.depth == 1);
        CHECK(f.render(g, g.dimensions.bounds(), rows, 2) == gfx_result::success);
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < g.dimensions.width; ++x) native += helpers::coverage_at(rows + y * 2, x, 1);
        }
        for (int size : {17, 19, 30, 40}) {
            CHECK(f.glyph(fixed24_8(size), cp, 0, &g) == gfx_result::success && g.depth == 8);
            CHECK(f.render(g, g.dimensions.bounds(), rows, 48) == gfx_result::success);
            long sum = 0;
            for (int y = 0; y < g.dimensions.height; ++y) {
                for (int x = 0; x < g.dimensions.width; ++x) sum += rows[y * 48 + x];
            }
            const long want = native * size * size / 400;
            // (enlarging, the edges fade past the rectangle: a pixel's worth)
            const long slack = size > 20 ? want / 8 : want / 50;
            if (sum < want - slack || sum > want + slack) printf("    %c at %d: %ld, not %ld\n", cp, size, sum, want);
            CHECK(sum >= want - slack && sum <= want + slack);
        }
    }
    // none: the nearest size, as it is; and a new id, so caches start over
    const uint32_t id = f.id();
    f.interpolation(resample_mode::none);
    CHECK(f.id() != id);
    font_glyph g;
    CHECK(f.glyph(fixed24_8(9), 'A', 0, &g) == gfx_result::success && g.table == 0 && g.size == fixed24_8(8));
    CHECK(f.glyph(fixed24_8(100), 'A', 0, &g) == gfx_result::success && g.table == 1 && g.size == fixed24_8(20));
    // nearest, doubled, is blocks
    f.interpolation(resample_mode::nearest);
    f.scaled_depth(font_bit_depth::alpha1);
    uint8_t rows[40 * 4];
    CHECK(f.glyph(fixed24_8(40), 'B', 0, &g) == gfx_result::success && g.depth == 1);
    CHECK(f.render(g, g.dimensions.bounds(), rows, 4) == gfx_result::success);
    bool ok = true;
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < g.dimensions.width; ++x) ok = ok && (helpers::coverage_at(rows + y * 4, x, 1) != 0) == fon_pixel('B', 20, x / 2, y / 2);
    }
    CHECK(ok);
}

TEST(font_glyph_cache_limits) {
    make_fon(0);
    const_buffer_stream s(g_fon.data, g_fon.size);
    win_font_decoder d(s);
    CHECK(d.initialize() == gfx_result::success);
    raster_font f(d), f2(d);
    stats_allocator stats(default_allocator());
    {
        font_glyph_cache c(stats, 1500, 0, 8);
        font_glyph g;
        for (int round = 0; round < 3; ++round) {
            for (int cp = 33; cp < 120; ++cp) {
                CHECK(f.glyph(fixed24_8(20), cp, 0, &g) == gfx_result::success);
                const font_glyph_cache::entry* const e = c.get(f, g, rotation(cp & 7));
                CHECK(e != nullptr && e->turned() == rotation(cp & 7) && e->dimensions() == rotate_size(g.dimensions, rotation(cp & 7)));
                CHECK(c.memory_size() <= 1500 && stats.live() == c.memory_size());
            }
        }
        CHECK(c.entries() > 1);
        // the same glyph is the same entry, and another font's isn't
        const auto* const e1 = c.get(f, g);
        CHECK(c.get(f, g) == e1);
        CHECK(c.get(f2, g) != e1);
        const size_t n = c.entries();
        c.remove(f2);
        CHECK_EQ(c.entries(), n - 1);
        CHECK(c.get(f, g) == e1);
        c.max_entries(2);
        CHECK(c.entries() == 2 && c.get(f, g) == e1);
        c.max_memory_size(100);
        CHECK(c.memory_size() <= 100);
        CHECK(c.get(f, g) == nullptr);  // too big for it now
        c.clear();
        CHECK_EQ(c.entries(), size_t(0));
    }
    CHECK_EQ(stats.live(), size_t(0));
    // memory that runs out: it makes room by dropping glyphs
    static uint8_t mem[1024];
    chunked_arena_allocator arena(default_allocator(), 256, mem, sizeof(mem));
    font_glyph_cache none(arena, 1, 0, 8);
    font_glyph g;
    CHECK(f.glyph(fixed24_8(20), 'A', 0, &g) == gfx_result::success);
    CHECK(none.get(f, g) == nullptr);
}

TEST(font_ids_across_threads) {
    // fonts made on several threads at once all get ids of their own (run this
    // under TSan too), and each thread draws with a font, stream and cache of
    // its own as one thread would
    make_fon(0);
    constexpr int k_threads = 8, k_fonts = 20000;
    clear(g_a);
    const srect16 r(0, 0, W - 1, H - 1);
    {
        const_buffer_stream s(g_fon.data, g_fon.size);
        win_font_decoder d(s);
        CHECK(d.initialize() == gfx_result::success);
        CHECK(draw::fast_text(g_a, r, text_info("Threads", raster_font(d), 20), white) == gfx_result::success);
    }
    std::vector<uint32_t> ids[k_threads];
    std::vector<gbmp> drawn(k_threads);
    bool drew[k_threads] = {};
    std::vector<std::thread> threads;
    for (int t = 0; t < k_threads; ++t) {
        threads.emplace_back([&, t] {
            const_buffer_stream s(g_fon.data, g_fon.size);
            win_font_decoder d(s);
            if (d.initialize() != gfx_result::success) return;
            ids[t].reserve(k_fonts + 1);
            for (int i = 0; i < k_fonts; ++i) ids[t].push_back(raster_font(d).id());
            raster_font f(d);
            ids[t].push_back(f.id());
            font_glyph_cache c;
            clear(drawn[size_t(t)]);
            drew[t] = draw::fast_text(drawn[size_t(t)], r, text_info("Threads", f, 20), white, c) == gfx_result::success;
        });
    }
    for (std::thread& t : threads) t.join();
    std::vector<uint32_t> all;
    for (int t = 0; t < k_threads; ++t) {
        CHECK(drew[t] && memcmp(drawn[size_t(t)].cbuffer().cdata, g_a.cbuffer().cdata, size_t(W * H)) == 0);
        all.insert(all.end(), ids[t].begin(), ids[t].end());
    }
    std::sort(all.begin(), all.end());
    CHECK_EQ(all.size(), size_t(k_threads) * (k_fonts + 1));
    CHECK(std::adjacent_find(all.begin(), all.end()) == all.end());
    CHECK(all.front() != 0);  // (caches take 0 for no font)
}

TEST(text_draws_agree) {
    // cached or not, turned before or after, fast_text or text: the same
    // pixels, and they're the font's
    make_fon(0);
    make_vlw(true);
    const_buffer_stream s1(g_fon.data, g_fon.size), s2(g_vlw.data, g_vlw.size);
    win_font_decoder w(s1);
    vlw_font_decoder v(s2);
    CHECK(w.initialize() == gfx_result::success && v.initialize() == gfx_result::success);
    raster_font fw(w), fv(v);
    font_glyph_cache pre, upright;
    upright.prerotate(false);
    const srect16 r(7, 5, 150, 92);
    // 20: 1 bit; 13: resized to 4 bits; 16: 8 bits; 45: too big for the stack buffer
    fw.scaled_depth(font_bit_depth::alpha4);
    const struct { const font* f; int size; } cases[] = {{&fw, 20}, {&fw, 13}, {&fv, 16}, {&fv, 45}};
    for (const auto& k : cases) {
        for (int rot = 0; rot < 8; ++rot) {
            const default_text_layout l(text_justify::center, text_wrap::word, rotation(rot));
            const text_info t("Any way up, OK", *k.f, k.size);
            clear(g_a);
            CHECK(draw::fast_text(g_a, r, t, l, white) == gfx_result::success);
            CHECK(total(g_a) > 0);
            for (int pass = 0; pass < 2; ++pass) {  // (the second from the cache)
                clear(g_b);
                CHECK(draw::fast_text(g_b, r, t, l, white, pre) == gfx_result::success);
                CHECK(same());
                clear(g_b);
                CHECK(draw::fast_text(g_b, r, t, l, white, upright) == gfx_result::success);
                CHECK(same());
            }
            clear(g_b);
            CHECK(draw::text(g_b, r, t, l, white, r) == gfx_result::success);
            CHECK(same());
            clear(g_b);
            CHECK(draw::text(g_b, r, t, l, white, matrix::identity, resample_mode::automatic, upright, draw_cache_none, r) == gfx_result::success);
            CHECK(same());
            // a whole-pixel matrix moves it
            clear(g_b);
            CHECK(draw::text(g_b, r.offset(-3, -2), t, l, white, matrix::create_translate(3, 2), resample_mode::automatic, pre, draw_cache_none, r) ==
                  gfx_result::success);
            CHECK(same());
        }
    }
    // the first character's pixels, straight from the file's
    clear(g_a);
    CHECK(draw::fast_text(g_a, srect16(10, 10, 150, 90), text_info("Q", fw, 20), white) == gfx_result::success);
    bool ok = true;
    for (int y = 0; y < 20; ++y) {
        for (int x = 0; x < fon_width('Q', 20); ++x) ok = ok && (at(g_a, 10 + x, 10 + y) == 255) == fon_pixel('Q', 20, x, y);
    }
    CHECK(ok);
    // it stops at its rectangle, and at a clip
    clear(g_a);
    CHECK(draw::fast_text(g_a, srect16(20, 20, 60, 45), text_info("Too much text for this", fw, 20), white, srect16(0, 0, 50, 99)) == gfx_result::success);
    long outside = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (x < 20 || x > 50 || y < 20 || y > 45) outside += at(g_a, x, y);
        }
    }
    CHECK(outside == 0 && total(g_a) > 0);
    // a gradient runs across the whole text
    const gradient_stop<gray> stops[] = {{ufixed16_16(0), gray(uint8_t(40))}, {ufixed16_16(1), white}};
    linear_gradient ramp(spoint16(0, 0), spoint16(159, 0), stops);
    clear(g_a);
    clear(g_b);
    CHECK(draw::text(g_a, r, text_info("MMMMMMMM", fw, 20), default_text_layout(), ramp) == gfx_result::success);
    CHECK(draw::copy(g_b, spoint16(0, 0), ramp.transformed(matrix()), rect16(0, 0, W - 1, H - 1)) == gfx_result::success);
    ok = true;
    for (int i = 0; i < W * H; ++i) {
        const int c = g_a.cbuffer().cdata[i];
        ok = ok && (c == 0 || c - int(g_b.cbuffer().cdata[i]) <= 1);
        ok = ok && (c == 0 || int(g_b.cbuffer().cdata[i]) - c <= 1);
    }
    CHECK(ok && total(g_a) > 0);
}

TEST(text_layout_lines) {
    make_fon(0);
    const_buffer_stream s(g_fon.data, g_fon.size);
    win_font_decoder d(s);
    CHECK(d.initialize() == gfx_result::success);
    raster_font f(d);
    text_layout_cache lc(16);
    const auto width = [](const char* t) {
        int w = 0;
        for (; *t; ++t) w += fon_width(*t, 8);
        return w;
    };
    const srect16 r(10, 20, 10 + 59, 20 + 49);
    for (int cached = 0; cached < 2; ++cached) {
        default_text_layout l;
        l.cache = cached ? &lc : nullptr;
        // words wrap, spaces at the break vanish, newlines of any kind break
        const text_info t("one two  three\r\nfour-five\n\nsix", f, 8);
        place(l, t, r);
        int line = -1, last = -1, starts[8], first_cp[8];
        for (int i = 0; i < g_placed.count; ++i) {
            const text_glyph& g = g_placed.glyphs[i];
            if (g.location.y != last && line < 7) {
                last = g.location.y;
                starts[++line] = g.location.x;
                first_cp[line] = g.codepoint;
                CHECK_EQ((g.location.y - 20) % 9, 0);  // 8 and 1 of leading
            }
            CHECK(int(g.location.x) + g.glyph.dimensions.width - 1 <= r.x2);
            CHECK_EQ(int(static_cast<const char*>(t.text)[g.position]), int(g.codepoint));
        }
        CHECK(line >= 3);
        for (int i = 0; i <= line; ++i) CHECK(starts[i] == 10 && first_cp[i] != ' ');
        // right and centered, to the pixel
        l.wrap = text_wrap::none;
        l.justify = text_justify::bottom_right;
        place(l, text_info("ab\ncde  ", f, 8), r);
        CHECK_EQ(int(g_placed.glyphs[0].location.x), 70 - width("ab"));
        CHECK_EQ(int(g_placed.glyphs[2].location.x), 70 - width("cde"));  // not counting the spaces
        CHECK_EQ(int(g_placed.glyphs[2].location.y), 70 - 9);
        l.justify = text_justify::center;
        place(l, text_info("ab", f, 8), r);
        CHECK(math::abs(int(g_placed.glyphs[0].location.x) - (10 + (60 - width("ab")) / 2)) <= 1);
        CHECK(math::abs(int(g_placed.glyphs[0].location.y) - (20 + (50 - 9) / 2)) <= 1);
        srect16 area;
        CHECK(l.measure(text_info("ab", f, 8), r, &area) == gfx_result::success);
        CHECK(area.x1 <= g_placed.glyphs[0].location.x && int(area.width()) >= width("ab") && int(area.width()) <= width("ab") + 1);
        // margins and tabs
        l.justify = text_justify::top_left;
        l.margins = smargins16(5, 3, 0, 0);
        place(l, text_info("a\tb", f, 8), srect16(0, 0, 159, 99));
        CHECK(g_placed.glyphs[0].location == spoint16(5, 3));
        CHECK_EQ(int(g_placed.glyphs[1].location.x), 5 + 4 * fon_width('M', 8));
        l.margins = smargins16();
        // a word too long for a line breaks in the middle
        l.wrap = text_wrap::word;
        place(l, text_info("abcdefghijklmnopqrstuvwxyz", f, 8), r);
        CHECK_EQ(g_placed.count, 26);
        CHECK(g_placed.glyphs[25].location.y > 20);
        // turned, a line of text runs down from the top right
        l.wrap = text_wrap::none;
        l.turned = rotation::rotate90;
        place(l, text_info("ab", f, 8), r);
        CHECK(g_placed.glyphs[0].location == spoint16(int16_t(70 - 8), 20));
        CHECK_EQ(int(g_placed.glyphs[1].location.y), 20 + fon_width('a', 8));
        CHECK(l.measure(text_info("ab", f, 8), r, &area) == gfx_result::success);
        CHECK(int(area.height()) == width("ab") && area.x2 == r.x2);
        l.turned = rotation::none;
        // size 0: the largest size that fits, or the smallest
        fixed24_8 size;
        CHECK(l.measure(text_info("ab", f), r, &area, &size) == gfx_result::success && size == fixed24_8(20));
        CHECK(l.measure(text_info("abcdef", f), r, &area, &size) == gfx_result::success && size == fixed24_8(8));
        CHECK(l.measure(text_info("a\nb\nc\nd\ne\nf\ng\nh", f), r, &area, &size) == gfx_result::success && size == fixed24_8(8));
        CHECK(l.measure(text_info("", f), r, &area) == gfx_result::canceled);
    }
    // text in another encoding, and bytes that aren't text
    default_text_layout l;
    const uint8_t oem[] = {'a', 0x82};
    place(l, text_info(oem, 2, f, 8, text_encoding::cp437), r);
    CHECK(g_placed.count == 2 && g_placed.glyphs[1].codepoint == 0xE9);
    place(l, text_info("a\xFF" "b", f, 8), r);
    CHECK(g_placed.count == 3 && g_placed.glyphs[1].codepoint == 0xFFFD);
    CHECK(l.layout(text_info(), r, &placed::add, &g_placed) == gfx_result::invalid_argument);
}

TEST(text_layout_editing) {
    // lines(), offset_at() and position_at() say where layout() puts things
    make_fon(0);
    const_buffer_stream s(g_fon.data, g_fon.size);
    win_font_decoder d(s);
    CHECK(d.initialize() == gfx_result::success);
    raster_font f(d);
    struct found final {
        text_line lines[16];
        int count;
        static gfx_result add(const text_line& l, void* s) {
            found& me = *static_cast<found*>(s);
            if (me.count < 16) me.lines[me.count++] = l;
            return gfx_result::success;
        }
    };
    static const char* const texts[] = {"one two  three\r\nfour-five\n\nsix", "abcdefghijklmnopqrstuvwxyz", "a\tb  \n", "trailing   ", "\n\n"};
    const srect16 r(10, 20, 10 + 59, 20 + 499);
    for (const char* text : texts) {
        for (int wrap = 0; wrap < 3; ++wrap) {
            for (int justify = 0; justify < 3; ++justify) {
                default_text_layout l(static_cast<text_justify>(justify), static_cast<text_wrap>(wrap));
                const text_info t(text, f, 8);
                found all{};
                CHECK(l.lines(t, r, &found::add, &all) == gfx_result::success);
                CHECK(all.count > 0 && all.lines[0].start == 0 && all.lines[all.count - 1].next == strlen(text) && !all.lines[all.count - 1].more);
                for (int i = 0; i < all.count; ++i) {
                    const text_line& n = all.lines[i];
                    CHECK(n.index == size_t(i) && n.start <= n.end && n.end <= n.next && (i == 0 || n.start == all.lines[i - 1].next));
                    // each is laid out from its start as it is with what's before it
                    found one{};
                    CHECK(l.lines(text_info(text + n.start, strlen(text) - n.start, f, 8), r, &found::add, &one) == gfx_result::success);
                    CHECK(one.lines[0].end + n.start == n.end && one.lines[0].next + n.start == n.next && one.lines[0].width == n.width);
                }
                place(l, t, r);
                CHECK(g_placed.count > 0 || text[0] == '\n');
                for (int i = 0; i < g_placed.count; ++i) {
                    const text_glyph& g = g_placed.glyphs[i];
                    int k = 0;
                    while (g.position >= all.lines[k].next) ++k;
                    fixed24_8 x;
                    CHECK(l.offset_at(t, r, all.lines[k], g.position, &x) == gfx_result::success);
                    CHECK_EQ(int(g.location.x), 10 + ((x.raw + 128) >> 8) + g.glyph.offset.x);
                    // a touch in either half of it
                    size_t at = 0;
                    CHECK(l.position_at(t, r, all.lines[k], x, &at) == gfx_result::success && at == g.position);
                    CHECK(l.position_at(t, r, all.lines[k], x + g.glyph.advance - fixed24_8(1), &at) == gfx_result::success && at == g.position + 1);
                }
                size_t at = 0;
                CHECK(l.position_at(t, r, all.lines[0], fixed24_8(5000), &at) == gfx_result::success && at == all.lines[0].end);
                CHECK(l.position_at(t, r, all.lines[0], fixed24_8(-5000), &at) == gfx_result::success && at == 0);
            }
        }
    }
    // no text is one empty line, and a layout of an app's own needn't know
    const default_text_layout l;
    found none{};
    CHECK(l.lines(text_info("", f, 8), r, &found::add, &none) == gfx_result::success && none.count == 1 && none.lines[0].next == 0 && !none.lines[0].more);
    CHECK(l.lines(text_info(), r, &found::add, &none) == gfx_result::invalid_argument);
    struct own final : text_layout {
        gfx_result layout(const text_info&, const srect16&, text_glyph_callback, void*) const override { return gfx_result::success; }
        gfx_result measure(const text_info&, const srect16&, srect16*, fixed24_8*) const override { return gfx_result::success; }
    } mine;
    CHECK(mine.lines(text_info("a", f, 8), r, &found::add, &none) == gfx_result::not_supported);
}

TEST(font_real_files) {
    // every glyph of two real files, against a separate Python parser's hashes
    // (of each glyph's width, height, and for the .vlw advance, offset; then its rows)
    const auto hash = [](uint32_t h, const uint8_t* p, size_t n) {
        while (n--) h = (h ^ *p++) * 16777619u;
        return h;
    };
    const_buffer_stream s1(test_fonts::fixed_fon, sizeof(test_fonts::fixed_fon)), s2(test_fonts::noto_sans_bold_15_vlw, sizeof(test_fonts::noto_sans_bold_15_vlw));
    win_font_decoder w(s1);
    vlw_font_decoder v(s2);
    CHECK(w.initialize() == gfx_result::success && v.initialize() == gfx_result::success);
    CHECK(w.strikes() == 1 && w.strike(0).height == 13 && w.strike(0).ascent == 11 && w.strike(0).monospace);
    CHECK(v.strike(0).height == 16 && v.strike(0).ascent == 12 && !v.strike(0).monospace);
    uint8_t rows[24 * 24];
    raster_glyph g;
    uint32_t h = 2166136261u;
    for (int cp = 32; cp < 127; ++cp) {
        CHECK(w.glyph(0, cp, &g) == gfx_result::success);
        const uint8_t head[] = {uint8_t(g.dimensions.width), uint8_t(g.dimensions.height)};
        const size_t stride = size_t(g.dimensions.width + 7) / 8;
        CHECK(w.decode(0, g, g.dimensions.bounds(), rows, stride) == gfx_result::success);
        h = hash(hash(h, head, 2), rows, stride * g.dimensions.height);
    }
    CHECK_EQ(h, uint32_t(0xd9a4682eu));
    h = 2166136261u;
    for (int cp = 33; cp < 177; ++cp) {
        if (cp == 127) cp = 176;  // (its one glyph past ASCII, the degree sign)
        CHECK(v.glyph(0, cp, &g) == gfx_result::success);
        const uint8_t head[] = {uint8_t(g.dimensions.width), uint8_t(g.dimensions.height), uint8_t(g.advance), uint8_t(g.offset.y), uint8_t(g.offset.x)};
        CHECK(v.decode(0, g, g.dimensions.bounds(), rows, g.dimensions.width) == gfx_result::success);
        h = hash(hash(h, head, 5), rows, size_t(g.dimensions.width) * g.dimensions.height);
    }
    CHECK_EQ(h, uint32_t(0xb68004c3u));
}

TEST(coverage_narrow_rows) {
    // narrow 1-bit rows go straight to memory: every width, bit offset and way
    // up, in 2, 3 and 4 byte pixels, writing nothing outside the row
    const uint8_t bits[] = {0xA7, 0x00, 0xFF, 0x3C, 0x91, 0x6E};
    const auto check = [&bits](auto ink) {
        using P = decltype(ink);
        uint8_t mem[48 * 3 * 4];
        bool ok = true;
        for (int inv = 0; inv < 2; ++inv) {
            for (unsigned off = 0; off < 8; ++off) {
                for (int n = 1; n <= 40; ++n) {
                    bitmap<P> b(size16(48, 3), mem);
                    b.fill(b.bounds(), P());
                    ok = ok && helpers::blend_row_cov<1>(b, 3, 1, n, ink, bits, off, inv != 0, 255) == gfx_result::success;
                    for (int y = 0; y < 3; ++y) {
                        for (int x = 0; x < 48; ++x) {
                            const unsigned k = unsigned(x - 3) + off;
                            const bool on = y == 1 && x >= 3 && x < 3 + n && (((bits[k >> 3] >> (7 - (k & 7))) & 1) != 0) != (inv != 0);
                            P p;
                            (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
                            ok = ok && p == (on ? ink : P());
                        }
                    }
                }
            }
        }
        return ok;
    };
    CHECK(check(rgb_pixel<16>(31, 9, 4)));
    CHECK(check(rgb_pixel<24>(200, 90, 40)));
    CHECK(check(rgba_pixel<32>(200, 90, 40, 255)));
}

TEST(text_output_images) {
    // out/text_*.bmp, to look at: real fonts, laid out, turned, resized and painted
    using rgb = rgb_pixel<24>;
    static uint8_t mem[320 * 240 * 3];
    bitmap<rgb> b(size16(320, 240), mem);
    const rgb ink(20, 40, 90), frame(215, 215, 215), paper(255, 255, 255);
    const auto save = [&](const char* name) {
        CHECK(test::write_bmp(name, 320, 240, [&](int x, int y) {
            rgb p;
            (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
            return 0xFF000000u | uint32_t(p.channel<0>()) << 16 | uint32_t(p.channel<1>()) << 8 | p.channel<2>();
        }));
        b.fill(b.bounds(), paper);
    };
    b.fill(b.bounds(), paper);
    const_buffer_stream s1(test_fonts::fixed_fon, sizeof(test_fonts::fixed_fon)), s2(test_fonts::noto_sans_bold_15_vlw, sizeof(test_fonts::noto_sans_bold_15_vlw));
    win_font_decoder w(s1);
    vlw_font_decoder v(s2);
    CHECK(w.initialize() == gfx_result::success && v.initialize() == gfx_result::success);
    const raster_font fon(w), vlw(v);
    font_glyph_cache glyphs;
    const struct { const raster_font* f; int size; const char* a; const char* c; const char* d; } fonts[] = {
        {&fon, 13, "out/text_fon_justify.bmp", "out/text_fon_rotations.bmp", "out/text_fon_sizes.bmp"},
        {&vlw, 16, "out/text_vlw_justify.bmp", "out/text_vlw_rotations.bmp", "out/text_vlw_sizes.bmp"}};
    for (const auto& k : fonts) {
        // the nine justifications, wrapped at words
        for (int i = 0; i < 9; ++i) {
            const srect16 r(int16_t(4 + i % 3 * 106), int16_t(4 + i / 3 * 79), int16_t(103 + i % 3 * 106), int16_t(77 + i / 3 * 79));
            CHECK(draw::fast_rectangle(b, r.inflate(1, 1), frame) == gfx_result::success);
            CHECK(draw::fast_text(b, r, text_info("Words wrap in\ntheir rectangle", *k.f, k.size), default_text_layout(text_justify(i)), ink, glyphs) == gfx_result::success);
        }
        save(k.a);
        // the eight rotations
        for (int i = 0; i < 8; ++i) {
            const srect16 r(int16_t(4 + i % 4 * 79), int16_t(20 + i / 4 * 110), int16_t(76 + i % 4 * 79), int16_t(92 + i / 4 * 110));
            CHECK(draw::fast_rectangle(b, r.inflate(1, 1), frame) == gfx_result::success);
            CHECK(draw::fast_text(b, r, text_info("Turned Rg7", *k.f, k.size), default_text_layout(text_justify::top_left, text_wrap::word, rotation(i)), ink, glyphs) ==
                  gfx_result::success);
        }
        save(k.c);
        // sizes the file doesn't have
        int y = 4;
        for (int size : {9, 11, 13, 16, 20, 26, 32, 48}) {
            CHECK(draw::fast_text(b, srect16(4, int16_t(y), 319, int16_t(y + size)), text_info("Resized Rg 0123", *k.f, size),
                                  default_text_layout(text_justify::top_left, text_wrap::none), ink) == gfx_result::success);
            y += size + 5;
        }
        save(k.d);
    }
    // a gradient across a paragraph, and text through a rotation
    const gradient_stop<rgb> stops[] = {{ufixed16_16(0), rgb(220, 30, 60)}, {ufixed16_16(1), rgb(30, 60, 220)}};
    const linear_gradient ramp(spoint16(0, 0), spoint16(319, 0), stops);
    CHECK(draw::text(b, srect16(10, 8, 309, 90), text_info("One gradient runs across all of the text, from its first glyph to its last.", vlw, 24),
                     default_text_layout(), ramp) == gfx_result::success);
    CHECK(draw::text(b, srect16(60, 140, 299, 199), text_info("Through a matrix", vlw, 28), default_text_layout(), ink,
                     matrix::create_rotate(-12, spoint16(160, 160))) == gfx_result::success);
    save("out/text_paint_matrix.bmp");
}
