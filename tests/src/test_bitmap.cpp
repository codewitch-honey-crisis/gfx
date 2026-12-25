// phase 1: bitmaps
#include <gfx.hpp>
#include <stdlib.h>

#include "bmp_out.hpp"
#include "test_harness.hpp"
#include "test_near.hpp"

using namespace gfx;
using n = channel_name;

static_assert(is_draw_source_v<bitmap<rgb_pixel<16>>>);
static_assert(is_draw_destination_v<bitmap<rgb_pixel<16>>>);
static_assert(is_draw_source_v<const_bitmap<gsc_pixel<4>>>);
static_assert(!is_draw_destination_v<const_bitmap<gsc_pixel<4>>>);
static_assert(has_fill_v<bitmap<rgb_pixel<24>>>);
static_assert(has_span_v<bitmap<rgb_pixel<24>>> && has_cspan_v<bitmap<rgb_pixel<24>>>);
static_assert(has_span_v<bitmap<gsc_pixel<4>>> && has_cspan_v<const_bitmap<indexed_pixel<3>, ega_palette<rgb_pixel<24>>>>);  // rows of any pixels
static_assert(!has_span_v<const_bitmap<rgb_pixel<24>>> && has_cspan_v<const_bitmap<rgb_pixel<24>>>);
// surfaces follow their target
static_assert(is_draw_source_v<surface<bitmap<rgb_pixel<16>>>> && is_draw_destination_v<surface<bitmap<rgb_pixel<16>>>>);
static_assert(is_draw_source_v<surface<const bitmap<rgb_pixel<16>>>> && !is_draw_destination_v<surface<const bitmap<rgb_pixel<16>>>>);
static_assert(has_span_v<surface<bitmap<rgb_pixel<16>>>> && !has_span_v<surface<const bitmap<rgb_pixel<16>>>>);
static_assert(has_fill_v<surface<bitmap<gsc_pixel<1>>>>);
// the row layout is part of the type
static_assert(bitmap<rgb_pixel<24>>::sizeof_buffer(5, 4) == 60);
static_assert(bitmap<rgb_pixel<24>, palette_none<rgb_pixel<24>>, 4>::sizeof_buffer(5, 4) == 16 * 3 + 15);
static_assert(bitmap<gsc_pixel<4>>::sizeof_buffer(5, 3) == 8);                                   // 60 bits, rows run on
static_assert(bitmap<gsc_pixel<4>, palette_none<gsc_pixel<4>>, 1>::sizeof_buffer(5, 3) == 9);    // rows start on bytes

namespace {
// a value that differs per pixel type but is never zero
template <typename P>
P marker() {
    P px = P::from_logical(0);
    P::for_each_channel([&](auto ch) {
        using c = decltype(ch);
        if constexpr (!helpers::is_same_v<typename c::name_type, channel_name::nop>) {
            px.template channel_in_place<c::index>(typename c::int_type(c::max - c::max / 3));
        }
    });
    return px;
}

// fill a rect (partly off the bitmap) and verify every pixel by reading it back
template <typename P, size_t RowAlignment = 0>
bool fill_and_verify(uint16_t w, uint16_t h) {
    using bmp_t = bitmap<P, palette_none<P>, RowAlignment>;
    const size_t sz = bmp_t::sizeof_buffer(size16(w, h));
    uint8_t* mem = (uint8_t*)malloc(sz + 8);
    if (!mem) return false;
    memset(mem, 0xEE, sz + 8);  // sentinel past the end
    bmp_t b(size16(w, h), mem);
    const size_t stride = RowAlignment ? b.stride() : 0;
    bool ok = b.clear() == gfx_result::success;
    const P m = marker<P>();
    const rect16 r(3, 2, uint16_t(w + 10), uint16_t(h - 2));  // runs off the right edge
    ok = ok && b.fill(r, m) == gfx_result::success;
    const rect16 clip = r.crop(b.bounds());
    for (uint16_t y = 0; y < h && ok; ++y) {
        for (uint16_t x = 0; x < w && ok; ++x) {
            const P got = b.point(point16(x, y));
            const P want = clip.intersects(point16(x, y)) ? m : P::from_logical(0);
            if (got != want) ok = false;
        }
    }
    for (size_t i = sz; i < sz + 8; ++i) {
        if (mem[i] != 0xEE) ok = false;
    }
    if (stride) {
        // padding bytes at the end of each row were left alone by clear and fill
        const size_t row_bytes = (size_t(w) * P::bit_depth + 7) / 8;
        for (uint16_t y = 0; y + 1 < h; ++y) {
            for (size_t i = row_bytes; i < stride; ++i) {
                if (mem[y * stride + i] != 0xEE) ok = false;
            }
        }
    }
    free(mem);
    return ok;
}
}  // namespace

TEST(bitmap_fill_clear_all_depths) {
    CHECK(fill_and_verify<gsc_pixel<1>>(13, 7));
    CHECK(fill_and_verify<gsc_pixel<2>>(13, 7));
    CHECK(fill_and_verify<gsc_pixel<4>>(13, 7));
    CHECK(fill_and_verify<indexed_pixel<4>>(13, 7));
    CHECK(fill_and_verify<gsc_pixel<8>>(13, 7));
    CHECK(fill_and_verify<rgb_pixel<16, endian::little>>(13, 7));
    CHECK(fill_and_verify<rgb_pixel<16, endian::big>>(13, 7));
    CHECK(fill_and_verify<rgb_pixel<18>>(13, 7));
    CHECK(fill_and_verify<rgb666_pixel<endian::big>>(13, 7));
    CHECK(fill_and_verify<rgb_pixel<24, endian::little>>(13, 7));
    CHECK(fill_and_verify<rgb_pixel<24, endian::big>>(13, 7));
    CHECK(fill_and_verify<rgba_pixel<32, endian::big>>(13, 7));
    CHECK(fill_and_verify<rgb_pixel<48>>(5, 4));
    // padded rows
    CHECK((fill_and_verify<rgb_pixel<24>, 4>(5, 4)));
    CHECK((fill_and_verify<gsc_pixel<4>, 4>(5, 4)));
    CHECK((fill_and_verify<rgb_pixel<18>, 8>(5, 4)));
    CHECK((fill_and_verify<gsc_pixel<1>, 1>(13, 7)));
}

TEST(bitmap_point_and_iterators) {
    static_bitmap<rgb_pixel<16>,7, 5> b;
    CHECK(b.point(point16(3, 2), color<rgb_pixel<16>>::red) == gfx_result::success);
    CHECK(b.point(point16(3, 2)) == color<rgb_pixel<16>>::red);
    CHECK(b.point(point16(100, 2), color<rgb_pixel<16>>::red) == gfx_result::success);  // clipped, ignored
    CHECK(b.point(point16(100, 2)) == rgb_pixel<16>());                               // outside reads default
    CHECK(color<rgb_pixel<16>>::red == b[point16(3, 2)]);
    b[size_t(0)] = color<rgb_pixel<16>>::blue;
    b[size_t(1)] = b[size_t(0)];  // proxies copy the pixel
    CHECK(b.point(point16(1, 0)) == color<rgb_pixel<16>>::blue);

    // iterate and write through proxies on a sub-byte bitmap with odd width
    uint8_t buf[16] = {0};
    bitmap<gsc_pixel<4>> g(size16(5, 3), buf);
    uint8_t v = 0;
    for (auto px : g.pixels()) px = gsc_pixel<4>(uint8_t(v++ & 15));
    size_t count = 0;
    bool ok = true;
    for (gsc_pixel<4> px : g.cpixels()) ok = ok && px.channel<0>() == (count++ & 15);
    CHECK(ok);
    CHECK_EQ(count, 15u);
    CHECK_EQ(g.point(point16(4, 2)).channel<0>(), 14);
}

TEST(surfaces) {
    using p888 = rgb_pixel<24>;
    static_bitmap<p888, 10, 8> b;
    surface s(b, srect16(2, 3, 5, 6));
    CHECK_EQ(s.dimensions().width, 4);
    CHECK_EQ(s.dimensions().height, 4);
    CHECK(s.fill(color<p888>::white) == gfx_result::success);
    CHECK(b.point(point16(2, 3)) == color<p888>::white);
    CHECK(b.point(point16(5, 6)) == color<p888>::white);
    CHECK(b.point(point16(6, 6)) == p888::from_logical(0));
    CHECK(b.point(point16(2, 7)) == p888::from_logical(0));
    CHECK(s.point(point16(0, 0)) == color<p888>::white);
    CHECK(s.point(point16(4, 0), color<p888>::red) == gfx_result::success);  // outside the surface: ignored
    CHECK(b.point(point16(6, 3)) == p888::from_logical(0));
    // spans pass through, cut at the surface's edge
    const gfx_span sp = s.span(point16(1, 0));
    CHECK_EQ(sp.length, 3u);
    CHECK(sp.data == b.span(point16(3, 3)).data);
    CHECK(!s.span(point16(4, 0)));
    CHECK_EQ(b.buffer().length, b.size_bytes());

    // a surface hanging off the target's top left (a control scrolled partly off screen)
    surface off(b, srect16(-3, -2, 2, 1));
    CHECK_EQ(off.dimensions().width, 6);
    b.clear();
    CHECK(off.fill(color<p888>::red) == gfx_result::success);
    CHECK(b.point(point16(0, 0)) == color<p888>::red);
    CHECK(b.point(point16(2, 1)) == color<p888>::red);
    CHECK(b.point(point16(3, 1)) == p888::from_logical(0));
    CHECK(b.point(point16(0, 2)) == p888::from_logical(0));
    CHECK(off.point(point16(0, 0)) == p888());       // off the target reads default
    CHECK(off.point(point16(3, 2)) == color<p888>::red);
    CHECK(off.span(point16(3, 2)).length == 3u);
    CHECK(!off.span(point16(0, 0)));
    // copying from a surface that hangs off: only the part on the target copies,
    // and it lands where it would have
    static_bitmap<p888, 8, 8> dst;
    CHECK(draw::copy(dst, spoint16(1, 1), off) == gfx_result::success);
    CHECK(dst.point(point16(4, 3)) == color<p888>::red);   // surface (3,2) -> dst (1+3, 1+2)
    CHECK(dst.point(point16(3, 3)) == p888::from_logical(0));
    // and one hanging off the bottom right
    surface br(b, srect16(8, 6, 13, 11));
    CHECK(br.fill(color<p888>::blue) == gfx_result::success);
    CHECK(b.point(point16(9, 7)) == color<p888>::blue);

    // nested surfaces
    surface inner(s, srect16(1, 1, 2, 2));
    CHECK(inner.fill(color<p888>::green) == gfx_result::success);
    CHECK(b.point(point16(3, 4)) == color<p888>::green);
    CHECK(b.point(point16(4, 5)) == color<p888>::green);
    CHECK(inner.span(point16(0, 0)).length == 2u);

    // sub-byte target: surfaces just translate, so any depth works
    uint8_t buf[32] = {0};
    bitmap<gsc_pixel<4>> g(size16(7, 4), buf);
    surface gs(g, srect16(0, 1, 2, 2));
    CHECK(gs.fill(gsc_pixel<4>(9)) == gfx_result::success);
    bool ok = true;
    for (uint16_t y = 0; y < 4; ++y) {
        for (uint16_t x = 0; x < 7; ++x) {
            const bool inside = x <= 2 && y >= 1 && y <= 2;
            ok = ok && g.point(point16(x, y)).channel<0>() == (inside ? 9 : 0);
        }
    }
    CHECK(ok);
    // read-only surface over a const target
    const const_bitmap<gsc_pixel<4>> cg = g;
    surface ro(cg, srect16(0, 1, 2, 2));
    CHECK_EQ(ro.point(point16(2, 1)).channel<0>(), 9);
}

// a surface with a clip: its own coordinates and size, and nothing outside the clip
TEST(surface_clip) {
    using p888 = rgb_pixel<24>;
    static_bitmap<p888, 20, 16> b;
    const srect16 panel(4, 3, 13, 10);
    surface s(b, srect16(10, 8, 17, 13), panel);  // it hangs off the panel's bottom right
    CHECK_EQ(s.dimensions().width, 8);
    CHECK_EQ(s.dimensions().height, 6);
    CHECK(s.clip() == panel);
    CHECK(s.visible_bounds() == rect16(0, 0, 3, 2));
    const auto only_inside = [&](const srect16& r, p888 c) {
        bool ok = true;
        for (uint16_t y = 0; y < 16; ++y)
            for (uint16_t x = 0; x < 20; ++x) ok = ok && b.point(point16(x, y)) == (r.intersects(spoint16(int16_t(x), int16_t(y))) ? c : p888());
        return ok;
    };
    const srect16 shows(10, 8, 13, 10);
    CHECK(s.fill(color<p888>::red) == gfx_result::success);
    CHECK(only_inside(shows, color<p888>::red));
    CHECK(s.clear() == gfx_result::success);
    CHECK(only_inside(shows, p888()));
    for (uint16_t y = 0; y < 6; ++y)
        for (uint16_t x = 0; x < 8; ++x) CHECK(s.point(point16(x, y), color<p888>::blue) == gfx_result::success);
    CHECK(only_inside(shows, color<p888>::blue));
    CHECK(s.point(point16(0, 0)) == color<p888>::blue);
    b.fill(color<p888>::white);
    CHECK(s.point(point16(4, 0)) == p888());  // outside the clip reads default
    CHECK(s.point(point16(3, 2)) == color<p888>::white);
    // spans stop at the clip
    CHECK_EQ(s.span(point16(1, 0)).length, 3u);
    CHECK_EQ(s.cspan(point16(0, 2)).length, 4u);
    CHECK(!s.span(point16(4, 0)));
    CHECK(!s.span(point16(0, 3)));
    // copies onto one and from one, cropped at both ends
    static_bitmap<p888, 12, 12> tile;
    tile.fill(color<p888>::green);
    surface tl(b, srect16(0, 0, 8, 6), panel);  // hangs off the top left
    b.clear();
    CHECK(draw::copy(tl, spoint16(0, 0), tile) == gfx_result::success);
    CHECK(only_inside(srect16(4, 3, 8, 6), color<p888>::green));
    static_bitmap<p888, 20, 16> out;
    CHECK(draw::copy(out, spoint16(0, 0), tl) == gfx_result::success);
    CHECK(out.point(point16(4, 3)) == color<p888>::green);
    CHECK(out.point(point16(3, 3)) == p888());
    // moved: the clip stays
    s.location(spoint16(0, 0));
    CHECK(s.clip() == panel);
    CHECK(s.visible_bounds() == rect16(4, 3, 7, 5));
    // nowhere near it
    s.clip(srect16(15, 15, 18, 15));
    b.clear();
    CHECK(s.visible_bounds().x1 > s.visible_bounds().x2);
    CHECK(s.fill(color<p888>::red) == gfx_result::success);
    CHECK(draw::filled_ellipse(s, s.bounds(), color<p888>::red) == gfx_result::success);
    CHECK(draw::fast_filled_rectangle(s, s.bounds(), color<p888>::red) == gfx_result::success);
    CHECK(only_inside(srect16(0, 0, 0, 0), p888()));
}
namespace {
// every kind of draw on a clipped surface: inside, what an unclipped one gets, and nothing outside
template <typename P>
void check_clipped_draws() {
    static static_bitmap<P, 90, 70> whole, part, back;
    const srect16 at(-6, 12, 73, 61);
    const srect16 clips[] = {srect16(0, 0, 89, 69), srect16(11, 20, 50, 40), srect16(-9, 30, 20, 90), srect16(44, 0, 44, 69)};
    static const spoint16 star[] = {{40, 2}, {50, 40}, {8, 16}, {72, 16}, {30, 40}};
    const rgba_pixel<32> shade(200, 80, 20, 150);
    const auto draw_it = [&](surface<static_bitmap<P, 90, 70>>& s, int k) -> gfx_result {
        const srect16 all(s.bounds());
        switch (k) {
            case 0: return draw::filled_rounded_rectangle(s, all, shade, 11);
            case 1: return draw::rounded_rectangle(s, all, shade, 9, 3);
            case 2: return draw::fast_filled_ellipse(s, all, convert<P>(color<rgb_pixel<24>>::teal));
            case 3: return draw::fast_line(s, all, convert<P>(color<rgb_pixel<24>>::coral));
            case 4: return draw::filled_polygon(s, star, shade, fill_rule::even_odd);
            case 5: return draw::shadow(s, srect16(12, 10, 66, 36), rgba_pixel<32>(0, 0, 0, 160), 6, shadow_style({2, 3}, 7));
            case 6: return draw::fast_rounded_rectangle(s, all, convert<P>(color<rgb_pixel<24>>::gold), 8);
            case 7: return draw::rectangle(s, all, shade, 1);
            default: return draw::copy(s, spoint16(3, 2), back, copy_mode::blend, 120);
        }
    };
    for (uint16_t y = 0; y < 70; ++y)
        for (uint16_t x = 0; x < 90; ++x) (void)back.point(point16(x, y), convert<P>(rgb_pixel<24>(uint8_t(x * 2), uint8_t(y * 3), uint8_t(x ^ y))));
    for (int k = 0; k < 9; ++k) {
        for (const srect16& c : clips) {
            CHECK(draw::copy(whole, spoint16(0, 0), back, copy_mode::replace) == gfx_result::success);
            CHECK(draw::copy(part, spoint16(0, 0), back, copy_mode::replace) == gfx_result::success);
            surface<static_bitmap<P, 90, 70>> a(whole, at), b(part, at, c);
            CHECK(draw_it(a, k) == gfx_result::success);
            CHECK(draw_it(b, k) == gfx_result::success);
            bool ok = true;
            for (uint16_t y = 0; y < 70; ++y)
                for (uint16_t x = 0; x < 90; ++x) {
                    const point16 p(x, y);
                    if (c.intersects(spoint16(int16_t(x), int16_t(y)))) ok = ok && test::near_pixel(part.point(p), whole.point(p));
                    else ok = ok && part.point(p) == back.point(p);
                }
            if (!ok) printf("    draw %d, clip (%d,%d)-(%d,%d)\n", k, c.x1, c.y1, c.x2, c.y2);
            CHECK(ok);
        }
    }
}
}  // namespace
TEST(surface_clip_draws) {
    check_clipped_draws<rgb_pixel<16>>();
    check_clipped_draws<rgba_pixel<32>>();
    check_clipped_draws<gsc_pixel<4>>();
    check_clipped_draws<gsc_pixel<1>>();
}

namespace {
struct counting_heap {
    size_t live = 0;
    size_t allocations = 0;
    static void* alloc(void* st, size_t size, size_t) {
        auto* self = (counting_heap*)st;
        self->live += size;
        ++self->allocations;
        return malloc(size);
    }
    static void dealloc(void* st, void* p, size_t size) {
        ((counting_heap*)st)->live -= size;
        free(p);
    }
};
}  // namespace

TEST(bitmap_create_with_allocator) {
    counting_heap heap;
    allocator a{counting_heap::alloc, nullptr, counting_heap::dealloc, &heap};
    auto b = create_bitmap<rgb_pixel<16>>(size16(10, 10), a);
    CHECK(b.initialized());
    CHECK_EQ(heap.live, 200u);
    // clone an empty, writable bitmap of another source, palette included
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    static_bitmap<pal_t::pixel_type, 4, 4, pal_t> src(&pal);
    auto clone = create_bitmap_from(src, size16(6, 2), a);
    CHECK(clone.palette() == &pal);
    CHECK_EQ(heap.live, 200u + 6);  // 12 four-bit pixels
    // the caller frees through the same allocator; the bitmap is reset
    free_bitmap(b, a);
    free_bitmap(clone, a);
    CHECK(!b.initialized());
    CHECK(!clone.initialized());
    CHECK_EQ(heap.live, 0u);
    CHECK_EQ(heap.allocations, 2u);
    free_bitmap(b, a);  // a second free does nothing
    CHECK_EQ(heap.live, 0u);
    // no allocator: the default (heap) allocator, freed through it
    auto m = create_bitmap<gsc_pixel<8>>(size16(3, 3));
    CHECK(m.initialized());
    free_bitmap(m);
    CHECK(!m.initialized());
}

TEST(bitmap_draw_copy) {
    using p565 = rgb_pixel<16>;
    using p888 = rgb_pixel<24>;
    static_bitmap<p565, 8, 8> a;
    a.fill(color<p565>::red);
    a.fill(rect16(0, 0, 3, 3), color<p565>::green);
    // same type: row copy, cropped at the destination edge
    static_bitmap<p565, 8, 8> b;
    b.clear();
    CHECK(draw::copy(b, spoint16(4, 4), a, rect16(0, 0, 7, 7)) == gfx_result::success);
    CHECK(b.point(point16(4, 4)) == color<p565>::green);
    CHECK(b.point(point16(7, 7)) == color<p565>::green);
    CHECK(b.point(point16(3, 3)) == p565::from_logical(0));
    // overlapping copy within one bitmap (moves down and right)
    CHECK(draw::copy(a, spoint16(2, 2), a, rect16(0, 0, 5, 5)) == gfx_result::success);
    CHECK(a.point(point16(2, 2)) == color<p565>::green);
    CHECK(a.point(point16(5, 5)) == color<p565>::green);
    CHECK(a.point(point16(7, 7)) == color<p565>::red);
    // different type: converts
    static_bitmap<p888, 8, 8> c;
    CHECK(draw::copy(c, spoint16(0, 0), a) == gfx_result::success);
    CHECK(c.point(point16(0, 0)) == convert<p888>(color<p565>::green));
    // alpha source composites over the destination
    static_bitmap<rgba_pixel<32>, 2, 1> s;
    s.fill(rgba_pixel<32>(255, 255, 255, 0));
    s.point(point16(1, 0), rgba_pixel<32>(255, 255, 255, 255));
    c.fill(color<p888>::black);
    CHECK(draw::copy(c, spoint16(0, 0), s) == gfx_result::success);
    CHECK(c.point(point16(0, 0)) == color<p888>::black);  // transparent: unchanged
    CHECK(c.point(point16(1, 0)) == color<p888>::white);
    // to an indexed bitmap through its palette
    using pal_t = ega_palette<p888>;
    pal_t pal;
    static_bitmap<pal_t::pixel_type, 8, 8, pal_t> ib(&pal);
    CHECK(draw::copy(ib, spoint16(0, 0), c) == gfx_result::success);
    CHECK(ib.point(point16(1, 0)) == pal_t::white);
    // and from a const_bitmap
    const_bitmap<p565> ca = a;
    CHECK(draw::copy(b, spoint16(0, 0), ca, rect16(2, 2, 2, 2)) == gfx_result::success);
    CHECK(b.point(point16(0, 0)) == color<p565>::green);
}

TEST(bitmap_static_copies_pixels) {
    static_bitmap<gsc_pixel<8>, 4, 4> a;
    a.fill(gsc_pixel<8>(42));
    static_bitmap<gsc_pixel<8>, 4, 4> b = a;
    CHECK(b.buffer().data != a.buffer().data);
    CHECK_EQ(b.point(point16(3, 3)).channel<0>(), 42);
    a.fill(gsc_pixel<8>(1));
    CHECK_EQ(b.point(point16(3, 3)).channel<0>(), 42);
}

// ---- images for eyeballing ---------------------------------------------------
namespace {
template <typename Bmp>
bool dump(const char* path, const Bmp& b) {
    return test::write_bmp(path, b.dimensions().width, b.dimensions().height, [&](int x, int y) {
        typename Bmp::pixel_type px = b.point(point16(uint16_t(x), uint16_t(y)));
        rgb_pixel<24> c;
        convert_palette_to(b, px, &c);
        return 0xFF000000u | uint32_t(c.logical_value());
    });
}
}  // namespace

TEST(images_phase1) {
    // fills in several formats, side by side, each converted to 24-bit for output
    using p565 = rgb_pixel<16, endian::big>;
    static_bitmap<p565, 96, 64> a;
    a.fill(color<p565>::midnight_blue);
    a.fill(rect16(8, 8, 39, 55), color<p565>::orange);
    a.fill(rect16(24, 16, 71, 47), color<p565>::cornflower_blue);
    a.fill(rect16(80, 0, 200, 200), color<p565>::white);  // clipped
    // points: a spiral of single pixels
    for (int i = 0; i < 400; ++i) {
        const int x = 48 + (i * 7 % 41) - 20, y = 32 + (i * 11 % 29) - 14;
        a.point(point16(uint16_t(x), uint16_t(y)), color<p565>::yellow);
    }
    CHECK(dump("out/phase1_fill_565be.bmp", a));

    // 4-bit gray ramp with a surface filled in the middle
    static_bitmap<gsc_pixel<4>, 64, 32> g;
    for (uint16_t x = 0; x < 64; ++x) g.fill(rect16(x, 0, x, 31), gsc_pixel<4>(uint8_t(x / 4)));
    surface(g, srect16(20, 10, 43, 21)).fill(gsc_pixel<4>(15));
    CHECK(dump("out/phase1_gray4_ramp.bmp", g));

    // the 16 EGA colors through an indexed bitmap
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    static_bitmap<pal_t::pixel_type, 64, 16, pal_t> e(&pal);
    for (uint16_t i = 0; i < 16; ++i) e.fill(rect16(uint16_t(i * 4), 0, uint16_t(i * 4 + 3), 15), pal_t::pixel_type(uint8_t(i)));
    CHECK(dump("out/phase1_ega16.bmp", e));

    // alpha: a transparent-to-opaque red ramp copied over a checkerboard
    static_bitmap<rgb_pixel<24>, 64, 32> bg;
    for (uint16_t y = 0; y < 32; y += 8)
        for (uint16_t x = 0; x < 64; x += 8)
            bg.fill(rect16(x, y, uint16_t(x + 7), uint16_t(y + 7)), ((x + y) / 8) % 2 ? color<rgb_pixel<24>>::white : color<rgb_pixel<24>>::gray);
    static_bitmap<rgba_pixel<32>, 64, 16> ramp;
    for (uint16_t x = 0; x < 64; ++x) ramp.fill(rect16(x, 0, x, 15), rgba_pixel<32>(255, 0, 0, uint8_t(x * 4)));
    CHECK(draw::copy(bg, spoint16(0, 8), ramp) == gfx_result::success);
    CHECK(dump("out/phase1_alpha_over.bmp", bg));
}

namespace {
// fills random rectangles of a bitmap whose buffer starts at every byte
// offset 0..3, and compares with a pixel-by-pixel reference. Covers the word
// store paths, their alignment lead-ins and tails, and whole-row runs.
template <typename P>
bool fill_matches_reference_unaligned() {
    constexpr uint16_t W = 37, H = 11;
    using bmp_t = bitmap<P>;
    const size_t sz = bmp_t::sizeof_buffer(size16(W, H));
    static uint8_t raw[4 + 37 * 11 * 4 + 8];
    static uint8_t ref_raw[37 * 11 * 4];
    uint32_t seed = 1234;
    auto next = [&](int lo, int hi) {
        seed = seed * 1664525u + 1013904223u;
        return lo + int((seed >> 8) % uint32_t(hi - lo + 1));
    };
    for (size_t off = 0; off < 4; ++off) {
        for (int n = 0; n < 60; ++n) {
            memset(raw, 0xA5, sizeof(raw));
            memset(ref_raw, 0xA5, sizeof(ref_raw));
            bmp_t b(size16(W, H), raw + off);
            bmp_t ref(size16(W, H), ref_raw);
            seed = seed * 1664525u + 1013904223u;
            const P px = P::from_logical(typename P::int_type(seed & uint32_t(P::mask)));
            rect16 r;
            if (n % 10 == 0) {
                r = rect16(0, uint16_t(next(0, H - 1)), W - 1, uint16_t(next(0, H - 1)));  // whole rows
            } else {
                r = rect16(uint16_t(next(0, W - 1)), uint16_t(next(0, H - 1)), uint16_t(next(0, W - 1)), uint16_t(next(0, H - 1)));
            }
            if (b.fill(r, px) != gfx_result::success) return false;
            const rect16 rn = r.normalize();
            for (uint16_t y = rn.y1; y <= rn.y2; ++y)
                for (uint16_t x = rn.x1; x <= rn.x2; ++x) ref.point(point16(x, y), px);
            if (memcmp(raw + off, ref_raw, sz) != 0) return false;
            // nothing before or after the bitmap's memory was touched
            for (size_t i = 0; i < off; ++i)
                if (raw[i] != 0xA5) return false;
            for (size_t i = off + sz; i < sizeof(raw); ++i)
                if (raw[i] != 0xA5) return false;
        }
    }
    return true;
}
}  // namespace

TEST(bitmap_fill_unaligned_buffers) {
    CHECK(fill_matches_reference_unaligned<rgb_pixel<16>>());
    CHECK(fill_matches_reference_unaligned<pixel<endian::big, channel_traits<channel_name::R, 5>, channel_traits<channel_name::G, 6>, channel_traits<channel_name::B, 5>>>());
    CHECK(fill_matches_reference_unaligned<rgb_pixel<24>>());
    CHECK(fill_matches_reference_unaligned<rgba_pixel<32>>());
    CHECK(fill_matches_reference_unaligned<gsc_pixel<8>>());
    CHECK(fill_matches_reference_unaligned<gsc_pixel<1>>());
    CHECK(fill_matches_reference_unaligned<gsc_pixel<4>>());
}
