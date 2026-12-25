#include <gfx_compression.hpp>
#include <gfx_tvg_image.hpp>
namespace gfx {
namespace {
enum : uint8_t { color_rgba8888 = 0, color_rgb565, color_rgbaf32, color_custom };
enum : uint8_t { style_flat = 0, style_linear, style_radial };
// the biggest picture's side, in the coordinates it's drawn in, that's worth doubling them for
constexpr uint32_t k_doubled_side = 4096;

// a float's bits as a channel, 0 to 255
uint8_t channel_of(uint32_t bits) {
    const uint32_t exponent = (bits >> 23) & 255u;
    if ((bits >> 31) != 0 || exponent < 118) return 0;  // (under 1/512)
    if (exponent >= 127) return 255;
    const uint32_t shift = 150u - exponent;  // 24 to 32
    const uint32_t v = ((bits & 0x7FFFFFu) | 0x800000u) * 255u;
    return uint8_t(((v >> (shift - 1u)) + 1u) >> 1);
}
}  // namespace

// one decode's memory
struct tvg_image_decoder::run final {
    using color_type = rgba_pixel<32>;
    // a paint, and what it points to
    struct style final {
        uint8_t kind;
        color_type flat;
        gradient_stop<color_type> stops[2];
        linear_gradient<color_type> linear;
        radial_gradient<color_type> radial;
        style() : kind(style_flat), flat(), stops(), linear({}, {}, stops, 2), radial({}, 0, stops, 2) {}
        vector_paint paint() const { return kind == style_linear ? vector_paint(linear) : kind == style_radial ? vector_paint(radial) : vector_paint(flat); }
    };
    struct point final {
        fixed24_8 x, y;
    };

    const tvg_image_decoder& d;
    helpers::byte_reader in;
    vector_image_sink& sink;
    color_type* colors;
    uint32_t color_count, color_room;
    uint32_t* lengths;  // a path's, for each of its segments
    uint32_t length_room;
    geometry shape;
    style fills, lines;
    gfx_result status;  // the first thing that went wrong
    uint8_t buffer[GFX_STREAM_BUFFER_SIZE];

    run(const tvg_image_decoder& decoder, vector_image_sink& out)
        : d(decoder), in(*decoder.m_stream, buffer, sizeof(buffer)), sink(out), colors(nullptr), color_count(0), color_room(0), lengths(nullptr), length_room(0), shape(*decoder.m_alloc),
          fills(), lines(), status(gfx_result::success) {}
    run(const run&) = delete;
    run& operator=(const run&) = delete;
    ~run() {
        if (colors != nullptr) deallocate_array(*d.m_alloc, colors, color_room);
        if (lengths != nullptr) deallocate_array(*d.m_alloc, lengths, length_room);
    }

    // ---- reading ----

    bool fail(gfx_result r) {
        if (status == gfx_result::success) status = r;
        return false;
    }
    // keeps a draw's or a geometry's result
    bool keep(gfx_result r) { return r == gfx_result::success || fail(r); }
    bool good() { return (in.ok() && status == gfx_result::success) || fail(gfx_result::io_error); }
    uint32_t little(unsigned bytes) {
        uint32_t v = 0;
        for (unsigned i = 0; i < bytes; ++i) v |= uint32_t(in.u8()) << (8 * i);
        return v;
    }
    uint32_t number() {
        uint32_t v = 0;
        for (unsigned shift = 0; shift < 35; shift += 7) {
            const uint32_t b = in.u8();
            if (shift == 28 && b > 15) break;  // more than 32 bits
            v |= (b & 127u) << shift;
            if (b < 128) return v;
        }
        (void)fail(gfx_result::invalid_format);
        return 0;
    }
    // a count, which is stored less one
    uint32_t count() {
        const uint32_t v = number();
        return v == 0xFFFFFFFFu ? v : v + 1u;
    }
    // a unit with so many bits of fraction, saturated to what a geometry holds
    int32_t raw(unsigned bits) {
        const uint32_t v = little(d.m_bytes);
        const int32_t s = d.m_bytes == 1 ? int32_t(int8_t(uint8_t(v))) : d.m_bytes == 2 ? int32_t(int16_t(uint16_t(v))) : int32_t(v);
        if (bits >= d.m_scale) {
            const unsigned up = bits - d.m_scale;
            const int32_t most = helpers::geometry_limit >> up;
            return s > most ? helpers::geometry_limit : s < -most ? -helpers::geometry_limit : s * (int32_t(1) << up);
        }
        const unsigned down = d.m_scale - bits;
        return helpers::geometry_clamp((s >> down) + ((s >> (down - 1u)) & 1), helpers::geometry_limit);
    }
    fixed24_8 unit() { return fixed24_8::from_raw(raw(8u + d.m_doublings)); }
    fixed24_8 angle_unit() { return fixed24_8::from_raw(raw(8)); }
    point at() {
        const fixed24_8 x = unit();
        return point{x, unit()};
    }
    // makes room for one more in an array
    template <typename T>
    bool room(T** array, uint32_t* capacity, uint32_t needed) {
        if (needed < *capacity) return true;
        const uint32_t more = *capacity == 0 ? 16u : *capacity * 2u;
        if (size_t(more) != more || more > 0x1FFFFFFFu) return fail(gfx_result::out_of_memory);
        T* const p = *array == nullptr ? allocate_array<T>(*d.m_alloc, more) : reallocate_array(*d.m_alloc, *array, *capacity, more);
        if (p == nullptr) return fail(gfx_result::out_of_memory);
        *array = p;
        *capacity = more;
        return true;
    }

    // ---- the header, after the sizes ----

    bool read_colors() {
        const uint32_t n = number();
        // (room is made as they're read, so a damaged count doesn't ask for gigabytes)
        for (uint32_t i = 0; i < n; ++i) {
            if (!good() || !room(&colors, &color_room, i)) return false;
            uint8_t c[4];
            if (d.m_colors == color_rgb565) {
                const uint32_t v = little(2), r = v & 31u, g = (v >> 5) & 63u, b = v >> 11;
                c[0] = uint8_t(r << 3 | r >> 2);
                c[1] = uint8_t(g << 2 | g >> 4);
                c[2] = uint8_t(b << 3 | b >> 2);
                c[3] = 255;
            } else {
                for (uint8_t& v : c) v = d.m_colors == color_rgbaf32 ? channel_of(little(4)) : in.u8();
            }
            colors[i] = color_type(c[0], c[1], c[2], c[3]);
            color_count = i + 1u;
        }
        return good();
    }

    // ---- commands ----

    color_type color_at(uint32_t index) {
        if (index < color_count) return colors[index];
        (void)fail(gfx_result::invalid_format);
        return color_type();
    }
    bool read_style(unsigned kind, style& s) {
        s.kind = uint8_t(kind);
        if (kind == style_flat) {
            s.flat = color_at(number());
            return good();
        }
        if (kind > style_radial) return fail(gfx_result::invalid_format);
        const point a = at(), b = at();
        s.stops[0] = gradient_stop<color_type>(ufixed16_16(0), color_at(number()));
        s.stops[1] = gradient_stop<color_type>(ufixed16_16(1), color_at(number()));
        if (a.x.raw == b.x.raw && a.y.raw == b.y.raw) {
            // it's all past its end
            s.kind = style_flat;
            s.flat = s.stops[1].color;
        } else if (kind == style_linear) {
            s.linear = linear_gradient<color_type>({a.x, a.y}, {b.x, b.y}, s.stops, 2);
        } else {
            const int64_t dx = int64_t(b.x.raw) - a.x.raw, dy = int64_t(b.y.raw) - a.y.raw;
            const uint32_t r = uint32_t(math::isqrt(uint64_t(dx * dx + dy * dy)));
            s.radial = radial_gradient<color_type>({a.x, a.y}, fixed24_8::from_raw(int32_t(r > uint32_t(helpers::geometry_limit) ? uint32_t(helpers::geometry_limit) : r)), s.stops, 2);
        }
        return good();
    }
    bool fill() { return keep(sink.fill(shape, fills.paint(), fill_rule::even_odd)); }
    bool stroke(fixed24_8 width) {
        if (width.raw < 0) width.raw = -width.raw;
        return keep(sink.stroke(shape, lines.paint(), stroke_style(width, line_cap::round, line_join::round)));
    }
    bool polygon(uint32_t n, bool closed) {
        shape.clear();
        for (uint32_t i = 0; i < n; ++i) {
            const point p = at();
            if (!good() || !keep(i == 0 ? shape.move_to(p.x, p.y) : shape.line_to(p.x, p.y))) return false;
        }
        return !closed || keep(shape.close());
    }
    bool rectangle() {
        shape.clear();
        const point p = at(), size = at();
        if (!good()) return false;
        const fixed24_8 x2 = p.x + size.x, y2 = p.y + size.y;
        return keep(shape.move_to(p.x, p.y)) && keep(shape.line_to(x2, p.y)) && keep(shape.line_to(x2, y2)) && keep(shape.line_to(p.x, y2)) && keep(shape.close());
    }
    bool separate_lines(uint32_t n) {
        shape.clear();
        for (uint32_t i = 0; i < n; ++i) {
            const point a = at(), b = at();
            if (!good() || !keep(shape.move_to(a.x, a.y)) || !keep(shape.line_to(b.x, b.y))) return false;
        }
        return true;
    }
    // One node of a path, from *out_now, which moves. whole: the shape has its segment from
    // the start. (Not inlined: it isn't there when a stretch is stroked.)
    GFX_NOINLINE bool step(uint8_t node, const point& start, bool whole, point* out_now) {
        gfx_result r;
        switch (node & 7u) {
            case 0:
                *out_now = at();
                r = shape.line_to(out_now->x, out_now->y);
                break;
            case 1:
                out_now->x = unit();
                r = shape.line_to(out_now->x, out_now->y);
                break;
            case 2:
                out_now->y = unit();
                r = shape.line_to(out_now->x, out_now->y);
                break;
            case 3: {
                const point a = at(), b = at();
                *out_now = at();
                r = shape.cubic_to(a.x, a.y, b.x, b.y, out_now->x, out_now->y);
                break;
            }
            case 4:
            case 5: {
                const uint8_t flags = in.u8();
                const fixed24_8 rx = unit(), ry = (node & 7u) == 4 ? rx : unit(), turn = (node & 7u) == 4 ? fixed24_8() : angle_unit();
                *out_now = at();
                // (its sweep turns left, where SVG's turns right)
                r = shape.arc_to(rx, ry, turn, (flags & 1u) != 0, (flags & 2u) == 0, out_now->x, out_now->y);
                break;
            }
            case 6:
                *out_now = start;
                r = whole ? shape.close() : shape.line_to(out_now->x, out_now->y);
                break;
            default: {
                const point a = at();
                *out_now = at();
                r = shape.quad_to(a.x, a.y, out_now->x, out_now->y);
                break;
            }
        }
        return good() && keep(r);
    }
    // A path of n segments. width: null to gather the whole of it (out_varies: its line
    // width changes on the way), or the width to stroke it from, each stretch as it ends.
    bool path(uint32_t n, fixed24_8* width, bool* out_varies) {
        for (uint32_t i = 0; i < n; ++i) {
            if (!good() || !room(&lengths, &length_room, i)) return false;
            lengths[i] = count();
        }
        shape.clear();
        for (uint32_t i = 0; i < n; ++i) {
            const point start = at();
            point now = start;
            if (!good() || !keep(shape.move_to(start.x, start.y))) return false;
            bool whole = true;  // the shape has this segment from its start
            for (uint32_t j = 0; j < lengths[i]; ++j) {
                const uint8_t node = in.u8();
                if ((node & 16u) != 0) {
                    const fixed24_8 w = unit();
                    if (width == nullptr) {
                        *out_varies = true;
                    } else if (w.raw != width->raw) {
                        if (!good() || !stroke(*width)) return false;
                        *width = w;
                        shape.clear();
                        if (!keep(shape.move_to(now.x, now.y))) return false;
                        whole = false;
                    }
                }
                if (!step(node, start, whole, &now)) return false;
            }
        }
        return width == nullptr || stroke(*width);
    }
    bool stroked_path(uint32_t n, bool filled) {
        fixed24_8 width = unit();
        const uint32_t from = in.position();
        bool varies = false;
        if (!good() || !path(n, nullptr, &varies) || (filled && !fill())) return false;
        if (!varies) return stroke(width);
        // back over it, a stretch at a time
        return (in.seek(from) || fail(gfx_result::io_error)) && path(n, &width, nullptr);
    }
    // false at the end, or when something's wrong
    bool command() {
        const uint8_t c = in.u8();
        const unsigned kind = c >> 6, what = c & 63u;
        if (!good() || what == 0) return false;
        if (what > 10) return fail(gfx_result::invalid_format);
        if (what < 8) {
            const uint32_t n = count();
            if (!read_style(kind, what < 4 ? fills : lines)) return false;
            if (what == 1) return polygon(n, true) && fill();
            if (what == 3) {
                bool varies;
                return path(n, nullptr, &varies) && fill();
            }
            if (what == 2) {
                for (uint32_t i = 0; i < n; ++i) {
                    if (!rectangle() || !fill()) return false;
                }
                return true;
            }
            if (what == 7) return stroked_path(n, false);
            const fixed24_8 width = unit();
            return (what == 4 ? separate_lines(n) : polygon(n, what == 5)) && stroke(width);
        }
        const uint8_t packed = in.u8();
        const uint32_t n = (packed & 63u) + 1u;
        if (!read_style(kind, fills) || !read_style(packed >> 6, lines)) return false;
        if (what == 10) return stroked_path(n, true);
        const fixed24_8 width = unit();
        if (what == 8) return polygon(n, true) && fill() && stroke(width);
        for (uint32_t i = 0; i < n; ++i) {
            if (!rectangle() || !fill() || !stroke(width)) return false;
        }
        return true;
    }
};

gfx_result tvg_image_decoder::initialize() {
    if (initialized()) return gfx_result::success;
    if (!m_stream->caps().read || !m_stream->caps().seek) return gfx_result::invalid_argument;
    if (m_stream->seek(0) != 0) return gfx_result::io_error;
    uint8_t b[12];
    if (m_stream->read(b, 4) != 4) return gfx_result::io_error;
    if (b[0] != 0x72 || b[1] != 0x56) return gfx_result::invalid_format;
    if (b[2] != 1) return gfx_result::not_supported;
    m_scale = b[3] & 15u;
    m_colors = (b[3] >> 4) & 3u;
    const unsigned range = b[3] >> 6;
    if (range == 3) return gfx_result::invalid_format;
    if (m_colors == color_custom) return gfx_result::not_supported;
    m_bytes = range == 0 ? 2 : range == 1 ? 1 : 4;
    if (m_stream->read(b, size_t(m_bytes) * 2u) != size_t(m_bytes) * 2u) return gfx_result::io_error;
    uint32_t side[2] = {0, 0};
    for (unsigned i = 0; i < unsigned(m_bytes) * 2u; ++i) side[i / m_bytes] |= uint32_t(b[i]) << (8u * (i % m_bytes));
    for (uint32_t& s : side) {
        if (s == 0) s = m_bytes == 1 ? 256u : 65536u;  // (as big as there is)
        // coordinates in a draw go to 32767
        if (s > 32767u) return gfx_result::not_supported;
    }
    // fractions finer than a geometry's are kept while the picture's small enough
    const uint32_t most = side[0] > side[1] ? side[0] : side[1];
    m_doublings = 0;
    while (m_scale > 8u + m_doublings && (most << (m_doublings + 1u)) <= k_doubled_side) ++m_doublings;
    m_size = size16(uint16_t(side[0]), uint16_t(side[1]));
    return gfx_result::success;
}
gfx_result tvg_image_decoder::decode(vector_image_sink& sink) const {
    if (!initialized()) return gfx_result::invalid_state;
    const long long start = 4 + (long long)(m_bytes) * 2;
    if ((long long)(m_stream->seek(start)) != start) return gfx_result::io_error;
    void* const memory = m_alloc->allocate(m_alloc->state, sizeof(run), alignof(run));
    if (memory == nullptr) return gfx_result::out_of_memory;
    run& r = *new (helpers::place{memory}) run(*this, sink);
    if (r.read_colors()) {
        while (r.command()) {
        }
    }
    const gfx_result result = r.status;
    r.~run();
    m_alloc->deallocate(m_alloc->state, memory, sizeof(run));
    return result;
}
}  // namespace gfx
