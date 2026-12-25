// Comparing pictures that were drawn in different ways.
//
// Small round shapes are drawn a quarter at a time and mirrored (raster_mirror), and an
// edge's image upside down can round the other way. So the same shape by another route (a
// transform, a clip shape, a geometry, a window onto part of it) can be a step or two of a
// channel off. Anything more is a mistake.
#ifndef TEST_NEAR_HPP
#define TEST_NEAR_HPP
#include <gfx.hpp>
#include <utility>
namespace test {
template <typename P, size_t... I>
bool near_pixel(P a, P b, int most, std::index_sequence<I...>) {
    const int d[] = {int(a.template channel<I>()) - int(b.template channel<I>())...};
    for (const int v : d) {
        if (v > most || v < -most) return false;
    }
    return true;
}
template <typename P>
bool near_pixel(P a, P b, int most = 2) {
    return near_pixel(a, b, most, std::make_index_sequence<P::channels>());
}
// every pixel of two draw sources of one size and pixel type
template <typename A, typename B>
bool near_pixels(const A& a, const B& b, int most = 2) {
    const gfx::size16 d = a.dimensions();
    for (uint16_t y = 0; y < d.height; ++y) {
        for (uint16_t x = 0; x < d.width; ++x) {
            if (!near_pixel(a.point(gfx::point16(x, y)), b.point(gfx::point16(x, y)), most)) return false;
        }
    }
    return true;
}
}  // namespace test
#endif
