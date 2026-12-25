// gfx3's TrueType fonts on an 8-bit AVR (ATmega1284), run in simavr by
// run.sh: a program of its own. A .ttf read straight from flash through a
// progmem_stream, drawn uncached, from a glyph cache on the heap, and as
// outlines as one shape, against hashes from a desktop build of this file:
//   g++ -std=c++17 -I../../src -I<htcw_io>/src -I<htcw_bits> avr_test_ttf.cpp ../../src/source/*.cpp <htcw_io>/src/source/*.cpp
// (on the desktop it prints the hashes instead of checking them).
#ifdef __AVR__
#include <avr/io.h>
#endif
#include <stdio.h>
#include <gfx.hpp>
#include "ttf_data.hpp"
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


static const uint8_t font_pgm[TTF_SIZE] PROGMEM = TTF_BYTES;
static uint8_t ram1[96 * 64];
#ifdef __AVR__
// Arduino's core has this; avr-libc alone doesn't
extern "C" void __cxa_pure_virtual() {
    for (;;) {}
}
#endif

static uint32_t hash(unsigned len, uint32_t* sum) {
    uint32_t h = 2166136261ul, s = 0;
    for (unsigned i = 0; i < len; ++i) {
        h = (h ^ ram1[i]) * 16777619ul;
        s += ram1[i];
    }
    *sum = s;
    return h;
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

using g8 = gsc_pixel<8>;
int main() {
#ifdef __AVR__
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;
#endif
    uint32_t sum;
    progmem_stream stream(GFX_PROGMEM_ADDRESS(font_pgm), TTF_SIZE);
    ttf_font_decoder decoder(stream);
    check(decoder.initialize() == gfx_result::success && decoder.glyphs() == 100, "font in flash");
    vector_font f(decoder);
    bitmap<g8> b(size16(96, 64), ram1);
    const srect16 all(0, 0, 95, 63);
    const text_info info("Quick fox, wrapped.", f, f.em_size(15));
    {
        b.fill(b.bounds(), g8(uint8_t(20)));
        const bool ok = draw::fast_text(b, all, info, default_text_layout(text_justify::center), g8(uint8_t(230))) == gfx_result::success;
        const uint32_t h = hash(sizeof(ram1), &sum);
        report(ok, h, sum, 0xB1A23779ul, 217062ul, "uncached");
    }
    {
        font_glyph_cache glyphs(default_allocator(), 3000, 0, 16);
        for (int i = 0; i < 2; ++i) {
            b.fill(b.bounds(), g8(uint8_t(20)));
            const bool ok = draw::fast_text(b, all, info, default_text_layout(text_justify::center), g8(uint8_t(230)), glyphs) == gfx_result::success;
            const uint32_t h = hash(sizeof(ram1), &sum);
            report(ok, h, sum, 0xB1A23779ul, 217062ul, "cached");
        }
    }
    {
        b.fill(b.bounds(), g8(uint8_t(20)));
        const default_text_layout l(text_justify::center);
        const bool ok = draw::rasterize(b, text_edges(all, text_info("Tilt \xC3\xA9", f, f.em_size(26)), l), g8(uint8_t(230))) == gfx_result::success;
        const uint32_t h = hash(sizeof(ram1), &sum);
        report(ok, h, sum, 0xD7EB0684ul, 189369ul, "outlines");
    }
    printf("%u passed, %u failed\n", pass, fail);
#ifdef __AVR__
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
#endif
    return 0;
}
