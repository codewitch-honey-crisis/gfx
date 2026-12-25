// gfx3's text on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
// program of its own. A Windows font read straight from flash through a
// progmem_stream, drawn uncached, from a glyph cache on the heap, resized
// and turned, against hashes from a desktop build of this same file:
//   g++ -std=c++17 -I../../src -I<htcw_io>/src -I<htcw_bits> avr_test_font.cpp ../../src/source/*.cpp <htcw_io>/src/source/*.cpp
// (on the desktop it prints the hashes instead of checking them).
#ifdef __AVR__
#include <avr/io.h>
#endif
#include <stdio.h>
#include <gfx.hpp>
#include "font_data.hpp"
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


static const uint8_t font_pgm[FONT_SIZE] PROGMEM = FONT_BYTES;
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
    progmem_stream stream(GFX_PROGMEM_ADDRESS(font_pgm), FONT_SIZE);
    win_font_decoder decoder(stream);
    check(decoder.initialize() == gfx_result::success && decoder.strikes() == 1 && decoder.strike(0).height == 8, "font in flash");
    raster_font f(decoder);
    font_glyph_cache glyphs(default_allocator(), 2000, 0, 16);
    bitmap<g8> b(size16(96, 64), ram1);
    const srect16 all(0, 0, 95, 63);
    const char* const words = "The quick brown fox, wrapped and centered.";
    {
        b.fill(b.bounds(), g8(uint8_t(20)));
        const bool ok = draw::fast_text(b, all, text_info(words, f, 8), default_text_layout(text_justify::center), g8(uint8_t(230))) == gfx_result::success;
        const uint32_t h = hash(sizeof(ram1), &sum);
        report(ok, h, sum, 0x310F0515ul, 285000ul, "uncached");
    }
    for (int i = 0; i < 2; ++i) {
        b.fill(b.bounds(), g8(uint8_t(20)));
        const bool ok = draw::fast_text(b, all, text_info(words, f, 8), default_text_layout(text_justify::center), g8(uint8_t(230)), glyphs) == gfx_result::success;
        const uint32_t h = hash(sizeof(ram1), &sum);
        report(ok, h, sum, 0x310F0515ul, 285000ul, "cached");
    }
    check(glyphs.entries() > 10 && glyphs.memory_size() <= 2000, "cache limits");
    {
        b.fill(b.bounds(), g8(uint8_t(20)));
        const bool ok = draw::fast_text(b, all, text_info("Sized up", f, 13), default_text_layout(), g8(uint8_t(230)), glyphs) == gfx_result::success &&
                        draw::fast_text(b, all, text_info("turned", f, 8), default_text_layout(text_justify::bottom_left, text_wrap::none, rotation::rotate270),
                                        g8(uint8_t(130)), glyphs) == gfx_result::success;
        const uint32_t h = hash(sizeof(ram1), &sum);
        report(ok, h, sum, 0x9A0EB2A7ul, 209782ul, "resized and turned");
    }
    {
        // heap_allocator, where a size_t has 16 bits and max_align is 1
        heap_allocator heap(ram1, 2000);
        void* blocks[12] = {};
        uint16_t seed = 1;
        bool ok = heap.capacity() > 1500;
        for (int i = 0; i < 600; ++i) {
            seed = uint16_t(seed * 25173u + 13849u);
            void*& p = blocks[(seed >> 8) % 12];
            const size_t size = 1 + (seed >> 4) % 300;
            if (p == nullptr) p = heap.allocate(size, 2);
            else if (seed & 0x4000) heap.deallocate(p), p = nullptr;
            else if (void* const q = heap.reallocate(p, 0, size, 2)) p = q;
            ok = ok && heap.check();
        }
        for (void* p : blocks) heap.deallocate(p);
        ok = ok && heap.check() && heap.used() == 0 && heap.allocate(heap.largest_free()) != nullptr;
        check(ok, "heap in a buffer");
    }
    printf("%u passed, %u failed\n", pass, fail);
#ifdef __AVR__
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
#endif
    return 0;
}
