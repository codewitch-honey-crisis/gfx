#include <gfx_draw_icon.hpp>
#include <gfx_font.hpp>
// GFX_ATOMIC_INCREMENT(p): adds 1 to the uint32_t at p in one step, and gives
// the new value (see gfx_font.hpp).
#ifndef GFX_ATOMIC_INCREMENT
// where it's an instruction or two, and on ESP-IDF, which supplies it for the
// chips that have no such instruction (S2, C3). Elsewhere the call could fail
// to link (AVR, ESP8266, Cortex-M0), and there are rarely threads.
#if (defined(__GCC_ATOMIC_INT_LOCK_FREE) && __GCC_ATOMIC_INT_LOCK_FREE == 2) || \
    (defined(ESP_PLATFORM) && !defined(ESP8266) && !defined(CONFIG_IDF_TARGET_ESP8266))
#define GFX_ATOMIC_INCREMENT(p) __atomic_add_fetch((p), 1u, __ATOMIC_RELAXED)
#elif defined(_MSC_VER)
#include <intrin.h>
#define GFX_ATOMIC_INCREMENT(p) uint32_t(_InterlockedIncrement(reinterpret_cast<volatile long*>(p)))
#else
#define GFX_ATOMIC_INCREMENT(p) (++*(p))
#endif
#endif
namespace gfx {
font_format detect_font(stream& source) {
    uint8_t b[8];
    if (!source.caps().read || !source.caps().seek || source.seek(0) != 0) return font_format::unknown;
    const size_t n = source.read(b, sizeof(b));
    (void)source.seek(0);
    if (n != sizeof(b)) return font_format::unknown;
    const uint32_t tag = uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
    switch (tag) {
        case 0x00010000u:  // TrueType
        case 0x74727565u:  // true
        case 0x4F54544Fu:  // OTTO
        case 0x74746366u:  // ttcf
            return font_format::ttf;
        case 0x774F4646u: return font_format::woff;
        case 0x774F4632u: return font_format::woff2;
        default: break;
    }
    if (b[0] == 'M' && b[1] == 'Z') return font_format::win;
    // a count of glyphs, then version 11
    if (tag != 0 && tag <= 0x110000u && b[4] == 0 && b[5] == 0 && b[6] == 0 && b[7] == 11) return font_format::vlw;
    // a bare .fnt starts with its version, then its size
    if (b[0] == 0 && (b[1] == 2 || b[1] == 3) && (b[2] | b[3] | b[4]) != 0 && b[5] == 0) return font_format::win;
    return font_format::unknown;
}
uint32_t font::next_id() {
    // (can't be the font's address: the next font made there would be taken for
    // this one by any cache still holding its glyphs)
    static uint32_t last = 0;
    return GFX_ATOMIC_INCREMENT(&last);
}

namespace helpers {
bool coverage_window::fetch(int32_t x, int32_t y) {
    if (status != gfx_result::success) return false;
    size_t w = size.width, rows = 1;
    int32_t x0 = 0;
    stride = coverage_stride(w, depth);
    if (stride <= capacity) {
        rows = capacity / stride;
    } else {
        // wider than the buffer: a piece of one row, on a byte boundary
        w = capacity * 8 / depth;
        x0 = int32_t(size_t(x) / w * w);
        if (size_t(x0) + w > size.width) w = size.width - size_t(x0);
        stride = coverage_stride(w, depth);
    }
    const int32_t y0 = int32_t(size_t(y) / rows * rows);
    int32_t y1 = y0 + int32_t(rows) - 1;
    if (y1 >= size.height) y1 = size.height - 1;
    held = rect16(uint16_t(x0), uint16_t(y0), uint16_t(size_t(x0) + w - 1), uint16_t(y1));
    status = load(context, held, buffer, stride);
    if (status != gfx_result::success) stride = 0;
    return status == gfx_result::success;
}
gfx_result glyph_source::point(point16 location, pixel_type* out_pixel) const {
    const icon_walk w = icon_locate(m_rotation, m_upright.width, m_upright.height, location.x, location.y);
    if (m_bits != nullptr) {
        *out_pixel = pixel_type(coverage_at(m_bits + size_t(w.sy) * m_stride, int(w.sx), m_depth));
    } else {
        *out_pixel = pixel_type(m_window->at(w.sx, w.sy));
        return m_window->status;
    }
    return gfx_result::success;
}
}  // namespace helpers

// ---- raster_font ----

namespace {
// raster sizes are held to this, so the scaling stays in 32 bits
constexpr int32_t k_max_size = 1024;
// v strike pixels at a size, 24.8 (floor)
int32_t scaled(int32_t v, fixed24_8 size, uint16_t height) { return math::floor_div<int32_t>(v * size.raw, int32_t(height)); }

struct native_reader final {
    const raster_font_decoder* decoder;
    size_t strike;
    const raster_glyph* glyph;
    static gfx_result load(const void* c, const rect16& window, uint8_t* out_rows, size_t stride) {
        const native_reader& r = *static_cast<const native_reader*>(c);
        return r.decoder->decode(r.strike, *r.glyph, window, out_rows, stride);
    }
};
// The glyph's coverage averaged over a box, whose edges are in 24.8. A box a
// pixel wide is bilinear interpolation, a wider one an area average.
uint8_t box(helpers::coverage_window& w, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    uint32_t sum = 0;
    const uint32_t bw = uint32_t(x1 - x0), bh = uint32_t(y1 - y0);
    for (int32_t y = y0 >> 8; y * 256 < y1; ++y) {
        const int32_t t = y * 256 > y0 ? y * 256 : y0, b = y * 256 + 256 < y1 ? y * 256 + 256 : y1;
        uint32_t row = 0;
        for (int32_t x = x0 >> 8; x * 256 < x1; ++x) {
            const uint32_t a = w.at(x, y);
            if (a == 0) continue;
            const int32_t l = x * 256 > x0 ? x * 256 : x0, r = x * 256 + 256 < x1 ? x * 256 + 256 : x1;
            row += a * uint32_t(r - l);
        }
        // the row's average with 4 more bits, so the sum of rows fits
        sum += (row * 16u + bw / 2u) / bw * uint32_t(b - t);
    }
    const uint32_t a = ((sum + bh / 2u) / bh + 8u) >> 4;
    return uint8_t(a > 255u ? 255u : a);
}
}  // namespace

const raster_font_decoder* raster_font::decoder(size_t table, size_t* out_strike) const {
    for (size_t i = 0; i < m_count; ++i) {
        const size_t n = m_decoders[i]->strikes();
        if (table < n) {
            *out_strike = table;
            return m_decoders[i];
        }
        table -= n;
    }
    return nullptr;
}
size_t raster_font::sizes() const {
    size_t n = 0;
    for (size_t i = 0; i < m_count; ++i) n += m_decoders[i]->strikes();
    return n;
}
fixed24_8 raster_font::size_at(size_t index) const {
    size_t s;
    const raster_font_decoder* d = decoder(index, &s);
    return d == nullptr ? fixed24_8() : fixed24_8(d->strike(s).height);
}
bool raster_font::choose(fixed24_8 size, size_t* out_table, raster_strike* out_strike, fixed24_8* out_size) const {
    if (size.raw > k_max_size * 256) size.raw = k_max_size * 256;
    if (size.raw < 256) size.raw = 256;
    bool any = false;
    size_t table = 0;
    int32_t best = 0;
    for (size_t i = 0; i < m_count; ++i) {
        const size_t n = m_decoders[i]->strikes();
        for (size_t s = 0; s < n; ++s, ++table) {
            const raster_strike k = m_decoders[i]->strike(s);
            if (k.height == 0 || k.height > k_max_size) continue;
            // how far off it is; with resampling, any larger one beats any smaller
            int32_t off = int32_t(k.height) * 256 - size.raw;
            if (off < 0) off = m_interpolation == resample_mode::none ? -off : -off + k_max_size * 256;
            if (!any || off < best) {
                any = true;
                best = off;
                *out_table = table;
                *out_strike = k;
            }
        }
    }
    *out_size = any && m_interpolation == resample_mode::none ? fixed24_8(out_strike->height) : size;
    return any;
}
gfx_result raster_font::metrics(fixed24_8 size, font_metrics* out_metrics) const {
    if (out_metrics == nullptr) return gfx_result::invalid_argument;
    size_t table = 0;
    raster_strike k{};
    if (!choose(size, &table, &k, &size)) return gfx_result::invalid_state;
    out_metrics->ascent = fixed24_8::from_raw(scaled(k.ascent, size, k.height));
    out_metrics->descent = size - out_metrics->ascent;
    out_metrics->line_advance = size + fixed24_8::from_raw(scaled(k.leading, size, k.height));
    out_metrics->monospace = k.monospace;
    return gfx_result::success;
}
gfx_result raster_font::glyph(fixed24_8 size, int32_t codepoint, int32_t next_codepoint, font_glyph* out_glyph) const {
    (void)next_codepoint;
    if (out_glyph == nullptr) return gfx_result::invalid_argument;
    size_t table = 0, strike = 0;
    raster_strike k{};
    if (!choose(size, &table, &k, &size)) return gfx_result::invalid_state;
    const raster_font_decoder* const d = decoder(table, &strike);
    raster_glyph& g = out_glyph->source;
    gfx_result r = d->glyph(strike, codepoint, &g);
    if (r == gfx_result::invalid_argument) r = d->default_glyph(strike, &g);
    if (r != gfx_result::success) return r;
    out_glyph->table = uint16_t(table);
    out_glyph->size = size;
    if (size.raw == int32_t(k.height) * 256) {
        out_glyph->dimensions = g.dimensions;
        out_glyph->offset = g.offset;
        out_glyph->advance = fixed24_8(g.advance);
        out_glyph->depth = k.depth;
        return gfx_result::success;
    }
    // the whole pixels its picture touches at this size
    const int32_t x1 = scaled(g.offset.x, size, k.height) >> 8, y1 = scaled(g.offset.y, size, k.height) >> 8;
    const int32_t x2 = (scaled(int32_t(g.offset.x) + g.dimensions.width, size, k.height) + 255) >> 8;
    const int32_t y2 = (scaled(int32_t(g.offset.y) + g.dimensions.height, size, k.height) + 255) >> 8;
    const bool blank = g.dimensions.width == 0 || g.dimensions.height == 0;
    out_glyph->dimensions = blank ? size16(0, 0) : size16(uint16_t(x2 - x1), uint16_t(y2 - y1));
    out_glyph->offset = spoint16(int16_t(x1), int16_t(y1));
    out_glyph->advance = fixed24_8::from_raw(scaled(g.advance, size, k.height));
    out_glyph->depth = uint8_t(m_scaled_depth);
    return gfx_result::success;
}
gfx_result raster_font::render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const {
    size_t strike;
    const raster_font_decoder* const d = decoder(glyph.table, &strike);
    if (d == nullptr || out_rows == nullptr || window.x2 >= glyph.dimensions.width || window.y2 >= glyph.dimensions.height) return gfx_result::invalid_argument;
    const raster_strike k = d->strike(strike);
    const raster_glyph& g = glyph.source;
    if (glyph.size.raw == int32_t(k.height) * 256) return d->decode(strike, g, window, out_rows, stride);
    return resized(*d, strike, glyph, window, out_rows, stride);
}
// (not inlined: a glyph read as it is doesn't need the buffer)
GFX_NOINLINE gfx_result raster_font::resized(const raster_font_decoder& d, size_t strike, const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const {
    const raster_strike k = d.strike(strike);
    const raster_glyph& g = glyph.source;
    uint8_t buffer[GFX_GLYPH_STACK_SIZE / 2];
    const native_reader reader{&d, strike, &g};
    helpers::coverage_window w(&reader, &native_reader::load, buffer, sizeof(buffer), g.dimensions, k.depth);
    // strike pixels per rendered pixel, 16.16
    const int32_t step = int32_t(math::div_shift(k.height, uint32_t(glyph.size.raw), 24, 0x7FFFFFFFu));
    const int32_t half = (step > 65536 ? step : 65536) >> 9;  // of the box averaged, 24.8
    for (int32_t y = window.y1; y <= int32_t(window.y2); ++y, out_rows += stride) {
        // the pixel's center in the glyph's own pixels, 24.8
        const int32_t cy = (((2 * (y + glyph.offset.y) + 1) * (step >> 1)) >> 8) - int32_t(g.offset.y) * 256;
        for (int32_t x = window.x1; x <= int32_t(window.x2); ++x) {
            const int32_t cx = (((2 * (x + glyph.offset.x) + 1) * (step >> 1)) >> 8) - int32_t(g.offset.x) * 256;
            const uint8_t a = m_interpolation == resample_mode::nearest ? w.at(cx >> 8, cy >> 8) : box(w, cx - half, cy - half, cx + half, cy + half);
            helpers::coverage_put(out_rows, int(x - window.x1), glyph.depth, a);
        }
    }
    return w.status;
}

// ---- font_glyph_cache ----

namespace {
struct glyph_reader final {
    const font* f;
    const font_glyph* glyph;
    static gfx_result load(const void* c, const rect16& window, uint8_t* out_rows, size_t stride) {
        const glyph_reader& r = *static_cast<const glyph_reader*>(c);
        return r.f->render(*r.glyph, window, out_rows, stride);
    }
};
// the most a font gets to render a glyph in
constexpr size_t k_scratch_limit = 8192;
gfx_result turn_glyph(const helpers::glyph_source& src, size16 d, uint8_t depth, uint8_t* bits, size_t stride) {
    alpha_pixel<8> px;
    for (uint16_t y = 0; y < d.height; ++y) {
        for (uint16_t x = 0; x < d.width; ++x) {
            const gfx_result r = src.point(point16(x, y), &px);
            if (r != gfx_result::success) return r;
            helpers::coverage_put(bits + y * stride, x, depth, px.opacity8());
        }
    }
    return gfx_result::success;
}
GFX_NOINLINE gfx_result turn_in_pieces(const font& f, const font_glyph& glyph, rotation rot, uint8_t* bits, size_t stride) {
    uint8_t buffer[GFX_GLYPH_STACK_SIZE];
    const glyph_reader reader{&f, &glyph};
    helpers::coverage_window w(&reader, &glyph_reader::load, buffer, sizeof(buffer), glyph.dimensions, glyph.depth);
    return turn_glyph(helpers::glyph_source(nullptr, &w, glyph.dimensions, glyph.depth, rot), rotate_size(glyph.dimensions, rot), glyph.depth, bits, stride);
}
}  // namespace

font_glyph_cache::font_glyph_cache(allocator& alloc, size_t max_bytes, size_t max_entries, size_t buckets)
    : m_alloc(&alloc), m_buckets(nullptr), m_bucket_count(8), m_newest(nullptr), m_oldest(nullptr), m_bytes(0), m_max_bytes(max_bytes), m_entries(0),
      m_max_entries(max_entries), m_prerotate(true) {
    while (m_bucket_count < buckets && m_bucket_count < 4096) m_bucket_count *= 2;
}
font_glyph_cache::entry** font_glyph_cache::bucket(uint32_t f, uint32_t data, int32_t size, uint16_t table, uint8_t depth, uint8_t turned) const {
    uint32_t h = 2166136261u;
    const uint32_t v[4] = {f, data, uint32_t(size), uint32_t(table) << 16 | uint32_t(depth) << 8 | turned};
    for (uint32_t k : v) {
        h = (h ^ k) * 16777619u;
        h ^= h >> 15;
    }
    return &m_buckets[h & (m_bucket_count - 1)];
}
void font_glyph_cache::link(entry* e) {
    e->m_newer = nullptr;
    e->m_older = m_newest;
    if (m_newest != nullptr) m_newest->m_newer = e;
    m_newest = e;
    if (m_oldest == nullptr) m_oldest = e;
}
void font_glyph_cache::unlink(entry* e) {
    (e->m_newer != nullptr ? e->m_newer->m_older : m_newest) = e->m_older;
    (e->m_older != nullptr ? e->m_older->m_newer : m_oldest) = e->m_newer;
}
bool font_glyph_cache::drop_oldest() {
    entry* const e = m_oldest;
    if (e == nullptr) return false;
    entry** p = bucket(e->m_font, e->m_data, e->m_size, e->m_table, e->m_depth, e->m_turned);
    while (*p != e) p = &(*p)->m_next;
    *p = e->m_next;
    unlink(e);
    const size_t n = e->bytes();
    m_bytes -= n;
    --m_entries;
    m_alloc->deallocate(m_alloc->state, e, n);
    return true;
}
// A glyph's picture, upright or turned. Never inlined: get() is on
// the stack for every glyph, and most are there already.
GFX_NOINLINE gfx_result font_glyph_cache::fill(const font& f, const font_glyph& glyph, uint8_t* bits, size_t stride) const {
    // memory for the font while it renders, given back straight after (so not from
    // an allocator that can't take it back)
    if (!m_alloc->caps.deallocate && !m_alloc->caps.deallocate_recent) return f.render(glyph, glyph.dimensions.bounds(), bits, stride);
    draw_cache scratch(*m_alloc, 0, k_scratch_limit);
    return f.render(glyph, glyph.dimensions.bounds(), bits, stride, scratch);
}
GFX_NOINLINE gfx_result font_glyph_cache::fill_turned(const font& f, const font_glyph& glyph, rotation rot, uint8_t* bits, size_t stride) const {
    const size16 d = rotate_size(glyph.dimensions, rot);
    const size_t upright = helpers::coverage_stride(glyph.dimensions.width, glyph.depth), n = upright * glyph.dimensions.height;
    if (m_alloc->caps.deallocate || m_alloc->caps.deallocate_recent) {
        // the whole glyph upright, read once, if there's room
        uint8_t* const whole = static_cast<uint8_t*>(m_alloc->allocate(m_alloc->state, n, 1));
        if (whole != nullptr) {
            gfx_result r = fill(f, glyph, whole, upright);
            if (r == gfx_result::success) r = turn_glyph(helpers::glyph_source(whole, nullptr, glyph.dimensions, glyph.depth, rot), d, glyph.depth, bits, stride);
            m_alloc->deallocate(m_alloc->state, whole, n);
            return r;
        }
    }
    return turn_in_pieces(f, glyph, rot, bits, stride);
}
const font_glyph_cache::entry* font_glyph_cache::get(const font& f, const font_glyph& glyph, rotation rot) {
    if (!m_prerotate) rot = rotation::none;
    const size_t table_bytes = m_bucket_count * sizeof(entry*);
    if (m_buckets == nullptr) {
        if (m_max_bytes != 0 && table_bytes >= m_max_bytes) return nullptr;
        m_buckets = allocate_array<entry*>(*m_alloc, m_bucket_count);
        if (m_buckets == nullptr) return nullptr;
        for (size_t i = 0; i < m_bucket_count; ++i) m_buckets[i] = nullptr;
        m_bytes = table_bytes;
    }
    entry** const b = bucket(f.id(), glyph.source.data, glyph.size.raw, glyph.table, glyph.depth, uint8_t(rot));
    for (entry* e = *b; e != nullptr; e = e->m_next) {
        if (e->m_font == f.id() && e->m_data == glyph.source.data && e->m_size == glyph.size.raw && e->m_table == glyph.table && e->m_depth == glyph.depth &&
            e->m_turned == uint8_t(rot)) {
            if (e != m_newest) {
                unlink(e);
                link(e);
            }
            return e;
        }
    }
    const size16 d = rotate_size(glyph.dimensions, rot);
    const size_t stride = helpers::coverage_stride(d.width, glyph.depth), n = sizeof(entry) + stride * d.height;
    if (m_max_bytes != 0) {
        if (table_bytes + n > m_max_bytes) return nullptr;  // it would never fit
        while (m_bytes + n > m_max_bytes) drop_oldest();
    }
    while (m_max_entries != 0 && m_entries >= m_max_entries) drop_oldest();
    void* p;
    while ((p = m_alloc->allocate(m_alloc->state, n, alignof(entry))) == nullptr) {
        if (!drop_oldest()) return nullptr;
    }
    entry* const e = static_cast<entry*>(p);
    uint8_t* const bits = static_cast<uint8_t*>(p) + sizeof(entry);
    gfx_result r = gfx_result::success;
    if (d.width != 0 && d.height != 0) {
        r = rot == rotation::none ? fill(f, glyph, bits, stride) : fill_turned(f, glyph, rot, bits, stride);
    }
    if (r != gfx_result::success) {
        m_alloc->deallocate(m_alloc->state, p, n);
        return nullptr;
    }
    e->m_font = f.id();
    e->m_data = glyph.source.data;
    e->m_size = glyph.size.raw;
    e->m_table = glyph.table;
    e->m_dimensions = d;
    e->m_depth = glyph.depth;
    e->m_turned = uint8_t(rot);
    e->m_next = *b;
    *b = e;
    link(e);
    m_bytes += n;
    ++m_entries;
    return e;
}
void font_glyph_cache::max_memory_size(size_t value) {
    m_max_bytes = value;
    if (value == 0) return;
    while (m_bytes > value && drop_oldest()) {
    }
    if (m_bytes > value) clear(true);
}
void font_glyph_cache::max_entries(size_t value) {
    m_max_entries = value;
    while (value != 0 && m_entries > value) drop_oldest();
}
void font_glyph_cache::remove(const font& f) {
    // bring each of the font's glyphs to the old end, and drop it there
    for (entry* e = m_newest; e != nullptr;) {
        entry* const older = e->m_older;
        if (e->m_font == f.id()) {
            unlink(e);
            e->m_older = nullptr;
            e->m_newer = m_oldest;
            if (m_oldest != nullptr) m_oldest->m_older = e;
            m_oldest = e;
            if (m_newest == nullptr) m_newest = e;
            drop_oldest();
        }
        e = older;
    }
}
void font_glyph_cache::clear(bool release) {
    while (drop_oldest()) {
    }
    if (!release) return;
    if (m_buckets != nullptr) deallocate_array(*m_alloc, m_buckets, m_bucket_count);
    m_buckets = nullptr;
    m_bytes = 0;
}
}  // namespace gfx
