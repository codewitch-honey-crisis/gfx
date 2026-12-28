#include <gfx_text.hpp>
namespace gfx {
// ---- text_layout_cache ----
text_layout_cache::text_layout_cache(size_t slots, allocator& alloc) : m_alloc(&alloc), m_slots(nullptr), m_pairs(nullptr), m_count(4) {
    while (m_count < slots && m_count < 16384) m_count *= 2;
}
gfx_result text_layout_cache::glyph(const font& f, fixed24_8 size, int32_t codepoint, int32_t next_codepoint, font_glyph* out_glyph) {
    if (m_slots == nullptr) {
        m_slots = allocate_array<slot>(*m_alloc, m_count);
        if (m_slots == nullptr) return f.glyph(size, codepoint, next_codepoint, out_glyph);
        for (size_t i = 0; i < m_count; ++i) m_slots[i].font = 0;  // (no font's id)
    }
    // neighboring codepoints get neighboring slots
    const uint32_t h = uint32_t(codepoint) + f.id() * 97u + uint32_t(size.raw) * 7u;
    slot& s = m_slots[h & (m_count - 1)];
    if (s.font != f.id() || s.size != size.raw || s.codepoint != codepoint) {
        s.font = 0;
        const gfx_result r = f.glyph(size, codepoint, 0, &s.glyph);
        if (r != gfx_result::success) return r;
        s.font = f.id();
        s.size = size.raw;
        s.codepoint = codepoint;
    }
    *out_glyph = s.glyph;
    // Pairs are kept apart: there are many more of them than of glyphs.
    if (next_codepoint != 0 && f.kerning()) out_glyph->advance += kern(f, *out_glyph, codepoint, next_codepoint);
    return gfx_result::success;
}
fixed24_8 text_layout_cache::kern(const font& f, const font_glyph& glyph, int32_t codepoint, int32_t next_codepoint) {
    if (m_pairs == nullptr) {
        m_pairs = allocate_array<pair>(*m_alloc, m_count * ways);
        if (m_pairs == nullptr) return f.kern(glyph, next_codepoint);
        for (size_t i = 0; i < m_count * ways; ++i) m_pairs[i].a = 0;  // (no pair: a codepoint is never 0)
    }
    const uint32_t face = (f.id() * 97u + uint32_t(glyph.size.raw)) * 2654435769u;
    const uint32_t a = (uint32_t(codepoint) << 11) | (face >> 21), b = (uint32_t(next_codepoint) << 11) | ((face >> 10) & 0x7FFu);
    uint32_t h = (a ^ (b >> 11)) * 2654435769u;
    h ^= h >> 15;
    // any of a few places, the newest first
    pair* const p = m_pairs + ((h & (m_count - 1)) * ways);
    for (size_t i = 0; i < ways; ++i) {
        if (p[i].a == a && p[i].b == b) return p[i].kern;
    }
    for (size_t i = ways - 1; i > 0; --i) p[i] = p[i - 1];
    p[0] = pair{a, b, f.kern(glyph, next_codepoint)};
    return p[0].kern;
}
void text_layout_cache::clear(bool release) {
    if (!release) {
        for (size_t i = 0; m_slots != nullptr && i < m_count; ++i) m_slots[i].font = 0;
        for (size_t i = 0; m_pairs != nullptr && i < m_count * ways; ++i) m_pairs[i].a = 0;
        return;
    }
    if (m_slots != nullptr) deallocate_array(*m_alloc, m_slots, m_count);
    if (m_pairs != nullptr) deallocate_array(*m_alloc, m_pairs, m_count * ways);
    m_slots = nullptr;
    m_pairs = nullptr;
}

// ---- default_text_layout ----

// The text and the rectangle it goes in, seen upright: x runs along the lines
// from 0 to width, y down them from 0 to height (24.8), whichever way the
// text is turned on the destination.
struct default_text_layout::frame final {
    const uint8_t* text;
    size_t size;
    const font* f;
    const text_encoder* encoding;
    fixed24_8 font_size;
    font_metrics metrics;
    srect16 inner;  // on the destination
    int32_t width, height;
    int32_t tab;
    rotation turned;
    bool ascii;  // a byte under 128 is its own codepoint

    // the codepoint at a position, and its length
    int32_t decode(size_t at, size_t* out_length) const {
        if (ascii && at < size && text[at] < 0x80) {
            *out_length = 1;
            return text[at];
        }
        int32_t cp = 0;
        *out_length = at < size ? encoding->next(text + at, size - at, &cp) : 0;
        return cp;
    }
    int32_t next_of(size_t at) const {
        size_t n;
        const int32_t cp = decode(at, &n);
        return n != 0 && cp >= 0x20 ? cp : 0;
    }
    // where a point in the frame (24.8) lands
    pointfx map_point(int32_t x, int32_t y) const {
        const int32_t fw = width & ~255, fh = height & ~255;
        if (uint8_t(turned) & 4u) x = fw - x;
        int32_t u = x, v = y;
        switch (uint8_t(turned) & 3u) {
            case 0: break;
            case 1: u = fh - y; v = x; break;
            case 2: u = fw - x; v = fh - y; break;
            default: u = y; v = fw - x; break;
        }
        return pointfx(fixed24_8::from_raw(u + int32_t(inner.x1) * 256), fixed24_8::from_raw(v + int32_t(inner.y1) * 256));
    }
    // where a rectangle in the frame (whole pixels) lands
    srect16 map(int32_t x, int32_t y, int32_t w, int32_t h) const {
        const int32_t fw = width >> 8, fh = height >> 8;
        if (uint8_t(turned) & 4u) x = fw - x - w;
        int32_t u = x, v = y;
        switch (uint8_t(turned) & 3u) {
            case 0: break;
            case 1: u = fh - y - h; v = x; break;
            case 2: u = fw - x - w; v = fh - y - h; break;
            default: u = y; v = fw - x - w; break;
        }
        u += inner.x1;
        v += inner.y1;
        const size16 d = rotate_size(size16(uint16_t(w), uint16_t(h)), turned);
        const auto px = [](int32_t c) { return int16_t(c < -32768 ? -32768 : c > 32767 ? 32767 : c); };
        return srect16(px(u), px(v), px(u + d.width - 1), px(v + d.height - 1));
    }
};
struct default_text_layout::line final {
    size_t end;     // of what's written
    size_t next;    // where the next line starts
    int32_t width;  // without the spaces at its end, 24.8
    bool more;      // there is a next line
    bool split;     // it broke inside a word
};
namespace {
bool is_space(int32_t cp) { return cp == ' ' || cp == '\t' || (cp >= 0x2000 && cp <= 0x200B && cp != 0x2007) || cp == 0x3000; }
bool is_newline(int32_t cp) { return cp >= '\n' && cp <= '\r'; }
int32_t round_px(int32_t raw) { return (raw + 128) >> 8; }
}  // namespace

gfx_result default_text_layout::get(const frame& f, int32_t codepoint, int32_t next, font_glyph* out_glyph) const {
    return cache != nullptr ? cache->glyph(*f.f, f.font_size, codepoint, next, out_glyph) : f.f->glyph(f.font_size, codepoint, next, out_glyph);
}
default_text_layout::frame default_text_layout::make_frame(const text_info& info, const srect16& bounds) const {
    frame f{};
    const srect16 b = bounds.normalize();
    f.text = static_cast<const uint8_t*>(info.text);
    f.size = info.text == nullptr ? 0 : info.text_byte_count;
    f.f = info.text_font;
    f.encoding = info.encoding;
    // (an encoder of an app's own is always asked)
    f.ascii = info.encoding == &text_encoding::utf8 || info.encoding == &text_encoding::latin1;
    f.font_size = info.font_size;
    f.turned = turned;
    const int32_t w = int32_t(b.x2) - b.x1 + 1 - margins.x1 - margins.x2, h = int32_t(b.y2) - b.y1 + 1 - margins.y1 - margins.y2;
    f.inner = srect16(int16_t(b.x1 + margins.x1), int16_t(b.y1 + margins.y1), 0, 0);
    f.width = (rotation_swaps_axes(turned) ? h : w) * 256;
    f.height = (rotation_swaps_axes(turned) ? w : h) * 256;
    return f;
}
// the line starting at start
gfx_result default_text_layout::next_line(const frame& f, size_t start, line* out_line) const {
    size_t at = start;
    int32_t x = 0;
    int32_t ink = 0;  // the width up to the last character that isn't a space
    // the last place a word ended: where, the width there, and where the next one starts
    bool can_break = false, in_space = false;
    size_t break_end = 0, break_next = 0;
    int32_t break_width = 0;
    *out_line = line{start, start, 0, false, false};
    while (at < f.size) {
        size_t n;
        const int32_t cp = f.decode(at, &n);
        if (n == 0) break;
        if (is_newline(cp)) {
            out_line->end = at;
            out_line->next = at + n;
            if (cp == '\r' && f.decode(at + n, &n) == '\n') out_line->next += n;  // one newline, not two
            out_line->width = ink;
            out_line->more = true;
            return gfx_result::success;
        }
        if (cp == '\t') {
            if (!in_space) {
                break_end = at;
                break_width = ink;
            }
            x = (x / f.tab + 1) * f.tab;
        } else if (cp >= 0x20) {
            font_glyph g;
            const gfx_result r = get(f, cp, f.next_of(at + n), &g);
            if (r != gfx_result::success) return r;
            if (is_space(cp)) {
                if (!in_space) {
                    break_end = at;
                    break_width = ink;
                }
            } else {
                int32_t right = (int32_t(g.offset.x) + g.dimensions.width) * 256;
                if (g.advance.raw > right) right = g.advance.raw;
                right += x;
                if (wrap != text_wrap::none && right > f.width && at > start) {
                    out_line->more = true;
                    if (in_space) {  // a word that doesn't fit after a space, which is where to break either way
                        out_line->end = break_end;
                        out_line->width = break_width;
                        out_line->next = at;
                    } else if (wrap == text_wrap::word && can_break) {
                        out_line->end = break_end;
                        out_line->width = break_width;
                        out_line->next = break_next;
                    } else {
                        out_line->end = out_line->next = at;
                        out_line->width = ink;
                        out_line->split = true;
                    }
                    return gfx_result::success;
                }
                ink = right;
            }
            x += g.advance.raw;
        }
        at += n;
        in_space = is_space(cp);
        if (in_space) {
            can_break = break_end > start;
            break_next = at;
        } else if (cp == '-') {
            can_break = true;
            break_end = break_next = at;
            break_width = ink;
        }
    }
    out_line->end = out_line->next = f.size;
    out_line->width = ink;
    return gfx_result::success;
}
// how many lines the text makes, and the widest one's width
gfx_result default_text_layout::extent(const frame& f, int32_t* out_width, uint32_t* out_lines, bool* out_split) const {
    *out_width = 0;
    *out_lines = 0;
    *out_split = false;
    line l{0, 0, 0, true, false};
    while (l.more) {
        const gfx_result r = next_line(f, l.next, &l);
        if (r != gfx_result::success) return r;
        if (l.width > *out_width) *out_width = l.width;
        if (l.split) *out_split = true;
        ++*out_lines;
    }
    return gfx_result::success;
}
// works out the size, its metrics and the tab stops
gfx_result default_text_layout::prepare(frame* f) const {
    const auto measure_font = [this](frame* t) {
        gfx_result r = t->f->metrics(t->font_size, &t->metrics);
        if (r != gfx_result::success) return r;
        font_glyph m;
        r = get(*t, 'M', 0, &m);
        if (r != gfx_result::success) return r;
        t->tab = m.advance.raw * (tab_width == 0 ? 1 : tab_width);
        if (t->tab < 256) t->tab = 256;
        return r;
    };
    if (f->font_size.raw > 0) return measure_font(f);
    if (f->font_size.raw < 0) return gfx_result::invalid_argument;
    // a size of 0: the largest of the font's own sizes (any whole one, if it
    // has none) that fits without breaking a word, or its smallest
    size_t count = f->f->sizes();
    const bool any = count == 0;
    if (any) count = size_t(f->height > int32_t(65536) ? 256 : f->height < 256 ? 1 : f->height >> 8);
    fixed24_8 best, smallest;
    size_t lo = 0, hi = count;
    for (size_t i = 0; i < count; ++i) {
        // (sizes of a scalable font fit or don't in order: halve the range)
        const size_t k = any ? (lo + hi) / 2 : i;
        if (any && lo >= hi) break;
        const fixed24_8 s = any ? fixed24_8(int32_t(k + 1)) : f->f->size_at(k);
        if (any) smallest = fixed24_8(1);
        if (!any && (smallest.raw == 0 || s < smallest)) smallest = s;
        if (!any && s <= best) continue;
        frame t = *f;
        t.font_size = s;
        int32_t width = 0;
        uint32_t lines = 0;
        bool split = false;
        gfx_result r = measure_font(&t);
        if (r == gfx_result::success) r = extent(t, &width, &lines, &split);
        if (r != gfx_result::success) return r;
        const bool fits = !split && width <= f->width && int64_t(lines) * t.metrics.line_advance.raw <= f->height;
        if (fits) {
            best = s;
            lo = k + 1;
        } else {
            hi = k;
        }
    }
    f->font_size = best.raw != 0 ? best : smallest;
    return measure_font(f);
}
namespace {
int32_t justified(int32_t space, int which) { return which == 0 ? 0 : which == 1 ? space / 2 : space; }
}  // namespace
gfx_result default_text_layout::layout(const text_info& info, const srect16& bounds, text_glyph_callback callback, void* state) const {
    return place(info, bounds, nullptr, callback, state);
}
gfx_result default_text_layout::layout_visible(const text_info& info, const srect16& bounds, const srect16& visible, text_glyph_callback callback, void* state) const {
    return place(info, bounds, &visible, callback, state);
}
gfx_result default_text_layout::place(const text_info& info, const srect16& bounds, const srect16* visible, text_glyph_callback callback, void* state) const {
    if (info.text_font == nullptr || info.encoding == nullptr || callback == nullptr) return gfx_result::invalid_argument;
    frame f = make_frame(info, bounds);
    if (f.size == 0 || f.width <= 0 || f.height <= 0) return gfx_result::success;
    gfx_result r = prepare(&f);
    if (r != gfx_result::success) return r;
    const int across = int(justify) % 3, down = int(justify) / 3;
    const int32_t advance = f.metrics.line_advance.raw;
    int32_t top = 0;
    if (down != 0) {
        int32_t width;
        uint32_t lines;
        bool split;
        r = extent(f, &width, &lines, &split);
        if (r != gfx_result::success) return r;
        top = justified(f.height - int32_t(lines) * advance, down);
    }
    // the part of the frame, top to bottom, whose lines are wanted. A line's glyphs can
    // stick out of it (an accent, a swash), so any within half a line are too.
    int32_t from = 0, to = f.height;
    if (visible != nullptr) {
        const srect16 all = f.map(0, 0, f.width >> 8, f.height >> 8);
        int32_t a, b;  // from the frame's top edge, down
        switch (uint8_t(turned) & 3u) {
            case 0: a = visible->y1 - int32_t(all.y1); b = visible->y2 - int32_t(all.y1); break;
            case 1: a = all.x2 - int32_t(visible->x2); b = all.x2 - int32_t(visible->x1); break;
            case 2: a = all.y2 - int32_t(visible->y2); b = all.y2 - int32_t(visible->y1); break;
            default: a = visible->x1 - int32_t(all.x1); b = visible->x2 - int32_t(all.x1); break;
        }
        a = a * 256 - advance / 2;
        b = (b + 1) * 256 + advance / 2;
        if (a > from) from = a;
        if (b < to) to = b;
    }
    line l{0, 0, 0, true, false};
    for (; l.more && top < to; top += advance) {
        size_t at = l.next;
        // a line of plain left-justified text needs no looking ahead
        const bool ahead = across != 0 || wrap != text_wrap::none || top + advance <= from;
        if (ahead) {
            r = next_line(f, at, &l);
            if (r != gfx_result::success) return r;
            if (top + advance <= from) continue;  // above the rectangle, or what shows of it
        }
        int32_t x = across == 0 ? 0 : justified(f.width - l.width, across);
        const int32_t start = x, baseline = round_px(top + f.metrics.ascent.raw);
        const size_t end = ahead ? l.end : f.size;
        if (!ahead) l.more = false;
        while (at < end) {
            size_t n;
            const int32_t cp = f.decode(at, &n);
            if (n == 0) break;
            if (!ahead && is_newline(cp)) {
                l.next = at + n;
                if (cp == '\r' && f.decode(l.next, &n) == '\n') l.next += n;
                l.more = true;
                break;
            }
            if (cp == '\t') {
                x = start + ((x - start) / f.tab + 1) * f.tab;
            } else if (cp >= 0x20) {
                text_glyph g;
                r = get(f, cp, f.next_of(at + n), &g.glyph);
                if (r != gfx_result::success) return r;
                const size16 d = g.glyph.dimensions;
                if (d.width != 0 && d.height != 0) {
                    g.codepoint = cp;
                    g.position = at;
                    g.turned = turned;
                    g.location = f.map(round_px(x) + g.glyph.offset.x, baseline + g.glyph.offset.y, d.width, d.height).point1();
                    g.pen = f.map_point(x, baseline * 256);
                    r = callback(g, state);
                    if (r != gfx_result::success) return r;
                }
                x += g.glyph.advance.raw;
            }
            at += n;
        }
    }
    return gfx_result::success;
}
gfx_result default_text_layout::measure(const text_info& info, const srect16& bounds, srect16* out_area, fixed24_8* out_font_size) const {
    if (info.text_font == nullptr || info.encoding == nullptr || out_area == nullptr) return gfx_result::invalid_argument;
    frame f = make_frame(info, bounds);
    if (f.size == 0 || f.width <= 0 || f.height <= 0) return gfx_result::canceled;
    int32_t width;
    uint32_t lines;
    bool split;
    gfx_result r = prepare(&f);
    if (r == gfx_result::success) r = extent(f, &width, &lines, &split);
    if (r != gfx_result::success) return r;
    const int32_t height = int32_t(lines) * f.metrics.line_advance.raw;
    const int32_t x = justified(f.width - width, int(justify) % 3), y = justified(f.height - height, int(justify) / 3);
    const int32_t x1 = x >> 8, y1 = y >> 8, x2 = (x + width + 255) >> 8, y2 = (y + height + 255) >> 8;
    *out_area = f.map(x1, y1, x2 > x1 ? x2 - x1 : 1, y2 > y1 ? y2 - y1 : 1);
    if (out_font_size != nullptr) *out_font_size = f.font_size;
    return gfx_result::success;
}
gfx_result default_text_layout::lines(const text_info& info, const srect16& bounds, text_line_callback callback, void* state) const {
    if (info.text_font == nullptr || info.encoding == nullptr || callback == nullptr) return gfx_result::invalid_argument;
    frame f = make_frame(info, bounds);
    gfx_result r = prepare(&f);
    if (r != gfx_result::success) return r;
    text_line out{};
    line l{0, 0, 0, true, false};
    for (; l.more; ++out.index) {
        out.start = l.next;
        r = next_line(f, l.next, &l);
        if (r != gfx_result::success) return r;
        out.end = l.end;
        out.next = l.next;
        out.left = fixed24_8::from_raw(justified(f.width - l.width, int(justify) % 3));
        out.width = fixed24_8::from_raw(l.width);
        out.more = l.more;
        out.split = l.split;
        r = callback(out, state);
        if (r != gfx_result::success) return r;
    }
    return gfx_result::success;
}
// Goes along a line as place() does. visit(position, x, the width of the character there) says whether to go on, and out_x is where it stopped
template <typename Visit>
gfx_result default_text_layout::walk(const frame& f, const text_line& on, size_t end, int32_t* out_x, const Visit& visit) const {
    const int32_t start = on.left.raw;
    int32_t x = start;
    if (end > f.size) end = f.size;
    for (size_t at = on.start; at < end;) {
        size_t n;
        const int32_t cp = f.decode(at, &n);
        if (n == 0 || is_newline(cp)) break;
        int32_t to = x;
        if (cp == '\t') {
            to = start + ((x - start) / f.tab + 1) * f.tab;
        } else if (cp >= 0x20) {
            font_glyph g;
            const gfx_result r = get(f, cp, f.next_of(at + n), &g);
            if (r != gfx_result::success) return r;
            to += g.advance.raw;
        }
        if (!visit(at, x, to - x)) break;
        x = to;
        at += n;
    }
    *out_x = x;
    return gfx_result::success;
}
gfx_result default_text_layout::offset_at(const text_info& info, const srect16& bounds, const text_line& line, size_t position, fixed24_8* out_offset) const {
    if (info.text_font == nullptr || info.encoding == nullptr || out_offset == nullptr) return gfx_result::invalid_argument;
    frame f = make_frame(info, bounds);
    gfx_result r = prepare(&f);
    if (r != gfx_result::success) return r;
    int32_t x = 0;
    r = walk(f, line, position < line.next ? position : line.next, &x, [](size_t, int32_t, int32_t) { return true; });
    *out_offset = fixed24_8::from_raw(x);
    return r;
}
gfx_result default_text_layout::position_at(const text_info& info, const srect16& bounds, const text_line& line, fixed24_8 offset, size_t* out_position) const {
    if (info.text_font == nullptr || info.encoding == nullptr || out_position == nullptr) return gfx_result::invalid_argument;
    frame f = make_frame(info, bounds);
    gfx_result r = prepare(&f);
    if (r != gfx_result::success) return r;
    int32_t x = 0;
    size_t found = line.end;
    r = walk(f, line, line.end, &x, [&](size_t at, int32_t left, int32_t width) {
        if (offset.raw >= left + width / 2) return true;
        found = at;
        return false;
    });
    *out_position = found;
    return r;
}
}  // namespace gfx
