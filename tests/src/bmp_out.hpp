#ifndef GFX3_TEST_BMP_OUT_HPP
#define GFX3_TEST_BMP_OUT_HPP
// Writes a 32-bit BGRA .bmp for eyeballing test output. Independent of gfx so
// it can be trusted while gfx itself is under test: the caller supplies a
// function returning 0xAARRGGBB for each (x, y).
#include <stdint.h>
#include <stdio.h>

namespace test {
template <typename GetArgb>
bool write_bmp(const char* path, int width, int height, GetArgb get_argb) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    const uint32_t img = (uint32_t)width * (uint32_t)height * 4u;
    const uint32_t hdr = 14 + 40;
    uint8_t h[54] = {'B', 'M'};
    auto put32 = [&](int off, uint32_t v) {
        h[off] = (uint8_t)v; h[off + 1] = (uint8_t)(v >> 8);
        h[off + 2] = (uint8_t)(v >> 16); h[off + 3] = (uint8_t)(v >> 24);
    };
    put32(2, hdr + img);
    put32(10, hdr);
    put32(14, 40);
    put32(18, (uint32_t)width);
    put32(22, (uint32_t)-height);  // negative height: rows stored top-down
    h[26] = 1;                     // planes
    h[28] = 32;                    // bits per pixel
    put32(34, img);
    bool ok = fwrite(h, 1, sizeof(h), f) == sizeof(h);
    for (int y = 0; ok && y < height; ++y) {
        for (int x = 0; ok && x < width; ++x) {
            const uint32_t c = get_argb(x, y);
            const uint8_t px[4] = {(uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16), (uint8_t)(c >> 24)};
            ok = fwrite(px, 1, 4, f) == 4;
        }
    }
    fclose(f);
    return ok;
}
}  // namespace test
#endif
