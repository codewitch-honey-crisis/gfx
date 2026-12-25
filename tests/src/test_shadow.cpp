// session 22: draw::shadow()
#include <gfx.hpp>
#include <stdio.h>
#include <string.h>

#include "bmp_out.hpp"
#include "test_harness.hpp"
#include "test_near.hpp"

using namespace gfx;

namespace {
constexpr int W = 160, H = 120;
using gray = gsc_pixel<8>;
using gray_bmp = bitmap<gray>;
using rgb24 = rgb_pixel<24>;
const size16 k_dim(W, H);
uint8_t g_1[W * H * 4], g_2[W * H * 4], g_mem[65536];
const gray k_white(uint8_t(255)), k_black(uint8_t(0));
const matrix k_plain;  // transform() through it is the same shape, by way of the mask

void clear(uint8_t* m = g_1) { memset(m, 0, W * H); }
int most_apart(const uint8_t* a, const uint8_t* b) {
    int r = 0;
    for (int i = 0; i < W * H; ++i) {
        const int d = math::abs(int(a[i]) - int(b[i]));
        if (d > r) r = d;
    }
    return r;
}
long total(const uint8_t* a) {
    long s = 0;
    for (int i = 0; i < W * H; ++i) s += a[i];
    return s;
}
// The kernel by definition, in integers: three filters 4 * blur samples wide over
// the shape sampled 4 x 4 to a pixel. The same as a pixel's center sees.
void reference(uint8_t* out_coverage, const rounded_rectangle_edges& shape, int blur) {
    constexpr int S = 4, SW = W * S, SH = H * S;
    static uint32_t a[SW * SH], line[SW + SH];
    static uint8_t mask[SW * SH];
    memset(mask, 0, sizeof(mask));
    bitmap<gray> big(size16(uint16_t(SW), uint16_t(SH)), mask);
    CHECK(draw::rasterize(big, transform(shape, matrix::create_scale(S, S)), k_white) == gfx_result::success);
    for (int i = 0; i < SW * SH; ++i) a[i] = uint32_t(mask[i]) * 256u;
    const int n = blur * S;
    for (int pass = 0; pass < 6; ++pass) {
        const bool rows = pass < 3;
        const int len = rows ? SW : SH, count = rows ? SH : SW, step = rows ? 1 : SW, next = rows ? SW : 1;
        for (int k = 0; k < count; ++k) {
            uint32_t* const p = a + k * next;
            for (int i = 0; i < len; ++i) line[i] = p[i * step];
            uint64_t sum = 0;
            // the even filters lie half a sample off, one way and then the
            // other; the third's half sample is the one from a pixel's center
            // to its samples'
            const int lead = pass % 3 == 1 ? n / 2 - 1 : n / 2;
            for (int i = -n; i < len; ++i) {
                const int in = i + lead, gone = in - n;
                if (in >= 0 && in < len) sum += line[in];
                if (gone >= 0 && gone < len) sum -= line[gone];
                if (i >= 0) p[i * step] = uint32_t(sum / uint64_t(n));
            }
        }
    }
    for (int y = 0; y < H; ++y) {
        // the third filter's window [i - n/2 + 1, i + n/2] is centered between samples i and i + 1
        for (int x = 0; x < W; ++x) out_coverage[y * W + x] = uint8_t((a[(y * S + 1) * SW + x * S + 1] + 128u) / 256u);
    }
}
// draws shape's shadow alone: cast from far off to the left, so the shape doesn't cover any
template <typename Shape>
void alone(gray_bmp& b, const Shape& shape, coord blur, draw_cache& cache) {
    b.fill(b.bounds(), k_black);
    CHECK(draw::shadow(b, shape, k_white, shadow_style({1000, 0}, blur), cache) == gfx_result::success);
}
struct box_case {
    srect16 r;
    int radius, blur;
};
const box_case k_boxes[] = {{{40, 40, 119, 79}, 8, 8}, {{40, 40, 119, 79}, 0, 12}, {{50, 30, 109, 89}, 30, 4},
                            {{70, 50, 90, 65}, 6, 16}, {{40, 30, 119, 89}, 12, 2}, {{76, 58, 83, 61}, 2, 8}};
srect16 far(const srect16& r) { return r.offset(-1000, 0); }
}  // namespace

TEST(shadow_against_exact_blur) {
    gray_bmp b(k_dim, g_1);
    draw_cache cache(g_mem, sizeof(g_mem));
    for (const box_case& c : k_boxes) {
        reference(g_2, rounded_rectangle_edges(c.r, c.radius), c.blur);
        const rounded_rectangle_edges shape(far(c.r), c.radius);
        alone(b, shape, c.blur, cache);
        const int box = most_apart(g_1, g_2);
        alone(b, transform(shape, k_plain), c.blur, cache);
        const int mask = most_apart(g_1, g_2);
        if (box > 3 || mask > 10) printf("    r%d b%d: box %d mask %d\n", c.radius, c.blur, box, mask);
        CHECK(box <= 3);
        CHECK(mask <= 10);
    }
}

TEST(shadow_hard_edge_is_the_shape) {
    gray_bmp a(k_dim, g_1), b(k_dim, g_2);
    for (const int radius : {0, 7, 20}) {
        const srect16 r(30, 20, 109, 89);
        clear(g_2);
        CHECK(draw::filled_rounded_rectangle(b, r, k_white, radius) == gfx_result::success);
        alone(a, rounded_rectangle_edges(far(r), radius), 0, draw_cache_none);
        CHECK(most_apart(g_1, g_2) <= 1);
        alone(a, transform(rounded_rectangle_edges(far(r), radius), k_plain), 0, draw_cache_none);
        CHECK(most_apart(g_1, g_2) <= 1);
    }
}

TEST(shadow_same_with_any_cache) {
    static uint8_t small[2000];
    gray_bmp a(k_dim, g_1), b(k_dim, g_2);
    geometry g(default_allocator());
    CHECK(g.move_to(80, 100) == gfx_result::success);
    CHECK(g.cubic_to(10, 60, 30, 5, 80, 40) == gfx_result::success);
    CHECK(g.cubic_to(130, 5, 150, 60, 80, 100) == gfx_result::success);
    const ellipse_edges big(srect16(-20, 30, 150, 100));
    const auto each = [&](auto draw) {
        draw_cache none(nullptr, 0), little(small, 700), middle(small, sizeof(small)), heap(default_allocator()), capped(default_allocator(), 0, 3000);
        clear(g_1);
        CHECK(draw(a, draw_cache_none) == gfx_result::success);
        CHECK(total(g_1) != 0);
        for (draw_cache* c : {&none, &little, &middle, &heap, &capped}) {
            clear(g_2);
            CHECK(draw(b, *c) == gfx_result::success);
            CHECK_EQ(memcmp(g_1, g_2, W * H), 0);
        }
    };
    for (const int blur : {0, 1, 5, 14, 33}) {
        for (int kind = 0; kind < 3; ++kind) {
            shadow_style s({3, 5}, blur, 0, kind == 1 ? shadow_edge::cutout : shadow_edge::under);
            if (kind == 2) s = s.as_inset();
            each([&](gray_bmp& d, draw_cache& c) { return draw::shadow(d, srect16(30, 30, 119, 79), k_white, 9, s, c); });
            each([&](gray_bmp& d, draw_cache& c) { return draw::shadow(d, big, k_white, s, c); });
            each([&](gray_bmp& d, draw_cache& c) { return draw::shadow(d, g, k_white, s, c); });
        }
    }
}

TEST(shadow_in_strips_is_the_whole) {
    gray_bmp a(k_dim, g_1), b(k_dim, g_2);
    draw_cache cache(default_allocator());
    const srect16 r(30, 25, 121, 80);
    const auto star = transform(rounded_rectangle_edges(srect16(50, 30, 109, 69), 6), matrix::create_rotate(20, spoint16(80, 50)));
    for (int kind = 0; kind < 6; ++kind) {
        shadow_style s({2, 6}, 10, 0, kind % 3 == 1 ? shadow_edge::cutout : shadow_edge::under);
        if (kind % 3 == 2) s = s.as_inset();
        const auto draw = [&](gray_bmp& d, const srect16& clip) {
            return kind < 3 ? draw::shadow(d, r, k_white, 9, s, cache, clip) : draw::shadow(d, star, k_white, s, cache, clip);
        };
        clear(g_1);
        clear(g_2);
        CHECK(draw(a, srect16(0, 0, W - 1, H - 1)) == gfx_result::success);
        for (int y = 0; y < H; y += 17) {
            for (int x = 0; x < W; x += 61) CHECK(draw(b, srect16(int16_t(x), int16_t(y), int16_t(x + 60), int16_t(y + 16))) == gfx_result::success);
        }
        CHECK_EQ(memcmp(g_1, g_2, W * H), 0);
    }
}

TEST(shadow_stops_at_the_shape) {
    gray_bmp a(k_dim, g_1), b(k_dim, g_2);
    draw_cache cache(default_allocator());
    const srect16 r(40, 30, 119, 79);
    const rounded_rectangle_edges box(r, 12);
    static uint8_t shape[W * H], whole[W * H];
    gray_bmp sb(k_dim, shape);
    sb.fill(sb.bounds(), k_black);
    CHECK(draw::rasterize(sb, box, k_white) == gfx_result::success);
    clear();
    for (int way = 0; way < 2; ++way) {
        // the shadow with nothing in front of it, and then each way of stopping
        const auto draw = [&](gray_bmp& d, const shadow_style& s) {
            d.fill(d.bounds(), k_black);
            return way == 0 ? draw::shadow(d, box, k_white, s, cache) : draw::shadow(d, transform(box, k_plain), k_white, s, cache);
        };
        const srect16 away = far(r);
        const rounded_rectangle_edges cast(away, 12);
        CHECK((way == 0 ? draw::shadow(a, cast, k_white, shadow_style({1003, 5}, 9), cache)
                        : (clear(), draw::shadow(a, transform(cast, k_plain), k_white, shadow_style({1003, 5}, 9), cache))) == gfx_result::success);
        memcpy(whole, g_1, sizeof(whole));
        CHECK(draw(b, shadow_style({3, 5}, 9, 0, shadow_edge::cutout)) == gfx_result::success);
        bool cut = true, under = true, inset = true;
        for (int i = 0; i < W * H; ++i) cut = cut && math::abs(int(g_2[i]) - int(helpers::div255(uint32_t(whole[i]) * (255u - shape[i])))) <= 1;
        CHECK(draw(b, shadow_style({3, 5}, 9)) == gfx_result::success);
        // (a step apart: the whole one was cast from 1000 pixels away, which rounds the mask's place)
        for (int i = 0; i < W * H; ++i) under = under && (math::abs(int(g_2[i]) - int(whole[i])) <= 1 || (shape[i] == 255 && g_2[i] == 0));
        CHECK_EQ(int(g_2[55 * W + 80]), 0);  // the middle is skipped
        // an inset shadow is what the box moved by the offset leaves of the shape
        CHECK(draw(b, shadow_style({3, 5}, 9).as_inset()) == gfx_result::success);
        for (int i = 0; i < W * H; ++i) inset = inset && math::abs(int(g_2[i]) - int(helpers::div255((255u - whole[i]) * shape[i]))) <= 1;
        CHECK(cut);
        CHECK(under);
        CHECK(inset);
        clear();
    }
}

TEST(shadow_spread) {
    gray_bmp a(k_dim, g_1), b(k_dim, g_2);
    // a square box's spread is a bigger square box; an ellipse's, a bigger ellipse
    clear();
    alone(a, rounded_rectangle_edges(srect16(-960, 40, -901, 79), 0), 6, draw_cache_none);
    b.fill(b.bounds(), k_black);
    CHECK(draw::shadow(b, srect16(-956, 44, -905, 75), k_white, shadow_style({1000, 0}, 6, 4)) == gfx_result::success);
    CHECK_EQ(memcmp(g_1, g_2, W * H), 0);
    alone(a, ellipse_edges(srect16(-960, 40, -901, 79)), 6, draw_cache_none);
    b.fill(b.bounds(), k_black);
    CHECK(draw::shadow(b, ellipse_edges(srect16(-965, 35, -896, 84)), k_white, shadow_style({1000, 0}, 6, -5)) == gfx_result::success);
    CHECK_EQ(memcmp(g_1, g_2, W * H), 0);
    // corners as big as the spread or more grow by it
    alone(a, rounded_rectangle_edges(srect16(-960, 30, -881, 89), 14), 6, draw_cache_none);
    b.fill(b.bounds(), k_black);
    CHECK(draw::shadow(b, srect16(-956, 34, -885, 85), k_white, 10, shadow_style({1000, 0}, 6, 4)) == gfx_result::success);
    CHECK_EQ(memcmp(g_1, g_2, W * H), 0);
    // shrunk to nothing: no shadow, and an inset one all shadow
    b.fill(b.bounds(), k_black);
    CHECK(draw::shadow(b, srect16(40, 40, 79, 59), k_white, shadow_style({0, 0}, 6, -20)) == gfx_result::success);
    CHECK_EQ(total(g_2), 0L);
    CHECK(draw::shadow(b, srect16(40, 40, 79, 59), k_white, shadow_style({0, 0}, 6, 20).as_inset()) == gfx_result::success);
    CHECK_EQ(total(g_2), 40L * 20L * 255L);
    // other shapes have none
    const auto turned = transform(rounded_rectangle_edges(srect16(40, 40, 79, 59), 3), k_plain);
    CHECK(draw::shadow(b, turned, k_white, shadow_style({0, 0}, 6, 2)) == gfx_result::not_supported);
}

TEST(shadow_dirty_rect_holds_every_pixel) {
    static uint8_t mem[W * H];
    gray_bmp b(k_dim, mem);
    draw_cache cache(default_allocator());
    for (const box_case& c : k_boxes) {
        for (int kind = 0; kind < 4; ++kind) {
            shadow_style s({fixed24_8(5) / 2, -3}, c.blur, kind < 2 ? 3 : 0, shadow_edge::cutout);
            if (kind & 1) s = s.as_inset();
            const rounded_rectangle_edges box(c.r, c.radius);
            const auto other = transform(box, k_plain);
            b.fill(b.bounds(), k_black);
            srect16 r;
            CHECK(kind < 2 ? shadow_dirty_rect(box, s, &r) : shadow_dirty_rect(other, s, &r));
            CHECK((kind < 2 ? draw::shadow(b, box, k_white, s, cache) : draw::shadow(b, other, k_white, s, cache)) == gfx_result::success);
            bool ok = true;
            int x1 = W, x2 = -1;
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) {
                    if (mem[y * W + x] == 0) continue;
                    ok = ok && r.intersects(spoint16(int16_t(x), int16_t(y)));
                    if (x < x1) x1 = x;
                    if (x > x2) x2 = x;
                }
            }
            CHECK(ok);
            // and not many more
            if (!s.inset) CHECK(x1 - r.x1 <= 3 + c.blur / 2 && r.x2 - x2 <= 3 + c.blur / 2);
        }
    }
    srect16 r;
    CHECK(!shadow_dirty_rect(srect16(0, 0, 9, 9), shadow_style({0, 0}, 4, -5), &r));
}

TEST(shadow_clip_shapes) {
    gray_bmp a(k_dim, g_1), b(k_dim, g_2);
    draw_cache cache(default_allocator());
    const srect16 r(40, 30, 119, 79);
    const auto window = clip_to(ellipse_edges(srect16(20, 20, 100, 100)));
    static uint8_t clip[W * H];
    gray_bmp cb(k_dim, clip);
    cb.fill(cb.bounds(), k_black);
    CHECK(draw::filled_ellipse(cb, srect16(20, 20, 100, 100), k_white) == gfx_result::success);
    for (int kind = 0; kind < 6; ++kind) {
        shadow_style s({3, 5}, 9, 0, shadow_edge::cutout);
        if (kind % 3 == 1) s.edge = shadow_edge::under;
        if (kind % 3 == 2) s = s.as_inset();
        const rounded_rectangle_edges box(r, 12);
        const auto other = transform(box, k_plain);
        clear(g_1);
        clear(g_2);
        CHECK((kind < 3 ? draw::shadow(a, box, k_white, s, cache) : draw::shadow(a, other, k_white, s, cache)) == gfx_result::success);
        CHECK((kind < 3 ? draw::shadow(b, box, k_white, s, cache, window) : draw::shadow(b, other, k_white, s, cache, window)) == gfx_result::success);
        int most = 0;
        for (int i = 0; i < W * H; ++i) {
            // (the rows' way of stopping under the shape leaves a pixel more at its corners than the rasterizer's)
            if (kind == 1 && r.intersects(spoint16(int16_t(i % W), int16_t(i / W)))) continue;
            const int d = math::abs(int(g_2[i]) - int(helpers::div255(uint32_t(g_1[i]) * clip[i])));
            if (d > most) most = d;
        }
        CHECK(most <= 1);
    }
}

TEST(shadow_paints_and_destinations) {
    // gradients and textures, whose tables share the cache; a 565 and a 1-bit
    // destination, and one with an empty shape
    draw_cache cache(default_allocator());
    const srect16 r(40, 30, 119, 79);
    const shadow_style s({2, 4}, 10);
    static const gradient_stop<rgb24> stops[] = {{0, rgb24(255, 0, 0)}, {1, rgb24(0, 0, 255)}};
    const linear_gradient ramp(spoint16(20, 0), spoint16(140, 0), stops);
    bitmap<rgb24> b(k_dim, g_1), c(k_dim, g_2);
    for (int way = 0; way < 2; ++way) {
        const auto draw = [&](bitmap<rgb24>& d, draw_cache& m) {
            d.fill(d.bounds(), rgb24(0, 0, 0));
            return way == 0 ? draw::shadow(d, r, ramp, 8, s, m) : draw::shadow(d, transform(rounded_rectangle_edges(r, 8), k_plain), ramp, s, m);
        };
        CHECK(draw(b, cache) == gfx_result::success);
        CHECK(draw(c, cache) == gfx_result::success);
        CHECK_EQ(memcmp(g_1, g_2, W * H * 3), 0);
        rgb24 left, right;
        CHECK(b.point(point16(36, 55), &left) == gfx_result::success);
        CHECK(b.point(point16(124, 55), &right) == gfx_result::success);
        CHECK(left.channel<0>() > left.channel<2>());
        CHECK(right.channel<2>() > right.channel<0>());
    }
    bitmap<gsc_pixel<1>> mono(k_dim, g_1);
    mono.fill(mono.bounds(), gsc_pixel<1>(uint8_t(1)));
    CHECK(draw::shadow(mono, r, dither(rgba_pixel<32>(0, 0, 0, 160)), 8, s, cache) == gfx_result::success);
    CHECK(draw::shadow(mono, r, rgba_pixel<32>(0, 0, 0, 0), 8, s, cache) == gfx_result::success);
    const geometry nothing(default_allocator());
    CHECK(draw::shadow(mono, nothing, k_white, s, cache) == gfx_result::success);
    // off the edges, and far off
    gray_bmp e(k_dim, g_1);
    CHECK(draw::shadow(e, srect16(-300, -300, 400, 400), k_white, 50, s, cache) == gfx_result::success);
    CHECK(draw::shadow(e, srect16(-32768, -32768, 32767, 32767), k_white, 50, s, cache) == gfx_result::success);
    CHECK(draw::shadow(e, srect16(30000, 30000, 32767, 32767), k_white, 50, shadow_style({0, 0}, 1000, 100)) == gfx_result::success);
}

// drawn whole, a shadow is what one with nothing on top of it is: the parts that stop at
// the shape are the same outside it, and there's more inside
TEST(shadow_whole_and_like_lvgl) {
    const rounded_rectangle_edges box(srect16(40, 30, 110, 80), 9);
    const shadow_style style({0, 4}, 8);
    shadow_style whole = style;
    whole.edge = shadow_edge::whole;
    static_draw_cache<4096> cache;
    clear(g_1);
    clear(g_2);
    gray_bmp a(k_dim, g_1), b(k_dim, g_2);
    CHECK(draw::shadow(a, box, k_white, whole, cache) == gfx_result::success);
    CHECK(draw::shadow(b, box, k_white, style, cache) == gfx_result::success);
    bool same = true;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) same = same && ((x >= 40 && x <= 110 && y >= 30 && y <= 80) || g_1[y * W + x] == g_2[y * W + x]);
    }
    CHECK(same);
    CHECK_EQ(int(g_1[55 * W + 75]), 255);
    CHECK_EQ(int(g_2[55 * W + 75]), 0);
    // by way of the mask too, and in a clip shape
    clear(g_2);
    CHECK(draw::shadow(b, transform(box, k_plain), k_white, whole, cache) == gfx_result::success);
    CHECK(most_apart(g_1, g_2) <= 6);
    const ellipse_edges hole(srect16(50, 35, 100, 75));
    clear(g_2);
    CHECK(draw::shadow(b, box, k_white, whole, cache, clip_to(hole)) == gfx_result::success);
    CHECK(g_2[55 * W + 75] == 255 && g_2[32 * W + 42] == 0);
    constexpr shadow_style lv = shadow_style::like_lvgl(16, {1, 2}, 3), clear_box = shadow_style::like_lvgl(16, {1, 2}, 3, false);
    static_assert(lv.blur.raw == 5 * 256 && lv.spread.raw == 3 * 256 && lv.edge == shadow_edge::under && clear_box.edge == shadow_edge::cutout);
}

TEST(shadow_output_images) {
    bitmap<rgb24> b(k_dim, g_1);
    draw_cache cache(default_allocator());
    b.fill(b.bounds(), rgb24(214, 222, 232));
    const rgb24 face(255, 255, 255);
    const rgba_pixel<32> shade(0, 0, 0, 96);
    const srect16 one(14, 12, 69, 35), two(90, 12, 145, 35), three(14, 50, 69, 73);
    CHECK(draw::shadow(b, one, shade, 6, shadow_style({0, 3}, 10), cache) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(b, one, face, 6, cache) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(b, two, face, 6, cache) == gfx_result::success);
    CHECK(draw::shadow(b, two, shade, 6, shadow_style({0, 2}, 6).as_inset(), cache) == gfx_result::success);
    CHECK(draw::shadow(b, three, shade, 6, shadow_style({0, 3}, 10, 0, shadow_edge::cutout), cache) == gfx_result::success);
    CHECK(draw::filled_rounded_rectangle(b, three, rgba_pixel<32>(60, 120, 250, 90), 6, cache) == gfx_result::success);
    CHECK(draw::shadow(b, ellipse_edges(srect16(95, 48, 140, 75)), shade, shadow_style({3, 5}, 5), cache) == gfx_result::success);
    CHECK(draw::filled_ellipse(b, srect16(95, 48, 140, 75), face, cache) == gfx_result::success);
    static const spoint16 star[] = {{42, 82}, {46, 93}, {58, 93}, {48, 100}, {52, 112}, {42, 105}, {32, 112}, {36, 100}, {26, 93}, {38, 93}};
    geometry g(default_allocator());
    CHECK(g.polygon(const_spath16(10, star)) == gfx_result::success);
    CHECK(draw::shadow(b, g, shade, shadow_style({2, 3}, 5), cache) == gfx_result::success);
    CHECK(draw::rasterize(b, g, rgb24(250, 190, 40), fill_rule::non_zero, cache) == gfx_result::success);
    const auto ring = stroke(g, stroke_style(3));
    const auto moved = transform(ring, matrix::create_translate(75, 0));
    CHECK(draw::shadow(b, moved, shade, shadow_style({2, 3}, 5), cache) == gfx_result::success);
    CHECK(draw::rasterize(b, moved, rgb24(60, 90, 200), fill_rule::non_zero, cache) == gfx_result::success);
    CHECK(test::write_bmp("shadow.bmp", W, H, [&](int x, int y) {
        rgb24 c;
        (void)b.point(point16(uint16_t(x), uint16_t(y)), &c);
        return 0xFF000000u | (uint32_t(c.channel<0>()) << 16) | (uint32_t(c.channel<1>()) << 8) | uint32_t(c.channel<2>());
    }));
}
