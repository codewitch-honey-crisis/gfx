#include <gfx_win_font.hpp>
namespace gfx {
namespace {
uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | uint16_t(p[1]) << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(le16(p)) | uint32_t(le16(p + 2)) << 16; }
}  // namespace
bool win_font_decoder::read_at(uint32_t position, void* out, size_t size) const {
    return m_stream->seek(position) == position && m_stream->read(static_cast<uint8_t*>(out), size) == size;
}
// the font resource (FNT) at offset
gfx_result win_font_decoder::add(uint32_t offset) {
    uint8_t h[0x66 - 0x42];  // the header from dfType to dfWidthBytes
    uint8_t v[2];
    if (!read_at(offset, v, 2) || !read_at(offset + 0x42, h, sizeof(h))) return gfx_result::io_error;
    const auto at = [&h](int position) { return h + (position - 0x42); };
    const uint16_t version = le16(v);
    if ((version != 0x200 && version != 0x300) || (at(0x42)[0] & 1) != 0) return gfx_result::not_supported;  // (bit 0: a vector font)
    table t;
    t.offset = offset;
    t.info.height = le16(at(0x58));
    t.info.ascent = le16(at(0x4A));
    t.info.leading = le16(at(0x4E));
    t.info.depth = 1;
    t.info.monospace = le16(at(0x56)) != 0;
    t.charset = at(0x55)[0];
    t.first = at(0x5F)[0];
    t.last = at(0x60)[0];
    t.wide = version == 0x300;
    // the default character counts from the first
    t.fallback = uint8_t(t.first + at(0x61)[0]);
    if (t.last < t.first || t.info.height == 0 || t.info.height > 1024) return gfx_result::not_supported;
    if (t.info.ascent > t.info.height) t.info.ascent = t.info.height;
    if (t.info.leading > t.info.height) t.info.leading = 0;
    if (t.fallback < t.first || t.fallback > t.last) t.fallback = t.first;
    if (m_count == m_capacity) {
        const size_t n = m_capacity == 0 ? 1 : m_capacity * 2;
        table* const p = reallocate_array<table>(*m_alloc, m_tables, m_capacity, n);
        if (p == nullptr) return gfx_result::out_of_memory;
        m_tables = p;
        m_capacity = n;
    }
    m_tables[m_count++] = t;
    return gfx_result::success;
}
gfx_result win_font_decoder::initialize() {
    if (initialized()) return gfx_result::success;
    if (!m_stream->caps().read || !m_stream->caps().seek) return gfx_result::invalid_argument;
    uint8_t b[12];
    if (!read_at(0, b, 2)) return gfx_result::io_error;
    if (b[0] != 'M' || b[1] != 'Z') return add(0);  // a bare .fnt
    if (!read_at(0x3C, b, 4)) return gfx_result::io_error;
    const uint32_t ne = le32(b);
    if (ne > 0x7FFFFFFFu || !read_at(ne, b, 2)) return gfx_result::io_error;
    if (b[0] != 'N' || b[1] != 'E') return gfx_result::not_supported;
    if (!read_at(ne + 0x24, b, 2)) return gfx_result::io_error;
    uint32_t at = ne + le16(b);
    if (!read_at(at, b, 2)) return gfx_result::io_error;
    const uint16_t shift = le16(b);
    if (shift > 15) return gfx_result::not_supported;
    gfx_result last = gfx_result::not_supported;
    // resource types, each with its entries, up to a type of 0
    for (at += 2;;) {
        if (!read_at(at, b, 4)) {
            last = gfx_result::io_error;
            break;
        }
        const uint16_t type = le16(b), count = le16(b + 2);
        if (type == 0) break;
        at += 8;
        if (type != 0x8008) {  // not RT_FONT
            at += uint32_t(count) * 12;
            continue;
        }
        for (uint16_t i = 0; i < count; ++i, at += 12) {
            if (!read_at(at, b, 2)) break;
            const gfx_result r = add(uint32_t(le16(b)) << shift);
            if (r != gfx_result::success) last = r;
            if (r == gfx_result::out_of_memory) {
                deinitialize();
                return r;
            }
        }
    }
    // one good size is enough
    return m_count != 0 ? gfx_result::success : last;
}
void win_font_decoder::deinitialize() {
    if (m_tables != nullptr) deallocate_array(*m_alloc, m_tables, m_capacity);
    m_tables = nullptr;
    m_count = m_capacity = 0;
}
gfx_result win_font_decoder::character(const table& t, uint8_t ch, raster_glyph* out_glyph) const {
    uint8_t b[6];
    const uint32_t size = t.wide ? 6 : 4;
    if (!read_at(t.offset + (t.wide ? 0x94 : 0x76) + size * uint32_t(ch - t.first), b, size)) return gfx_result::io_error;
    const uint16_t w = le16(b);
    if (w > 1024) return gfx_result::invalid_format;
    out_glyph->dimensions = size16(w, t.info.height);
    out_glyph->offset = spoint16(0, int16_t(-int(t.info.ascent)));
    out_glyph->advance = int16_t(w);
    out_glyph->data = t.offset + (t.wide ? le32(b + 2) : le16(b + 2));
    return gfx_result::success;
}
gfx_result win_font_decoder::glyph(size_t strike, int32_t codepoint, raster_glyph* out_glyph) const {
    if (strike >= m_count) return gfx_result::invalid_state;
    const table& t = m_tables[strike];
    const text_encoder& e = m_encoding != nullptr ? *m_encoding : t.charset == 255 ? text_encoding::cp437 : text_encoding::cp1252;
    uint8_t ch = 0;
    size_t n = 1;
    if (e.from_utf32(codepoint, &ch, &n) != text_result::success || ch < t.first || ch > t.last) return gfx_result::invalid_argument;
    return character(t, ch, out_glyph);
}
gfx_result win_font_decoder::default_glyph(size_t strike, raster_glyph* out_glyph) const {
    if (strike >= m_count) return gfx_result::invalid_state;
    return character(m_tables[strike], m_tables[strike].fallback, out_glyph);
}
gfx_result win_font_decoder::decode(size_t strike, const raster_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const {
    if (strike >= m_count || (window.x1 & 7) != 0) return gfx_result::invalid_argument;
    // the picture is stored in columns a byte wide, each from top to bottom
    const uint32_t height = m_tables[strike].info.height;
    const size_t rows = size_t(window.y2) - window.y1 + 1;
    for (uint16_t c = window.x1 >> 3; c <= window.x2 >> 3; ++c) {
        uint32_t at = glyph.data + c * height + window.y1;
        uint8_t* p = out_rows + (c - (window.x1 >> 3));
        uint8_t b[16];
        for (size_t left = rows; left != 0;) {
            const size_t n = left < sizeof(b) ? left : sizeof(b);
            if (!read_at(at, b, n)) return gfx_result::io_error;
            for (size_t i = 0; i < n; ++i, p += stride) *p = b[i];
            at += uint32_t(n);
            left -= n;
        }
    }
    return gfx_result::success;
}
}  // namespace gfx
