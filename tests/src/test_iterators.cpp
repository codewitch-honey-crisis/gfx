// iterators and ranges: array_view, range, index_iterator, bitmap pixel and
// row iterators, palette_entries, and standard library interop
#include <gfx.hpp>

#include "test_harness.hpp"

#ifdef GFX_STL_ITERATORS
#include <algorithm>
#endif

using namespace gfx;

TEST(iter_array_view) {
    int a[5] = {1, 2, 3, 4, 5};
    array_view<int> v(a);
    CHECK_EQ(v.size(), 5u);
    CHECK(!v.empty());
    int sum = 0;
    for (int x : v) sum += x;
    CHECK_EQ(sum, 15);
    v[2] = 30;
    CHECK_EQ(a[2], 30);
    const array_view<const int> c = v;  // mutable converts to read-only
    CHECK_EQ(c[2], 30);
    CHECK_EQ(v.subview(3).size(), 2u);
    CHECK_EQ(v.subview(3)[0], 4);
    CHECK_EQ(v.subview(1, 2).size(), 2u);
    CHECK_EQ(v.subview(9).size(), 0u);  // cut to what the view holds
    CHECK(array_view<int>().empty());

    // paths are array_views of points
    spoint16 pts[3] = {{1, 2}, {5, -1}, {3, 7}};
    spath16 p(pts);
    CHECK_EQ(p.size(), 3u);
    CHECK(p.begin() == pts && p.end() == pts + 3);
    CHECK(p.bounds() == srect16(1, -1, 5, 7));
    const_spath16 cp = p;
    CHECK_EQ(cp[1].x, 5);

    // rect split into an array_view
    srect16 parts[4];
    CHECK_EQ(srect16(0, 0, 9, 9).split(srect16(3, 3, 6, 6), array_view<srect16>(parts)), 4u);
}

TEST(iter_index_iterator) {
    struct sq {
        int operator()(size_t i) const { return int(i * i); }
    };
    using it = index_iterator<sq>;
    range<it> r(it(sq{}, 0), it(sq{}, 6));
    CHECK_EQ(r.size(), 6u);
    CHECK_EQ(r[5], 25);
    int sum = 0;
    for (int x : r) sum += x;
    CHECK_EQ(sum, 0 + 1 + 4 + 9 + 16 + 25);
    it a = r.begin();
    a += 4;
    CHECK_EQ(*a, 16);
    CHECK_EQ(*(a - 1), 9);
    CHECK_EQ(a[-2], 4);
    CHECK(a > r.begin() && a < r.end() && a != r.begin());
    CHECK_EQ(r.end() - a, 2);
    CHECK_EQ(*--a, 9);
    CHECK_EQ(*a++, 9);
    CHECK_EQ(*a, 16);
}

// every pixel through the stepping iterator, both directions, against point(),
// on padded rows and sub-byte pixels
template <typename P, size_t RowAlignment>
static bool walk_matches(uint16_t w, uint16_t h) {
    using bmp_t = bitmap<P, palette_none<P>, RowAlignment>;
    uint8_t buf[512] = {0};
    if (bmp_t::sizeof_buffer(size16(w, h)) > sizeof(buf)) return false;
    bmp_t b(size16(w, h), buf);
    uint32_t v = 7;
    for (auto px : b.pixels()) {
        px = P::from_logical(typename P::int_type(v));  // masked to the pixel's bits
        v = v * 2654435761u + 3;
    }
    bool ok = true;
    size_t i = 0;
    for (P px : b.cpixels()) {
        ok = ok && px == b.point(point16(uint16_t(i % w), uint16_t(i / w)));
        ++i;
    }
    ok = ok && i == size_t(w) * h;
    // backwards, wrapping rows the other way
    auto it = b.cpixels().end();
    for (size_t j = size_t(w) * h; j-- > 0;) {
        --it;
        ok = ok && *it == b.point(point16(uint16_t(j % w), uint16_t(j / w)));
    }
    ok = ok && it == b.cpixels().begin();
    // jumps
    auto r = b.cpixels();
    for (size_t j = 0; j < r.size(); j += 3) ok = ok && r[j] == r.begin()[ptrdiff_t(j)];
    // rows
    size_t y = 0;
    for (auto row : b.rows()) {
        size_t x = 0;
        ok = ok && row.size() == w;
        for (P px : row) ok = ok && px == b.point(point16(uint16_t(x++), uint16_t(y)));
        ++y;
    }
    ok = ok && y == h && b.rows().size() == h;
    return ok;
}

TEST(iter_bitmap_pixels_and_rows) {
    CHECK((walk_matches<rgb_pixel<16>, 0>(7, 5)));
    CHECK((walk_matches<rgb_pixel<24>, 4>(5, 4)));  // padded rows
    CHECK((walk_matches<gsc_pixel<4>, 0>(5, 3)));   // rows run on mid-byte
    CHECK((walk_matches<gsc_pixel<4>, 1>(5, 3)));   // rows start on bytes
    CHECK((walk_matches<gsc_pixel<1>, 0>(13, 7)));
    CHECK((walk_matches<gsc_pixel<1>, 2>(13, 7)));

    // writing a row through its range touches only that row
    static_bitmap<gsc_pixel<8>, 4, 3> b;
    b.clear(b.bounds());
    for (auto px : b.rows()[1]) px = gsc_pixel<8>(9);
    size_t nines = 0;
    for (gsc_pixel<8> px : b.cpixels()) nines += px.channel<0>() == 9;
    CHECK_EQ(nines, 4u);
    CHECK_EQ(b.point(point16(3, 1)).channel<0>(), 9);
    CHECK_EQ(b.point(point16(0, 2)).channel<0>(), 0);
}

TEST(iter_palette_entries) {
    using pal_t = ega_palette<rgb_pixel<24>>;
    pal_t pal;
    auto e = palette_entries(pal);
    CHECK_EQ(e.size(), 16u);
    size_t i = 0;
    bool ok = true;
    for (rgb_pixel<24> c : e) {
        rgb_pixel<24> m;
        ok = ok && pal.map(indexed_pixel<4>(uint8_t(i++)), &m) == gfx_result::success && m == c;
    }
    CHECK(ok);
    CHECK_EQ(i, 16u);
    CHECK(e[15] == rgb_pixel<24>(0xFF, 0xFF, 0xFF));
}

TEST(iter_containers) {
    // the members that a standard container has
    int a[5] = {1, 2, 3, 4, 5};
    const array_view<int> v(a);
    CHECK_EQ(v.front(), 1);
    CHECK_EQ(v.back(), 5);
    CHECK(v.cbegin() == a && v.cend() == a + 5);
    array_view<int>::value_type total = 0;
    for (array_view<int>::const_iterator i = v.cbegin(); i != v.cend(); ++i) total += *i;
    CHECK_EQ(total, 15);

    static_bitmap<gsc_pixel<8>, 3, 2> b;
    uint8_t k = 0;
    for (auto px : b.pixels()) px = gsc_pixel<8>(k++);
    CHECK_EQ(b.cpixels().front().channel<0>(), 0);
    CHECK_EQ(b.cpixels().back().channel<0>(), 5);
    CHECK_EQ(b.pixels().cbegin()[2].channel<0>(), 2);
    CHECK_EQ(b.rows().front().size(), 3u);
    CHECK_EQ(b.rows().back()[0].operator gsc_pixel<8>().channel<0>(), 3);

    // -> where dereferencing gives a value, as well as where it's a pointer
    CHECK_EQ(b.cpixels().begin()->channel<0>(), 0);
    CHECK_EQ((b.crows().begin() + 1)->front().channel<0>(), 3);
    decltype(b.cpixels().begin()) nowhere;
    nowhere = b.cpixels().begin() + 4;
    CHECK_EQ(nowhere->channel<0>(), 4);

    // a path as the anti-aliased draws take it, over any points
    const spoint16 pts[3] = {{1, 2}, {5, -1}, {3, 7}};
    const coord_path p(pts);
    CHECK(!p.empty() && coord_path().empty());
    int32_t xs = 0;
    for (const coord_point& at : p) xs += at.x.raw;
    CHECK_EQ(xs, 9 * 256);
    CHECK_EQ(p.begin()->y.raw, 2 * 256);
    CHECK_EQ(p.back().y.raw, 7 * 256);
    CHECK_EQ(p.end() - p.begin(), 3);
}

namespace {
struct link {
    int value;
    link* next;
};
class link_iterator final : public forward_iterator_base<link_iterator, link> {
    link* m_at;

   public:
    link_iterator() : m_at(nullptr) {}
    explicit link_iterator(link* at) : m_at(at) {}
    link& deref() const { return *m_at; }
    void increment() { m_at = m_at->next; }
    bool equals(const link_iterator& rhs) const { return m_at == rhs.m_at; }
};
}  // namespace

TEST(iter_forward) {
    link c{3, nullptr}, b{2, &c}, a{1, &b};
    const range<link_iterator> r{link_iterator(&a), link_iterator()};
    CHECK_EQ(r.size(), 3u);  // (it counts them)
    CHECK(!r.empty());
    CHECK_EQ(r.front().value, 1);
    int sum = 0;
    for (link& l : r) sum += l.value;
    CHECK_EQ(sum, 6);
    link_iterator i = r.begin();
    CHECK_EQ(i++->value, 1);
    CHECK_EQ((*i).value, 2);
    CHECK_EQ((++i)->value, 3);
    CHECK(++i == r.end() && i != r.begin());
}

#ifdef GFX_STL_ITERATORS
TEST(iter_stl_interop) {
    // sort a bitmap's pixels in place through proxies
    static_bitmap<gsc_pixel<8>, 5, 4> b;
    uint8_t v = 200;
    for (auto px : b.pixels()) px = gsc_pixel<8>(v -= 9);
    auto r = b.pixels();
    std::sort(r.begin(), r.end(), [](gsc_pixel<8> a, gsc_pixel<8> c) { return a.channel<0>() < c.channel<0>(); });
    CHECK(std::is_sorted(b.cpixels().begin(), b.cpixels().end(), [](gsc_pixel<8> a, gsc_pixel<8> c) { return a.channel<0>() < c.channel<0>(); }));
    CHECK_EQ(b.point(point16(0, 0)).channel<0>(), 200 - 9 * 20);
    // sub-byte too
    uint8_t buf[8] = {0};
    bitmap<gsc_pixel<4>> g(size16(5, 3), buf);
    uint8_t k = 0;
    for (auto px : g.pixels()) px = gsc_pixel<4>(uint8_t((k += 7) & 15));
    std::reverse(g.pixels().begin(), g.pixels().end());
    std::sort(g.pixels().begin(), g.pixels().end(), [](gsc_pixel<4> a, gsc_pixel<4> c) { return a.channel<0>() < c.channel<0>(); });
    CHECK(std::is_sorted(g.cpixels().begin(), g.cpixels().end(), [](gsc_pixel<4> a, gsc_pixel<4> c) { return a.channel<0>() < c.channel<0>(); }));
    // count and find
    CHECK_EQ(std::count(b.cpixels().begin(), b.cpixels().end(), gsc_pixel<8>(200 - 9 * 20)), 1);
    const ega_palette<rgb_pixel<24>> ega;  // the range points at it, so it must outlive the range
    const auto pal = palette_entries(ega);
    CHECK_EQ(std::find(pal.begin(), pal.end(), rgb_pixel<24>(0xFF, 0xFF, 0xFF)) - pal.begin(), 15);
    // path points with a standard algorithm
    spoint16 pts[3] = {{1, 2}, {5, -1}, {3, 7}};
    spath16 p(pts);
    CHECK_EQ(std::max_element(p.begin(), p.end(), [](spoint16 a, spoint16 c) { return a.y < c.y; })->y, 7);
    // a forward iterator
    link c{3, nullptr}, d{2, &c}, e{1, &d};
    CHECK(std::find_if(link_iterator(&e), link_iterator(), [](const link& l) { return l.value == 2; }) == link_iterator(&d));
    CHECK_EQ(std::distance(link_iterator(&e), link_iterator()), 3);
}
#endif
