// gfx3's dithering on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
// program of its own, against hashes from a desktop build of this file (see
// avr_test_font.cpp for how; on the desktop it prints them).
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

int main() {
#ifdef __AVR__
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;
#endif
    using rgb = rgb_pixel<24>;
    uint32_t sum;
    static const gradient_stop<rgb> stops[] = {{0, rgb(250, 200, 30)}, {1, rgb(10, 40, 180)}};
    const linear_gradient ramp(spoint16(0, 0), spoint16(96, 64), stops);
    static uint8_t mem[1200];
    draw_cache cache(mem, sizeof(mem));
    const srect16 r(3, 2, 91, 60);
    {
        bitmap<gsc_pixel<1>> b(size16(96, 64), ram1);
        const bool ok = draw::filled_ellipse(b, r, dither(ramp), cache) == gfx_result::success;
        const uint32_t h = hash(sizeof(ram1), &sum);
        report(ok, h, sum, 0xA0DB94E9ul, 63886ul, "mono bayer");
        memset(ram1, 0, sizeof(ram1));
        const bool ok2 = draw::filled_ellipse(b, r, dither<dither_mode::floyd_steinberg>(ramp), cache) == gfx_result::success;
        const uint32_t h2 = hash(sizeof(ram1), &sum);
        report(ok2, h2, sum, 0x18314F32ul, 62339ul, "mono floyd-steinberg");
        memset(ram1, 0, sizeof(ram1));
        check(draw::filled_ellipse(b, r, dither<dither_mode::floyd_steinberg>(ramp)) == gfx_result::out_of_memory, "no memory");
    }
    {
        using pal_t = ega_palette<rgb>;
        static const pal_t pal;
        bitmap<pal_t::pixel_type, pal_t> b(size16(96, 64), ram1, &pal);
        const bool ok = draw::filled_ellipse(b, r, dither(ramp), cache) == gfx_result::success;
        const uint32_t h = hash(sizeof(ram1), &sum);
        report(ok, h, sum, 0x6D3B8D5Cul, 277535ul, "ega bayer");
    }
    printf("%u passed, %u failed\n", pass, fail);
#ifdef __AVR__
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
#endif
    return 0;
}
