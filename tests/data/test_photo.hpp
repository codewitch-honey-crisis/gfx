// A picture to dither, worked out rather than stored: a sky with a sun and its
// glow, hills in haze, and a lit ball. Smooth ramps, saturated colors and hard
// edges. No gfx dependency, and no floats.
#ifndef GFX_TEST_PHOTO_HPP
#define GFX_TEST_PHOTO_HPP
#include <stdint.h>
namespace test_photo {
static inline int photo_mix(int a, int b, int t, int of) { return a + (b - a) * (t < 0 ? 0 : t > of ? of : t) / of; }
// the color at (x, y) of a 320x240 picture, 0xRRGGBB
static inline uint32_t photo_rgb(int x, int y) {
    int r = photo_mix(30, 255, y, 170), g = photo_mix(70, 190, y, 170), b = photo_mix(160, 120, y, 170);
    const int sx = x - 235, sy = y - 62, sd = sx * sx + sy * sy;
    if (sd < 22 * 22) {
        r = 255; g = 245; b = 200;
    } else {
        const int glow = 9000 - sd;
        r = photo_mix(r, 255, glow, 11000); g = photo_mix(g, 225, glow, 11000); b = photo_mix(b, 150, glow, 11000);
    }
    // three rows of hills, darker nearer
    for (int k = 0; k < 3; ++k) {
        const int period = 130 - 25 * k, u = (x + 45 * k * k + 20 * k) % period, h = u * (period - u) * (26 + 8 * k) / (period * period / 4);
        if (y > 158 + 27 * k - h) {
            const int d = y - (158 + 27 * k - h);
            r = photo_mix(120 - 48 * k, 70 - 28 * k, d, 60); g = photo_mix(130 - 25 * k, 100 - 25 * k, d, 60); b = photo_mix(140 - 52 * k, 90 - 35 * k, d, 60);
        }
    }
    // the ball, lit from the upper right
    const int bx = x - 92, by = y - 142, bd = bx * bx + by * by;
    if (bd < 52 * 52) {
        const int hx = bx - 18, hy = by + 20, light = 5200 - (hx * hx + hy * hy);
        r = photo_mix(70, 250, light, 5200); g = photo_mix(8, 60, light, 5200); b = photo_mix(20, 50, light, 5200);
        if (light > 4950) r = g = b = 250;
    }
    return uint32_t(r) << 16 | uint32_t(g) << 8 | uint32_t(b);
}
}  // namespace test_photo
#endif
