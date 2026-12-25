// gfx3's images on an 8-bit AVR (ATmega1284), run in simavr by run.sh: a
// program of its own, against hashes from a desktop build of this file (see
// avr_test_font.cpp for how; on the desktop it prints them).
// draw::image() isn't here: with it and both decoders the rasterizer takes the
// program past the 128 KB of flash. The desktop's tests cover it.
#ifdef __AVR__
#include <avr/io.h>
#endif
#include <stdio.h>
#include <gfx.hpp>
using namespace gfx;
#ifdef __AVR__
#include <avr/pgmspace.h>
#endif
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

#include "image_data.hpp"

static unsigned pass = 0, fail = 0;
static void check(bool ok, const char* what) {
    if (ok) {
        ++pass;
    } else {
        ++fail;
        printf("FAIL %s\n", what);
    }
}


static uint8_t ram1[48 * 36 * 2];
#ifdef __AVR__
// Arduino's core has this; avr-libc alone doesn't
extern "C" void __cxa_pure_virtual() {
    for (;;) {}
}
#endif

static uint32_t hash() {
    uint32_t h = 2166136261ul;
    for (unsigned i = 0; i < sizeof(ram1); ++i) h = (h ^ ram1[i]) * 16777619ul;
    return h;
}
#ifdef __AVR__
#define EXPECT(name, value) check(hash() == (value), name)
#define FILE_STREAM(name, data) progmem_stream name(GFX_PROGMEM_ADDRESS(data), sizeof(data))
#else
#define EXPECT(name, value) printf("%s: 0x%08lXul\n", name, (unsigned long)hash())
#define FILE_STREAM(name, data) const_buffer_stream name(data, sizeof(data))
#endif

using px_t = rgb_pixel<16>;
static bitmap<px_t> target(size16(48, 36), ram1);
static void clear() { target.fill(target.bounds(), color<px_t>::white); }

int main() {
#ifdef __AVR__
    UBRR0 = 0;
    UCSR0B = 1 << TXEN0;
    fdev_setup_stream(&out, uart_putc, nullptr, _FDEV_SETUP_WRITE);
    stdout = &out;
#endif
    stats_allocator heap(default_allocator());
    {
        FILE_STREAM(in, k_small_444_jpg);
        jpg_image_decoder d(in, heap);
        check(d.initialize() == gfx_result::success && d.dimensions() == size16(48, 36), "jpg headers");
        const raster_image img(d, heap);
        clear();
        check(draw::fast_image(target, spoint16(0, 0), img) == gfx_result::success, "jpg");
        EXPECT("jpg pixels", 0x95C3125Cul);
        clear();
        check(draw::fast_image(target, spoint16(3, 2), img, fixed16_16::from_raw(40000), rotation::rotate90) == gfx_result::success, "jpg shrunk and turned");
        EXPECT("jpg shrunk pixels", 0x68E3D519ul);
        clear();
        check(draw::fast_image(target, spoint16(9, 1), img, 0, rotation::rotate180) == gfx_result::success, "jpg fitted");
        EXPECT("jpg fitted pixels", 0x06C21E6Eul);
    }
    printf("jpg heap %u\n", unsigned(heap.peak()));
    heap.reset_stats();
    {
        FILE_STREAM(in, k_small_palette_png);
        png_image_decoder d(in, heap);
        check(d.initialize() == gfx_result::success && d.dimensions() == size16(48, 36), "png headers");
        const raster_image img(d, heap);
        clear();
        check(draw::fast_image(target, spoint16(0, 0), img) == gfx_result::success, "png");
        EXPECT("png pixels", 0xAB99AFADul);
    }
    printf("png heap %u\n", unsigned(heap.peak()));
#ifdef __AVR__
    {
        // an 8 KB window and the picture held whole: more than there is here
        FILE_STREAM(in, k_small_interlaced_png);
        png_image_decoder d(in, heap);
        check(d.initialize() == gfx_result::success, "interlaced headers");
        const raster_image img(d, heap);
        check(draw::fast_image(target, spoint16(0, 0), img) == gfx_result::out_of_memory, "interlaced runs out");
    }
#endif
    check(heap.live() == 0, "nothing kept");
    printf("%u passed, %u failed\n", pass, fail);
#ifdef __AVR__
    __asm__ volatile("cli");
    for (;;) __asm__ volatile("sleep");
#endif
    return 0;
}
