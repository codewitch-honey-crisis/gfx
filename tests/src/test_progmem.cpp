// PROGMEM: the progmem_* types read the same as their RAM twins.
//
// In a normal desktop build, memory_space::progmem is memory_space::ram, so
// these check that the aliases are the plain types. Build with
// -DGFX3_TEST_PROGMEM_EMULATE=ON to take the real PROGMEM code paths (flash
// reads through progmem_copy, no cspan(), pspan() rows in draw::copy); the
// "flash" arrays are then ordinary memory, and the reads are counted.
#include <gfx.hpp>
#include <string.h>

#include "test_harness.hpp"
#include "test_clip.hpp"

using namespace gfx;

namespace {
#ifdef GFX_PROGMEM_EMULATE
size_t reads() { return helpers::progmem_emulated_reads; }
#else
size_t reads() { return 0; }
#endif

// fills raw memory with a deterministic byte pattern
void fill_bytes(uint8_t* p, size_t n, uint32_t seed) {
    for (size_t i = 0; i < n; ++i) {
        seed = seed * 1664525u + 1013904223u;
        p[i] = uint8_t(seed >> 24);
    }
}

// the same bytes seen as a RAM const_bitmap and as a progmem_bitmap: every
// read, iterator and operator[] agrees
template <typename P, typename Pal = palette_none<P>>
bool reads_match(const Pal* pal = nullptr) {
    constexpr size16 sz(13, 7);  // odd width: sub-byte rows start mid-byte
    static uint8_t buf[const_bitmap<P, Pal>::sizeof_buffer(sz) + 1];
    fill_bytes(buf, sizeof(buf), 7u + unsigned(P::bit_depth));
    const const_bitmap<P, Pal> ram(sz, buf, pal);
    const progmem_bitmap<P, Pal> pgm(sz, buf, pal);
    bool ok = true;
    for (uint16_t y = 0; y < sz.height; ++y) {
        for (uint16_t x = 0; x < sz.width; ++x) {
            ok &= ram.point(point16(x, y)) == pgm.point(point16(x, y));
            ok &= ram[point16(x, y)] == pgm[point16(x, y)];
            ok &= ram[size_t(y) * sz.width + x] == pgm[size_t(y) * sz.width + x];
        }
    }
    // pixel and row iterators
    auto ri = ram.pixels().begin();
    for (P px : pgm.pixels()) {
        ok &= px == *ri;
        ++ri;
    }
    uint16_t y = 0;
    for (auto row : pgm.rows()) {
        for (uint16_t x = 0; x < sz.width; ++x) ok &= row[x] == ram.point(point16(x, y));
        ++y;
    }
    ok &= y == sz.height;
    return ok;
}

// copies a source held as RAM and as PROGMEM (the same bytes) into two
// destinations; they must match exactly
template <typename SP, typename DP, typename SPal = palette_none<SP>, typename DPal = palette_none<DP>>
bool copies_match(const SPal* spal = nullptr, const DPal* dpal = nullptr, copy_mode mode = copy_mode::blend) {
    constexpr size16 ssz(37, 9);  // wider than the 64-byte row window for 32-bit pixels
    constexpr size16 dsz(40, 12);
    static uint8_t sbuf[const_bitmap<SP, SPal>::sizeof_buffer(ssz)];
    static uint8_t d1[bitmap<DP, DPal>::sizeof_buffer(dsz)];
    static uint8_t d2[bitmap<DP, DPal>::sizeof_buffer(dsz)];
    fill_bytes(sbuf, sizeof(sbuf), 99u + unsigned(SP::bit_depth));
    fill_bytes(d1, sizeof(d1), 5);
    memcpy(d2, d1, sizeof(d1));
    const const_bitmap<SP, SPal> ram(ssz, sbuf, spal);
    const progmem_bitmap<SP, SPal> pgm(ssz, sbuf, spal);
    bitmap<DP, DPal> a(dsz, d1, dpal), b(dsz, d2, dpal);
    const srect16 clip(2, 1, 38, 10);
    const rect16 sr(1, 1, 35, 8);
    bool ok = true;
    for (int pass = 0; pass < 2; ++pass) {
        const srect16* cp = pass ? &clip : nullptr;
        const spoint16 loc(int16_t(pass ? -3 : 2), int16_t(pass ? 2 : 1));
        ok &= test::with_clip(cp, [&](const auto& k) { return draw::copy(a, loc, ram, sr, mode, k); }) == gfx_result::success;
        ok &= test::with_clip(cp, [&](const auto& k) { return draw::copy(b, loc, pgm, sr, mode, k); }) == gfx_result::success;
    }
    ok &= memcmp(d1, d2, sizeof(d1)) == 0;
    return ok;
}
}  // namespace

TEST(progmem_types) {
#ifdef GFX_HAS_PROGMEM
    // flash is its own space: distinct types, no direct row memory
    CHECK(memory_space::progmem != memory_space::ram);
    CHECK(!has_cspan_v<progmem_bitmap<rgb_pixel<16>>>);
    CHECK(has_pspan_v<progmem_bitmap<rgb_pixel<16>>>);
    CHECK(has_pspan_v<progmem_bitmap<gsc_pixel<1>>>);
    CHECK(!(helpers::is_same_v<progmem_spath16, const_spath16>));
#else
    // flash reads like RAM: the progmem types are the plain ones
    CHECK(memory_space::progmem == memory_space::ram);
    CHECK((helpers::is_same_v<progmem_bitmap<rgb_pixel<16>>, const_bitmap<rgb_pixel<16>>>));
    CHECK((helpers::is_same_v<progmem_spath16, const_spath16>));
    CHECK((helpers::is_same_v<progmem_palette<indexed_pixel<4>, rgb_pixel<24>>, const_palette<indexed_pixel<4>, rgb_pixel<24>>>));
    CHECK(!has_pspan_v<progmem_bitmap<rgb_pixel<16>>>);
#endif
    CHECK(is_draw_source_v<progmem_bitmap<rgb_pixel<16>>>);
    CHECK(is_draw_source_v<progmem_bitmap<gsc_pixel<1>>>);
}

TEST(progmem_bitmap_reads) {
    const size_t before = reads();
    CHECK(reads_match<rgb_pixel<16>>());
    CHECK(reads_match<rgb_pixel<16, endian::big>>());
    CHECK(reads_match<rgb_pixel<24>>());
    CHECK(reads_match<rgba_pixel<32>>());
    CHECK(reads_match<rgb_pixel<18>>());
    CHECK(reads_match<gsc_pixel<1>>());
    CHECK(reads_match<gsc_pixel<2>>());
    CHECK(reads_match<gsc_pixel<4>>());
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    CHECK((reads_match<pal_t::pixel_type, pal_t>(&pal)));
#ifdef GFX_PROGMEM_EMULATE
    CHECK(reads() > before);
#else
    CHECK(reads() == before);
#endif
}

TEST(progmem_bitmap_copies) {
    const size_t before = reads();
    // same type: memcpy_P rows (byte-aligned) or pixel reads (sub-byte)
    CHECK((copies_match<rgb_pixel<16>, rgb_pixel<16>>()));
    CHECK((copies_match<rgb_pixel<24>, rgb_pixel<24>>()));
    CHECK((copies_match<gsc_pixel<1>, gsc_pixel<1>>()));
    CHECK((copies_match<gsc_pixel<4>, gsc_pixel<4>>()));
    // conversions through the windowed row reader
    CHECK((copies_match<rgb_pixel<24>, rgb_pixel<16>>()));
    CHECK((copies_match<rgb_pixel<16>, rgb_pixel<16, endian::big>>()));
    CHECK((copies_match<gsc_pixel<1>, rgb_pixel<16>>()));
    // alpha: blended and replaced
    CHECK((copies_match<rgba_pixel<32>, rgb_pixel<16>>()));
    CHECK((copies_match<rgba_pixel<32>, rgba_pixel<32>>()));
    CHECK((copies_match<rgba_pixel<32>, rgba_pixel<32>, palette_none<rgba_pixel<32>>, palette_none<rgba_pixel<32>>>(nullptr, nullptr, copy_mode::replace)));
    // indexed sources and destinations
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    CHECK((copies_match<pal_t::pixel_type, rgb_pixel<16>, pal_t>(&pal)));
    CHECK((copies_match<pal_t::pixel_type, pal_t::pixel_type, pal_t, pal_t>(&pal, &pal)));
    CHECK((copies_match<rgb_pixel<16>, pal_t::pixel_type, palette_none<rgb_pixel<16>>, pal_t>(nullptr, &pal)));
#ifdef GFX_PROGMEM_EMULATE
    CHECK(reads() > before);
#else
    CHECK(reads() == before);
#endif
}

TEST(progmem_palette_lookups) {
    using P = indexed_pixel<4>;
    using M = rgb_pixel<16>;
    static M table[16];
    for (int i = 0; i < 16; ++i) table[i] = M(uint8_t(i * 2), uint8_t(63 - i * 3), uint8_t(31 - i));
    const const_palette<P, M> ram(table);
    const progmem_palette<P, M> pgm(table);
    bool ok = true;
    for (int i = 0; i < 16; ++i) {
        M a, b;
        ok &= ram.map(P(uint8_t(i)), &a) == gfx_result::success && pgm.map(P(uint8_t(i)), &b) == gfx_result::success && a == b;
    }
    for (int c = 0; c < 64; c += 3) {
        P a, b;
        const M want(uint8_t(c / 2), uint8_t(c), uint8_t(31 - c / 2));
        ok &= ram.nearest(want, &a) == gfx_result::success && pgm.nearest(want, &b) == gfx_result::success && a == b;
    }
    CHECK(ok);
    // a progmem_bitmap with a progmem_palette, copied to 565
    using pal_t = progmem_palette<P, M>;
    CHECK((copies_match<P, rgb_pixel<16>, pal_t>(&pgm)));
}

TEST(progmem_paths) {
    static spoint16 star[10];
    for (int i = 0; i < 10; ++i) {
        const int r = (i & 1) ? 12 : 28;
        star[i] = spoint16(int16_t(32 + r * math::cos_deg(i * 36 - 90) / math::trig_one),
                           int16_t(32 + r * math::sin_deg(i * 36 - 90) / math::trig_one));
    }
    const const_spath16 ram(star);
    const progmem_spath16 pgm(star);
    CHECK_EQ(pgm.size(), size_t(10));
    CHECK(ram.bounds() == pgm.bounds());
    CHECK(pgm.intersects(spoint16(32, 32), true) == ram.intersects(spoint16(32, 32), true));
    CHECK(pgm.intersects(star[3]) && ram.intersects(star[3]));
    CHECK(pgm.subview(2, 3).size() == 3);

    using P = rgb_pixel<16>;
    constexpr size16 sz(64, 64);
    static uint8_t b1[bitmap<P>::sizeof_buffer(sz)], b2[bitmap<P>::sizeof_buffer(sz)];
    bitmap<P> a(sz, b1), b(sz, b2);
    const srect16 clip(5, 3, 50, 47);
    bool ok = true;
    for (int pass = 0; pass < 2; ++pass) {
        const srect16* cp = pass ? &clip : nullptr;
        a.clear(a.bounds());
        b.clear(b.bounds());
        ok &= test::with_clip(cp, [&](const auto& k) { return draw::fast_polygon(a, ram, color<P>::red, k); }) == gfx_result::success;
        ok &= test::with_clip(cp, [&](const auto& k) { return draw::fast_polygon(b, pgm, color<P>::red, k); }) == gfx_result::success;
        ok &= test::with_clip(cp, [&](const auto& k) { return draw::fast_polyline(a, ram, color<P>::green, k); }) == gfx_result::success;
        ok &= test::with_clip(cp, [&](const auto& k) { return draw::fast_polyline(b, pgm, color<P>::green, k); }) == gfx_result::success;
        ok &= test::with_clip(cp, [&](const auto& k) { return draw::fast_filled_polygon(a, ram, color<rgba_pixel<32>>::blue.opacity8(128), fill_rule::even_odd, k); }) == gfx_result::success;
        ok &= test::with_clip(cp, [&](const auto& k) { return draw::fast_filled_polygon(b, pgm, color<rgba_pixel<32>>::blue.opacity8(128), fill_rule::even_odd, k); }) == gfx_result::success;
        ok &= memcmp(b1, b2, sizeof(b1)) == 0;
    }
    CHECK(ok);
    // one point, and a self-crossing path with more crossings per row than
    // the 16-entry buffer (the zero-storage fallback walk)
    static spoint16 zig[40];
    for (int i = 0; i < 40; ++i) zig[i] = spoint16(int16_t((i * 37) % 60), int16_t(i % 2 ? 60 : 2));
    a.clear(a.bounds());
    b.clear(b.bounds());
    CHECK(draw::fast_filled_polygon(a, const_spath16(zig), color<P>::white) == gfx_result::success);
    CHECK(draw::fast_filled_polygon(b, progmem_spath16(zig), color<P>::white) == gfx_result::success);
    CHECK(draw::fast_polyline(a, const_spath16(1, zig), color<P>::red) == gfx_result::success);
    CHECK(draw::fast_polyline(b, progmem_spath16(1, zig), color<P>::red) == gfx_result::success);
    CHECK(memcmp(b1, b2, sizeof(b1)) == 0);
}

TEST(progmem_tables) {
    // the trig table and the CGA/EGA tables read the same from flash
    CHECK_EQ(math::sin_deg(30), 16383);
    CHECK_EQ(math::cos_deg(180), -32767);
    CHECK_EQ(math::sin_deg(-90), -32767);
    rgb_pixel<24> c;
    ega_palette<rgb_pixel<24>> ega;
    CHECK(ega.map(indexed_pixel<4>(6), &c) == gfx_result::success);  // brown: 0xAA5500
    CHECK(c == rgb_pixel<24>(0xAA, 0x55, 0x00));
    cga_palette<rgb_pixel<24>, 1, true> cga;
    CHECK(cga.map(indexed_pixel<2>(3), &c) == gfx_result::success);  // bright white
    CHECK(c == rgb_pixel<24>(0xFF, 0xFF, 0xFF));
}

TEST(progmem_addresses) {
    // GFX_PROGMEM_ADDRESS works for every flash type, and reads the same as
    // a pointer (the far form on a big AVR; here, the same bytes)
    static uint8_t px[8 * 4 * 2];
    fill_bytes(px, sizeof(px), 3);
    const progmem_bitmap<rgb_pixel<16>> by_ptr(size16(8, 4), px);
    const progmem_bitmap<rgb_pixel<16>> by_addr(size16(8, 4), GFX_PROGMEM_ADDRESS(px));
    bool ok = true;
    for (uint16_t y = 0; y < 4; ++y)
        for (uint16_t x = 0; x < 8; ++x) ok &= by_ptr.point(point16(x, y)) == by_addr.point(point16(x, y));
    CHECK(ok);
    static rgb_pixel<16> pal_tbl[16];
    for (int i = 0; i < 16; ++i) pal_tbl[i] = rgb_pixel<16>(uint8_t(i), uint8_t(i * 4), uint8_t(31 - i));
    const progmem_palette<indexed_pixel<4>, rgb_pixel<16>> pal(GFX_PROGMEM_ADDRESS(pal_tbl));
    rgb_pixel<16> c;
    CHECK(pal.map(indexed_pixel<4>(9), &c) == gfx_result::success && c == pal_tbl[9]);
    static spoint16 tri[3] = {spoint16(1, 1), spoint16(30, 4), spoint16(12, 20)};
    const progmem_spath16 path(3, GFX_PROGMEM_ADDRESS(tri));
    CHECK(path.size() == 3 && path[2] == tri[2] && path.bounds() == const_spath16(tri).bounds());
    CHECK(path.subview(1).size() == 2 && path.subview(1)[0] == tri[1]);
}

TEST(progmem_stream_reads) {
    static uint8_t data[300];
    fill_bytes(data, sizeof(data), 11);
    progmem_stream s(GFX_PROGMEM_ADDRESS(data), sizeof(data));
    CHECK(s.caps().read && s.caps().seek && !s.caps().write);
    CHECK_EQ(s.getch(), int(data[0]));
    uint8_t buf[100];
    CHECK_EQ(s.read(buf, 100), size_t(100));
    CHECK(memcmp(buf, data + 1, 100) == 0);
    CHECK_EQ(s.seek(-10, seek_origin::end), 290ull);
    CHECK_EQ(s.read(buf, 100), size_t(10));  // cut at the end
    CHECK(memcmp(buf, data + 290, 10) == 0);
    CHECK_EQ(s.getch(), -1);
    CHECK_EQ(s.seek(5, seek_origin::start), 5ull);
    CHECK_EQ(s.seek(3, seek_origin::current), 8ull);
    CHECK_EQ(s.getch(), int(data[8]));
    CHECK_EQ(s.seek(-1000, seek_origin::current), 0ull);  // clamped
    CHECK_EQ(s.putch(1), -1);
    CHECK_EQ(s.write(buf, 4), size_t(0));
    const progmem_stream empty;
    CHECK(empty.size() == 0);
}

TEST(progmem_view_iterates) {
    static const uint16_t values[4] = {10, 20, 30, 40};
    const progmem_array_view<const uint16_t, memory_space::progmem> v(values);
    unsigned sum = 0;
    for (uint16_t x : v) sum += x;
    CHECK_EQ(sum, 100u);
    CHECK_EQ(v.front(), 10);
    CHECK_EQ(v.back(), 40);
    CHECK_EQ(v.end() - v.begin(), 4);
    CHECK_EQ(v.begin()[2], 30);
    static const spoint16 pts[2] = {{1, 2}, {3, 4}};
    int xs = 0;
    for (const spoint16& p : progmem_spath16(pts)) xs += p.x;
    CHECK_EQ(xs, 4);
}
