// gfx3's paints on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
// program of its own, like the matrix, geometry and stroke ones. Draws a
// linear gradient with its stops in PROGMEM, a plain radial, a focal radial,
// a conic, a rotated bilinear texture read from a PROGMEM bitmap, a bicubic
// stretch and a gradient polygon into rgb565, each with the stack buffer and a
// 64-byte cache, against hashes from a desktop build of this same file:
//   g++ -std=c++17 -DGFX_PAINT_SMALL -DIO_NO_FS -I../../src -I<htcw_io>/src -I<htcw_bits> avr_test_paint.cpp ../../src/source/gfx_core.cpp
// (GFX_PAINT_SMALL, the AVR default, filters textures through rgba: without it
// the rgb565 texture is filtered in its own channels and hashes differently).
// (on the desktop it prints the hashes instead of checking them).
#ifdef __AVR__
#include <avr/io.h>
#endif
#include <stdio.h>
#include <gfx.hpp>
using namespace gfx;
using rgb16 = rgb_pixel<16>;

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

static uint8_t ram1[64 * 48 * 2];
static uint8_t gray_tex[8 * 6];
// at file scope: a function-local static with a constructor needs __cxa_guard_*, which avr-libc lacks
static static_draw_cache<64> tiny;
static const gradient_stop<rgb16> pstops[] GFX_PROGMEM = {{0, rgb16(31, 0, 0)}, {0.5f, rgb16(0, 63, 0)}, {1, rgb16(0, 0, 31)}};
static const gradient_stop<rgb16> stops2[] = {{0, rgb16(31, 63, 31)}, {0.25f, rgb16(31, 20, 0)}, {1, rgb16(0, 0, 8)}};
static const uint16_t ptex[16] GFX_PROGMEM = {0xF800, 0x07E0, 0x001F, 0xFFFF, 0x0000, 0xF81F, 0xFFE0, 0x07FF,
                                              0x8410, 0x4208, 0xC618, 0x2104, 0xA145, 0x3333, 0x7777, 0xBBBB};
static const spoint16 zig[] = {{4, 40}, {14, 6}, {24, 40}, {34, 8}, {44, 40}, {58, 4}};

static uint32_t hash(uint32_t* sum) {
    uint32_t h = 2166136261ul, s = 0;
    for (unsigned i = 0; i < 64u * 48u * 2u; ++i) {
        h = (h ^ ram1[i]) * 16777619ul;
        s += ram1[i];
    }
    *sum = s;
    return h;
}

static bool draw_case(int k, bitmap<rgb16>& b, draw_cache& c) {
    switch (k) {
        case 0: {
#ifdef GFX_HAS_PROGMEM
            const progmem_linear_gradient<rgb16> g({2, 2}, {60, 40}, GFX_PROGMEM_ADDRESS(pstops), 3, spread_method::reflect);
#else
            const progmem_linear_gradient<rgb16> g({2, 2}, {60, 40}, pstops, 3, spread_method::reflect);
#endif
            return draw::filled_ellipse(b, srect16(2, 2, 61, 45), g, c) == gfx_result::success;
        }
        case 1:
            return draw::filled_rounded_rectangle(b, srect16(0, 0, 63, 47), radial_gradient(spoint16(30, 22), 20, stops2, spread_method::repeat), 6, c) ==
                   gfx_result::success;
        case 2:
            return draw::filled_ellipse(b, srect16(2, 2, 61, 45), radial_gradient({32, 24}, 22, {20, 18}, 2, stops2, 3), c) == gfx_result::success;
        case 3:
            return draw::filled_ellipse(b, srect16(2, 2, 61, 45), conic_gradient(spoint16(32, 24), 45, stops2), c) == gfx_result::success;
        case 4: {
#ifdef GFX_HAS_PROGMEM
            const progmem_bitmap<rgb16> t(size16(4, 4), GFX_PROGMEM_ADDRESS(ptex));
#else
            const progmem_bitmap<rgb16> t(size16(4, 4), (const uint8_t*)ptex);
#endif
            const matrix place = matrix::create_scale(fixed16_16(5), fixed16_16(5)).rotate(20);
            return draw::filled_ellipse(b, srect16(2, 2, 61, 45), texture(t, place, spread_method::reflect, resample_mode::bilinear), c) ==
                   gfx_result::success;
        }
        case 5: {
            const bitmap<gsc_pixel<8>> t(size16(8, 6), gray_tex);
            return draw::copy(b, spoint16(0, 0), t, copy_mode::blend, matrix::create_fit_to(ssize16(8, 6), srect16(3, 2, 60, 44)), resample_mode::bicubic, c) ==
                   gfx_result::success;
        }
        default:
            // a gradient on a polygon fill (strokes are the stroke program's;
            // with them this one doesn't fit in 128 KB)
            return draw::filled_polygon(b, const_spath16(zig), linear_gradient(spoint16(0, 0), spoint16(64, 0), stops2), fill_rule::even_odd, c) ==
                   gfx_result::success;
    }
}

int main() {
#ifdef __AVR__
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;
#endif
    for (unsigned i = 0; i < sizeof(gray_tex); ++i) gray_tex[i] = uint8_t(i * 37u + (i >> 3) * 11u);
    static const uint32_t want_h[7] = {0xEE712AD2ul, 0x8E9F1D41ul, 0x2D47E837ul, 0xA19B3B94ul, 0xE0BC3261ul, 0xF039712Aul, 0xDCC9FB7Aul};
    static const uint32_t want_s[7] = {337437ul, 814260ul, 344368ul, 544831ul, 537864ul, 623397ul, 176353ul};
    static const char* const names[7] = {"linear progmem stops", "radial", "focal radial", "conic", "progmem texture", "bicubic stretch", "gradient polygon"};
    for (int k = 0; k < 7; ++k) {
        for (int pass_no = 0; pass_no < 2; ++pass_no) {
            bitmap<rgb16> b(size16(64, 48), ram1);
            b.fill(b.bounds(), rgb16(0, 0, 0));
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
