// phase 1: positioning
#include <gfx.hpp>

#include "test_harness.hpp"

using namespace gfx;

// copy vs in place, all at compile time
static_assert(srect16(0, 0, 9, 9).offset(2, 3) == srect16(2, 3, 11, 12));
static_assert(spoint16(1, 1).offset(2, 2) == spoint16(3, 3));
static_assert(srect16(5, 5, 9, 9).inflate(1, 2) == srect16(4, 3, 10, 11));
static_assert(srect16(9, 9, 5, 5).inflate(1, 2) == srect16(10, 11, 4, 3));  // flipped keeps orientation
static_assert(srect16(9, 0, 0, 9).crop(srect16(2, 2, 5, 5)) == srect16(5, 2, 2, 5));
static_assert(srect16(9, 9, 0, 0).normalize() == srect16(0, 0, 9, 9));
static_assert(srect16(0, 0, 3, 3).merge(srect16(10, 10, 5, 5)) == srect16(0, 0, 10, 10));
static_assert(srect16(0, 0, 3, 3).center(srect16(0, 0, 9, 9)) == srect16(3, 3, 6, 6));
static_assert(srect16(9, 0, 0, 0).delta_x() == -1 && srect16(0, 0, 9, 0).delta_x() == 1);
static_assert(ssize16(3, 4).flip() == ssize16(4, 3));
static_assert(size16(10, 20).bounds() == rect16(0, 0, 9, 19));

TEST(positioning_in_place_returns_self) {
    srect16 r(0, 0, 4, 4);
    srect16& ref = r.offset_in_place(1, 1).inflate_in_place(1, 1);
    CHECK(&ref == &r);
    CHECK(r == srect16(0, 0, 6, 6));
    spoint16 p(1, 2);
    p.offset_in_place(spoint16(3, 4));
    CHECK(p == spoint16(4, 6));
    srect16 f(1, 2, 3, 4);
    f.flip_all_in_place();
    CHECK(f == srect16(3, 4, 1, 2));
}

TEST(positioning_split) {
    const srect16 outer(0, 0, 9, 9);
    srect16 parts[4];
    const size_t n = outer.split(srect16(3, 3, 6, 6), 4, parts);
    CHECK_EQ(n, 4u);
    // the pieces plus the hole cover the outer rect exactly once
    size_t area = 16;
    for (size_t i = 0; i < n; ++i) area += parts[i].area();
    CHECK_EQ(area, outer.area());
    for (size_t i = 0; i < n; ++i) {
        CHECK(!parts[i].intersects(srect16(3, 3, 6, 6)));
        for (size_t j = i + 1; j < n; ++j) CHECK(!parts[i].intersects(parts[j]));
    }
}

TEST(positioning_32bit) {
    srect32 r(0, 0, 99999, 99999);
    r.offset_in_place(100000, -5);
    CHECK_EQ(r.x1, 100000);
    CHECK_EQ(r.y1, -5);
    CHECK_EQ(r.width(), 100000);
    const spoint16 small = (spoint16)spoint32(12, -7);
    CHECK(small == spoint16(12, -7));
}

TEST(positioning_paths) {
    spoint16 pts[] = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    spath16 path(pts);  // size from the array
    CHECK_EQ(path.size(), 4u);
    CHECK(path.bounds() == srect16(0, 0, 10, 10));
    CHECK(path.intersects(spoint16(5, 5), true));
    CHECK(!path.intersects(spoint16(5, 5), false));  // not on an edge
    CHECK(path.intersects(spoint16(10, 5)));          // on an edge
    CHECK(!path.intersects(spoint16(11, 5), true));
    path.offset_in_place(1, 2);
    CHECK(pts[0] == spoint16(1, 2));  // the view changed the caller's points
    const_spath16 view = path;        // mutable converts to const
    CHECK(view.bounds() == srect16(1, 2, 11, 12));
    static const spoint16 table[] = {{0, 0}, {3, 4}};
    const_spath16 ro(table);  // read-only data needs no const_cast
    CHECK_EQ(ro.dimensions().width, 4);
#ifndef GFX_NO_FLOATING_POINT
    pointr fp[] = {{1, 2}, {3, 4}};
    pathr pf(fp);
    pf.scale_in_place(2);
    CHECK(fp[1] == pointr(6, 8));
#endif
}
