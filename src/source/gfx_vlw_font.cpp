#include <gfx_vlw_font.hpp>
namespace gfx {
namespace {
// The file: a header of 6 big-endian words (glyph count, version, size, 0,
// ascent, descent), a 28-byte record for each glyph (codepoint, height,
// width, advance, top above the baseline, left, 0), then their pictures.
constexpr uint32_t k_header = 24, k_record = 28;
int32_t be32(const uint8_t* p) { return int32_t(uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]); }
bool record_ok(const uint8_t* r) {
    for (int i = 1; i <= 5; ++i) {
        const int32_t v = be32(r + i * 4);
        if (v < (i <= 2 ? 0 : -1024) || v > 1024) return false;
    }
    return true;
}
}  // namespace
gfx_result vlw_font_decoder::initialize() {
    if (initialized()) return gfx_result::success;
    if (!m_stream->caps().read || !m_stream->caps().seek) return gfx_result::invalid_argument;
    uint8_t b[k_record];
    if (m_stream->seek(0) != 0 || m_stream->read(b, k_header) != k_header) return gfx_result::io_error;
    const int32_t count = be32(b), ascent = be32(b + 16), descent = be32(b + 20);
    if (count <= 0 || count > 0x110000 || ascent < 0 || descent < 0 || ascent + descent == 0 || ascent > 1024 || descent > 1024 || ascent + descent > 1024) return gfx_result::invalid_format;
    m_count = uint32_t(count);
    m_marks = allocate_array<mark>(*m_alloc, marks());
    if (m_marks == nullptr) return gfx_result::out_of_memory;
    m_sorted = true;
    m_info.height = uint16_t(ascent + descent);
    m_info.ascent = uint16_t(ascent);
    m_info.leading = 0;
    m_info.depth = 8;
    m_info.monospace = true;
    m_space = int16_t((ascent + descent) * 2 / 7);  // (TFT_eSPI's rule: the file has no space)
    uint32_t data = k_header + m_count * k_record;
    int32_t before = -1, advance = 0;
    for (uint32_t i = 0; i < m_count; ++i) {
        const bool got = m_stream->read(b, k_record) == k_record;
        if (!got || !record_ok(b)) {
            deinitialize();
            return got ? gfx_result::invalid_format : gfx_result::io_error;
        }
        const int32_t cp = be32(b);
        if (i % k_step == 0) m_marks[i / k_step] = mark{cp, data};
        if (cp <= before) m_sorted = false;
        before = cp;
        if (i == 0) advance = be32(b + 12);
        if (be32(b + 12) != advance) m_info.monospace = false;
        data += uint32_t(be32(b + 4)) * uint32_t(be32(b + 8));
    }
    if (m_info.monospace) m_space = int16_t(advance);
    return gfx_result::success;
}
void vlw_font_decoder::deinitialize() {
    if (m_marks != nullptr) deallocate_array(*m_alloc, m_marks, marks());
    m_marks = nullptr;
    m_count = 0;
}
gfx_result vlw_font_decoder::glyph(size_t strike, int32_t codepoint, raster_glyph* out_glyph) const {
    if (strike >= strikes()) return gfx_result::invalid_state;
    // the run of glyphs it could be in: one, or all of them if they're out of order
    size_t lo = 0, hi = marks();
    if (m_sorted) {
        while (hi - lo > 1) {
            const size_t mid = lo + (hi - lo) / 2;
            (m_marks[mid].codepoint <= codepoint ? lo : hi) = mid;
        }
    }
    uint32_t data = m_marks[lo].data, i = uint32_t(lo) * k_step;
    const uint32_t end = m_sorted && i + k_step < m_count ? i + k_step : m_count, at = k_header + i * k_record;
    if (m_stream->seek(at) != at) return gfx_result::io_error;
    uint8_t b[k_record];
    for (; i < end; ++i) {
        if (m_stream->read(b, k_record) != k_record || !record_ok(b)) return gfx_result::io_error;
        const uint16_t h = uint16_t(be32(b + 4)), w = uint16_t(be32(b + 8));
        if (be32(b) == codepoint) {
            out_glyph->dimensions = size16(w, h);
            out_glyph->offset = spoint16(int16_t(be32(b + 20)), int16_t(-be32(b + 16)));
            out_glyph->advance = int16_t(be32(b + 12));
            out_glyph->data = data;
            return gfx_result::success;
        }
        data += uint32_t(w) * h;
    }
    if (codepoint == ' ' || codepoint == 0xA0) return default_glyph(strike, out_glyph);
    return gfx_result::invalid_argument;
}
gfx_result vlw_font_decoder::default_glyph(size_t strike, raster_glyph* out_glyph) const {
    if (strike >= strikes()) return gfx_result::invalid_state;
    *out_glyph = raster_glyph{size16(0, 0), spoint16(0, 0), m_space, 0};
    return gfx_result::success;
}
gfx_result vlw_font_decoder::decode(size_t strike, const raster_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const {
    if (strike >= strikes()) return gfx_result::invalid_argument;
    const size_t n = size_t(window.x2) - window.x1 + 1;
    for (uint32_t y = window.y1; y <= window.y2; ++y, out_rows += stride) {
        const uint32_t at = glyph.data + y * glyph.dimensions.width + window.x1;
        if (m_stream->seek(at) != at || m_stream->read(out_rows, n) != n) return gfx_result::io_error;
    }
    return gfx_result::success;
}
}  // namespace gfx
