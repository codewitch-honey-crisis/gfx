// session 24: images made of shapes: vector_image and the TinyVG decoder
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "../data/test_images.hpp"
#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;
using namespace test_images;

namespace {
constexpr int W = 320, H = 240;
using rgb24 = rgb_pixel<24, endian::big>;
using rgb16 = rgb_pixel<16>;
using rgba = rgba_pixel<32>;
const size16 k_dim(W, H);
uint8_t g_1[W * H * 4], g_2[W * H * 4], g_file[4096];

struct opened final {
    const_buffer_stream in;
    stats_allocator heap;
    tvg_image_decoder decoder;
    vector_image img;
    opened(const uint8_t* file, size_t size) : in(file, size), heap(default_allocator()), decoder(in, heap), img(decoder, heap) {
        CHECK(decoder.initialize() == gfx_result::success);
    }
    template <size_t N>
    explicit opened(const uint8_t (&file)[N]) : opened(file, N) {}
};
// the biggest difference in any channel, and how many pixels differ by more than some
struct difference final {
    int most, count;
};
difference compare(const uint8_t* a, const uint8_t* b, size_t bytes, int over) {
    difference d{0, 0};
    for (size_t i = 0; i < bytes; ++i) {
        const int v = a[i] < b[i] ? b[i] - a[i] : a[i] - b[i];
        if (v > d.most) d.most = v;
        if (v > over) ++d.count;
    }
    return d;
}
// writes a file: bytes, coordinates at a scale and range, and counts
struct writer final {
    size_t size = 0;
    int scale, bytes;
    writer(int scale_, int range, int format, int w, int h) : scale(scale_), bytes(range == 0 ? 2 : range == 1 ? 1 : 4) {
        for (int v : {0x72, 0x56, 1, scale_ | format << 4 | range << 6}) u8(v);
        little(uint32_t(w), bytes);
        little(uint32_t(h), bytes);
    }
    writer& u8(int v) {
        g_file[size++] = uint8_t(v);
        return *this;
    }
    writer& little(uint32_t v, int n) {
        for (int i = 0; i < n; ++i) u8(int(v >> (8 * i) & 255u));
        return *this;
    }
    // sixteenths of a unit
    writer& at(int sixteenths) { return little(uint32_t(scale >= 4 ? sixteenths * (1 << (scale - 4)) : sixteenths >> (4 - scale)), bytes); }
};
template <typename Bmp>
void save(const char* path, const Bmp& b) {
    test::write_bmp(path, b.dimensions().width, b.dimensions().height, [&](int x, int y) {
        rgba_pixel<32> c;
        typename Bmp::pixel_type p;
        (void)b.point(point16(uint16_t(x), uint16_t(y)), &p);
        (void)convert_palette_to(b, p, &c);
        return uint32_t(c.logical_value()) >> 8 | 0xFF000000u;
    });
}
constexpr fixed24_8 px(int sixteenths) { return fixed24_8::from_raw(sixteenths * 16); }
}  // namespace

TEST(tvg_headers) {
    CHECK(opened(everything_tvg).img.dimensions() == size16(400, 768));
    CHECK(opened(shield_8_tvg).img.dimensions() == size16(24, 24));
    CHECK(opened(shield_16_tvg).img.dimensions() == size16(24, 24));
    const opened s(shield_32_tvg);
    CHECK(s.img.dimensions() == size16(24, 24));
    CHECK(s.img.raster() == nullptr);
    const_buffer_stream in(everything_tvg, sizeof(everything_tvg));
    CHECK(detect_image(in) == image_format::tvg);
    CHECK(image_size(s.img, 2, rotation::rotate90) == size16(48, 48));
    // not ones it can read
    auto refuse = [](size_t at, uint8_t value, gfx_result want) {
        memcpy(g_file, shield_16_tvg, sizeof(shield_16_tvg));
        g_file[at] = value;
        const_buffer_stream bad(g_file, sizeof(shield_16_tvg));
        tvg_image_decoder d(bad);
        CHECK(d.initialize() == want);
        CHECK(!d.initialized());
    };
    refuse(0, 0, gfx_result::invalid_format);
    refuse(2, 2, gfx_result::not_supported);
    refuse(3, uint8_t(shield_16_tvg[3] | 0x30), gfx_result::not_supported);   // custom colors
    refuse(3, uint8_t(shield_16_tvg[3] | 0xC0), gfx_result::invalid_format);
}

TEST(tvg_every_command) {
    // each shape against the same drawn by hand, at every range and at scales either
    // side of the geometry's own
    static const struct {
        int scale, range;
    } kinds[] = {{4, 0}, {4, 2}, {8, 0}, {8, 2}, {11, 2}, {15, 2}, {0, 1}, {0, 0}};
    const rgba red(200, 20, 30, 255), sheer(10, 90, 220, 128);
    for (const auto& k : kinds) {
        const int u = k.scale == 0 ? 16 : 1;  // whole units when that's all there is
        auto c = [&](int sixteenths) { return sixteenths / u * u; };
        for (int what = 1; what <= 10; ++what) {
            writer w(k.scale, k.range, 0, 100, 90);
            w.u8(2).u8(200).u8(20).u8(30).u8(255).u8(10).u8(90).u8(220).u8(128);
            geometry g(default_allocator());
            const int width = 48;
            // the header
            const bool path = what == 3 || what == 7 || what == 10, rects = what == 2 || what == 9;
            const int n = path ? 1 : rects ? 1 : what == 4 ? 2 : 4;
            w.u8(what);
            w.u8(n - 1);
            w.u8(what == 4 || what == 5 || what == 6 || what == 7 ? 1 : 0);
            if (what >= 8) w.u8(1);
            if (what >= 4) w.at(width);
            const int xs[4] = {c(163), c(900), c(1203), c(320)}, ys[4] = {c(170), c(256), c(1100), c(777)};
            if (rects) {
                w.at(xs[0]).at(ys[0]).at(c(640)).at(c(421));
                (void)g.rectangle(px(xs[0]), px(ys[0]), px(c(640)), px(c(421)));
            } else if (path) {
                w.u8(7);  // eight nodes
                w.at(xs[0]).at(ys[0]);
                w.u8(0).at(xs[1]).at(ys[1]);
                w.u8(1).at(c(1000));
                w.u8(2).at(c(500));
                w.u8(3).at(c(1200)).at(c(600)).at(c(1100)).at(c(900)).at(c(800)).at(c(950));
                w.u8(4).u8(0).at(c(160)).at(c(640)).at(c(800));
                w.u8(5).u8(3).at(c(320)).at(c(160));
                w.little(uint32_t(30) << k.scale, w.bytes);  // degrees
                w.at(c(400)).at(c(900));
                w.u8(7).at(c(100)).at(c(800)).at(c(200)).at(c(500));
                w.u8(6);
                (void)g.move_to(px(xs[0]), px(ys[0]));
                (void)g.line_to(px(xs[1]), px(ys[1]));
                (void)g.horizontal_line_to(px(c(1000)));
                (void)g.vertical_line_to(px(c(500)));
                (void)g.cubic_to(px(c(1200)), px(c(600)), px(c(1100)), px(c(900)), px(c(800)), px(c(950)));
                (void)g.arc_to(px(c(160)), px(c(160)), 0, false, true, px(c(640)), px(c(800)));
                (void)g.arc_to(px(c(320)), px(c(160)), 30, true, false, px(c(400)), px(c(900)));
                (void)g.quad_to(px(c(100)), px(c(800)), px(c(200)), px(c(500)));
                (void)g.close();
            } else {
                for (int i = 0; i < 4; ++i) {
                    w.at(xs[i]).at(ys[i]);
                    (void)(i == 0 || (what == 4 && i == 2) ? g.move_to(px(xs[i]), px(ys[i])) : g.line_to(px(xs[i]), px(ys[i])));
                }
                if (what != 4 && what != 6) (void)g.close();
            }
            w.u8(0);
            const opened file(g_file, w.size);
            bitmap<rgb24> a(size16(100, 90), g_1), b(size16(100, 90), g_2);
            a.fill(a.bounds(), color<rgb24>::white);
            b.fill(b.bounds(), color<rgb24>::white);
            CHECK(draw::image(a, spoint16(0, 0), file.img) == gfx_result::success);
            const bool fills = what <= 3 || what >= 8;
            if (fills) CHECK(draw::rasterize(b, g, red, fill_rule::even_odd) == gfx_result::success);
            if (what >= 4) CHECK(draw::rasterize(b, stroke(g, stroke_style(px(width), line_cap::round, line_join::round)), sheer) == gfx_result::success);
            // (doubled coordinates cut a curve in other places, within its tolerance: 1/8 pixel)
            const difference d = compare(g_1, g_2, 100 * 90 * 3, 0);
            if (k.scale <= 8) CHECK_EQ(d.count, 0);
            CHECK(d.most <= 32);
            CHECK_EQ(file.heap.live(), size_t(0));
        }
    }
}

TEST(tvg_colors_and_gradients) {
    // a color in each format, and a gradient of two
    for (int format = 0; format < 3; ++format) {
        writer w(4, 0, format, 64, 32);
        w.u8(2);
        if (format == 0) w.u8(255).u8(0).u8(132).u8(255).u8(0).u8(255).u8(0).u8(255);
        if (format == 1) w.little(31u | 16u << 11, 2).little(63u << 5, 2);
        if (format == 2) {
            for (uint32_t f : {0x3F800000u, 0x80000000u, 0x3F048485u, 0x40000000u, 0u, 0x3F800000u, 0xBF000000u, 0x3F800000u}) w.little(f, 4);
        }
        w.u8(2).u8(0).u8(0).at(0).at(0).at(512).at(512);           // a rectangle
        w.u8(2 | 1 << 6).u8(0).at(512).at(0).at(1024).at(0).u8(0).u8(1).at(512).at(0).at(512).at(256);
        w.u8(2 | 2 << 6).u8(0).at(768).at(384).at(768).at(384).u8(0).u8(1).at(512).at(256).at(512).at(256).u8(0);  // no radius
        const opened file(g_file, w.size);
        bitmap<rgb24> a(size16(64, 32), g_1);
        a.fill(a.bounds(), color<rgb24>::white);
        CHECK(draw::image(a, spoint16(0, 0), file.img) == gfx_result::success);
        auto at = [](int x, int y) { return &g_1[(y * 64 + x) * 3]; };
        CHECK_EQ(int(at(10, 10)[0]), 255);
        CHECK_EQ(int(at(10, 10)[1]), 0);
        CHECK_EQ(int(at(10, 10)[2]), 132);
        CHECK(at(33, 8)[0] > 240 && at(33, 8)[1] < 15);
        CHECK(at(48, 8)[0] > 115 && at(48, 8)[0] < 140 && at(48, 8)[1] > 115);
        CHECK(at(62, 8)[1] > 240 && at(62, 8)[0] < 15);
        CHECK(at(48, 24)[1] == 255 && at(48, 24)[0] == 0);
    }
}

TEST(tvg_line_widths_along_a_path) {
    // 3 pixels, then 9, then 3 again: each stretch is its own width
    writer w(4, 0, 0, 100, 30);
    w.u8(1).u8(0).u8(0).u8(0).u8(255);
    w.u8(7).u8(0).u8(0).at(48).u8(2).at(80).at(240).u8(1).at(480).u8(1 | 16).at(144).at(960).u8(1 | 16).at(48).at(1440).u8(0);
    const opened file(g_file, w.size);
    bitmap<rgb24> a(size16(100, 30), g_1);
    a.fill(a.bounds(), color<rgb24>::white);
    CHECK(draw::image(a, spoint16(0, 0), file.img) == gfx_result::success);
    auto rows = [](int x) {
        int n = 0;
        for (int y = 0; y < 30; ++y) n += g_1[(y * 100 + x) * 3] < 128;
        return n;
    };
    CHECK(rows(15) >= 2 && rows(15) <= 4);
    CHECK(rows(45) >= 8 && rows(45) <= 10);
    CHECK(rows(80) >= 2 && rows(80) <= 4);
    CHECK_EQ(rows(97), 0);
}

TEST(tvg_same_at_each_coordinate_size) {
    bitmap<rgb24> a(size16(192, 192), g_1), b(size16(192, 192), g_2);
    const opened s16(shield_16_tvg), s32(shield_32_tvg);
    a.fill(a.bounds(), color<rgb24>::white);
    b.fill(b.bounds(), color<rgb24>::white);
    CHECK(draw::fast_image(a, {0, 0}, s16.img, 8) == gfx_result::success);
    CHECK(draw::fast_image(b, {0, 0}, s32.img, 8) == gfx_result::success);
    CHECK(compare(g_1, g_2, 192 * 192 * 3, 32).count < 192 * 192 * 3 / 100);
    int drawn = 0;
    for (size_t i = 0; i < 192 * 192 * 3; ++i) drawn += g_1[i] != 255;
    CHECK(drawn > 10000);
}

TEST(vector_image_rotations_and_fit) {
    // turned as a raster image is: each pixel is where the upright one's goes
    const opened file(shield_16_tvg);
    bitmap<rgb24> a(size16(48, 48), g_1), b(size16(48, 48), g_2);
    a.fill(a.bounds(), color<rgb24>::white);
    CHECK(draw::fast_image(a, {0, 0}, file.img, 2) == gfx_result::success);
    for (int turn = 0; turn < 8; ++turn) {
        b.fill(b.bounds(), color<rgb24>::white);
        CHECK(draw::fast_image(b, {0, 0}, file.img, 2, rotation(turn)) == gfx_result::success);
        int off = 0;
        for (int y = 0; y < 48; ++y) {
            for (int x = 0; x < 48; ++x) {
                const int u = turn & 4 ? 47 - x : x;
                const int tx = (turn & 3) == 0 ? u : (turn & 3) == 1 ? 47 - y : (turn & 3) == 2 ? 47 - u : y;
                const int ty = (turn & 3) == 0 ? y : (turn & 3) == 1 ? u : (turn & 3) == 2 ? 47 - y : 47 - u;
                if (math::abs(int(g_1[(y * 48 + x) * 3 + 1]) - int(g_2[(ty * 48 + tx) * 3 + 1])) > 24) ++off;
            }
        }
        CHECK(off < 12);
    }
    // fitted and centered, like create_fit_preserve
    bitmap<rgb24> c(size16(100, 60), g_1), d(size16(100, 60), g_2);
    c.fill(c.bounds(), color<rgb24>::white);
    d.fill(d.bounds(), color<rgb24>::white);
    CHECK(draw::fast_image(c, {0, 0}, file.img, 0) == gfx_result::success);
    CHECK(draw::image(d, spoint16(20, 0), file.img, matrix::create_translate(-20, 0) * matrix::create_scale(fixed16_16::from_raw(163840), fixed16_16::from_raw(163840)) * matrix::create_translate(20, 0)) == gfx_result::success);
    CHECK(compare(g_1, g_2, 100 * 60 * 3, 8).count == 0);
}

TEST(vector_image_clips_strips_and_caches) {
    // in strips, with any cache or none, it's the same picture
    const opened file(everything_tvg);
    const matrix m = matrix::create_scale(fixed16_16::from_raw(20000), fixed16_16::from_raw(20000)) * matrix::create_rotate(12) * matrix::create_translate(60, 0);
    bitmap<rgb16> a(k_dim, g_1), b(k_dim, g_2);
    a.fill(a.bounds(), color<rgb16>::white);
    CHECK(draw::image(a, spoint16(0, 0), file.img, m) == gfx_result::success);
    b.fill(b.bounds(), color<rgb16>::white);
    static_draw_cache<700> small;
    draw_cache big(default_allocator());
    for (int y = 0; y < H; y += 40) {
        const srect16 strip(0, int16_t(y), W - 1, int16_t(y + 39));
        draw_cache& cache = (y / 40) % 3 == 0 ? static_cast<draw_cache&>(small) : (y / 40) % 3 == 1 ? big : draw_cache_none;
        CHECK(draw::image(b, spoint16(0, 0), file.img, m, resample_mode::automatic, cache, strip) == gfx_result::success);
    }
    CHECK(compare(g_1, g_2, W * H * 2, 0).count == 0);
    // through a shape: nothing outside it
    b.fill(b.bounds(), color<rgb16>::white);
    CHECK(draw::image(b, spoint16(0, 0), file.img, m, resample_mode::automatic, big, clip_to(ellipse_edges(srect16(60, 40, 160, 200)))) == gfx_result::success);
    int inside = 0, outside = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (g_2[(y * W + x) * 2] == 255 && g_2[(y * W + x) * 2 + 1] == 255) continue;
            (x >= 60 && x <= 160 && y >= 40 && y <= 200 ? inside : outside)++;
        }
    }
    CHECK(inside > 1000);
    CHECK_EQ(outside, 0);
    CHECK_EQ(file.heap.live(), size_t(0));
}

TEST(vector_image_opacity_and_dither) {
    const opened file(shield_16_tvg);
    bitmap<rgb24> a(size16(24, 24), g_1);
    a.fill(a.bounds(), color<rgb24>::white);
    CHECK(draw::image(a, spoint16(0, 0), file.img, uint8_t(0)) == gfx_result::success);
    int touched = 0;
    for (int i = 0; i < 24 * 24 * 3; ++i) touched += g_1[i] != 255;
    CHECK_EQ(touched, 0);
    using pal_t = ega_palette<rgb_pixel<24>>;
    static const pal_t pal;
    bitmap<pal_t::pixel_type, pal_t> e(k_dim, g_1, &pal);
    e.fill(e.bounds(), pal_t::pixel_type(15));
    const opened all(everything_tvg);
    const matrix m = matrix::create_scale(fixed16_16::from_raw(20000), fixed16_16::from_raw(20000));
    CHECK(draw::image(e, spoint16(0, 0), dither(all.img), m) == gfx_result::success);
    save("out/tvg_ega_bayer.bmp", e);
    CHECK(draw::image(e, spoint16(0, 0), dither<dither_mode::floyd_steinberg>(all.img), m) == gfx_result::not_supported);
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
TEST(vector_image_out_of_memory) {
    bitmap<rgb16> b(k_dim, g_1);
    int worked = 0;
    for (int n = 0; n < 60; ++n) {
        failing f(n);
        const_buffer_stream in(everything_tvg, sizeof(everything_tvg));
        tvg_image_decoder d(in, f.alloc);
        CHECK(d.initialize() == gfx_result::success);
        const vector_image img(d, f.alloc);
        const gfx_result r = draw::fast_image(b, {0, 0}, img, 0);
        CHECK(r == gfx_result::success || r == gfx_result::out_of_memory);
        worked += r == gfx_result::success;
        CHECK_EQ(f.live, 0L);
    }
    CHECK(worked > 0 && worked < 60);
    // the same for shadows, which take scratch memory from their cache's allocator
    for (int n = 0; n < 6; ++n) {
        failing f(n);
        draw_cache cache(f.alloc);
        bitmap<rgb16> c(k_dim, g_2);
        c.fill(c.bounds(), color<rgb16>::white);
        CHECK(draw::shadow(c, srect16(60, 60, 160, 120), rgba(0, 0, 0, 160), corner_radii(8), shadow_style({0, 4}, 12), cache) == gfx_result::success);
        if (n == 0) memcpy(g_1, g_2, W * H * 2);
        CHECK(compare(g_1, g_2, W * H * 2, 0).count == 0);
    }
}

TEST(tvg_damaged_files) {
    uint32_t seed = 11;
    auto next = [&] { return (seed = seed * 1103515245u + 12345u) >> 16; };
    struct file {
        const uint8_t* data;
        size_t size;
    } files[] = {{everything_tvg, sizeof(everything_tvg)}, {shield_8_tvg, sizeof(shield_8_tvg)}, {shield_16_tvg, sizeof(shield_16_tvg)}, {shield_32_tvg, sizeof(shield_32_tvg)}};
    bitmap<rgb16> b(size16(64, 64), g_1);
    int drawn = 0;
    for (const file& f : files) {
        for (int i = 0; i < 500; ++i) {
            memcpy(g_file, f.data, f.size);
            size_t size = f.size;
            if (i < 100) size = f.size * size_t(i) / 100;
            else for (int k = 0; k < 4; ++k) g_file[next() % f.size] = uint8_t(next());
            const_buffer_stream in(g_file, size);
            stats_allocator heap(default_allocator());
            tvg_image_decoder d(in, heap);
            if (d.initialize() == gfx_result::success) {
                const gfx_result r = draw::fast_image(b, {0, 0}, vector_image(d, heap), 0);
                if (i < 100) CHECK(r == gfx_result::io_error);
                drawn += r == gfx_result::success;
            }
            CHECK_EQ(heap.live(), size_t(0));
        }
    }
    CHECK(drawn > 0);
}

TEST(vector_image_output_images) {
    const opened all(everything_tvg), icon(shield_32_tvg);
    bitmap<rgb16> b(k_dim, g_1);
    b.fill(b.bounds(), color<rgb16>::white);
    CHECK(draw::fast_image(b, {0, 0}, all.img, 0) == gfx_result::success);
    CHECK(draw::fast_image(b, {0, 0}, icon.img) == gfx_result::success);
    CHECK(draw::fast_image(b, {0, 40}, icon.img, 2) == gfx_result::success);
    CHECK(draw::image(b, spoint16(0, 0), icon.img, matrix::create_scale(3, 3) * matrix::create_rotate(20) * matrix::create_translate(250, 20)) == gfx_result::success);
    CHECK(draw::image(b, spoint16(236, 130), icon.img, uint8_t(90), matrix::create_translate(-236, -130) * matrix::create_scale(3, 3) * matrix::create_translate(236, 130)) == gfx_result::success);
    save("out/tvg.bmp", b);
}
