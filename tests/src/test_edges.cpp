// session 18: flattened edges (edge_list, flattened_edges, flatten)
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "test_harness.hpp"
#include "test_near.hpp"

using namespace gfx;

namespace {
using gray = gsc_pixel<8>;
const gray white(uint8_t(255));
constexpr int W = 128, H = 96;
using gbmp = static_bitmap<gray, W, H>;
gbmp g_a, g_b;
uint8_t g_mem[16384];
void clear(gbmp& b) { b.fill(b.bounds(), gray(uint8_t(0))); }
bool same() { return memcmp(g_a.cbuffer().cdata, g_b.cbuffer().cdata, size_t(W * H)) == 0; }
bool alike() { return test::near_pixels(g_a, g_b); }
bool blank(const gbmp& b) {
    for (int i = 0; i < W * H; ++i) {
        if (b.cbuffer().cdata[i]) return false;
    }
    return true;
}
// counts how often a source is walked
struct counted final {
    ellipse_edges inner;
    int* walks;
    bool bounds(srect16* out_bounds) const { return inner.bounds(out_bounds); }
    void scale_steps(uint32_t s) { inner.scale_steps(s); }
    template <typename Sink>
    void edges(Sink& sink) const {
        ++*walks;
        inner.edges(sink);
    }
};
template <typename Source>
void check_same(const Source& source, fill_rule rule = fill_rule::non_zero) {
    uint8_t cache_mem[600];
    draw_cache small(cache_mem, sizeof(cache_mem));
    edge_list list(g_mem, sizeof(g_mem));
    const auto f = flatten_edges(source, list);
    CHECK(f.kept());
    CHECK(!list.empty());
    clear(g_a);
    CHECK(draw::rasterize(g_a, source, white, rule) == gfx_result::success);
    CHECK(!blank(g_a));
    clear(g_b);
    CHECK(draw::rasterize(g_b, list, white, rule) == gfx_result::success);
    CHECK(alike());
    clear(g_b);
    CHECK(draw::rasterize(g_b, f, white, rule, small) == gfx_result::success);
    CHECK(alike());
    // through a transform and as a clip
    const matrix m = matrix::create_rotate(17).translate(20, -8);
    clear(g_a);
    clear(g_b);
    CHECK(draw::rasterize(g_a, source, white, rule, m) == gfx_result::success);
    CHECK(draw::rasterize(g_b, f, white, rule, m) == gfx_result::success);
    CHECK(same());
    // cut for that transform's stretch, the list alone is the same too
    clear(g_b);
    CHECK(list.flatten(source, fixed16_16::from_raw(int32_t(helpers::make_raster_xform(m).max_stretch()))) == gfx_result::success);
    CHECK(draw::rasterize(g_b, list, white, rule, m) == gfx_result::success);
    CHECK(same());
    CHECK(list.flatten(source) == gfx_result::success);
    clear(g_a);
    clear(g_b);
    CHECK(draw::filled_ellipse(g_a, srect16(20, 5, 120, 80), white, clip_to(source, rule)) == gfx_result::success);
    CHECK(draw::filled_ellipse(g_b, srect16(20, 5, 120, 80), white, clip_to(list, rule)) == gfx_result::success);
    CHECK(same());
}
}  // namespace

TEST(edges_replay_the_shape) {
    check_same(ellipse_edges(srect16(5, 5, 100, 80)));
    check_same(arc_edges(srect16(5, 5, 100, 80), 20, 250));
    check_same(rounded_rectangle_edges(srect16(5, 5, 100, 80), 14));
    const spoint16 star[] = {spoint16(60, 5), spoint16(92, 90), spoint16(10, 40), spoint16(110, 40), spoint16(28, 90)};
    check_same(helpers::polygon_edges(star), fill_rule::even_odd);
    uint8_t gm[512], gm2[2048];
    geometry g(gm, sizeof(gm));
    CHECK(g.move_to(10, 20) == gfx_result::success);
    CHECK(g.cubic_to(50, -20, 80, 100, 110, 30) == gfx_result::success);
    CHECK(g.quad_to(90, 90, 20, 70) == gfx_result::success);
    CHECK(g.close() == gfx_result::success);
    edge_list list(gm2, sizeof(gm2));
    CHECK(list.flatten(g) == gfx_result::success);
    clear(g_a);
    clear(g_b);
    CHECK(draw::filled_path(g_a, g, white) == gfx_result::success);
    CHECK(draw::rasterize(g_b, list, white) == gfx_result::success);
    CHECK(!blank(g_a) && same());
    check_same(g.view());
    // the geometry itself, cut for twice its size
    clear(g_a);
    clear(g_b);
    const matrix twice = matrix::create_scale(2, 2).translate(-20, -10);
    CHECK(draw::filled_path(g_a, g, white, fill_rule::non_zero, twice) == gfx_result::success);
    CHECK(draw::rasterize(g_b, flatten_edges(g, list, 2), white, fill_rule::non_zero, twice) == gfx_result::success);
    CHECK(!blank(g_a) && same());
    clear(g_b);
    CHECK(draw::rasterize(g_b, transform(list, twice), white) == gfx_result::success);
    CHECK(same());
    const int16_t dashes[] = {9, 5};
    check_same(stroke(g, stroke_style(5, line_cap::round, line_join::round)));
    check_same(stroke(g, stroke_style(5, line_cap::round, line_join::round).dashed(dashes)));
}

TEST(edges_max_stretch) {
    const auto of = [](const matrix& m) { return int32_t(helpers::raster_xform(m).max_stretch()); };
    const auto near1 = [](int32_t v, int32_t want) { return v >= want - want / 32 && v <= want + want / 64; };
    // scales are exact
    CHECK_EQ(of(matrix::create_scale(2, 2)), 131072);
    CHECK_EQ(of(matrix::create_scale(1, 3)), 196608);
    CHECK_EQ(of(matrix(0, 2, -2, 0, 5, 5)), 131072);
    // turning isn't stretching
    for (int a = 0; a < 360; ++a) {
        const matrix r = matrix::create_rotate(a);
        CHECK(near1(of(r), 65536));
        CHECK(near1(of(matrix::create_translate(3, 8) * matrix::create_rotate(a, {64, 32})), 65536));
        CHECK(near1(of(matrix::create_scale(3, 3) * r), 196608));
        CHECK(near1(of(matrix::create_scale(2, 1) * r), 131072));
        CHECK(near1(of(r * matrix::create_scale(2, 1)), 131072));
#ifndef GFX_NO_FLOATING_POINT
        CHECK(near1(int32_t(helpers::raster_xformr(matrixr::create_rotate(a)).max_stretch()), 65536));
#endif
    }
    // a shear of 1 stretches by the golden ratio
    CHECK(near1(of(matrix(1, 0, 1, 1, 0, 0)), 106039));
}

TEST(edges_kept_when_turned) {
    int walks = 0;
    const counted shape{ellipse_edges(srect16(30, 20, 95, 75)), &walks};
    edge_list list(g_mem, sizeof(g_mem));
    const auto f = flatten_edges(shape, list);
    CHECK(f.kept());
    walks = 0;
    for (int a = 0; a < 360; ++a) {
        clear(g_b);
        CHECK(draw::rasterize(g_b, f, white, fill_rule::non_zero, matrix::create_rotate(a, {64, 48})) == gfx_result::success);
        CHECK(!blank(g_b));
    }
    CHECK_EQ(walks, 0);
    // nor if it's cut for a size and turned at that size
    const auto big = flatten_edges(shape, list, 3);
    walks = 0;
    for (int a = 0; a < 360; ++a) {
        CHECK(draw::rasterize(g_b, big, white, fill_rule::non_zero, matrix::create_rotate(a) * matrix::create_scale(3, 3)) == gfx_result::success);
    }
    CHECK_EQ(walks, 0);
    // enlarged, it's cut again
    CHECK(draw::rasterize(g_b, f, white, fill_rule::non_zero, matrix::create_scale(2, 2)) == gfx_result::success);
    CHECK(walks > 0);
}

TEST(edges_kept_once_and_streamed_when_too_big) {
    int walks = 0;
    const counted shape{ellipse_edges(srect16(5, 5, 100, 80)), &walks};
    uint8_t mem[64 + 1];
    // too small: every draw streams from the shape, with the same pixels
    edge_list tiny(mem + 1, 64);
    const auto s = flatten_edges(shape, tiny);
    CHECK(!s.kept() && tiny.empty());
    clear(g_a);
    clear(g_b);
    CHECK(draw::rasterize(g_a, shape, white) == gfx_result::success);
    walks = 0;
    CHECK(draw::rasterize(g_b, s, white) == gfx_result::success);
    CHECK(walks > 0 && same());
    // it fits: the shape is walked once, however often it's drawn
    walks = 0;
    edge_list list(g_mem, sizeof(g_mem));
    const auto f = flatten_edges(shape, list);
    for (int i = 0; i < 3; ++i) {
        clear(g_b);
        CHECK(draw::rasterize(g_b, f, white) == gfx_result::success);
        CHECK(same());
    }
    CHECK_EQ(walks, 1);
    // enlarged past the scale it was cut for, it goes back to the shape
    const matrix big = matrix::create_scale(3, 3).translate(-10, -10);
    clear(g_a);
    clear(g_b);
    CHECK(draw::rasterize(g_a, shape, white, fill_rule::non_zero, big) == gfx_result::success);
    walks = 0;
    CHECK(draw::rasterize(g_b, f, white, fill_rule::non_zero, big) == gfx_result::success);
    CHECK(walks > 0 && same());
    // unless it was cut for that scale
    const auto f3 = flatten_edges(shape, list, 3);
    walks = 0;
    clear(g_b);
    CHECK(draw::rasterize(g_b, f3, white, fill_rule::non_zero, big) == gfx_result::success);
    CHECK(walks == 0 && same());
}

TEST(edges_memory) {
    // an allocator, with a limit, and a buffer before it
    stats_allocator stats(default_allocator());
    {
        edge_list list(stats);
        CHECK(list.flatten(ellipse_edges(srect16(0, 0, 100, 80))) == gfx_result::success);
        CHECK(stats.live() > 0 && list.size_bytes() <= list.capacity_bytes());
        const size_t held = list.capacity_bytes();
        CHECK(list.flatten(ellipse_edges(srect16(0, 0, 10, 8))) == gfx_result::success);
        CHECK_EQ(list.capacity_bytes(), held);
        // an empty shape is an empty list, not a failure
        CHECK(list.flatten(arc_edges(srect16(0, 0, 9, 9), 5, 5)) == gfx_result::success);
        srect16 b;
        CHECK(list.empty() && !list.bounds(&b));
        CHECK(draw::rasterize(g_a, list, white) == gfx_result::success);
    }
    CHECK_EQ(stats.live(), size_t(0));
    edge_list limited(stats, 256);
    CHECK(limited.flatten(ellipse_edges(srect16(0, 0, 100, 80))) == gfx_result::out_of_memory);
    CHECK(limited.empty() && limited.capacity_bytes() <= 256);
    uint8_t mem[128];
    edge_list both(mem, sizeof(mem), stats);
    CHECK(both.flatten(ellipse_edges(srect16(5, 5, 100, 80))) == gfx_result::success);
    clear(g_a);
    clear(g_b);
    CHECK(draw::filled_ellipse(g_a, srect16(5, 5, 100, 80), white) == gfx_result::success);
    CHECK(draw::rasterize(g_b, both, white) == gfx_result::success);
    CHECK(same());
}
