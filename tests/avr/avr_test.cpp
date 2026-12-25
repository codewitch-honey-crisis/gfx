// gfx3 on an 8-bit AVR (ATmega1284: 128 KB flash, 16 KB RAM), run in simavr
// by run.sh.
// Checks the two AVR limits: 32-bit bit positions and indexes (16-bit size_t),
// and flash past 64 KB (far addresses).
#include <avr/io.h>
#include <stdio.h>
#include <gfx.hpp>
using namespace gfx;
using P = rgb_pixel<16>;

static int uart_putc(char c, FILE*) { while (!(UCSR0A & (1 << UDRE0))) {} UDR0 = c; return 0; }
static FILE out;

// a 67,200-byte rgb565 image (200x168) built at compile time: it crosses the
// 64 KB line (it starts just past the vectors), and its last pixel is at bit
// 537,584. Kept no bigger than that: the test fills most of the 1284's flash.
constexpr uint16_t W = 200, H = 168;
constexpr uint16_t f(uint32_t x, uint32_t y) { return uint16_t(x * 7u + y * 13u + (x * y >> 3)); }
// the image: 67,200 bytes, too big for one C array on AVR (size_t is 16
// bits), so make_image.py writes it out and img.S links it in
extern "C" const uint8_t img[] PROGMEM;
constexpr uint32_t img_size = 67200;
static const spoint16 tri[] PROGMEM = {{2, 2}, {60, 10}, {20, 40}};

static unsigned pass = 0, fail = 0;
static void check(bool ok, const char* what) {
    if (ok) ++pass;
    else { ++fail; printf("FAIL %s\n", what); }
}

static uint8_t ram1[bitmap<gsc_pixel<1>>::sizeof_buffer(size16(256, 256))];  // 8 KB, 65,536 bits
static uint8_t row[W * 2];
// at file scope: a function-local static with a constructor needs __cxa_guard_*, which avr-libc lacks
static static_draw_cache<64> tiny;

int main() {
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;
    const uint32_t addr = GFX_PROGMEM_ADDRESS(img).value;
    printf("image at 0x%05lx..0x%05lx, index_t %u bytes\n", (unsigned long)addr, (unsigned long)(addr + img_size - 1), (unsigned)sizeof(index_t));
    check(addr + img_size > 0x10000ul, "image crosses 64 KB");

    // far flash, big bit positions
    const progmem_bitmap<P> big(size16(W, H), GFX_PROGMEM_ADDRESS(img));
    bool ok = true;
    for (uint16_t y = 0; y < H; y += 3)
        for (uint16_t x = (y % 7); x < W; x += 11) ok &= big.point(point16(x, y)).value == f(x, y);
    check(ok, "sampled pixels");
    check(big.point(point16(W - 1, H - 1)).value == f(W - 1, H - 1), "last pixel");
    check(big[index_t(W) * H - 1].value == f(W - 1, H - 1), "last pixel by index");
    // draw::copy of the last row (memcpy_PF rows), and a converted copy
    bitmap<P> r(size16(W, 1), row);
    check(draw::copy(r, spoint16(0, 0), big, rect16(0, H - 1, W - 1, H - 1)) == gfx_result::success, "copy row");
    ok = true;
    for (uint16_t x = 0; x < W; ++x) ok &= r.point(point16(x, 0)).value == f(x, H - 1);
    check(ok, "copied row");
    static uint8_t row888[W * 3];
    bitmap<rgb_pixel<24>> r24(size16(W, 1), row888);
    check(draw::copy(r24, spoint16(0, 0), big, rect16(0, H - 2, W - 1, H - 2)) == gfx_result::success, "convert row");
    ok = true;
    for (uint16_t x = 0; x < W; ++x) ok &= r24.point(point16(x, 0)) == convert<rgb_pixel<24>>(P::from_value(f(x, H - 2)));
    check(ok, "converted row");
    // iterating every pixel: an index past 65,535
    uint32_t n = 0;
    uint16_t xor_ = 0;
    for (P px : big.pixels()) {
        xor_ ^= px.value;
        ++n;
    }
    uint16_t want = 0;
    for (uint32_t y = 0; y < H; ++y)
        for (uint32_t x = 0; x < W; ++x) want ^= f(x, y);
    check(n == uint32_t(W) * H && xor_ == want, "iterate all 40,000 pixels");

    // a stream over the far image
    progmem_stream s(GFX_PROGMEM_ADDRESS(img), img_size);
    check(s.seek(-2, seek_origin::end) == img_size - 2, "stream seek");
    uint8_t b2[2] = {};
    check(s.read(b2, 2) == 2 && uint16_t(b2[0] | (b2[1] << 8)) == f(W - 1, H - 1), "stream read at the end");

    // gfx's own tables and a path, through far addresses
    check(math::sin_deg(30) == 16383 && math::cos_deg(180) == -32767, "sin table");
    ega_palette<rgb_pixel<24>> ega;
    rgb_pixel<24> c;
    check(ega.map(indexed_pixel<4>(6), &c) == gfx_result::success && c == rgb_pixel<24>(0xAA, 0x55, 0x00), "ega table");
    const progmem_spath16 path(3, GFX_PROGMEM_ADDRESS(tri));
    check(path[1] == spoint16(60, 10) && path.bounds() == srect16(2, 2, 60, 40), "path");

    // RAM: a 1-bit 256x256 bitmap, 65,536 bits
    bitmap<gsc_pixel<1>> m(size16(256, 256), ram1);
    m.clear(m.bounds());
    check(m.fill(rect16(200, 250, 255, 255), gsc_pixel<1>(1)) == gfx_result::success, "1bpp fill");
    check(m.point(point16(255, 255)).value == 1 && m.point(point16(199, 255)).value == 0, "1bpp past bit 65,535");
    m.point(point16(10, 255), gsc_pixel<1>(1));
    check(ram1[sizeof(ram1) - 32 + 1] == 0x20, "1bpp byte placement");
    uint32_t on = 0;
    for (gsc_pixel<1> px : m.pixels()) on += px.value;
    check(on == 56u * 6u + 1u, "1bpp count over 65,536 pixels");
    check(draw::fast_filled_rectangle(m, srect16(0, 254, 255, 255), gsc_pixel<1>(0)) == gfx_result::success && m.point(point16(255, 255)).value == 0, "fast draw at the end");

    // the anti-aliased rasterizer (16-bit int and size_t here): a PROGMEM
    // triangle and an even-odd star, the same pixels as the desktop
    // (hash from the desktop build), with the stack buffer and a tiny cache
    {
        static const spoint16 star[] = {{32, 1}, {45, 46}, {8, 17}, {60, 17}, {19, 46}};
        for (int pass_no = 0; pass_no < 2; ++pass_no) {
            bitmap<gsc_pixel<8>> g(size16(64, 48), ram1);
            g.fill(gsc_pixel<8>(0));
            draw_cache& c = pass_no ? (draw_cache&)tiny : draw_cache_none;
            bool ok = draw::filled_polygon(g, path, gsc_pixel<8>(255), fill_rule::non_zero, c) == gfx_result::success;
            ok &= draw::filled_polygon(g, const_spath16(star), gsc_pixel<8>(128), fill_rule::even_odd, c) == gfx_result::success;
            uint32_t h = 2166136261ul, sum = 0;
            for (unsigned i = 0; i < 64u * 48u; ++i) {
                h = (h ^ ram1[i]) * 16777619ul;
                sum += ram1[i];
            }
            check(ok && h == 0xAB0E7294ul && sum == 258379ul, pass_no ? "aa polygons, 64-byte cache" : "aa polygons, stack");
        }
        // the shape generators: the sine table read from far flash, 32-bit
        // vertex math with a 16-bit int
        for (int pass_no = 0; pass_no < 2; ++pass_no) {
            bitmap<gsc_pixel<8>> g(size16(64, 48), ram1);
            g.fill(gsc_pixel<8>(0));
            draw_cache& c = pass_no ? (draw_cache&)tiny : draw_cache_none;
            bool ok = draw::filled_ellipse(g, srect16(2, 2, 61, 45), gsc_pixel<8>(255), c) == gfx_result::success;
            ok &= draw::filled_arc(g, srect16(5, 3, 58, 44), gsc_pixel<8>(128), 30, 250, c) == gfx_result::success;
            ok &= draw::filled_rounded_rectangle(g, srect16(10, 8, 53, 40), gsc_pixel<8>(64), ssize16(9, 6), c) == gfx_result::success;
            uint32_t h = 2166136261ul, sum = 0;
            for (unsigned i = 0; i < 64u * 48u; ++i) {
                h = (h ^ ram1[i]) * 16777619ul;
                sum += ram1[i];
            }
            check(ok && h == 0x79998AFBul && sum == 233416ul, pass_no ? "aa shapes, 64-byte cache" : "aa shapes, stack");
        }
    }

    printf("%u passed, %u failed\n", pass, fail);
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
}
