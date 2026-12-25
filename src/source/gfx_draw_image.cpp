#include <string.h>

#include <gfx_draw_image.hpp>
namespace gfx {
namespace helpers {
srect16 image_strip_reach(const image_strip& strip, const matrix& forward, const srect16& all) {
    const matrix& p = forward;
    const uint32_t most = (math::uabs(p.a.raw) | math::uabs(p.b.raw) | math::uabs(p.c.raw) | math::uabs(p.d.raw)) >> 16;
    if (most >= 64) return all;  // (the corners could overflow)
    const raster_xform x(p);
    const int32_t h = int32_t(strip.size.height) * raster_one;
    const int32_t top = strip.from < 0 ? 0 : strip.from >> 8, bottom = strip.to >> 8 > h ? h : strip.to >> 8;
    int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    for (int i = 0; i < 4; ++i) {
        int32_t u, v;
        x.map((i & 1) != 0 ? int32_t(strip.size.width) * raster_one : 0, (i & 2) != 0 ? bottom : top, &u, &v);
        if (i == 0 || u < x1) x1 = u;
        if (i == 0 || u > x2) x2 = u;
        if (i == 0 || v < y1) y1 = v;
        if (i == 0 || v > y2) y2 = v;
    }
    // (and a pixel for rounding, another for the edges)
    auto within = [](int32_t v, int32_t slack, int16_t lo, int16_t hi) {
        v = (v >> raster_shift) + slack;
        return v < lo ? lo : v > hi ? hi : int16_t(v);
    };
    return srect16(within(x1, -2, all.x1, all.x2), within(y1, -2, all.y1, all.y2), within(x2, 2, all.x1, all.x2), within(y2, 2, all.y1, all.y2));
}
image_strips::image_strips(allocator& alloc, size16 size)
    : m_alloc(alloc), m_memory(nullptr), m_size(0), m_window(), m_first(0), m_next(0), m_rows(0), m_overlap(0), m_channels(0), m_scratch(0),
      m_strip{nullptr, 0, rect16(0, 0, 0, 0), size, -0x7FFFFFFF - 1, 0} {}
image_strips::~image_strips() {
    if (m_memory != nullptr) m_alloc.deallocate(m_alloc.state, m_memory, m_size);
}
bool image_strips::reserve(const rect16& window, uint8_t channels, uint16_t block_height, uint8_t overlap, size_t scratch) {
    m_window = window;
    m_channels = channels;
    m_overlap = overlap;
    m_first = m_next = window.y1;
    const uint32_t stride = uint32_t(window.width()) * channels, least = (block_height == 0 ? 1u : block_height) + 2u * overlap;
    // rows that come one at a time are drawn 16 at a time, if there's room
    uint32_t rows = (block_height < 16 ? 16u : block_height) + 2u * overlap;
    for (;; rows = least) {
        if (rows > window.height()) rows = window.height();
        const uint32_t held = (stride * rows + 15u) & ~uint32_t(15), total = held + uint32_t(scratch);
        if (stride <= 0x7FFFFFFFu / rows && size_t(total) == total) {
            m_size = size_t(total);
            m_memory = static_cast<uint8_t*>(m_alloc.allocate(m_alloc.state, m_size, max_align));
        }
        if (m_memory != nullptr || rows <= least) break;
    }
    m_rows = rows;
    m_scratch = scratch;
    m_strip.data = m_memory;
    m_strip.stride = size_t(stride);
    return m_memory != nullptr;
}
gfx_result image_strips::flush(bool last) {
    m_strip.held = rect16(m_window.x1, uint16_t(m_first), m_window.x2, uint16_t(m_next - 1));
    m_strip.to = last ? int32_t(0x7FFFFFFF) : int32_t((m_next - m_overlap) << 16);
    const gfx_result r = draw_strip();
    if (r != gfx_result::success || last) return r;
    // what the next one's first rows reach back to
    const uint32_t keep = m_next - 2u * m_overlap;
    memmove(m_memory, m_memory + size_t(keep - m_first) * m_strip.stride, size_t(m_next - keep) * m_strip.stride);
    m_first = keep;
    m_strip.from = m_strip.to;
    return r;
}
void image_strips::put(const image_block& b, const rect16& part, uint32_t y) {
    const size_t n = size_t(b.format), width = size_t(part.width());
    const uint8_t* s = b.data + size_t(y - b.bounds.y1) * b.stride + size_t(part.x1 - b.bounds.x1) * n;
    uint8_t* d = m_memory + size_t(y - m_first) * m_strip.stride + size_t(part.x1 - m_window.x1) * m_channels;
    if (n == m_channels) {
        memcpy(d, s, width * n);
        return;
    }
    // gray
    for (size_t i = 0; i < width; ++i, d += 3) d[0] = d[1] = d[2] = s[i];
}
gfx_result image_strips::block(const image_block& b) {
    const rect16 c = b.bounds.crop(m_window);
    gfx_result r = gfx_result::success;
    if (c.x1 == m_window.x1 && c.x2 == m_window.x2) {
        for (uint32_t y = c.y1; y <= c.y2; ++y) {
            if (m_next - m_first == m_rows) r = flush(false);
            if (r != gfx_result::success) return r;
            put(b, c, y);
            ++m_next;
        }
    } else {
        if (c.x1 == m_window.x1 && m_next - m_first + c.height() > m_rows) r = flush(false);
        if (r != gfx_result::success) return r;
        for (uint32_t y = c.y1; y <= c.y2; ++y) put(b, c, y);
        if (c.x2 != m_window.x2) return r;
        m_next = uint32_t(c.y2) + 1u;
    }
    return m_next == uint32_t(m_window.y2) + 1u ? flush(true) : r;
}

void image_window(const matrix& inverse, size16 size, const srect16& area, resample_mode interpolation, rect16* out_window, uint8_t* out_overlap) {
    paint_mapper map;
    map.set(inverse);
    // (as texture_context chooses)
    const bool shift = map.is_translation() && (map.e & 0xFFFF) == 0 && (map.f & 0xFFFF) == 0;
    const bool cubic = interpolation == resample_mode::automatic || interpolation == resample_mode::bicubic;
    *out_overlap = shift || interpolation == resample_mode::nearest ? uint8_t(0) : cubic && map.max_step() <= 65536u ? uint8_t(2) : uint8_t(1);
    int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    for (int i = 0; i < 4; ++i) {
        int32_t u, v;
        map.at((i & 1) != 0 ? area.x2 : area.x1, (i & 2) != 0 ? area.y2 : area.y1, &u, &v);
        u >>= 16;
        v >>= 16;
        if (i == 0 || u < x1) x1 = u;
        if (i == 0 || u > x2) x2 = u;
        if (i == 0 || v < y1) y1 = v;
        if (i == 0 || v > y2) y2 = v;
    }
    const int32_t more = *out_overlap == 0 && shift ? 0 : *out_overlap + 1, w = size.width, h = size.height;
    auto within = [](int32_t v, int32_t n) { return uint16_t(v < 0 ? 0 : v >= n ? n - 1 : v); };
    *out_window = rect16(within(x1 - more, w), within(y1 - more, h), within(x2 + more, w), within(y2 + more, h));
}
bool image_upright(size16 size, const matrix& xform, const int32_t* corners, srect16* out_bounds, rotation* out_rotation, bool* out_exact) {
    // what's off the axes has to move the picture's far edge under 1/64 pixel
    auto none = [](fixed16_16 v, uint16_t length) { return math::uabs(v.raw) <= 1023u / (length == 0 ? 1u : length); };
    unsigned turn;
    if (none(xform.b, size.width) && none(xform.c, size.height)) {
        // (mirrored: left to right, and that turned upside down is top to bottom)
        turn = xform.a.raw > 0 ? (xform.d.raw > 0 ? 0 : 6) : (xform.d.raw > 0 ? 4 : 2);
    } else if (none(xform.a, size.width) && none(xform.d, size.height)) {
        turn = xform.c.raw < 0 ? (xform.b.raw > 0 ? 1 : 5) : (xform.b.raw > 0 ? 7 : 3);
    } else {
        return false;
    }
    int32_t v[4];
    *out_exact = true;
    for (int i = 0; i < 4; ++i) {
        if (corners[i] < -32767 * raster_one || corners[i] > 32767 * raster_one) return false;
        v[i] = (corners[i] + raster_one / 2) >> raster_shift;
        const int32_t off = corners[i] - v[i] * raster_one;
        if (off < -4 || off > 4) *out_exact = false;
    }
    const int32_t x1 = v[0] < v[2] ? v[0] : v[2], x2 = v[0] < v[2] ? v[2] : v[0], y1 = v[1] < v[3] ? v[1] : v[3], y2 = v[1] < v[3] ? v[3] : v[1];
    if (x1 == x2 || y1 == y2 || x2 - x1 > 32767 || y2 - y1 > 32767) return false;
    *out_bounds = srect16(int16_t(x1), int16_t(y1), int16_t(x2 - 1), int16_t(y2 - 1));
    *out_rotation = rotation(turn);
    return true;
}
size16 image_shrunk(size16 size, const matrix& xform, resample_mode interpolation) {
    if (interpolation == resample_mode::nearest) return size;
    auto shrink = [](uint16_t n, int32_t a, int32_t b) {
        const uint32_t x = math::uabs(a), y = math::uabs(b);
        if (x >= 65536u || y >= 65536u) return n;
        // the length of (a, b)
        const uint32_t s = uint32_t(math::isqrt((x >> 1) * (x >> 1) + (y >> 1) * (y >> 1))) * 2u;
        if (s >= 65400u) return n;  // (as good as whole)
        const uint32_t v = (uint32_t(n) * s + 32768u) >> 16;
        return uint16_t(v == 0 ? 1 : v);
    };
    return size16(shrink(size.width, xform.a.raw, xform.b.raw), shrink(size.height, xform.c.raw, xform.d.raw));
}
matrix image_placement(size16 size, size16 shrunk, const coord_point& location) {
    const int32_t sx = int32_t((uint32_t(size.width) << 16) / shrunk.width), sy = int32_t((uint32_t(size.height) << 16) / shrunk.height);
    return matrix::from_raw(sx, 0, 0, sy, 0, 0) * matrix::create_translate(location.x, location.y);
}
matrix image_landing(size16 picture, size16 size, rotation rot, spoint16 location) {
    const int32_t sx = int32_t((uint32_t(size.width) << 16) / picture.width), sy = int32_t((uint32_t(size.height) << 16) / picture.height);
    const int32_t w = int32_t(size.width) * 65536, h = int32_t(size.height) * 65536, x = int32_t(location.x) * 65536, y = int32_t(location.y) * 65536;
    const bool flip = (uint8_t(rot) & 4u) != 0;
    // (mirrored first, left to right)
    const int32_t a = flip ? -sx : sx, e = flip ? w : 0;
    switch (uint8_t(rot) & 3u) {
        case 0: return matrix::from_raw(a, 0, 0, sy, x + e, y);
        case 1: return matrix::from_raw(0, a, -sy, 0, x + h, y + e);
        case 2: return matrix::from_raw(-a, 0, 0, -sy, x + w - e, y + h);
        default: return matrix::from_raw(0, -a, sy, 0, x, y + w - e);
    }
}
bool image_extent(const matrix& xform, size16 size, srect16* in_out_area) {
    const raster_xform x(xform);
    int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    for (int i = 0; i < 4; ++i) {
        int32_t u, v;
        x.map((i & 1) != 0 ? int32_t(size.width) * raster_one : 0, (i & 2) != 0 ? int32_t(size.height) * raster_one : 0, &u, &v);
        if (i == 0 || u < x1) x1 = u;
        if (i == 0 || u > x2) x2 = u;
        if (i == 0 || v < y1) y1 = v;
        if (i == 0 || v > y2) y2 = v;
    }
    const srect16 b(coord_pixel(x1), coord_pixel(y1), coord_pixel(x2 - 1), coord_pixel(y2 - 1));
    if (x2 <= x1 || y2 <= y1 || !b.intersects(*in_out_area)) return false;
    *in_out_area = in_out_area->crop(b);
    return true;
}
}  // namespace helpers
}  // namespace gfx
