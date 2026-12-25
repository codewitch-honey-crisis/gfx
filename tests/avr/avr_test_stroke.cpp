// gfx3's strokes on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
// program of its own, like the matrix and geometry ones. Strokes a PROGMEM
// polyline with round joins, a dashed polygon, an ellipse ring, an arc with
// round caps, a geometry with curves and a transformed line, each with the
// stack buffer and a 64-byte cache, against hashes from a desktop build of
// this same file:
//   g++ -std=c++17 -I../../src -I<htcw_io>/src -I<htcw_bits> avr_test_stroke.cpp ../../src/source/gfx_core.cpp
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
static uint8_t cmds[200];
// at file scope: a function-local static with a constructor needs __cxa_guard_*, which avr-libc lacks
static static_draw_cache<64> tiny;
static const spoint16 zig[] GFX_PROGMEM = {{4, 40}, {14, 6}, {24, 40}, {34, 8}, {44, 40}, {58, 4}};
static const spoint16 box[] = {{6, 6}, {56, 6}, {56, 40}, {6, 40}};
static const int16_t dash[] = {7, 3, 1, 3};

static uint32_t hash(uint32_t* sum) {
    uint32_t h = 2166136261ul, s = 0;
    for (unsigned i = 0; i < 64u * 48u; ++i) {
        h = (h ^ ram1[i]) * 16777619ul;
        s += ram1[i];
    }
    *sum = s;
    return h;
}

static bool draw_case(int k, bitmap<gsc_pixel<8>>& b, draw_cache& c) {
    const gsc_pixel<8> ink(255);
    switch (k) {
        case 0: return draw::polyline(b, progmem_spath16(zig), ink, 4, line_cap::round, line_join::round, 4, c) == gfx_result::success;
        case 1: return draw::polygon(b, const_spath16(box), ink, stroke_style(3, line_cap::butt, line_join::miter).dashed(dash), c) == gfx_result::success;
        case 2: return draw::ellipse(b, srect16(4, 4, 59, 43), ink, 5, c) == gfx_result::success;
        case 3: return draw::arc(b, srect16(8, 2, 55, 45), ink, 200, 480, 6, line_cap::round, c) == gfx_result::success;
        case 4: {
            geometry g(cmds, sizeof(cmds));
            bool ok = g.move_to(4, 44) == gfx_result::success;
            ok &= g.cubic_to(4, 0, 60, 48, 60, 4) == gfx_result::success;
            ok &= g.quad_to(30, 20, 20, 4) == gfx_result::success;
            ok &= g.circle(32, 24, 8) == gfx_result::success;
            return ok && draw::path(b, g, ink, 3, line_cap::square, line_join::miter, 4, c) == gfx_result::success;
        }
        default:
            return draw::line(b, srect16(10, 24, 54, 24), ink, 3, line_cap::round, matrix::create_rotate(30, spoint16(32, 24)), c) == gfx_result::success;
    }
}

int main() {
#ifdef __AVR__
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;
#endif
    static const uint32_t want_h[6] = {0xEB029D5Aul, 0xD5DF6FC5ul, 0xEBC732D1ul, 0x20926805ul, 0xB0657F51ul, 0x9BCC3397ul};
    static const uint32_t want_s[6] = {175391ul, 73512ul, 187276ul, 173980ul, 132856ul, 35394ul};
    static const char* const names[6] = {"polyline", "dashed polygon", "ellipse", "arc", "geometry", "transformed line"};
    for (int k = 0; k < 6; ++k) {
        for (int pass_no = 0; pass_no < 2; ++pass_no) {
            bitmap<gsc_pixel<8>> b(size16(64, 48), ram1);
            b.fill(gsc_pixel<8>(0));
            const bool ok = draw_case(k, b, pass_no ? (draw_cache&)tiny : draw_cache_none);
            uint32_t sum;
            const uint32_t h = hash(&sum);
#ifdef __AVR__
            check(ok && h == want_h[k] && sum == want_s[k], names[k]);
#else
            static uint32_t first;
            check(ok && (pass_no == 0 || h == first), names[k]);  // the cache changes nothing
            first = h;
            if (pass_no == 0) printf("%s: hash 0x%08lXul sum %luul\n", names[k], (unsigned long)h, (unsigned long)sum);
            (void)want_h;
            (void)want_s;
#endif
        }
    }
    printf("%u passed, %u failed\n", pass, fail);
#ifdef __AVR__
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
#endif
    return 0;
}
