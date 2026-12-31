// session 23: images: png and jpg decoders, draw::fast_image() and draw::image()
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "../data/test_photo.hpp"
#include "../data/test_images.hpp"
#include "bmp_out.hpp"
#include "test_harness.hpp"

using namespace gfx;
using namespace test_images;

namespace {
// a fraction (without floats: they can be compiled out)
constexpr fixed16_16 part(int n, int of) { return fixed16_16::from_raw(int32_t(int64_t(n) * 65536 / of)); }
constexpr int W = 320, H = 240;
using rgb24 = rgb_pixel<24, endian::big>;
using rgba32 = rgba_pixel<32, endian::big>;
using rgb16 = rgb_pixel<16>;
const size16 k_dim(W, H);
uint8_t g_1[W * H * 4], g_2[W * H * 4], g_src[W * H * 4], g_mem[65536];

// a stream that counts what's read from it
class counting_stream final : public io::stream {
    const_buffer_stream m_in;

   public:
    size_t total;
    counting_stream(const uint8_t* data, size_t size) : m_in(data, size), total(0) {}
    int getch() override { return ++total, m_in.getch(); }
    size_t read(uint8_t* d, size_t n) override {
        const size_t r = m_in.read(d, n);
        total += r;
        return r;
    }
    int putch(int) override { return -1; }
    size_t write(const uint8_t*, size_t) override { return 0; }
    unsigned long long seek(long long p, io::seek_origin o) override { return m_in.seek(p, o); }
    io::stream_caps caps() const override { return m_in.caps(); }
};
// an allocator whose nth allocation fails
struct failing final {
    int left;
    allocator alloc;
    static void* get(void* s, size_t n, size_t a) {
        failing& f = *static_cast<failing*>(s);
        return f.left-- <= 0 ? nullptr : default_allocator().allocate(default_allocator().state, n, a);
    }
    static void put(void*, void* p, size_t n) { default_allocator().deallocate(default_allocator().state, p, n); }
    explicit failing(int n) : left(n), alloc{get, nullptr, put, this, allocator_caps::heap()} {}
};
struct opened final {
    const_buffer_stream in;
    stats_allocator heap;
    auto_raster_image_decoder decoder;
    raster_image img;
    template <size_t N>
    explicit opened(const uint8_t (&file)[N]) : in(file, N), heap(default_allocator()), decoder(in, heap), img(decoder, heap) {
        CHECK(decoder.initialize() == gfx_result::success);
    }
    ~opened() { CHECK_EQ(heap.live(), size_t(0)); }
};
template <typename P>
int most_apart(const bitmap<P>& a, const bitmap<P>& b) {
    int most = 0;
    for (int i = 0; i < int(a.sizeof_buffer(a.dimensions())); ++i) {
        const int d = math::abs(int(a.buffer().data[i]) - int(b.buffer().data[i]));
        if (d > most) most = d;
    }
    return most;
}
template <typename P>
bool same(const bitmap<P>& a, const bitmap<P>& b) {
    return memcmp(a.buffer().data, b.buffer().data, a.sizeof_buffer(a.dimensions())) == 0;
}
// the whole picture as a bitmap, by way of the decoder alone
template <typename P>
bitmap<P> whole(const opened& o, uint8_t* memory = g_src) {
    bitmap<P> b(o.img.dimensions(), memory);
    b.clear(b.bounds());
    CHECK(draw::fast_image(b, spoint16(0, 0), o.img) == gfx_result::success);
    return b;
}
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
}  // namespace

TEST(image_detect_and_headers) {
    const struct {
        const uint8_t* data;
        size_t size;
        image_format file;
        int w, h;
        pixel_format format;
        gfx_result result;
    } files[] = {
        {photo_jpg, sizeof(photo_jpg), image_format::jpg, 320, 240, pixel_format::rgb888, gfx_result::success},
        {photo_png, sizeof(photo_png), image_format::png, 320, 240, pixel_format::rgb888, gfx_result::success},
        {sprite_png, sizeof(sprite_png), image_format::png, 64, 64, pixel_format::rgba8888, gfx_result::success},
        {small_444_jpg, sizeof(small_444_jpg), image_format::jpg, 48, 36, pixel_format::rgb888, gfx_result::success},
        {small_gray_jpg, sizeof(small_gray_jpg), image_format::jpg, 48, 36, pixel_format::gray8, gfx_result::success},
        {small_palette_png, sizeof(small_palette_png), image_format::png, 48, 36, pixel_format::rgb888, gfx_result::success},
        {small_interlaced_png, sizeof(small_interlaced_png), image_format::png, 48, 36, pixel_format::rgb888, gfx_result::success},
        {small_progressive_jpg, sizeof(small_progressive_jpg), image_format::jpg, 0, 0, pixel_format::gray8, gfx_result::not_supported},
    };
    for (const auto& f : files) {
        counting_stream in(f.data, f.size);
        auto_raster_image_decoder d(in);
        CHECK(d.initialize() == f.result);
        CHECK(d.file_format() == f.file);
        const raster_image img(d);
        CHECK(img.dimensions() == size16(uint16_t(f.w), uint16_t(f.h)));
        CHECK(d.format() == f.format);
        // the headers only
        CHECK(in.total < 1200);
    }
    const uint8_t svg[] = "\xEF\xBB\xBF <svg xmlns='http://www.w3.org/2000/svg'/>", xml[] = "<?xml version='1.0'?><svg/>", tvg[] = {0x72, 0x56, 1, 0}, junk[] = "hello, world", nothing[] = {0};
    auto format_of = [](const uint8_t* p, size_t n) {
        const_buffer_stream s(p, n);
        return detect_image(s);
    };
    CHECK(format_of(svg, sizeof(svg) - 1) == image_format::svg);
    CHECK(format_of(xml, sizeof(xml) - 1) == image_format::svg);
    CHECK(format_of(tvg, sizeof(tvg)) == image_format::tvg);
    CHECK(format_of(junk, sizeof(junk) - 1) == image_format::unknown);
    CHECK(format_of(nothing, 0) == image_format::unknown);
    const_buffer_stream s(junk, sizeof(junk));
    auto_raster_image_decoder d(s);
    CHECK(d.initialize() == gfx_result::not_supported);
    // drawing one that isn't ready
    png_image_decoder p(s);
    const raster_image img(p);
    bitmap<rgb16> b(k_dim, g_1);
    CHECK(draw::fast_image(b, {0, 0}, img) == gfx_result::invalid_state);
    CHECK(draw::image(b, spoint16(0, 0), img, matrix::create_rotate(10)) == gfx_result::invalid_state);
}

TEST(image_decoded_pixels) {
    // the png is the picture exactly
    const opened png(photo_png), jpg(photo_jpg);
    const bitmap<rgb24> a = whole<rgb24>(png, g_1), b = whole<rgb24>(jpg, g_2);
    long wrong = 0, off = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            rgb24 p, q;
            (void)a.point(point16(uint16_t(x), uint16_t(y)), &p);
            (void)b.point(point16(uint16_t(x), uint16_t(y)), &q);
            const uint32_t c = test_photo::photo_rgb(x, y), v = uint32_t(q.logical_value());
            if (uint32_t(p.logical_value()) != c) ++wrong;
            for (int k = 0; k < 24; k += 8) off += math::abs(int((c >> k) & 255) - int((v >> k) & 255));
        }
    }
    CHECK_EQ(wrong, 0L);
    // and the jpg is close to it: under 2 levels of 255 on average
    CHECK(off < 2L * W * H * 3);
    // the interlaced one gives the same pixels as the picture it was made from, which a jpg is close to
    const opened inter(small_interlaced_png), full(small_444_jpg), gray(small_gray_jpg), pal(small_palette_png);
    const bitmap<rgb24> c = whole<rgb24>(inter, g_1), d = whole<rgb24>(full, g_2);
    off = 0;
    for (int i = 0; i < 48 * 36 * 3; ++i) off += math::abs(int(g_1[i]) - int(g_2[i]));
    CHECK(off < 4L * 48 * 36 * 3);
    CHECK(c.dimensions() == d.dimensions());
    (void)whole<rgb24>(pal, g_2);
    off = 0;
    for (int i = 0; i < 48 * 36 * 3; ++i) off += math::abs(int(g_1[i]) - int(g_2[i]));
    CHECK(off < 12L * 48 * 36 * 3);
    // gray goes to all three channels
    (void)whole<rgb24>(gray, g_2);
    bool level = true;
    for (int i = 0; i < 48 * 36 * 3; i += 3) level = level && g_2[i] == g_2[i + 1] && g_2[i] == g_2[i + 2];
    CHECK(level);
}

TEST(fast_image_rotations_and_clips) {
    const opened files[] = {opened(photo_jpg), opened(photo_png), opened(sprite_png), opened(small_interlaced_png)};
    for (const opened& o : files) {
        for (int scale = 0; scale < 3; ++scale) {
            const scalar s = scale == 0 ? scalar(1) : scale == 1 ? scalar(part(5, 10)) : scalar(part(37, 100));
            const size16 z = image_size(o.img, s);
            bitmap<rgba32> up(z, g_src);
            up.clear(up.bounds());
            CHECK(draw::fast_image(up, {0, 0}, o.img, s) == gfx_result::success);
            for (int rot = 0; rot < 8; ++rot) {
                // turned, off to one side and through a clip: the same pixels, turned
                bitmap<rgba32> b(k_dim, g_1);
                b.clear(b.bounds());
                const srect16 clip(31, 17, 250, 190);
                const spoint16 at(-11, 9);
                CHECK(draw::fast_image(b, at, o.img, s, rotation(rot), clip) == gfx_result::success);
                CHECK(image_size(o.img, s, rotation(rot)) == rotate_size(z, rotation(rot)));
                long wrong = 0;
                for (int y = 0; y < H; ++y) {
                    for (int x = 0; x < W; ++x) {
                        rgba32 got, want;
                        want = rgba32(0, 0, 0, 0);
                        const helpers::icon_walk w = helpers::icon_locate(rotation(rot), z.width, z.height, x - at.x, y - at.y);
                        const bool in = x >= clip.x1 && x <= clip.x2 && y >= clip.y1 && y <= clip.y2 && w.sx >= 0 && w.sy >= 0 && w.sx < z.width && w.sy < z.height;
                        if (in) (void)up.point(point16(uint16_t(w.sx), uint16_t(w.sy)), &want);
                        (void)b.point(point16(uint16_t(x), uint16_t(y)), &got);
                        if (!(got == want)) ++wrong;
                    }
                }
                CHECK_EQ(wrong, 0L);
            }
        }
        // nothing to draw, and nothing drawn
        bitmap<rgb16> b(k_dim, g_1);
        CHECK(draw::fast_image(b, {400, 0}, o.img) == gfx_result::success);
        CHECK(draw::fast_image(b, {0, 0}, o.img, -1) == gfx_result::success);
        CHECK(draw::fast_image(b, {0, 0}, o.img, 1000) == gfx_result::not_supported);
    }
}

TEST(fast_image_fits_the_destination) {
    // a scale of 0: centered between the location and the far edges, in proportion
    const opened wide(photo_jpg), square(sprite_png);
    const struct {
        const opened& o;
        size16 to;
        spoint16 at;
        rotation rot;
        size16 want;
    } cases[] = {
        {wide, {100, 100}, {0, 0}, rotation::none, {100, 75}},     {wide, {100, 100}, {0, 0}, rotation::rotate90, {75, 100}},  {wide, {200, 60}, {0, 0}, rotation::none, {80, 60}},
        {wide, {110, 200}, {10, 40}, rotation::none, {100, 75}},   {wide, {160, 120}, {0, 0}, rotation::rotate180, {160, 120}}, {square, {200, 150}, {20, 30}, rotation::rotate270, {120, 120}},
        {square, {32, 200}, {0, 0}, rotation::mirror, {32, 32}}, {wide, {300, 3}, {0, 0}, rotation::none, {4, 3}},     {wide, {100, 100}, {100, 0}, rotation::none, {0, 0}},
    };
    for (const auto& c : cases) {
        const size16 room(uint16_t(c.to.width - c.at.x), uint16_t(c.to.height - c.at.y));
        CHECK(image_size(c.o.img, room, c.rot) == c.want);
        bitmap<rgba32> b(c.to, g_1);
        b.clear(b.bounds());
        CHECK(draw::fast_image(b, c.at, c.o.img, 0, c.rot) == gfx_result::success);
        // the pixels it covers (the photo is solid; the sprite's ring touches its edges)
        int x1 = 9999, y1 = 9999, x2 = -1, y2 = -1;
        for (int y = 0; y < c.to.height; ++y) {
            for (int x = 0; x < c.to.width; ++x) {
                if (g_1[(y * c.to.width + x) * 4 + 3] == 0) continue;
                if (x < x1) x1 = x;
                if (x > x2) x2 = x;
                if (y < y1) y1 = y;
                if (y > y2) y2 = y;
            }
        }
        if (c.want.width == 0) {
            CHECK(x2 == -1);
            continue;
        }
        const spoint16 at(int16_t(c.at.x + (room.width - c.want.width + 1) / 2), int16_t(c.at.y + (room.height - c.want.height + 1) / 2));
        const int slack = &c.o == &square ? 4 : 0;
        CHECK(x1 - at.x <= slack && y1 - at.y <= slack && x1 >= at.x && y1 >= at.y);
        CHECK(at.x + c.want.width - 1 - x2 <= slack && at.y + c.want.height - 1 - y2 <= slack);
        // and the same as a matrix that fits it
        if (c.rot == rotation::none) {
            bitmap<rgba32> m(c.to, g_2);
            m.clear(m.bounds());
            const size16 z = c.o.img.dimensions();
            CHECK(draw::image(m, spoint16(0, 0), c.o.img, matrix::create_fit_preserve(ssize16(int16_t(z.width), int16_t(z.height)), srect16(c.at.x, c.at.y, int16_t(c.to.width - 1), int16_t(c.to.height - 1)))) == gfx_result::success);
            if (c.want.height > 3) CHECK(memcmp(g_1, g_2, size_t(c.to.width) * c.to.height * 4) == 0);
        }
        // drawn a strip at a time, it's the same picture
        bitmap<rgba32> s(c.to, g_2);
        s.clear(s.bounds());
        for (int y = 0; y < c.to.height; y += 17) CHECK(draw::fast_image(s, c.at, c.o.img, 0, c.rot, srect16(0, int16_t(y), int16_t(c.to.width - 1), int16_t(y + 16))) == gfx_result::success);
        CHECK(memcmp(g_1, g_2, size_t(c.to.width) * c.to.height * 4) == 0);
    }
}

TEST(image_stops_when_the_clip_does) {
    // how much of each file a clip to its top, or to nothing, reads
    auto read = [](const uint8_t* data, size_t size, const srect16& clip) {
        counting_stream in(data, size);
        auto_raster_image_decoder d(in);
        CHECK(d.initialize() == gfx_result::success);
        const raster_image img(d);
        bitmap<rgb16> b(k_dim, g_1);
        in.total = 0;
        CHECK(draw::fast_image(b, {0, 0}, img, 1, rotation::none, clip) == gfx_result::success);
        const size_t fast = in.total;
        in.total = 0;
        CHECK(draw::image(b, coord_point(part(5, 10), 0), img, matrix::identity, resample_mode::bilinear, clip) == gfx_result::success);
        CHECK(in.total <= fast + 1024 + size / 8);
        return fast;
    };
    CHECK(read(photo_jpg, sizeof(photo_jpg), srect16(0, 0, 319, 30)) < sizeof(photo_jpg) / 2);
    CHECK(read(photo_png, sizeof(photo_png), srect16(0, 0, 319, 30)) < sizeof(photo_png) / 2);
    CHECK(read(photo_jpg, sizeof(photo_jpg), srect16(0, 0, 319, 239)) > sizeof(photo_jpg) - 1024);
    CHECK_EQ(read(photo_jpg, sizeof(photo_jpg), srect16(0, 240, 319, 300)), size_t(0));
    CHECK_EQ(read(photo_png, sizeof(photo_png), srect16(-10, -10, -1, -1)), size_t(0));
}

TEST(image_same_as_a_copy) {
    // Drawn strip by strip, an image has the pixels of a copy of the whole
    // picture: any seam, gap or overlap would show
    const opened files[] = {opened(photo_jpg), opened(photo_png), opened(small_interlaced_png), opened(small_gray_jpg)};
    const uint8_t back = 90;
    draw_cache cache(g_mem, sizeof(g_mem));
    for (const opened& o : files) {
        const bitmap<rgb24> src = whole<rgb24>(o);
        const int w = src.dimensions().width, h = src.dimensions().height;
        const matrix ms[] = {matrix::create_rotate(10, scalar_point(w / 2, h / 2)),  matrix::create_rotate(77, scalar_point(w / 2, h / 2)),  matrix::create_rotate(90, scalar_point(w / 2, h / 2)),
                             matrix::create_rotate(200, scalar_point(w / 2, h / 2)), matrix::create_scale(part(23, 10), part(14, 10)),                       matrix::create_scale(-1, 1) * matrix::create_translate(w, 0),
                             matrix::create_skew(20, 5),                             matrix::create_scale(1, part(-15, 10)) * matrix::create_translate(0, h)};
        const resample_mode modes[] = {resample_mode::automatic, resample_mode::nearest, resample_mode::bilinear, resample_mode::bicubic};
        for (const matrix& m : ms) {
            for (const resample_mode mode : modes) {
                bitmap<rgb16> a(k_dim, g_1), b(k_dim, g_2);
                memset(g_1, back, sizeof(g_1));
                memset(g_2, back, sizeof(g_2));
                CHECK(draw::image(a, spoint16(5, 3), o.img, m, mode) == gfx_result::success);
                CHECK(draw::copy(b, spoint16(5, 3), src, copy_mode::blend, m, mode) == gfx_result::success);
                // (a scale or a flip takes the fast way: it samples a little differently, and has a test below)
                const bool fast = m.b.raw == 0 && m.c.raw == 0 && mode != resample_mode::bicubic;
                if (!fast) CHECK(same(a, b));
                memcpy(g_2, g_1, sizeof(g_1));
                // through a clip shape, and a rectangle
                const auto clip = clip_to(ellipse_edges(srect16(20, 12, 200, 180)), fill_rule::non_zero, srect16(0, 20, 180, 170));
                CHECK(draw::image(a, spoint16(5, 3), o.img, m, mode, cache, clip) == gfx_result::success);
                CHECK(draw::copy(b, spoint16(5, 3), src, copy_mode::blend, m, mode, cache, clip) == gfx_result::success);
                CHECK(same(a, b));
            }
            // dithered
            bitmap<gsc_pixel<1>> a(k_dim, g_1), b(k_dim, g_2);
            a.clear(a.bounds());
            b.clear(b.bounds());
            CHECK(draw::image(a, spoint16(5, 3), dither(o.img), m, resample_mode::bilinear, cache) == gfx_result::success);
            CHECK(draw::copy(b, spoint16(5, 3), dither(src), src.bounds(), copy_mode::blend, m, resample_mode::bilinear, cache) == gfx_result::success);
            CHECK(memcmp(g_1, g_2, W * H / 8) == 0);
        }
        // a float matrix, a fraction, an opacity
        bitmap<rgb16> a(k_dim, g_1), b(k_dim, g_2);
        memset(g_1, back, sizeof(g_1));
        memset(g_2, back, sizeof(g_2));
#ifndef GFX_NO_FLOATING_POINT
        const matrixr mr = matrixr::create_rotate(0.3f, pointr(float(w) / 2, float(h) / 2));
        CHECK(draw::image(a, pointr(2.25f, 1.5f), o.img, 150, mr) == gfx_result::success);
        CHECK(draw::copy(b, pointr(2.25f, 1.5f), src, copy_mode::blend, 150, mr) == gfx_result::success);
        CHECK(same(a, b));
#endif
        const coord_point between(part(2025, 100), part(1150, 100));
        CHECK(draw::image(a, between, o.img) == gfx_result::success);
        CHECK(draw::copy(b, between, src, copy_mode::blend, matrix::identity) == gfx_result::success);
        CHECK(same(a, b));
        CHECK(draw::image(a, spoint16(9, 0), o.img, 77) == gfx_result::success);
        CHECK(draw::copy(b, spoint16(9, 0), src, copy_mode::blend, 77) == gfx_result::success);
        CHECK(most_apart(a, b) == 0);
        // error diffusion carries on across the strips
        bitmap<gsc_pixel<1>> c(k_dim, g_1), d(k_dim, g_2);
        c.clear(c.bounds());
        d.clear(d.bounds());
        const auto fs = dither<dither_mode::floyd_steinberg>(o.img);
        CHECK(draw::image(c, spoint16(3, 2), fs, matrix::identity, resample_mode::automatic, cache) == gfx_result::success);
        CHECK(draw::copy(d, spoint16(3, 2), dither<dither_mode::floyd_steinberg>(src), cache) == gfx_result::success);
        CHECK(memcmp(g_1, g_2, W * H / 8) == 0);
        CHECK(draw::image(c, spoint16(3, 2), fs, no_clip(), no_allocator()) == gfx_result::out_of_memory);
        CHECK(draw::image(c, spoint16(3, 2), fs, matrix::create_rotate(10), resample_mode::automatic, cache) == gfx_result::not_supported);
    }
}

TEST(image_fast_through_a_matrix) {
    // scales, flips and quarter turns: what fast_image() draws, and its memory
    const opened files[] = {opened(photo_jpg), opened(photo_png), opened(sprite_png)};
    for (const opened& o : files) {
        const size16 z = o.img.dimensions();
        for (int rot = 0; rot < 8; ++rot) {
            for (int size = 0; size < 3; ++size) {
                const scalar s = size == 0 ? scalar(1) : size == 1 ? scalar(part(1, 2)) : scalar(part(5, 4));
                const size16 up = image_size(o.img, s), t = rotate_size(up, rotation(rot));
                // the turn as a matrix that keeps the picture's corner at (7, 5)
                matrix m = matrix::create_scale(s, s);
                if ((rot & 4) != 0) m = m * matrix::create_scale(-1, 1) * matrix::create_translate(up.width, 0);
                m = m * matrix::create_rotate((rot & 3) * 90);
                const int tx = (rot & 3) == 1 || (rot & 3) == 2 ? t.width : 0, ty = (rot & 3) >= 2 ? t.height : 0;
                m = m * matrix::create_translate(tx + 7, ty + 5);
                bitmap<rgb16> a(k_dim, g_1), b(k_dim, g_2);
                a.fill(a.bounds(), color<rgb16>::teal);
                b.fill(b.bounds(), color<rgb16>::teal);
                const srect16 clip(10, 9, 260, 200);
                CHECK(draw::image(a, spoint16(0, 0), o.img, m, resample_mode::automatic, clip) == gfx_result::success);
                CHECK(draw::fast_image(b, {7, 5}, o.img, s, rotation(rot), clip) == gfx_result::success);
                CHECK(same(a, b));
                // whole pixels: the same however it's asked for, a float matrix too
                CHECK(draw::image(a, spoint16(0, 0), o.img, m, resample_mode::bilinear, clip) == gfx_result::success);
                CHECK(draw::fast_image(b, {7, 5}, o.img, s, rotation(rot), clip) == gfx_result::success);
                CHECK(same(a, b));
#ifndef GFX_NO_FLOATING_POINT
                const float k = 1.0f / 65536;
                const matrixr r(float(m.a.raw) * k, float(m.b.raw) * k, float(m.c.raw) * k, float(m.d.raw) * k, float(m.e.raw) * k, float(m.f.raw) * k);
                CHECK(draw::image(a, spoint16(0, 0), o.img, r, resample_mode::automatic, clip) == gfx_result::success);
                CHECK(draw::fast_image(b, {7, 5}, o.img, s, rotation(rot), clip) == gfx_result::success);
                CHECK(same(a, b));
#endif
            }
        }
        // a fit that centers it on half a pixel: rounded, unless sampling is asked for
        const srect16 box(20, 30, 20 + (z.width == 64 ? 47 : 99), 30 + (z.width == 64 ? 50 : 99));
        const matrix fit = matrix::create_fit_preserve(ssize16(int16_t(z.width), int16_t(z.height)), box);
        CHECK((fit.f.raw & 0xFFFF) != 0);
        bitmap<rgb16> a(k_dim, g_1), b(k_dim, g_2);
        a.fill(a.bounds(), color<rgb16>::teal);
        b.fill(b.bounds(), color<rgb16>::teal);
        CHECK(draw::image(a, spoint16(0, 0), o.img, fit) == gfx_result::success);
        const int w = box.width(), h = w * z.height / z.width;
        CHECK(draw::fast_image(b, {20, int16_t(30 + (box.height() - h + 1) / 2)}, o.img, part(w, z.width)) == gfx_result::success);
        CHECK(same(a, b));
        CHECK(draw::image(b, spoint16(0, 0), o.img, fit, resample_mode::bilinear) == gfx_result::success);
        CHECK(!same(a, b));
    }
    // it takes no strip
    const opened o(photo_jpg);
    bitmap<rgb16> a(k_dim, g_1);
    CHECK(draw::image(a, spoint16(0, 0), o.img, matrix::create_scale(part(1, 2), part(1, 2)) * matrix::create_rotate(90) * matrix::create_translate(120, 0)) == gfx_result::success);
    CHECK(o.heap.peak() < 9000);
}

TEST(image_alpha_blends) {
    const opened o(sprite_png);
    const bitmap<rgba32> src = whole<rgba32>(o);
    bitmap<rgb16> a(k_dim, g_1), b(k_dim, g_2);
    a.fill(a.bounds(), color<rgb16>::yellow);
    b.fill(b.bounds(), color<rgb16>::yellow);
    CHECK(draw::fast_image(a, {10, 20}, o.img) == gfx_result::success);
    CHECK(draw::copy(b, spoint16(10, 20), src) == gfx_result::success);
    CHECK(same(a, b));
    const matrix m = matrix::create_rotate(30, scalar_point(32, 32)) * matrix::create_scale(part(17, 10), part(17, 10));
    CHECK(draw::image(a, spoint16(60, 10), o.img, m) == gfx_result::success);
    CHECK(draw::copy(b, spoint16(60, 10), src, copy_mode::blend, m) == gfx_result::success);
    CHECK(same(a, b));
    // shrunk, a clear pixel's color doesn't bleed into the ones it's averaged with
    bitmap<rgba32> tiny(size16(16, 16), g_1);
    tiny.clear(tiny.bounds());
    CHECK(draw::fast_image(tiny, {0, 0}, o.img, part(25, 100)) == gfx_result::success);
    bool dark = false;
    for (int i = 0; i < 16 * 16; ++i) {
        const uint8_t* const p = g_1 + i * 4;
        if (p[3] > 8 && p[0] < 38 && p[2] < 18) dark = true;
    }
    CHECK(!dark);
}

TEST(image_shrinks_smoothly) {
    // a matrix that shrinks and fast_image() average the same pixels
    const opened o(photo_png);
    const fixed16_16 k = part(10, 32);
    bitmap<rgb24> a(size16(100, 75), g_1), b(size16(100, 75), g_2);
    CHECK(draw::fast_image(a, {0, 0}, o.img, k) == gfx_result::success);
    CHECK(draw::image(b, spoint16(0, 0), o.img, matrix::create_fit_to(ssize16(320, 240), srect16(0, 0, 99, 74))) == gfx_result::success);
    CHECK(same(a, b));
    // what the average is: pixel (50, 40) by hand
    double sum[3] = {0, 0, 0}, total = 0;
    for (int y = 0; y < 240; ++y) {
        for (int x = 0; x < 320; ++x) {
            const double x1 = x > 160 ? x : 160, x2 = x + 1 < 163.2 ? x + 1 : 163.2, y1 = y > 128 ? y : 128, y2 = y + 1 < 131.2 ? y + 1 : 131.2;
            if (x2 <= x1 || y2 <= y1) continue;
            const uint32_t c = test_photo::photo_rgb(x, y);
            for (int i = 0; i < 3; ++i) sum[i] += (x2 - x1) * (y2 - y1) * ((c >> (16 - i * 8)) & 255);
            total += (x2 - x1) * (y2 - y1);
        }
    }
    const uint8_t* const p = g_1 + (40 * 100 + 50) * 3;
    for (int i = 0; i < 3; ++i) CHECK(sum[i] / total - p[i] < 1.5 && p[i] - sum[i] / total < 1.5);
    // a jpg halved as it's decoded is close to one that's averaged
    const opened j(photo_jpg);
    bitmap<rgb24> c(size16(100, 75), g_2);
    CHECK(draw::fast_image(c, {0, 0}, j.img, k) == gfx_result::success);
    long off = 0;
    for (int i = 0; i < 100 * 75 * 3; ++i) off += math::abs(int(g_1[i]) - int(g_2[i]));
    CHECK(off < 3L * 100 * 75 * 3);
}

namespace {
// a write-only display: pixels only get there by its own copy, or one at a time
struct panel final {
    using type = panel;
    using pixel_type = rgb_pixel<16, endian::big>;
    using palette_type = palette_none<pixel_type>;
    bitmap<pixel_type> to;
    int copies, points;
    size16 dimensions() const { return to.dimensions(); }
    rect16 bounds() const { return to.bounds(); }
    gfx_result point(point16 at, pixel_type px) { return ++points, to.point(at, px); }
    template <typename Source>
    gfx_result copy_from(const rect16& r, const Source& src, point16 at) {
        ++copies;
        return draw::copy(to, spoint16(int16_t(at.x), int16_t(at.y)), src, r);
    }
};
}  // namespace
TEST(image_destinations) {
    const opened o(photo_jpg);
    const bitmap<rgb24> src = whole<rgb24>(o);
    // a display with its own copy
    bitmap<panel::pixel_type> plain(k_dim, g_2);
    panel p{bitmap<panel::pixel_type>(k_dim, g_1), 0, 0};
    CHECK(draw::fast_image(plain, {0, 0}, o.img) == gfx_result::success);
    CHECK(draw::fast_image(p, {0, 0}, o.img) == gfx_result::success);
    CHECK(same(p.to, plain));
    CHECK(p.points == 0 && p.copies > 0);
    CHECK(draw::fast_image(p, {0, 0}, o.img, 1, rotation::rotate270) == gfx_result::success);
    CHECK(draw::fast_image(plain, {0, 0}, o.img, 1, rotation::rotate270) == gfx_result::success);
    CHECK(same(p.to, plain));
    // indexed, gray, one bit, and a surface over the edge of its target
    using pal_t = ega_palette<rgb_pixel<24>>;
    static const pal_t pal;
    bitmap<pal_t::pixel_type, pal_t> e1(k_dim, g_1, &pal), e2(k_dim, g_2, &pal);
    CHECK(draw::fast_image(e1, {0, 0}, o.img) == gfx_result::success);
    CHECK(draw::copy(e2, spoint16(0, 0), src) == gfx_result::success);
    CHECK(memcmp(g_1, g_2, W * H / 2) == 0);
    bitmap<gsc_pixel<8>> l1(k_dim, g_1), l2(k_dim, g_2);
    CHECK(draw::fast_image(l1, {0, 0}, o.img) == gfx_result::success);
    CHECK(draw::copy(l2, spoint16(0, 0), src) == gfx_result::success);
    CHECK(most_apart(l1, l2) == 0);
    bitmap<gsc_pixel<1>> o1(k_dim, g_1), o2(k_dim, g_2);
    CHECK(draw::fast_image(o1, {0, 0}, o.img) == gfx_result::success);
    CHECK(draw::copy(o2, spoint16(0, 0), src) == gfx_result::success);
    CHECK(memcmp(g_1, g_2, W * H / 8) == 0);
    bitmap<rgb16> t1(size16(100, 80), g_1), t2(size16(100, 80), g_2);
    t1.clear(t1.bounds());
    t2.clear(t2.bounds());
    surface<bitmap<rgb16>> s1(t1, srect16(-40, -30, 139, 109)), s2(t2, srect16(-40, -30, 139, 109));
    CHECK(draw::fast_image(s1, {-5, -5}, o.img) == gfx_result::success);
    CHECK(draw::copy(s2, spoint16(-5, -5), src) == gfx_result::success);
    CHECK(same(t1, t2));
}

TEST(image_memory) {
    // what a draw takes, whatever the size of the picture
    const opened jpg(photo_jpg), png(photo_png), small(small_palette_png);
    bitmap<rgb16> b(k_dim, g_1);
    auto peak = [&](const opened& o, scalar scale) {
        const size_t before = o.heap.peak();
        CHECK(draw::fast_image(b, {0, 0}, o.img, scale) == gfx_result::success);
        CHECK_EQ(o.heap.live(), size_t(0));
        return before > o.heap.peak() ? before : o.heap.peak();
    };
    CHECK(peak(jpg, 1) < 9000);
    CHECK(peak(jpg, part(5, 10)) < 9000);
    CHECK(peak(jpg, part(4, 10)) < 9000 + 160 * 3 * 8 + 128 * 3 * 6 + 64);
    CHECK(peak(png, 1) < 32768 + 6000);
    // (a small picture's window is only as big as it needs)
    CHECK(peak(small, 1) < 1024 + 6000);
    // run out at every allocation there is: an error each time, and nothing kept
    for (int which = 0; which < 3; ++which) {
        const uint8_t* const data = which == 0 ? photo_jpg : which == 1 ? photo_png : small_interlaced_png;
        const size_t size = which == 0 ? sizeof(photo_jpg) : which == 1 ? sizeof(photo_png) : sizeof(small_interlaced_png);
        for (int kind = 0; kind < 3; ++kind) {
            int n = 0;
            for (; n < 10; ++n) {
                const_buffer_stream in(data, size);
                failing f(n);
                stats_allocator heap(f.alloc);
                auto_raster_image_decoder d(in, heap);
                CHECK(d.initialize() == gfx_result::success);
                const raster_image img(d, heap);
                const gfx_result r = kind == 0 ? draw::fast_image(b, {0, 0}, img) : kind == 1 ? draw::fast_image(b, {0, 0}, img, part(4, 10)) : draw::image(b, spoint16(0, 0), img, matrix::create_rotate(9));
                CHECK_EQ(heap.live(), size_t(0));
                if (r == gfx_result::success) break;
                CHECK(r == gfx_result::out_of_memory);
            }
            CHECK(n > 0 && n < 10);
        }
    }
    // a fixed buffer does as well as a heap (an arena only takes back its newest
    // block, so it's emptied between draws)
    arena_allocator arena(g_mem, sizeof(g_mem));
    const_buffer_stream in(photo_jpg, sizeof(photo_jpg));
    jpg_image_decoder d(in, arena);
    CHECK(d.initialize() == gfx_result::success);
    const raster_image img(d, arena);
    for (int i = 0; i < 20; ++i) {
        CHECK(draw::image(b, spoint16(0, 0), img, matrix::create_rotate(i * 9)) == gfx_result::success);
        arena.reset();
    }
}

namespace {
// a decoder that gives a picture a pixel at a time, as a jpg that isn't
// subsampled does at 1/8
struct speckled final : raster_image_decoder {
    gfx_result initialize() override { return gfx_result::success; }
    bool initialized() const override { return true; }
    void deinitialize() override {}
    size16 dimensions() const override { return size16(40, 30); }
    pixel_format format() const override { return pixel_format::rgb888; }
    uint16_t block_height(unsigned) const override { return 1; }
    gfx_result decode(unsigned, const rect16& w, raster_image_sink& sink) const override {
        for (int y = w.y1; y <= w.y2; ++y) {
            for (int x = w.x1; x <= w.x2; ++x) {
                const uint8_t px[3] = {uint8_t(x * 6), uint8_t(y * 8), 50};
                const gfx_result r = sink.block(image_block{rect16(uint16_t(x), uint16_t(y), uint16_t(x), uint16_t(y)), px, 3, pixel_format::rgb888});
                if (r != gfx_result::success) return r;
            }
        }
        return gfx_result::success;
    }
};
}  // namespace
TEST(image_in_single_pixels) {
    // they're gathered into rows before they're resized (a damaged file found this)
    const speckled d;
    const raster_image img(d);
    bitmap<rgb24> a(size16(20, 15), g_1);
    CHECK(draw::fast_image(a, {0, 0}, img, part(1, 2)) == gfx_result::success);
    long wrong = 0;
    for (int y = 0; y < 15; ++y) {
        for (int x = 0; x < 20; ++x) {
            const uint8_t* const p = g_1 + (y * 20 + x) * 3;
            if (p[0] != x * 12 + 3 || p[1] != y * 16 + 4 || p[2] != 50) ++wrong;
        }
    }
    CHECK_EQ(wrong, 0L);
    bitmap<rgb24> b(size16(80, 60), g_1), c(size16(80, 60), g_2);
    CHECK(draw::image(b, spoint16(0, 0), img, matrix::create_scale(2, 2), resample_mode::bicubic) == gfx_result::success);
    bitmap<rgb24> src(size16(40, 30), g_src);
    CHECK(draw::fast_image(src, {0, 0}, img) == gfx_result::success);
    CHECK(draw::copy(c, spoint16(0, 0), src, copy_mode::blend, matrix::create_scale(2, 2), resample_mode::bicubic) == gfx_result::success);
    CHECK(same(b, c));
}
TEST(image_smaller_than_an_eighth) {
    const opened files[] = {opened(small_444_jpg), opened(small_gray_jpg), opened(photo_jpg)};
    for (const opened& o : files) {
        const size16 z = o.img.dimensions(), t = image_size(o.img, part(1, 10));
        bitmap<rgb24> a(t, g_1), b(t, g_2);
        CHECK(draw::fast_image(a, {0, 0}, o.img, part(1, 10)) == gfx_result::success);
        // close to averaging the picture
        (void)whole<rgb24>(o);  // (into g_src)
        long off = 0;
        for (int y = 0; y < t.height; ++y) {
            for (int x = 0; x < t.width; ++x) {
                long sum[3] = {0, 0, 0};
                for (int j = 0; j < 100; ++j) {
                    const uint8_t* const p = g_src + ((y * 10 + j / 10) * z.height / (t.height * 10) * z.width + (x * 10 + j % 10) * z.width / (t.width * 10)) * 3;
                    for (int k = 0; k < 3; ++k) sum[k] += p[k];
                }
                for (int k = 0; k < 3; ++k) off += math::abs(int(sum[k] / 100) - int(g_1[(y * t.width + x) * 3 + k]));
            }
        }
        CHECK(off < 8L * t.width * t.height * 3);
        // through strips, and a piece at a time
        CHECK(draw::image(b, spoint16(0, 0), o.img, matrix::create_scale(part(1, 10), part(1, 10)) * matrix::create_rotate(3), resample_mode::bilinear) == gfx_result::success);
        for (int x = 0; x < t.width; ++x) CHECK(draw::fast_image(b, {0, 0}, o.img, part(1, 10), rotation::none, srect16(int16_t(x), 0, int16_t(x), int16_t(t.height - 1))) == gfx_result::success);
        CHECK(same(a, b));
    }
}

TEST(image_damaged_files) {
    // cut short, or with bytes changed: never a crash, and never memory kept
    // (more of this under ASan: see the handoff)
    uint32_t seed = 7;
    auto next = [&] { return (seed = seed * 1103515245u + 12345u) >> 16; };
    struct file {
        const uint8_t* data;
        size_t size;
    } files[] = {{small_444_jpg, sizeof(small_444_jpg)}, {small_gray_jpg, sizeof(small_gray_jpg)}, {small_palette_png, sizeof(small_palette_png)}, {small_interlaced_png, sizeof(small_interlaced_png)}, {sprite_png, sizeof(sprite_png)}};
    bitmap<rgb16> b(k_dim, g_1);
    int drawn = 0;
    for (const file& f : files) {
        for (int i = 0; i < 400; ++i) {
            memcpy(g_src, f.data, f.size);
            size_t size = f.size;
            if (i < 100) size = f.size * size_t(i) / 100;
            else for (int k = 0; k < 4; ++k) g_src[next() % f.size] = uint8_t(next());
            const_buffer_stream in(g_src, size);
            stats_allocator heap(default_allocator());
            auto_raster_image_decoder d(in, heap);
            if (d.initialize() == gfx_result::success && d.dimensions().width < 2000 && d.dimensions().height < 2000) {
                const raster_image img(d, heap);
                const gfx_result r = draw::image(b, spoint16(1, 1), img, matrix::create_scale(part(8, 10), part(8, 10)));
                if (i < 95 && f.data != small_palette_png) CHECK(r == gfx_result::io_error || r == gfx_result::invalid_format);
                if (r == gfx_result::success) ++drawn;
            }
            CHECK_EQ(heap.live(), size_t(0));
        }
    }
    CHECK(drawn > 0);
}

TEST(inflate_blocks_and_windows) {
    // stored, fixed and dynamic blocks, read in pieces of every size
    const uint8_t stored[] = {0x78, 0x01, 0x01, 0x05, 0x00, 0xFA, 0xFF, 'h', 'e', 'l', 'l', 'o', 0x06, 0x2C, 0x02, 0x15};
    const uint8_t fixed[] = {0x4B, 0x4C, 0x44, 0x05, 0x00};  // "a" and a match that overlaps itself: 14 of them, no zlib header
    struct piece {
        const uint8_t* at;
        size_t left;
        static size_t more(void* s, const uint8_t** out) {
            piece& p = *static_cast<piece*>(s);
            *out = p.at;
            const size_t n = p.left > 3 ? 3 : p.left;
            p.at += n;
            p.left -= n;
            return n;
        }
    };
    uint8_t out[64];
    for (size_t step = 1; step <= 5; ++step) {
        piece p{stored, sizeof(stored)};
        helpers::inflate_reader z;
        CHECK(z.begin(&piece::more, &p, default_allocator(), 5) == gfx_result::success);
        for (size_t i = 0; i < 5; i += step) CHECK(z.read(out + i, 5 - i < step ? 5 - i : step) == gfx_result::success);
        CHECK(memcmp(out, "hello", 5) == 0);
        CHECK(z.read(out, 1) == gfx_result::invalid_format);  // there's no more
        CHECK(z.finished());
        piece q{fixed, sizeof(fixed)};
        CHECK(z.begin(&piece::more, &q, default_allocator(), 0, false) == gfx_result::success);
        size_t n = 0;
        while (n < sizeof(out) && z.read(out + n, 1) == gfx_result::success) ++n;
        bool all = n > 2;
        for (size_t i = 0; i < n; ++i) all = all && out[i] == 'a';
        CHECK(all);
    }
    piece p{stored + 1, 9};
    helpers::inflate_reader z;
    CHECK(z.begin(&piece::more, &p, default_allocator()) == gfx_result::invalid_format);
}

TEST(image_output_images) {
    const opened jpg(photo_jpg), png(photo_png), sprite(sprite_png);
    draw_cache cache(g_mem, sizeof(g_mem));
    bitmap<rgb16> b(k_dim, g_1);
    b.fill(b.bounds(), color<rgb16>::white);
    (void)draw::fast_image(b, {4, 4}, jpg.img, part(4, 10));
    (void)draw::fast_image(b, {140, 4}, png.img, part(25, 100), rotation::rotate90);
    (void)draw::fast_image(b, {208, 4}, jpg.img, part(25, 100), rotation::mirror);
    (void)draw::fast_image(b, {208, 70}, sprite.img);
    (void)draw::fast_image(b, {276, 70}, sprite.img, part(5, 10));
    (void)draw::image(b, spoint16(0, 0), jpg.img, matrix::create_scale(part(4, 10), part(4, 10)) * matrix::create_rotate(-14) * matrix::create_translate(6, 146));
    (void)draw::image(b, spoint16(0, 0), png.img, matrix::create_scale(part(5, 10), part(5, 10)) * matrix::create_translate(150, 118), resample_mode::automatic, cache,
                      clip_to(ellipse_edges(srect16(160, 122, 300, 236)), fill_rule::non_zero));
    save("out/image.bmp", b);
    using pal_t = ega_palette<rgb_pixel<24>>;
    static const pal_t pal;
    bitmap<pal_t::pixel_type, pal_t> e(k_dim, g_1, &pal);
    CHECK(draw::image(e, spoint16(0, 0), dither(jpg.img), matrix::identity, resample_mode::automatic, cache) == gfx_result::success);
    save("out/image_ega_bayer.bmp", e);
    CHECK(draw::image(e, spoint16(0, 0), dither<dither_mode::floyd_steinberg>(jpg.img), matrix::identity, resample_mode::automatic, cache) == gfx_result::success);
    save("out/image_ega_fs.bmp", e);
}
