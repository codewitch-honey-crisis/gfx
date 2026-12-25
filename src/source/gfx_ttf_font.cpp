#include <gfx_ttf_font.hpp>
namespace gfx {
namespace {
constexpr uint32_t tag(char a, char b, char c, char d) { return uint32_t(uint8_t(a)) << 24 | uint32_t(uint8_t(b)) << 16 | uint32_t(uint8_t(c)) << 8 | uint8_t(d); }
uint16_t be16(const uint8_t* p) { return uint16_t(uint16_t(p[0]) << 8 | p[1]); }
uint32_t be32(const uint8_t* p) { return uint32_t(be16(p)) << 16 | be16(p + 2); }
// limits that no real font reaches, so a damaged one can't run for long
constexpr int k_max_depth = 6;        // composites in composites
constexpr int k_max_components = 256;  // of one glyph, all told
constexpr int k_max_subrs = 10;       // CFF's own limit on nesting
constexpr int k_max_operators = 20000;
constexpr int k_cff_stack = 48;       // CFF's own limit
constexpr int k_max_hints = 256;      // (CFF's is 96)
}  // namespace

// where a component goes: a 2x2 matrix in 16.16, and an offset with 8 fraction bits
struct ttf_font_decoder::placing final {
    int32_t a, b, c, d, e, f;
    bool plain;  // the matrix does nothing
    void map(int32_t x, int32_t y, int32_t* ox, int32_t* oy) const {
        if (plain) {
            *ox = x + e;
            *oy = y + f;
        } else {
            *ox = helpers::fx16_mul(x, a) + helpers::fx16_mul(y, c) + e;
            *oy = helpers::fx16_mul(x, b) + helpers::fx16_mul(y, d) + f;
        }
    }
};

ttf_font_decoder::ttf_font_decoder(stream& source, size_t font_index, allocator& alloc)
    : m_stream(&source), m_alloc(&alloc), m_pairs(nullptr), m_pair_count(0), m_font_index(font_index), m_metrics(), m_loca(), m_glyf(), m_hmtx(), m_cmap(), m_kern(),
      m_glyphs(0), m_advances(0), m_cmap_format(0), m_long_loca(false), m_cff(false), m_symbol(false), m_ascii(false), m_cid(false), m_ready(false), m_cff_base(0),
      m_fd_select(0), m_chars(), m_global(), m_local(), m_fonts() {}

// ---- reading ----

bool ttf_font_decoder::read_at(uint32_t position, void* out, size_t size) const {
    return m_stream->seek((long long)position) == position && m_stream->read(static_cast<uint8_t*>(out), size) == size;
}
// (0 past the end of the file, which every table reads as "nothing here")
uint16_t ttf_font_decoder::u16(uint32_t position) const {
    uint8_t b[2];
    return read_at(position, b, 2) ? be16(b) : uint16_t(0);
}
uint32_t ttf_font_decoder::u32(uint32_t position) const {
    uint8_t b[4];
    return read_at(position, b, 4) ? be32(b) : 0;
}
ttf_font_decoder::table ttf_font_decoder::find(uint32_t directory, uint32_t name) const {
    const uint32_t n = u16(directory + 4);
    uint8_t b[16];
    for (uint32_t i = 0; i < n && read_at(directory + 12 + i * 16, b, 16); ++i) {
        if (be32(b) == name) return table{be32(b + 8), be32(b + 12)};
    }
    return table{0, 0};
}

// ---- opening ----

gfx_result ttf_font_decoder::initialize() {
    if (m_ready) return gfx_result::success;
    if (!m_stream->caps().read || !m_stream->caps().seek) return gfx_result::invalid_argument;
    uint32_t dir = 0, version = u32(0);
    if (version == tag('t', 't', 'c', 'f')) {
        if (m_font_index >= u32(8)) return gfx_result::invalid_argument;
        dir = u32(12 + uint32_t(m_font_index) * 4);
        version = u32(dir);
    } else if (m_font_index != 0) {
        return gfx_result::invalid_argument;
    }
    if (version != 0x00010000u && version != tag('t', 'r', 'u', 'e') && version != tag('O', 'T', 'T', 'O')) return gfx_result::not_supported;
    uint8_t b[36];
    const table head = find(dir, tag('h', 'e', 'a', 'd')), hhea = find(dir, tag('h', 'h', 'e', 'a')), maxp = find(dir, tag('m', 'a', 'x', 'p'));
    m_hmtx = find(dir, tag('h', 'm', 't', 'x'));
    m_loca = find(dir, tag('l', 'o', 'c', 'a'));
    m_glyf = find(dir, tag('g', 'l', 'y', 'f'));
    if (head.offset == 0 || hhea.offset == 0 || maxp.offset == 0 || m_hmtx.offset == 0) return gfx_result::invalid_format;
    m_metrics = vector_font_metrics();
    m_metrics.units_per_em = u16(head.offset + 18);
    m_long_loca = u16(head.offset + 50) != 0;
    m_glyphs = u16(maxp.offset + 4);
    if (!read_at(hhea.offset, b, 36)) return gfx_result::io_error;
    int32_t ascent = int16_t(be16(b + 4)), descent = -int32_t(int16_t(be16(b + 6))), gap = int16_t(be16(b + 8));
    m_advances = be16(b + 34);
    const table os2 = find(dir, tag('O', 'S', '/', '2'));
    if (ascent + descent <= 0 && os2.offset != 0) {
        ascent = int16_t(u16(os2.offset + 68));
        descent = -int32_t(int16_t(u16(os2.offset + 70)));
        gap = int16_t(u16(os2.offset + 72));
    }
    if (m_metrics.units_per_em < 16 || m_glyphs == 0 || m_advances == 0 || ascent + descent <= 0 || ascent + descent > 32767 || ascent < 0) return gfx_result::invalid_format;
    m_metrics.ascent = int16_t(ascent);
    m_metrics.descent = int16_t(descent);
    m_metrics.line_gap = int16_t(gap < 0 ? 0 : gap);
    // post says whether it's monospaced; one advance for all says so too
    const table post = find(dir, tag('p', 'o', 's', 't'));
    m_metrics.monospace = m_advances == 1 || (post.offset != 0 && u32(post.offset + 12) != 0);
    if (!choose_cmap(find(dir, tag('c', 'm', 'a', 'p')))) return gfx_result::not_supported;
    m_cff = m_glyf.offset == 0 || m_loca.offset == 0;
    if (m_cff) {
        const table cff = find(dir, tag('C', 'F', 'F', ' '));
        if (cff.offset == 0) return gfx_result::not_supported;
        const gfx_result r = open_cff(cff);
        if (r != gfx_result::success) return r;
    }
    const gfx_result r = find_pairs(find(dir, tag('G', 'P', 'O', 'S')));
    if (r != gfx_result::success) {
        deinitialize();
        return r;
    }
    m_kern = table{0, 0};
    if (m_pair_count == 0) {
        // the old kern table: its first subtable, when it's horizontal pairs
        const table k = find(dir, tag('k', 'e', 'r', 'n'));
        if (k.offset != 0 && read_at(k.offset, b, 18) && be16(b) == 0 && be16(b + 2) >= 1 && (be16(b + 8) & 0xFF07u) == 1) m_kern = table{k.offset + 18, be16(b + 10)};
    }
    m_metrics.kerning = m_pair_count != 0 || m_kern.offset != 0;
    m_ready = true;
    return gfx_result::success;
}
void ttf_font_decoder::deinitialize() {
    if (m_pairs != nullptr) deallocate_array(*m_alloc, m_pairs, m_pair_count);
    m_pairs = nullptr;
    m_pair_count = 0;
    m_ready = false;
}

// ---- codepoints ----

bool ttf_font_decoder::choose_cmap(const table& t) {
    m_cmap = table{0, 0};
    if (t.offset == 0) return false;
    int best = 0;
    const uint32_t n = u16(t.offset + 2);
    uint8_t b[8];
    for (uint32_t i = 0; i < n && read_at(t.offset + 4 + i * 8, b, 8); ++i) {
        const uint16_t platform = be16(b), encoding = be16(b + 2);
        const uint32_t at = t.offset + be32(b + 4);
        const uint16_t format = u16(at);
        // all of Unicode, then its first 65536, then symbols, then Mac's ASCII
        int rank = 0;
        const bool unicode = (platform == 3 && (encoding == 1 || encoding == 10)) || (platform == 0 && encoding != 5);
        if (format == 12) rank = unicode ? 5 : 0;
        if (format == 4 || format == 6 || format == 0) rank = unicode ? (format == 4 ? 4 : 3) : platform == 3 && encoding == 0 ? 2 : platform == 1 && encoding == 0 ? 1 : 0;
        if (rank > best) {
            best = rank;
            m_cmap = table{at, format == 12 ? u32(at + 12) : format == 4 ? uint32_t(u16(at + 6) / 2u) : 0u};  // (groups or segments)
            m_cmap_format = format;
        }
    }
    m_symbol = best == 2;
    m_ascii = best == 1;
    return best != 0;
}
uint32_t ttf_font_decoder::lookup(uint32_t cp) const {
    const uint32_t at = m_cmap.offset;
    if (m_cmap_format == 0) {
        uint8_t g;
        return cp < 256 && read_at(at + 6 + cp, &g, 1) ? g : 0;
    }
    if (m_cmap_format == 6) {
        const uint32_t first = u16(at + 6), count = u16(at + 8);
        return cp >= first && cp - first < count ? u16(at + 10 + (cp - first) * 2) : 0;
    }
    // the first run that ends at or after it
    const uint32_t n = m_cmap.size;
    uint32_t lo = 0, hi = n;
    if (m_cmap_format == 12) {
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (u32(at + 16 + mid * 12 + 4) < cp) lo = mid + 1; else hi = mid;
        }
        uint8_t b[12];
        if (lo >= n || !read_at(at + 16 + lo * 12, b, 12) || cp < be32(b) || cp > be32(b + 4)) return 0;
        return be32(b + 8) + (cp - be32(b));
    }
    if (cp > 0xFFFF) return 0;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (u16(at + 14 + mid * 2) < cp) lo = mid + 1; else hi = mid;
    }
    if (lo >= n) return 0;
    const uint32_t start = u16(at + 16 + n * 2 + lo * 2), where = at + 16 + n * 6 + lo * 2, range = u16(where);
    if (cp < start) return 0;
    const uint32_t delta = u16(at + 16 + n * 4 + lo * 2);
    if (range == 0) return (cp + delta) & 0xFFFFu;
    const uint32_t g = u16(where + range + (cp - start) * 2);
    return g == 0 ? 0 : (g + delta) & 0xFFFFu;
}
uint32_t ttf_font_decoder::index(int32_t codepoint) const {
    if (codepoint < 0 || (m_ascii && codepoint > 126)) return 0;
    uint32_t g = lookup(uint32_t(codepoint));
    // symbol fonts keep their characters at U+F000
    if (g == 0 && m_symbol && codepoint < 256) g = lookup(0xF000u + uint32_t(codepoint));
    return g < m_glyphs ? g : 0;
}

// ---- measuring ----

int16_t ttf_font_decoder::bearing(uint32_t index) const {
    return int16_t(u16(index < m_advances ? m_hmtx.offset + index * 4 + 2 : m_hmtx.offset + m_advances * uint32_t(4) + (index - m_advances) * 2));
}
gfx_result ttf_font_decoder::glyph(uint32_t index, vector_glyph* out_glyph) const {
    if (out_glyph == nullptr || index >= m_glyphs) return gfx_result::invalid_argument;
    uint8_t b[10];
    const uint32_t i = index < m_advances ? index : m_advances - 1u;
    if (!read_at(m_hmtx.offset + i * 4, b, 2)) return gfx_result::io_error;
    *out_glyph = vector_glyph{int32_t(be16(b)), 0, 0, 0, 0};
    if (!m_cff) {
        uint32_t at, size;
        if (!locate(index, &at, &size)) return gfx_result::success;  // blank
        if (!read_at(at, b, 10)) return gfx_result::io_error;
        // hmtx, not the outline, says how far it starts from the pen
        const int32_t left = bearing(index), right = left + int16_t(be16(b + 6)) - int16_t(be16(b + 2));
        out_glyph->x_min = int16_t(left);
        out_glyph->y_min = int16_t(be16(b + 4));
        out_glyph->x_max = int16_t(right > 32767 ? 32767 : right);
        out_glyph->y_max = int16_t(be16(b + 8));
        return gfx_result::success;
    }
    // CFF doesn't keep the box: run the outline for it
    struct box_sink final : vector_outline_sink {
        int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        bool any = false;
        void add(int32_t x, int32_t y) {
            if (!any) {
                x1 = x2 = x;
                y1 = y2 = y;
                any = true;
            }
            if (x < x1) x1 = x;
            if (x > x2) x2 = x;
            if (y < y1) y1 = y;
            if (y > y2) y2 = y;
        }
        bool move(int32_t x, int32_t y) override { add(x, y); return true; }
        bool line(int32_t x, int32_t y) override { add(x, y); return true; }
        bool quad(int32_t xa, int32_t ya, int32_t x, int32_t y) override { add(xa, ya); add(x, y); return true; }
        bool cubic(int32_t xa, int32_t ya, int32_t xb, int32_t yb, int32_t x, int32_t y) override { add(xa, ya); add(xb, yb); add(x, y); return true; }
    } box;
    const gfx_result r = cff_glyph(index, box);
    if (r != gfx_result::success) return r;
    const auto units = [](int32_t v) { return int16_t(v < -32768 ? -32768 : v > 32767 ? 32767 : v); };
    out_glyph->x_min = units(box.x1 >> 8);
    out_glyph->y_min = units(box.y1 >> 8);
    out_glyph->x_max = units((box.x2 + 255) >> 8);
    out_glyph->y_max = units((box.y2 + 255) >> 8);
    return gfx_result::success;
}
gfx_result ttf_font_decoder::decode(uint32_t index, vector_outline_sink& sink) const {
    if (index >= m_glyphs) return gfx_result::invalid_argument;
    if (m_cff) return cff_glyph(index, sink);
    gfx_result r = gfx_result::success;
    int budget = k_max_components;
    uint32_t offset, size;
    if (!locate(index, &offset, &size)) return r;  // blank
    const placing at{65536, 0, 0, 65536, (int32_t(bearing(index)) - int16_t(u16(offset + 2))) * 256, 0, true};
    (void)glyf_outline(index, at, 0, &budget, sink, &r);
    return r;
}

// ---- kerning ----

gfx_result ttf_font_decoder::find_pairs(const table& t) {
    if (t.offset == 0) return gfx_result::success;
    // the lookups of every "kern" feature, whatever its script. They're nearly
    // always the same ones, so each is taken once.
    const uint32_t features = t.offset + u16(t.offset + 6), lookups = t.offset + u16(t.offset + 8);
    const uint32_t nf = u16(features), nl = u16(lookups);
    size_t capacity = 0;
    for (uint32_t l = 0; l < nl; ++l) {
        const uint32_t at = lookups + u16(lookups + 2 + l * 2);
        const uint16_t type = u16(at);
        if (type != 2 && type != 9) continue;
        bool wanted = false;
        uint32_t before = 0;
        for (uint32_t f = 0; f < nf && !wanted; ++f) {
            uint8_t b[6];
            if (!read_at(features + 2 + f * 6, b, 6)) break;
            const uint32_t fa = features + be16(b + 4);
            if (be32(b) != tag('k', 'e', 'r', 'n') || fa == before) continue;
            before = fa;
            const uint32_t n = u16(fa + 2);
            for (uint32_t i = 0; i < n && !wanted; ++i) wanted = u16(fa + 4 + i * 2) == l;
        }
        if (!wanted) continue;
        const gfx_result r = add_pairs(at, uint16_t(l), &capacity);
        if (r != gfx_result::success) {
            m_pair_count = capacity;  // (what there is to free)
            return r;
        }
    }
    // no more than it needs
    if (m_pair_count != capacity) {
        pair_table* const p = m_pair_count == 0 ? nullptr : reallocate_array<pair_table>(*m_alloc, m_pairs, capacity, m_pair_count);
        if (p != nullptr) {
            m_pairs = p;
        } else if (m_pair_count != 0) {
            m_pair_count = capacity;
            return gfx_result::out_of_memory;
        } else {
            if (m_pairs != nullptr) deallocate_array(*m_alloc, m_pairs, capacity);
            m_pairs = nullptr;
        }
    }
    return gfx_result::success;
}
gfx_result ttf_font_decoder::add_pairs(uint32_t at, uint16_t id, size_t* capacity) {
    const uint16_t type = u16(at);
    const uint32_t n = u16(at + 4);
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t s = at + u16(at + 6 + i * 2);
        if (type == 9) {  // an extension: the real one is farther than 16 bits reach
            if (u16(s + 2) != 2) continue;
            s += u32(s + 4);
        }
        const uint16_t format = u16(s);
        if (format != 1 && format != 2) continue;
        // (only what moves the first glyph's advance matters)
        if ((u16(s + 4) & 4u) == 0) continue;
        if (m_pair_count == *capacity) {
            const size_t c = *capacity == 0 ? 8 : *capacity * 2;
            pair_table* const p = m_pairs == nullptr ? allocate_array<pair_table>(*m_alloc, c) : reallocate_array<pair_table>(*m_alloc, m_pairs, *capacity, c);
            if (p == nullptr) return gfx_result::out_of_memory;
            m_pairs = p;
            *capacity = c;
        }
        m_pairs[m_pair_count++] = pair_table{s, id};
    }
    return gfx_result::success;
}
// a glyph's place in a coverage table, or -1
int32_t ttf_font_decoder::coverage(uint32_t at, uint32_t glyph) const {
    const uint16_t format = u16(at);
    uint32_t lo = 0, hi = u16(at + 2);
    if (format == 1) {
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2, g = u16(at + 4 + mid * 2);
            if (g == glyph) return int32_t(mid);
            if (g < glyph) lo = mid + 1; else hi = mid;
        }
    } else if (format == 2) {
        uint8_t b[6];
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (!read_at(at + 4 + mid * 6, b, 6)) return -1;
            if (glyph < be16(b)) hi = mid;
            else if (glyph > be16(b + 2)) lo = mid + 1;
            else return int32_t(be16(b + 4) + (glyph - be16(b)));
        }
    }
    return -1;
}
uint32_t ttf_font_decoder::glyph_class(uint32_t at, uint32_t glyph) const {
    const uint16_t format = u16(at);
    if (format == 1) {
        const uint32_t first = u16(at + 2), n = u16(at + 4);
        return glyph >= first && glyph - first < n ? u16(at + 6 + (glyph - first) * 2) : 0;
    }
    if (format != 2) return 0;
    uint32_t lo = 0, hi = u16(at + 2);
    uint8_t b[6];
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (!read_at(at + 4 + mid * 6, b, 6)) return 0;
        if (glyph < be16(b)) hi = mid;
        else if (glyph > be16(b + 2)) lo = mid + 1;
        else return be16(b + 4);
    }
    return 0;
}
// false if the subtable says nothing about the pair, and the next one should be asked
bool ttf_font_decoder::pair(uint32_t at, uint32_t left, uint32_t right, int32_t* out_values) const {
    uint8_t b[16];
    if (!read_at(at, b, 10)) return false;
    const int32_t c = coverage(at + be16(b + 2), left);
    if (c < 0) return false;
    // a value has a field for each bit of its format; the advance is bit 2
    const auto fields = [](uint32_t v) {
        uint32_t n = 0;
        for (v &= 0xFFu; v != 0; v >>= 1) n += v & 1u;
        return n;
    };
    const uint32_t f1 = be16(b + 4), skip = fields(f1 & 3u) * 2, record = (fields(f1) + fields(be16(b + 6))) * 2;
    if (be16(b) == 1) {
        if (uint32_t(c) >= be16(b + 8)) return false;
        const uint32_t set = at + u16(at + 10 + uint32_t(c) * 2);
        uint32_t lo = 0, hi = u16(set);
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2, p = set + 2 + mid * (record + 2), g = u16(p);
            if (g == right) {
                *out_values = int16_t(u16(p + 2 + skip));
                return true;
            }
            if (g < right) lo = mid + 1; else hi = mid;
        }
        return false;
    }
    if (!read_at(at, b, 16)) return false;
    const uint32_t c1 = glyph_class(at + be16(b + 8), left), c2 = glyph_class(at + be16(b + 10), right);
    if (c1 >= be16(b + 12) || c2 >= be16(b + 14)) return false;
    *out_values = int16_t(u16(at + 16 + (c1 * be16(b + 14) + c2) * record + skip));
    return true;
}
int32_t ttf_font_decoder::kern(uint32_t left, uint32_t right) const {
    int32_t sum = 0;
    if (m_kern.offset != 0) {
        const uint32_t key = left << 16 | (right & 0xFFFFu);
        uint32_t lo = 0, hi = m_kern.size;
        uint8_t b[6];
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (!read_at(m_kern.offset + mid * 6, b, 6)) return 0;
            if (be32(b) == key) return int16_t(be16(b + 4));
            if (be32(b) < key) lo = mid + 1; else hi = mid;
        }
        return 0;
    }
    for (size_t i = 0; i < m_pair_count;) {
        // the first subtable in each lookup that knows the pair decides it
        const uint16_t id = m_pairs[i].lookup;
        bool found = false;
        for (; i < m_pair_count && m_pairs[i].lookup == id; ++i) {
            int32_t k = 0;
            if (!found && pair(m_pairs[i].offset, left, right, &k)) {
                found = true;
                sum += k;
            }
        }
    }
    return sum;
}

// ---- TrueType outlines ----

// reads forward through part of the file, keeping its own place
struct ttf_font_decoder::glyf_cursor final {
    const ttf_font_decoder* decoder;
    uint32_t next, end;  // what to load next
    uint8_t buffer[32];
    uint8_t at, count;
    bool failed;
    glyf_cursor(const ttf_font_decoder* d, uint32_t position, uint32_t end_) : decoder(d), next(position), end(end_), buffer(), at(0), count(0), failed(false) {}
    uint32_t position() const { return next - uint32_t(count - at); }
    // (not inlined: there are three of these side by side, and it's seldom needed)
    GFX_NOINLINE bool load() {
        const uint32_t left = next < end ? end - next : 0, n = left < sizeof(buffer) ? left : uint32_t(sizeof(buffer));
        if (n == 0 || !decoder->read_at(next, buffer, n)) {
            failed = true;
            return false;
        }
        next += n;
        at = 0;
        count = uint8_t(n);
        return true;
    }
    uint8_t u8() { return at == count && !load() ? uint8_t(0) : buffer[at++]; }
    int32_t s16() {
        const uint32_t h = u8();
        return int16_t(h << 8 | u8());
    }
    // a coordinate's step, as a point's flag says it's stored
    int32_t step(uint8_t flag, uint8_t is_byte, uint8_t same) {
        if (flag & is_byte) {
            const int32_t v = u8();
            return (flag & same) ? v : -v;
        }
        return (flag & same) ? 0 : s16();
    }
};
bool ttf_font_decoder::locate(uint32_t index, uint32_t* out_offset, uint32_t* out_size) const {
    uint8_t b[8];
    uint32_t from, to;
    if (m_long_loca) {
        if (!read_at(m_loca.offset + index * 4, b, 8)) return false;
        from = be32(b);
        to = be32(b + 4);
    } else {
        if (!read_at(m_loca.offset + index * 2, b, 4)) return false;
        from = be16(b) * uint32_t(2);
        to = be16(b + 2) * uint32_t(2);
    }
    if (to <= from || to - from < 10 || to > m_glyf.size) return false;
    *out_offset = m_glyf.offset + from;
    *out_size = to - from;
    return true;
}
bool ttf_font_decoder::glyf_outline(uint32_t index, const placing& at, int depth, int* budget, vector_outline_sink& sink, gfx_result* result) const {
    uint32_t offset, size;
    if (index >= m_glyphs || !locate(index, &offset, &size)) return true;
    const int contours = int16_t(u16(offset));
    if (contours >= 0) return glyf_simple(offset + 10, offset + size, contours, at, sink, result);
    if (depth >= k_max_depth) return true;
    // a glyph made of others
    return glyf_parts(offset + 10, offset + size, at, depth, budget, sink, result);
}
GFX_NOINLINE bool ttf_font_decoder::glyf_parts(uint32_t p, uint32_t end, const placing& at, int depth, int* budget, vector_outline_sink& sink, gfx_result* result) const {
    for (;;) {
        if (--*budget < 0) return true;
        placing to;
        uint16_t part;
        bool more;
        const uint32_t n = glyf_part(p, end, at, &part, &to, &more, result);
        if (n == 0) return true;
        if (!glyf_outline(part, to, depth + 1, budget, sink, result)) return false;
        if (*result != gfx_result::success || !more) return true;
        p += n;
    }
}
// One part of a glyph made of others: which glyph it is, and where it goes. Gives
// the bytes it takes (0: there's no more to read). Not inlined, so it isn't on the stack
// while the part is drawn.
GFX_NOINLINE uint32_t ttf_font_decoder::glyf_part(uint32_t p, uint32_t end, const placing& at, uint16_t* out_part, placing* out_to, bool* out_more, gfx_result* result) const {
    placing& to = *out_to;
    uint8_t b[16];
    const uint32_t left = end - p;
    if (left < 6 || p > end) return 0;
    const size_t n = left < sizeof(b) ? size_t(left) : sizeof(b);
    memset(b, 0, sizeof(b));
    if (!read_at(p, b, n)) {
        *result = gfx_result::io_error;
        return 0;
    }
    const uint16_t flags = be16(b);
    *out_part = be16(b + 2);
    const uint8_t* q = b + 4;
    int32_t dx = 0, dy = 0;
    // (offsets that are point numbers instead, which fonts hardly use, count as 0)
    if (flags & 1u) {
        if (flags & 2u) {
            dx = int16_t(be16(q));
            dy = int16_t(be16(q + 2));
        }
        q += 4;
    } else {
        if (flags & 2u) {
            dx = int8_t(q[0]);
            dy = int8_t(q[1]);
        }
        q += 2;
    }
    const auto f2dot14 = [&q] {
        const int32_t v = int32_t(int16_t(be16(q))) * 4;
        q += 2;
        return v;
    };
    int32_t a = 65536, bb = 0, c = 0, d = 65536;
    if (flags & 0x08u) {
        a = d = f2dot14();
    } else if (flags & 0x40u) {
        a = f2dot14();
        d = f2dot14();
    } else if (flags & 0x80u) {
        a = f2dot14();
        bb = f2dot14();
        c = f2dot14();
        d = f2dot14();
    }
    // this component's matrix, then the one it's in
    const bool plain = (flags & 0xC8u) == 0;
    to.plain = at.plain && plain;
    using helpers::fx16_mul;
    if (at.plain) {
        to.a = a;
        to.b = bb;
        to.c = c;
        to.d = d;
    } else {
        to.a = fx16_mul(a, at.a) + fx16_mul(bb, at.c);
        to.b = fx16_mul(a, at.b) + fx16_mul(bb, at.d);
        to.c = fx16_mul(c, at.a) + fx16_mul(d, at.c);
        to.d = fx16_mul(c, at.b) + fx16_mul(d, at.d);
    }
    at.map(dx * 256, dy * 256, &to.e, &to.f);
    *out_more = (flags & 0x20u) != 0;
    return uint32_t(q - b);
}
// where a glyph's x steps and y steps start, from its flags; false if they're cut short
GFX_NOINLINE bool ttf_font_decoder::glyf_lists(uint32_t first_flag, uint32_t end, uint32_t points, uint32_t* out_x, uint32_t* out_y) const {
    glyf_cursor flags(this, first_flag, end);
    uint32_t xs = 0;
    for (uint32_t i = 0; i < points;) {
        const uint8_t f = flags.u8();
        const uint32_t n = (f & 8u) ? uint32_t(flags.u8()) + 1u : 1u;
        if (flags.failed) return false;
        xs += (f & 2u) ? n : (f & 16u) ? 0u : n * 2;
        i += n;
    }
    *out_x = flags.position();
    *out_y = *out_x + xs;
    return true;
}
GFX_NOINLINE bool ttf_font_decoder::glyf_simple(uint32_t position, uint32_t end, int contours, const placing& at, vector_outline_sink& sink, gfx_result* result) const {
    if (contours == 0) return true;
    // The points are three lists, flags, then x and y steps, whose lengths
    // depend on the flags: find where each starts, then read them side by side.
    const uint32_t points = uint32_t(u16(position + uint32_t(contours - 1) * 2)) + 1u;
    const uint32_t hints = position + uint32_t(contours) * 2;
    const uint32_t first_flag = hints + 2 + u16(hints);
    uint32_t first_x, first_y;
    if (!glyf_lists(first_flag, end, points, &first_x, &first_y)) {
        *result = gfx_result::invalid_format;
        return true;
    }
    glyf_cursor flags(this, first_flag, end), x_steps(this, first_x, end), y_steps(this, first_y, end);
    uint8_t flag = 0, repeats = 0;
    int32_t x = 0, y = 0;
    uint32_t i = 0;
    for (int c = 0; c < contours; ++c) {
        const uint32_t last = u16(position + uint32_t(c) * 2);
        // The first point on the curve starts the contour. When the first of all
        // is a control, it waits for the end, and the last one, or the
        // middle of the first two, starts it.
        int32_t start_x = 0, start_y = 0, wait_x = 0, wait_y = 0, ctl_x = 0, ctl_y = 0;
        bool started = false, waiting = false, has_ctl = false;
        for (; i <= last && i < points; ++i) {
            if (repeats != 0) {
                --repeats;
            } else {
                flag = flags.u8();
                if (flag & 8u) repeats = flags.u8();
            }
            x += x_steps.step(flag, 2, 16);
            y += y_steps.step(flag, 4, 32);
            if (flags.failed || x_steps.failed || y_steps.failed) {
                *result = gfx_result::invalid_format;
                return true;
            }
            int32_t px, py;
            at.map(int32_t(uint32_t(x) << 8), int32_t(uint32_t(y) << 8), &px, &py);
            const bool on = (flag & 1u) != 0;
            if (!started) {
                if (on) {
                    start_x = px;
                    start_y = py;
                } else if (!waiting) {
                    wait_x = px;
                    wait_y = py;
                    waiting = true;
                    continue;
                } else {
                    start_x = (wait_x + px) / 2;
                    start_y = (wait_y + py) / 2;
                    ctl_x = px;
                    ctl_y = py;
                    has_ctl = true;
                }
                started = true;
                if (!sink.move(start_x, start_y)) return false;
            } else if (on) {
                if (!(has_ctl ? sink.quad(ctl_x, ctl_y, px, py) : sink.line(px, py))) return false;
                has_ctl = false;
            } else {
                if (has_ctl && !sink.quad(ctl_x, ctl_y, (ctl_x + px) / 2, (ctl_y + py) / 2)) return false;
                ctl_x = px;
                ctl_y = py;
                has_ctl = true;
            }
        }
        if (!started) continue;
        // back around to the start
        if (waiting) {
            if (has_ctl && !sink.quad(ctl_x, ctl_y, (ctl_x + wait_x) / 2, (ctl_y + wait_y) / 2)) return false;
            ctl_x = wait_x;
            ctl_y = wait_y;
            has_ctl = true;
        }
        if (has_ctl && !sink.quad(ctl_x, ctl_y, start_x, start_y)) return false;
    }
    return true;
}

// ---- CFF outlines ----

bool ttf_font_decoder::read_index(uint32_t at, cff_index* out_index, uint32_t* out_end) const {
    uint8_t b[3];
    if (!read_at(at, b, 2)) return false;
    *out_index = cff_index{0, 0, be16(b), 1};
    if (out_index->count == 0) {
        *out_end = at + 2;
        return true;
    }
    if (!read_at(at, b, 3) || b[2] < 1 || b[2] > 4) return false;
    out_index->offset_size = b[2];
    out_index->offsets = at + 3;
    out_index->data = at + 2 + (uint32_t(out_index->count) + 1u) * b[2];
    uint32_t last, size;
    if (!object(*out_index, out_index->count - 1u, &last, &size)) return false;
    *out_end = last + size;
    return true;
}
bool ttf_font_decoder::object(const cff_index& index, uint32_t i, uint32_t* out_offset, uint32_t* out_size) const {
    if (i >= index.count) return false;
    uint8_t b[8];
    const size_t n = index.offset_size;
    if (!read_at(index.offsets + i * uint32_t(n), b, n * 2)) return false;
    uint32_t from = 0, to = 0;
    for (size_t k = 0; k < n; ++k) {
        from = from << 8 | b[k];
        to = to << 8 | b[n + k];
    }
    if (from == 0 || to < from) return false;
    *out_offset = index.data + from;
    *out_size = to - from;
    return true;
}
// a DICT entry's operands (whole numbers: reals read as 0). in_out_count takes
// the most to read, and receives how many there were
bool ttf_font_decoder::dict(uint32_t offset, uint32_t size, uint16_t key, int32_t* out_values, int* in_out_count) const {
    glyf_cursor c(this, offset, offset + size);
    const int most = *in_out_count;
    int32_t values[4] = {};
    int n = 0;
    while (c.position() < offset + size && !c.failed) {
        const uint8_t b = c.u8();
        if (b <= 21) {
            const uint16_t op = b == 12 ? uint16_t(0x0C00u | c.u8()) : b;
            if (op == key) {
                *in_out_count = n < most ? n : most;
                for (int i = 0; i < *in_out_count; ++i) out_values[i] = values[i];
                return !c.failed;
            }
            n = 0;
            continue;
        }
        int32_t v = 0;
        if (b == 28) {
            v = c.s16();
        } else if (b == 29) {
            const uint32_t h = uint32_t(c.s16()) << 16;
            v = int32_t(h | (uint32_t(c.s16()) & 0xFFFFu));
        } else if (b == 30) {
            while (!c.failed && (c.u8() & 0x0Fu) != 0x0Fu) {}
        } else if (b >= 32 && b <= 246) {
            v = int32_t(b) - 139;
        } else if (b >= 247 && b <= 250) {
            v = (int32_t(b) - 247) * 256 + c.u8() + 108;
        } else if (b >= 251 && b <= 254) {
            v = -(int32_t(b) - 251) * 256 - c.u8() - 108;
        }
        if (n < 4) values[n++] = v;
    }
    return false;
}
// the local subroutines of a DICT's Private DICT
void ttf_font_decoder::private_subrs(uint32_t offset, uint32_t size, cff_index* out_index) const {
    *out_index = cff_index();
    int32_t v[2] = {};
    int n = 2;
    if (!dict(offset, size, 18, v, &n) || n != 2 || v[0] <= 0 || v[1] <= 0) return;
    const uint32_t at = m_cff_base + uint32_t(v[1]);
    int32_t subrs = 0;
    n = 1;
    uint32_t end;
    if (!dict(at, uint32_t(v[0]), 19, &subrs, &n) || n != 1 || subrs <= 0) return;
    if (!read_index(at + uint32_t(subrs), out_index, &end)) *out_index = cff_index();
}
gfx_result ttf_font_decoder::open_cff(const table& t) {
    m_cff_base = t.offset;
    uint8_t b[4];
    if (!read_at(t.offset, b, 4)) return gfx_result::io_error;
    if (b[0] != 1) return gfx_result::not_supported;
    cff_index names, tops, strings;
    uint32_t end = t.offset + b[2], top, top_size;
    if (!read_index(end, &names, &end) || !read_index(end, &tops, &end) || !read_index(end, &strings, &end) || !read_index(end, &m_global, &end) ||
        !object(tops, 0, &top, &top_size)) {
        return gfx_result::invalid_format;
    }
    int32_t v = 0;
    int n = 1;
    if (dict(top, top_size, 0x0C06, &v, &n) && n == 1 && v != 2) return gfx_result::not_supported;  // Type 1 charstrings
    n = 1;
    if (!dict(top, top_size, 17, &v, &n) || n != 1 || v <= 0 || !read_index(t.offset + uint32_t(v), &m_chars, &end)) return gfx_result::invalid_format;
    if (m_chars.count < m_glyphs) m_glyphs = m_chars.count;
    if (m_glyphs == 0) return gfx_result::invalid_format;
    private_subrs(top, top_size, &m_local);
    // a CID font has several, and a table of which glyph uses which
    n = 1;
    m_cid = dict(top, top_size, 0x0C24, &v, &n) && n == 1 && v > 0;
    if (m_cid) {
        if (!read_index(t.offset + uint32_t(v), &m_fonts, &end)) return gfx_result::invalid_format;
        n = 1;
        if (!dict(top, top_size, 0x0C25, &v, &n) || n != 1 || v <= 0) return gfx_result::invalid_format;
        m_fd_select = t.offset + uint32_t(v);
    }
    return gfx_result::success;
}

// a charstring being run
struct ttf_font_decoder::cff_run final {
    vector_outline_sink& sink;
    cff_index local;
    int32_t stack[k_cff_stack];  // 16.16
    int n;
    int32_t x, y;  // 24.8, as the sink takes them, with 8 more bits
    int hints, operators;
    bool has_width, done, failed;

    // steps from the current point, 16.16
    bool move(int32_t dx, int32_t dy) {
        step(dx, dy);
        return sink.move(x >> 8, y >> 8);
    }
    bool line(int32_t dx, int32_t dy) {
        step(dx, dy);
        return sink.line(x >> 8, y >> 8);
    }
    bool curve(int32_t dx1, int32_t dy1, int32_t dx2, int32_t dy2, int32_t dx3, int32_t dy3) {
        step(dx1, dy1);
        const int32_t x1 = x >> 8, y1 = y >> 8;
        step(dx2, dy2);
        const int32_t x2 = x >> 8, y2 = y >> 8;
        step(dx3, dy3);
        return sink.cubic(x1, y1, x2, y2, x >> 8, y >> 8);
    }
    void step(int32_t dx, int32_t dy) {
        // (a damaged file's may wrap: anywhere is as good as anywhere else)
        x = int32_t(uint32_t(x) + uint32_t(dx));
        y = int32_t(uint32_t(y) + uint32_t(dy));
    }
    // The first operator that clears the stack may have the glyph's width under
    // its operands. Where the operands start.
    int operands(int count) {
        const int extra = !has_width && n > count ? n - count : 0;
        has_width = true;
        return extra;
    }
};
bool ttf_font_decoder::cff_outline(cff_run& r, uint32_t offset, uint32_t size, int depth) const {
    glyf_cursor c(this, offset, offset + size);
    int32_t* const s = r.stack;
    const auto fail = [&r] {
        r.failed = r.done = true;
        return true;
    };
    while (!r.done) {
        if (c.position() >= offset + size) return true;  // (as good as a return)
        const uint8_t b = c.u8();
        if (c.failed) return fail();
        if (b >= 32 || b == 28) {
            int32_t v;
            if (b == 28) v = int32_t(uint32_t(c.s16()) << 16);
            else if (b <= 246) v = (int32_t(b) - 139) * 65536;
            else if (b <= 250) v = ((int32_t(b) - 247) * 256 + c.u8() + 108) * 65536;
            else if (b <= 254) v = (-(int32_t(b) - 251) * 256 - c.u8() - 108) * 65536;
            else {
                const uint32_t h = uint32_t(c.s16()) << 16;
                v = int32_t(h | (uint32_t(c.s16()) & 0xFFFFu));
            }
            if (c.failed || r.n >= k_cff_stack) return fail();
            s[r.n++] = v;
            continue;
        }
        if (++r.operators > k_max_operators) return fail();
        int i = 0;
        const int n = r.n;
        bool go = true;  // false once the sink has had enough
        switch (b) {
            case 1: case 3: case 18: case 23:  // hints: only how many matters
                r.hints += n / 2;
                r.has_width = true;
                break;
            case 19: case 20:  // hint masks, after any hints not yet declared
                r.hints += n / 2;
                r.has_width = true;
                if (r.hints > k_max_hints) return fail();
                for (int k = 0; k < (r.hints + 7) / 8; ++k) (void)c.u8();
                break;
            case 21:  // rmoveto
                i = r.operands(2);
                if (n - i < 2) return fail();
                go = r.move(s[i], s[i + 1]);
                break;
            case 22:  // hmoveto
                i = r.operands(1);
                if (n - i < 1) return fail();
                go = r.move(s[i], 0);
                break;
            case 4:  // vmoveto
                i = r.operands(1);
                if (n - i < 1) return fail();
                go = r.move(0, s[i]);
                break;
            case 5:  // rlineto
                for (; go && i + 2 <= n; i += 2) go = r.line(s[i], s[i + 1]);
                break;
            case 6: case 7:  // hlineto, vlineto: taking turns
                for (bool across = b == 6; go && i < n; ++i, across = !across) go = across ? r.line(s[i], 0) : r.line(0, s[i]);
                break;
            case 8:  // rrcurveto
                for (; go && i + 6 <= n; i += 6) go = r.curve(s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]);
                break;
            case 24:  // rcurveline
                for (; go && i + 8 <= n; i += 6) go = r.curve(s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]);
                if (go && i + 2 <= n) go = r.line(s[i], s[i + 1]);
                break;
            case 25:  // rlinecurve
                for (; go && i + 8 <= n; i += 2) go = r.line(s[i], s[i + 1]);
                if (go && i + 6 <= n) go = r.curve(s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]);
                break;
            case 26: case 27: {  // vvcurveto, hhcurveto
                int32_t across = 0;
                if (n & 1) across = s[i++];
                for (; go && i + 4 <= n; i += 4, across = 0) {
                    go = b == 26 ? r.curve(across, s[i], s[i + 1], s[i + 2], 0, s[i + 3]) : r.curve(s[i], across, s[i + 1], s[i + 2], s[i + 3], 0);
                }
                break;
            }
            case 30: case 31:  // vhcurveto, hvcurveto: taking turns
                for (bool across = b == 31; go && i + 4 <= n; i += 4, across = !across) {
                    const int32_t end = n - i == 5 ? s[i + 4] : 0;
                    go = across ? r.curve(s[i], 0, s[i + 1], s[i + 2], end, s[i + 3]) : r.curve(0, s[i], s[i + 1], s[i + 2], s[i + 3], end);
                }
                break;
            case 10: case 29: {  // callsubr, callgsubr
                const cff_index& subrs = b == 10 ? r.local : m_global;
                const int32_t bias = subrs.count < 1240 ? 107 : subrs.count < 33900 ? 1131 : 32768;
                uint32_t at, length;
                if (n < 1 || depth >= k_max_subrs) return fail();
                const int32_t which = (s[--r.n] >> 16) + bias;
                if (which < 0 || !object(subrs, uint32_t(which), &at, &length)) return fail();
                if (!cff_outline(r, at, length, depth + 1)) return false;
                continue;  // (the stack is the subroutine's to clear)
            }
            case 11: return true;  // return
            case 14:  // endchar
                r.done = true;
                return true;
            case 12: {
                const uint8_t e = c.u8();
                if (e == 35 && n >= 13) {  // flex
                    go = r.curve(s[0], s[1], s[2], s[3], s[4], s[5]) && r.curve(s[6], s[7], s[8], s[9], s[10], s[11]);
                } else if (e == 34 && n >= 7) {  // hflex
                    go = r.curve(s[0], 0, s[1], s[2], s[3], 0) && r.curve(s[4], 0, s[5], int32_t(0u - uint32_t(s[2])), s[6], 0);
                } else if (e == 36 && n >= 9) {  // hflex1
                    const int32_t back = int32_t(0u - (uint32_t(s[1]) + uint32_t(s[3]) + uint32_t(s[7])));
                    go = r.curve(s[0], s[1], s[2], s[3], s[4], 0) && r.curve(s[5], 0, s[6], s[7], s[8], back);
                } else if (e == 37 && n >= 11) {  // flex1: ends level with where it began, one way
                    uint32_t dx = 0, dy = 0;
                    for (int k = 0; k < 10; k += 2) {
                        dx += uint32_t(s[k]);
                        dy += uint32_t(s[k + 1]);
                    }
                    const uint32_t ax = int32_t(dx) < 0 ? 0u - dx : dx, ay = int32_t(dy) < 0 ? 0u - dy : dy;
                    const bool across = ax > ay;
                    go = r.curve(s[0], s[1], s[2], s[3], s[4], s[5]) &&
                         r.curve(s[6], s[7], s[8], s[9], across ? s[10] : int32_t(0u - dx), across ? int32_t(0u - dy) : s[10]);
                } else {
                    return fail();  // arithmetic, which fonts don't use
                }
                break;
            }
            default: return fail();
        }
        if (!go) {
            r.done = true;
            return false;
        }
        r.n = 0;
    }
    return true;
}
gfx_result ttf_font_decoder::cff_glyph(uint32_t index, vector_outline_sink& sink) const {
    uint32_t at, size;
    if (!object(m_chars, index, &at, &size)) return gfx_result::invalid_format;
    cff_run r{sink, m_local, {}, 0, 0, 0, 0, 0, false, false, false};
    if (m_cid) {
        // which of its fonts the glyph is in
        uint32_t fd = 0;
        uint8_t format = 0, v = 0;
        if (!read_at(m_fd_select, &format, 1)) return gfx_result::io_error;
        if (format == 0) {
            if (!read_at(m_fd_select + 1 + index, &v, 1)) return gfx_result::io_error;
            fd = v;
        } else if (format == 3) {
            // the last range that starts at or before it
            uint32_t lo = 0, hi = u16(m_fd_select + 1);
            while (hi - lo > 1 && hi > lo) {
                const uint32_t mid = lo + (hi - lo) / 2;
                if (u16(m_fd_select + 3 + mid * 3) <= index) lo = mid; else hi = mid;
            }
            if (!read_at(m_fd_select + 5 + lo * 3, &v, 1)) return gfx_result::io_error;
            fd = v;
        } else {
            return gfx_result::not_supported;
        }
        uint32_t d, d_size;
        if (!object(m_fonts, fd, &d, &d_size)) return gfx_result::invalid_format;
        private_subrs(d, d_size, &r.local);
    }
    (void)cff_outline(r, at, size, 0);
    return r.failed ? gfx_result::invalid_format : gfx_result::success;
}
}  // namespace gfx
