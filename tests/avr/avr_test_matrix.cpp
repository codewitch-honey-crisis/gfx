// gfx3's matrices on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
// program of its own, since avr_test.cpp (with its far-flash image) leaves no
// room for the transformed rasterizer instantiations.
// Checks the 16.16 transform math with a 16-bit int, against hashes from the
// desktop build. Also the shape clips and fractional arcs, which avr_test.cpp
// has no room for.
#include <avr/io.h>
#include <stdio.h>
#include <gfx.hpp>
using namespace gfx;

static int uart_putc(char c, FILE*) {
    while (!(UCSR0A & (1 << UDRE0))) {}
    UDR0 = c;
    return 0;
}
static FILE out;

static unsigned pass = 0, fail = 0;
static void check(bool ok, const char* what) {
    if (ok) {
        ++pass;
    } else {
        ++fail;
        printf("FAIL %s\n", what);
    }
}

static uint8_t ram1[64 * 48];
// at file scope: a function-local static with a constructor needs __cxa_guard_*, which avr-libc lacks
static static_draw_cache<64> tiny;
static const spoint16 tri3[3] PROGMEM = {spoint16(4, 4), spoint16(60, 12), spoint16(20, 44)};

int main() {
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;

    // the matrix math itself
    spoint16 p;
    matrix::create_rotate(90).map_point(spoint16(10, 0), &p);
    check(p.x == 0 && p.y == 10, "rotate 90");
    matrix::create_rotate(90, spoint16(50, 50)).map_point(spoint16(60, 50), &p);
    check(p.x == 50 && p.y == 60, "rotate about a point");
    const matrix m = matrix::create_rotate(37).scale(fixed16_16(3), fixed16_16(2)).translate(int16_t(-20), int16_t(9));
    matrix inv;
    check(matrix::invert(m, &inv), "invert");
    bool round_trip = true;
    for (int k = 0; k < 8; ++k) {
        const spoint16 q(int16_t(k * 37 - 100), int16_t(k * 11 - 40));
        (m * inv).map_point(q, &p);
        round_trip &= p.x >= q.x - 1 && p.x <= q.x + 1 && p.y >= q.y - 1 && p.y <= q.y + 1;
    }
    check(round_trip, "invert round trip");
    matrix::create_fit_preserve(ssize16(10, 10), srect16(20, 30, 119, 79)).map_point(spoint16(0, 0), &p);
    check(p.x == 45 && p.y == 30, "fit preserve");
    check(spoint16::zero.x == 0 && ssize16::max_.width == 32767, "positioning constants");

    // transformed draws: a rotation about a point with a fractional scale,
    // and a skewed polygon (PROGMEM) through a clip shape that stays put
    for (int pass_no = 0; pass_no < 2; ++pass_no) {
        bitmap<gsc_pixel<8>> g(size16(64, 48), ram1);
        g.fill(gsc_pixel<8>(0));
        draw_cache& c = pass_no ? (draw_cache&)tiny : draw_cache_none;
        const matrix r = matrix::create_rotate(30, spoint16(32, 24)).scale(fixed16_16::from_raw(0x14000), fixed16_16::from_raw(0xC000));
        bool ok = draw::filled_rounded_rectangle(g, srect16(12, 10, 51, 37), gsc_pixel<8>(255), int16_t(6), r, c) == gfx_result::success;
        ok &= draw::filled_polygon(g, progmem_spath16(3, GFX_PROGMEM_ADDRESS(tri3)), gsc_pixel<8>(90), fill_rule::non_zero, matrix::create_skew_x(20), c,
                                   clip_to(ellipse_edges(srect16(2, 2, 61, 45)))) == gfx_result::success;
        uint32_t h = 2166136261ul, sum = 0;
        for (unsigned i = 0; i < 64u * 48u; ++i) {
            h = (h ^ ram1[i]) * 16777619ul;
            sum += ram1[i];
        }
        check(ok && h == 0xAFAC5EB3ul && sum == 172340ul, pass_no ? "matrices, 64-byte cache" : "matrices, stack");
        // matrix::identity draws untransformed
        g.fill(gsc_pixel<8>(0));
        (void)draw::filled_rounded_rectangle(g, srect16(12, 10, 51, 37), gsc_pixel<8>(255), int16_t(6), matrix::identity, c);
        uint32_t h1 = 2166136261ul;
        for (unsigned i = 0; i < 64u * 48u; ++i) h1 = (h1 ^ ram1[i]) * 16777619ul;
        g.fill(gsc_pixel<8>(0));
        (void)draw::filled_rounded_rectangle(g, srect16(12, 10, 51, 37), gsc_pixel<8>(255), int16_t(6), c);
        uint32_t h2 = 2166136261ul;
        for (unsigned i = 0; i < 64u * 48u; ++i) h2 = (h2 ^ ram1[i]) * 16777619ul;
        check(h1 == h2, pass_no ? "identity, 64-byte cache" : "identity, stack");
    }

    // shape clips: two shapes' cells sharing the memory, the clip cursor
    for (int pass_no = 0; pass_no < 2; ++pass_no) {
        static const spoint16 star[10] = {spoint16(32, 1),  spoint16(38, 17), spoint16(62, 18), spoint16(42, 28), spoint16(52, 47),
                                          spoint16(32, 35), spoint16(12, 47), spoint16(22, 28), spoint16(2, 18),  spoint16(26, 17)};
        bitmap<gsc_pixel<8>> g(size16(64, 48), ram1);
        g.fill(gsc_pixel<8>(0));
        draw_cache& c = pass_no ? (draw_cache&)tiny : draw_cache_none;
        bool ok = draw::filled_polygon(g, const_spath16(10, star), gsc_pixel<8>(255), fill_rule::non_zero, c,
                                       clip_to(ellipse_edges(srect16(6, 3, 57, 44)))) == gfx_result::success;
        ok &= draw::filled_ellipse(g, srect16(0, 0, 63, 47), gsc_pixel<8>(100), c, clip_to(const_spath16(10, star), fill_rule::even_odd)) ==
              gfx_result::success;
        uint32_t h = 2166136261ul, sum = 0;
        for (unsigned i = 0; i < 64u * 48u; ++i) {
            h = (h ^ ram1[i]) * 16777619ul;
            sum += ram1[i];
        }
        check(ok && h == 0x39B6C3E1ul && sum == 92180ul, pass_no ? "shape clips, 64-byte cache" : "shape clips, stack");
    }
    // arcs at fractional angles (32-bit angle math with a 16-bit int), in
    // fixed point: 30.25 to 250.6 degrees, and -20.5 to 95.125
    for (int pass_no = 0; pass_no < 2; ++pass_no) {
        bitmap<gsc_pixel<8>> g(size16(64, 48), ram1);
        g.fill(gsc_pixel<8>(0));
        draw_cache& c = pass_no ? (draw_cache&)tiny : draw_cache_none;
        bool ok = draw::filled_arc(g, srect16(5, 3, 58, 44), gsc_pixel<8>(200), fixed16_16::from_raw(1982464), fixed16_16::from_raw(16423322), c) ==
                  gfx_result::success;
        ok &= draw::filled_arc(g, srect16(0, 0, 63, 47), gsc_pixel<8>(90), fixed24_8::from_raw(-5248), fixed24_8::from_raw(24352), c) == gfx_result::success;
        uint32_t h = 2166136261ul, sum = 0;
        for (unsigned i = 0; i < 64u * 48u; ++i) {
            h = (h ^ ram1[i]) * 16777619ul;
            sum += ram1[i];
        }
        check(ok && h == 0xF28A65D1ul && sum == 222326ul, pass_no ? "fractional arcs, 64-byte cache" : "fractional arcs, stack");
    }

    printf("%u passed, %u failed\n", pass, fail);
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
}
