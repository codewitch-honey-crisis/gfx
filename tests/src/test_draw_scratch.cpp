// session 24: the scratch memory of draws without a cache, and keeping them off the heap.
// The define is an app's: set in its own source, before gfx.
#define GFX_NO_DRAW_HEAP
#include <gfx.hpp>
#include <string.h>

#include "../data/test_fonts.hpp"
#include "test_harness.hpp"

using namespace gfx;

namespace {
constexpr int W = 200, H = 150;
using rgb16 = rgb_pixel<16>;
using bmp = bitmap<rgb16>;
uint8_t g_1[W * H * 2], g_2[W * H * 2];
const rgba_pixel<32> k_ink(30, 90, 200, 200);

// one of each family, all through the same allocator
void draw_all(bmp& b, allocator& scratch) {
    static const gradient_stop<rgb16> stops[] = {{ufixed16_16(0), color<rgb16>::red}, {ufixed16_16(1), color<rgb16>::blue}};
    const srect16 r(20, 15, 170, 120);
    b.fill(b.bounds(), color<rgb16>::white);
    CHECK(draw::shadow(b, r, k_ink, corner_radii(12), shadow_style({3, 5}, 10), no_clip(), scratch) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(b, r, linear_gradient<rgb16>({20, 15}, {170, 120}, stops), corner_radii(12), no_clip(), scratch) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, srect16(40, 30, 120, 100), k_ink, no_clip(), scratch) == gfx_result::success);
    CHECK(draw::line(b, srect16(5, 140, 190, 8), k_ink, 5, line_cap::round, no_clip(), scratch) == gfx_result::success);
    CHECK(draw::ellipse(b, r, k_ink, 3, matrix::create_rotate(20), srect16(0, 0, 150, 149), scratch) == gfx_result::success);
}
}  // namespace

TEST(draw_scratch_any_allocator_same_pixels) {
    bmp a(size16(W, H), g_1), b(size16(W, H), g_2);
    draw_all(a, no_allocator());
    draw_all(b, default_allocator());
    CHECK(memcmp(g_1, g_2, sizeof(g_1)) == 0);
    stats_allocator heap(default_allocator());
    draw_all(b, heap);
    CHECK(memcmp(g_1, g_2, sizeof(g_1)) == 0);
    // it took some, no more than a draw may, and gave it back
    CHECK(heap.peak() >= GFX_DRAW_CACHE_STACK_SIZE);
    // (growing around a gradient's table, it has the old block and the new for a moment)
    CHECK(heap.peak() < 2 * GFX_DRAW_SCRATCH_SIZE);
    CHECK(heap.largest_request() <= GFX_DRAW_SCRATCH_SIZE);
    CHECK_EQ(heap.live(), size_t(0));
}

TEST(draw_scratch_defined_away) {
    // in this file the default gives nothing, whatever the other files say
    CHECK(&GFX_DRAW_ALLOCATOR == &no_allocator());
    CHECK(no_allocator().allocate(no_allocator().state, 1, 1) == nullptr);
    bmp a(size16(W, H), g_1), b(size16(W, H), g_2);
    a.fill(a.bounds(), color<rgb16>::white);
    b.fill(b.bounds(), color<rgb16>::white);
    CHECK(draw::filled_ellipse(a, srect16(10, 10, 180, 140), k_ink) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, srect16(10, 10, 180, 140), k_ink, draw_cache_none) == gfx_result::success);
    CHECK(memcmp(g_1, g_2, sizeof(g_1)) == 0);
}

TEST(fast_text_scratch) {
    // a vector font's glyphs are drawn in it; a raster font's need none
    const_buffer_stream in(test_fonts::poppins_ttf, sizeof(test_fonts::poppins_ttf));
    ttf_font_decoder d(in);
    CHECK(d.initialize() == gfx_result::success);
    const vector_font f(d);
    const text_info info("Scratch \xC3\xA9", f, 30);
    bmp a(size16(W, H), g_1), b(size16(W, H), g_2);
    a.fill(a.bounds(), color<rgb16>::white);
    b.fill(b.bounds(), color<rgb16>::white);
    stats_allocator heap(default_allocator());
    CHECK(draw::fast_text(a, srect16(0, 0, W - 1, H - 1), info, color<rgb16>::black) == gfx_result::success);
    CHECK(draw::fast_text(b, srect16(0, 0, W - 1, H - 1), info, color<rgb16>::black, no_clip(), heap) == gfx_result::success);
    CHECK(memcmp(g_1, g_2, sizeof(g_1)) == 0);
    CHECK(heap.peak() > 0 && heap.peak() <= GFX_DRAW_SCRATCH_SIZE);
    CHECK_EQ(heap.live(), size_t(0));
}
