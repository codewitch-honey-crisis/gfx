// gfx3's shadows on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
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
    using gray = gsc_pixel<8>;
    uint32_t sum;
    static uint8_t mem[1500];
    draw_cache cache(mem, sizeof(mem));
    const gray ink(uint8_t(255));
    const srect16 r(20, 16, 75, 43);
    bitmap<gray> b(size16(96, 64), ram1);
    static const struct {
        const char* what;
        uint32_t h, s;
    } want[] = {
        {"box", 0xFF431117ul, 95738ul},
        {"box cutout, spread", 0x4925053Dul, 202408ul},
        {"ellipse inset", 0xCF08DCD3ul, 59990ul},
        {"polygon", 0x9D858CAAul, 101635ul},
        {"polygon hard", 0xD281DF62ul, 78297ul},
    };
    static const spoint16 pts[] = {{48, 8}, {80, 50}, {16, 40}};
    const helpers::polygon_edges tri{const_spath16(3, pts)};
    for (uint8_t i = 0; i < 5; ++i) {
        uint32_t first = 0;
        // with the cache and without: the same pixels
        for (uint8_t cached = 0; cached < 2; ++cached) {
            draw_cache& c = cached ? cache : draw_cache_none;
            memset(ram1, 0, sizeof(ram1));
            gfx_result res = gfx_result::success;
            switch (i) {
                case 0: res = draw::shadow(b, r, ink, 6, shadow_style({2, 4}, 9), c); break;
                case 1: res = draw::shadow(b, r, ink, 6, shadow_style({0, 3}, 20, 2, shadow_edge::cutout), c); break;
                case 2: res = draw::shadow(b, ellipse_edges(r), ink, shadow_style({0, 3}, 7).as_inset(), c); break;
                case 3: res = draw::shadow(b, tri, ink, shadow_style({3, 5}, 9), c); break;
                default: res = draw::shadow(b, tri, ink, shadow_style({3, 5}, 0), c); break;
            }
            const uint32_t h = hash(sizeof(ram1), &sum);
            if (cached) check(h == first, want[i].what);
            else report(res == gfx_result::success, h, sum, want[i].h, want[i].s, want[i].what);
            first = h;
        }
    }
    printf("%u passed, %u failed\n", pass, fail);
#ifdef __AVR__
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
#endif
    return 0;
}
