// gfx3's icons on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
// program of its own. draw::fast_icon from packed 1- and 4-bit alpha maps in
// RAM and in flash (all eight rotations, invert, translucent colors, 565),
// and draw::icon through a matrix with a gradient and a clip shape, against
// hashes from a desktop build of this same file:
//   g++ -std=c++17 -I../../src -I<htcw_io>/src -I<htcw_bits> avr_test_icon.cpp ../../src/source/gfx_core.cpp
// (on the desktop it prints the hashes instead of checking them).
#ifdef __AVR__
#include <avr/io.h>
#endif
#include <stdio.h>
#include <gfx.hpp>
using namespace gfx;
#ifndef PROGMEM
#define PROGMEM  // the desktop hash run
#endif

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

// a 13 by 9 icon, packed rows end to end (as bitmap<alpha_pixel<N>> stores it)
#define ICON4_BYTES                                                                                                                      \
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x13, 0x0F, 0x23, 0xF0, 0xFF, 0x00, 0xF0, 0x00, 0xF0, 0x0F, 0xF6, 0x00, 0xFF,              \
     0xF0, 0x3F, 0xFC, 0xF6, 0xF0, 0x0F, 0xF0, 0x10, 0x00, 0x10, 0x0F, 0x00, 0x0F, 0x0C, 0xF0, 0xF0, 0xF0, 0x00, 0x9F, 0xFF,              \
     0xF0, 0xF0, 0xFF, 0x00, 0xCF, 0x7F, 0x00, 0xF0, 0x0F, 0xF0, 0x6F, 0x0F, 0xF0, 0xF0, 0xF3, 0x04, 0x00, 0xFD, 0x00}
#define ICON1_BYTES {0xFF, 0xFE, 0x28, 0xB0, 0x0F, 0xEE, 0x6D, 0x58, 0x48, 0xEA, 0x33, 0x9C, 0x25, 0x90, 0xE0}
static const uint8_t icon4_ram[59] = ICON4_BYTES;
static const uint8_t icon1_ram[15] = ICON1_BYTES;
static const uint8_t icon4_pgm[59] PROGMEM = ICON4_BYTES;

static uint8_t ram1[64 * 48 * 2];
// at file scope: a function-local static with a constructor needs __cxa_guard_*, which avr-libc lacks
static static_draw_cache<256> cache;

static uint32_t hash(unsigned len, uint32_t* sum) {
    uint32_t h = 2166136261ul, s = 0;
    for (unsigned i = 0; i < len; ++i) {
        h = (h ^ ram1[i]) * 16777619ul;
        s += ram1[i];
    }
    *sum = s;
    return h;
}
// the eight rotations tiled, inverted every other time, a translucent color
// every third
template <typename D, typename S, typename P>
static bool sheet(D& b, const S& icon, P color, P faint) {
    bool ok = true;
    for (int r = 0; r < 8; ++r) {
        const spoint16 loc(int16_t(1 + (r & 3) * 16), int16_t(2 + (r >> 2) * 18));
        ok &= draw::fast_icon(b, loc, icon, (r % 3) == 2 ? faint : color, rotation(r), (r & 1) != 0) == gfx_result::success;
    }
    // clipped, and hanging off the edges
    ok &= draw::fast_icon(b, spoint16(55, 40), icon, color, rotation::rotate90, false, srect16(0, 0, 60, 45)) == gfx_result::success;
    ok &= draw::fast_icon(b, spoint16(-5, -4), icon, color, rotation::mirror_rotate270) == gfx_result::success;
    return ok;
}
static void report(bool ok, uint32_t h, uint32_t sum, uint32_t want_h, uint32_t want_s, const char* what) {
#ifdef __AVR__
    check(ok && h == want_h && sum == want_s, what);
#else
    check(ok, what);
    printf("%s: hash 0x%08lXul sum %luul\n", what, (unsigned long)h, (unsigned long)sum);
    (void)want_h;
    (void)want_s;
#endif
}

int main() {
#ifdef __AVR__
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;
#endif
    const const_bitmap<alpha_pixel<4>> i4(size16(13, 9), icon4_ram);
    const const_bitmap<alpha_pixel<1>> i1(size16(13, 9), icon1_ram);
    const progmem_bitmap<alpha_pixel<4>> p4(size16(13, 9), GFX_PROGMEM_ADDRESS(icon4_pgm));
    using g8 = gsc_pixel<8>;
    uint32_t sum, h4 = 0, s4 = 0;
    // 4-bit, RAM: packed rows straight to the blenders
    {
        bitmap<g8> b(size16(64, 48), ram1);
        b.fill(g8(30));
        const bool ok = sheet(b, i4, g8(220), g8(150));
        h4 = hash(64u * 48u, &s4);
        report(ok, h4, s4, 0xA1B17416ul, 178081ul, "fast_icon 4-bit");
    }
    // 4-bit from flash: the same pixels
    {
        bitmap<g8> b(size16(64, 48), ram1);
        b.fill(g8(30));
        const bool ok = sheet(b, p4, g8(220), g8(150));
        const uint32_t h = hash(64u * 48u, &sum);
        check(ok && h == h4 && sum == s4, "fast_icon 4-bit from flash");
    }
    // 1-bit
    {
        bitmap<g8> b(size16(64, 48), ram1);
        b.fill(g8(30));
        const bool ok = sheet(b, i1, g8(220), g8(150));
        const uint32_t h = hash(64u * 48u, &sum);
        report(ok, h, sum, 0xC31E14A7ul, 178210ul, "fast_icon 1-bit");
    }
    // 565, translucent
    {
        bitmap<rgb_pixel<16>> b(size16(64, 48), ram1);
        b.fill(rgb_pixel<16>(5, 20, 25));
        const bool ok = sheet(b, i4, rgba_pixel<32>(250, 200, 10, 255), rgba_pixel<32>(250, 40, 200, 140));
        const uint32_t h = hash(64u * 48u * 2u, &sum);
        report(ok, h, sum, 0x120041D7ul, 663714ul, "fast_icon 565");
    }
    // draw::icon: scaled, turned 30 degrees, bilinear, in a gradient
    {
        bitmap<g8> b(size16(64, 48), ram1);
        b.fill(g8(0));
        const gradient_stop<g8> st[] = {{0, g8(60)}, {1, g8(255)}};
        const linear_gradient lg(spoint16(0, 0), spoint16(13, 9), st);
        const matrix m = matrix::create_scale(fixed16_16(3), fixed16_16(3)) * matrix::create_rotate(30) * matrix::create_translate(int16_t(26), int16_t(2));
        const bool ok = draw::icon(b, spoint16(0, 0), i4, lg, m, resample_mode::bilinear, false, cache) == gfx_result::success;
        const uint32_t h = hash(64u * 48u, &sum);
        report(ok, h, sum, 0x7558EB44ul, 83199ul, "icon transformed");
    }
    // draw::icon through a clip shape, inverted, from flash
    {
        bitmap<g8> b(size16(64, 48), ram1);
        b.fill(g8(0));
        const matrix m = matrix::create_scale(fixed16_16(4), fixed16_16(4));
        const bool ok = draw::icon(b, spoint16(1, 1), p4, g8(255), m, resample_mode::nearest, true, cache,
                                   clip_to(ellipse_edges(srect16(4, 4, 59, 43)))) == gfx_result::success;
        const uint32_t h = hash(64u * 48u, &sum);
        report(ok, h, sum, 0x3C3EE200ul, 212691ul, "icon clip shape");
    }
    printf("%u passed, %u failed\n", pass, fail);
#ifdef __AVR__
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
#endif
    return 0;
}
