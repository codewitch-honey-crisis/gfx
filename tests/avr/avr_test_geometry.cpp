// gfx3's geometry on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
// program of its own, like the matrix one. Records curves, arcs (the
// fixed-point SVG arc math with a 16-bit int) and shapes, and draws them,
// against hashes from a desktop build of this same file:
//   g++ -std=c++17 -I../../src -I<htcw_io>/src -I<htcw_bits> avr_test_geometry.cpp ../../src/source/gfx_core.cpp
// (on the desktop it prints the hashes instead of checking them).
#ifdef __AVR__
#include <avr/io.h>
#endif
#include <stdio.h>
#include <gfx.hpp>
using namespace gfx;

#ifdef __AVR__
static int uart_putc(char c, FILE*) {
    while (!(UCSR0A & (1 << UDRE0))) {}
    UDR0 = c;
    return 0;
}
static FILE out;
#endif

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
static uint8_t cmds[400];
// at file scope: a function-local static with a constructor needs __cxa_guard_*, which avr-libc lacks
static static_draw_cache<64> tiny;

static uint32_t hash(uint32_t* sum) {
    uint32_t h = 2166136261ul, s = 0;
    for (unsigned i = 0; i < 64u * 48u; ++i) {
        h = (h ^ ram1[i]) * 16777619ul;
        s += ram1[i];
    }
    *sum = s;
    return h;
}

template <typename G>
static bool record(G& g) {
    bool ok = g.move_to(4, 40) == gfx_result::success;
    ok &= g.cubic_to(4, 0, 40, -10, 60, 30) == gfx_result::success;
    ok &= g.smooth_quad_to(-10, 10, false) == gfx_result::success;
    ok &= g.arc_to(20, 12, 25, true, false, 10, 44) == gfx_result::success;
    ok &= g.close() == gfx_result::success;
    ok &= g.circle(32, 24, 9) == gfx_result::success;
    ok &= g.rectangle(40, 4, 20, 14, 5, 4) == gfx_result::success;
    return ok;
}

int main() {
#ifdef __AVR__
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;
#endif
    static const uint32_t want_h[2] = {0x57C966F1ul, 0xAF808383ul};
    static const uint32_t want_s[2] = {211092ul, 211114ul};
    for (int kind = 0; kind < 2; ++kind) {
        for (int pass_no = 0; pass_no < 2; ++pass_no) {
            bitmap<gsc_pixel<8>> b(size16(64, 48), ram1);
            b.fill(gsc_pixel<8>(0));
            draw_cache& c = pass_no ? (draw_cache&)tiny : draw_cache_none;
            bool ok;
            if (kind == 0) {
                geometry g(cmds, sizeof(cmds));
                ok = record(g);
                ok &= draw::rasterize(b, g, gsc_pixel<8>(200), fill_rule::even_odd, c) == gfx_result::success;
            } else {
                geometry16 g(cmds, sizeof(cmds));
                ok = record(g);
                ok &= draw::rasterize(b, g, gsc_pixel<8>(200), fill_rule::even_odd, c) == gfx_result::success;
            }
            uint32_t sum;
            const uint32_t h = hash(&sum);
#ifdef __AVR__
            check(ok && h == want_h[kind] && sum == want_s[kind], kind ? (pass_no ? "geometry16, 64-byte cache" : "geometry16, stack")
                                                                         : (pass_no ? "geometry, 64-byte cache" : "geometry, stack"));
#else
            check(ok, "recorded");
            printf("kind %d cache %d: hash 0x%08lXul sum %luul\n", kind, pass_no, (unsigned long)h, (unsigned long)sum);
            (void)want_h;
            (void)want_s;
#endif
        }
    }
    // a geometry as a clip shape, through a transform
    {
        bitmap<gsc_pixel<8>> b(size16(64, 48), ram1);
        b.fill(gsc_pixel<8>(0));
        geometry g(cmds, sizeof(cmds));
        bool ok = g.move_to(0, 0) == gfx_result::success;
        ok &= g.arc_to(30, 30, 0, false, true, 60, 0) == gfx_result::success;
        ok &= g.close() == gfx_result::success;
        ok &= draw::filled_ellipse(b, srect16(0, 0, 63, 47), gsc_pixel<8>(255), tiny,
                                   clip_to(transform(g, matrix::create_translate(int16_t(2), int16_t(40))))) == gfx_result::success;
        uint32_t sum;
        const uint32_t h = hash(&sum);
#ifdef __AVR__
        check(ok && h == 0xBA27E6A4ul && sum == 349671ul, "geometry clip");
#else
        check(ok, "clip");
        printf("clip: hash 0x%08lXul sum %luul\n", (unsigned long)h, (unsigned long)sum);
#endif
    }
    printf("%u passed, %u failed\n", pass, fail);
#ifdef __AVR__
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
#endif
    return 0;
}
