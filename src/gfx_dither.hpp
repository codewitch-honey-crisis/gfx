#ifndef GFX_DITHER_HPP
#define GFX_DITHER_HPP
/// @file gfx_dither.hpp
/// Dithering, for destinations with few colors: indexed (e-paper, EGA),
/// monochrome, a few bits of gray, and rgb565, where it hides the bands in a
/// gradient. Pixels of any other color model work too, and colors can be given in
/// any. dither() wraps any paint, and the anti-aliased draws take the
/// result as they take any other:
///
///   draw::filled_ellipse(epd, r, dither(rgb_pixel<24>(200, 120, 40)));
///   draw::filled_rectangle(epd, r, dither(linear_gradient(a, b, stops)));
///   draw::copy(epd, spoint16(0, 0), dither(photo));
///   draw::copy(epd, spoint16(0, 0), dither<dither_mode::floyd_steinberg>(photo), cache);
///
/// It happens as the shape is drawn: there's no second pass and no picture of
/// the shape in memory. Only what's used is compiled in, and neither way
/// needs a table. Where the destination has 8 bits or more to a channel,
/// dither() does nothing, at no cost.
#include "gfx_draw_paint.hpp"

namespace gfx {
/// @brief How colors a destination doesn't have are made from ones it does.
enum struct dither_mode : uint8_t {
    /// @brief An 8x8 ordered (Bayer) pattern, fixed to the destination. What's
    /// redrawn, a part at a time or all at once, always matches what's around
    /// it. It needs no memory, though gradients and pictures onto a palette
    /// are much faster with a draw_cache that has 5 KB or more to spare.
    bayer,
    /// @brief Floyd-Steinberg error diffusion, for pictures drawn whole. It keeps
    /// more detail than bayer, but each pixel depends on those above it and to
    /// its left: redraw a part, or draw two shapes side by side, and there's a
    /// seam. Use bayer for user interfaces and anything redrawn in pieces. It needs a draw_cache with room for a row: 6
    /// bytes for each pixel the clipped destination is wide (2 when it's gray).
    /// Without one the draw returns out_of_memory.
    floyd_steinberg
};
/// @brief What dithering does with an anti-aliased edge.
enum struct dither_edges : uint8_t {
    /// @brief Blends it, then dithers that: smooth from a distance.
    blend,
    /// @brief Draws pixels at least half covered and leaves the rest: crisp small
    /// text and thin lines, for 1-bit panels especially.
    threshold
};

/// @brief A paint, dithered. Make one with dither().
/// @tparam Paint the paint it wraps
/// @tparam Mode how
template <typename Paint, dither_mode Mode>
struct dithered_paint final {
    /// @brief The paint's pixel type.
    using pixel_type = typename Paint::pixel_type;
    /// @brief The paint's palette type.
    using palette_type = typename Paint::palette_type;
    /// @brief The paint.
    Paint paint;
    /// @brief What happens at edges.
    dither_edges edges;
};
namespace helpers {
// an image (gfx_image.hpp), which dither() has a form of its own for
template <typename T, typename = void>
struct is_image {
    static constexpr bool value = false;
};
template <typename T>
struct is_image<T, void_t<decltype(T::is_image)>> {
    static constexpr bool value = true;
};
template <typename T>
inline constexpr bool is_image_v = is_image<T>::value;
}  // namespace helpers
/// @brief Dithers a color.
/// @tparam Mode how: bayer unless you say
/// @param color the color, in any pixel type that isn't indexed
/// @param edges what to do at anti-aliased edges
/// @return the paint
template <dither_mode Mode = dither_mode::bayer, typename Paint>
helpers::enable_if_t<is_pixel_v<Paint>, dithered_paint<solid_paint<Paint>, Mode>> dither(const Paint& color, dither_edges edges = dither_edges::blend) {
    static_assert(!Paint::is_indexed, "an indexed pixel can't be dithered: dither() mixes a color the destination doesn't have out of ones it does, and an index already is one of them. Draw the pixel without dither(). For a color from some other palette, dither the color itself, or solid_paint(pixel, &palette)");
    return dithered_paint<solid_paint<Paint>, Mode>{solid_paint<Paint>(color), edges};
}
/// @brief Dithers a paint: a gradient, a texture, a solid_paint, an any_paint, or a
/// draw source such as a bitmap (for draw::copy() too).
/// @tparam Mode how: bayer unless you say
/// @param paint the paint (copied in, as draws do)
/// @param edges what to do at anti-aliased edges
/// @return the paint
template <dither_mode Mode = dither_mode::bayer, typename Paint>
helpers::enable_if_t<!is_pixel_v<Paint> && !helpers::is_image_v<Paint>, dithered_paint<Paint, Mode>> dither(const Paint& paint, dither_edges edges = dither_edges::blend) {
    return dithered_paint<Paint, Mode>{paint, edges};
}

namespace helpers {
template <typename P, dither_mode M>
struct is_dithered<dithered_paint<P, M>> {
    static constexpr bool value = true;
};

template <typename T>
struct is_solid_paint {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool is_solid_paint_v = is_solid_paint<T>::value;
template <typename P, typename Pal>
struct is_solid_paint<solid_paint<P, Pal>> {
    static constexpr bool value = true;
};

// The 8x8 Bayer matrix, 0 to 63: the bits of x ^ y and y taken in turn, the
// lowest first. A few operations, so no table.
GFX_FORCE_INLINE uint32_t bayer8(uint32_t x, uint32_t y) {
    const uint32_t a = x ^ y;
    return (a & 1u) << 5 | (y & 1u) << 4 | (a & 2u) << 2 | (y & 2u) << 1 | (a & 4u) >> 1 | (y & 4u) >> 2;
}

// ---- which destinations, and what their colors are made of ----

// true if a channel that isn't alpha or padding has under 8 bits
template <typename D>
struct dither_coarse;
template <endian E, typename... Channels>
struct dither_coarse<pixel<E, Channels...>> {
    static constexpr bool value = ((!is_nop_v<typename Channels::name_type> && !is_same_v<typename Channels::name_type, channel_name::A> && Channels::bit_depth < 8) || ...);
};
// destinations whose channels can be dithered one by one, as they add up: red, green
// and blue, or gray. Any other (hsv, cmyk, ycbcr, rgbw...) is a set of colors to mix from, as
// a palette is: a step in one of its channels isn't a step in the color
template <typename D>
inline constexpr bool dither_is_rgb = D::template is_color_model_v<channel_name::R, channel_name::G, channel_name::B>;
template <typename D>
inline constexpr bool dither_is_gray = D::template is_color_model_v<channel_name::L>;
template <typename D>
inline constexpr bool dither_mixes = D::is_indexed || !(dither_is_rgb<D> || dither_is_gray<D>);
template <typename D>
inline constexpr bool dither_applies = D::is_indexed || dither_coarse<D>::value;

GFX_FORCE_INLINE uint32_t dither_red(uint32_t c) { return c >> 24; }
GFX_FORCE_INLINE uint32_t dither_green(uint32_t c) { return (c >> 16) & 0xFFu; }
GFX_FORCE_INLINE uint32_t dither_blue(uint32_t c) { return (c >> 8) & 0xFFu; }
inline uint32_t dither_gray(uint32_t rgba) {
    return uint32_t(convert<gsc_pixel<8>>(paint_rgba::from_logical(typename paint_rgba::int_type(rgba))).template channel<0>());
}

// A color to a destination's pixel. Two forms, each with
//   static constexpr int channels;                         // 3, or 1 for gray
//   D ordered(uint32_t rgba, uint32_t threshold);           // threshold 0..63
//   static void split(uint32_t rgba, int32_t* v);           // 0..255 each
//   D closest(const int32_t* v, int32_t* got);              // and what that pixel really is
// This one is for destinations whose channels are levels.
template <typename Destination, bool Mixes = dither_mixes<typename Destination::pixel_type>>
class dither_quantizer final {
    using destination_pixel_type = typename Destination::pixel_type;
    static constexpr bool rgb = dither_is_rgb<destination_pixel_type>;
    template <typename N>
    using ch = typename destination_pixel_type::template channel_by_name<N>;
    template <typename N>
    static GFX_FORCE_INLINE void put(destination_pixel_type* out_pixel, uint32_t v, uint32_t t) {
        if constexpr (ch<N>::bit_depth < 8) {
            // v * max / 255 rounded up or down by the threshold: exact at 0 and 255
            out_pixel->template channel_in_place<N>(typename ch<N>::int_type((v * 257u * uint32_t(ch<N>::max) + t * 1024u + 512u) >> 16));
        }
    }
    template <typename N>
    static GFX_FORCE_INLINE int32_t nearest(destination_pixel_type* out_pixel, int32_t v) {
        constexpr int32_t top = ch<N>::bit_depth < 8 ? int32_t(ch<N>::max) : 255;
        const int32_t level = (v * top + 127) / 255;
        if constexpr (ch<N>::bit_depth < 8) {
            out_pixel->template channel_in_place<N>(typename ch<N>::int_type(level));
            return (level * 255 + top / 2) / top;
        } else {
            // (in an else: MSVC calls it unreachable after the return)
            (void)out_pixel;
            (void)level;
            return v;
        }
    }

   public:
    static constexpr int channels = rgb ? 3 : 1;
    explicit dither_quantizer(const Destination&) {}
    destination_pixel_type ordered(uint32_t c, uint32_t t) {
        destination_pixel_type out = paint_from_rgba<destination_pixel_type>(c);  // (its other channels, as they are)
        if constexpr (rgb) {
            put<channel_name::R>(&out, dither_red(c), t);
            put<channel_name::G>(&out, dither_green(c), t);
            put<channel_name::B>(&out, dither_blue(c), t);
        } else {
            put<channel_name::L>(&out, dither_gray(c), t);
        }
        return out;
    }
    static void split(uint32_t c, int32_t* v) {
        if constexpr (rgb) {
            v[0] = int32_t(dither_red(c));
            v[1] = int32_t(dither_green(c));
            v[2] = int32_t(dither_blue(c));
        } else {
            v[0] = int32_t(dither_gray(c));
        }
    }
    destination_pixel_type closest(const int32_t* v, int32_t* got) {
        if constexpr (rgb) {
            destination_pixel_type out = paint_from_rgba<destination_pixel_type>(uint32_t(v[0]) << 24 | uint32_t(v[1]) << 16 | uint32_t(v[2]) << 8 | 0xFFu);
            got[0] = nearest<channel_name::R>(&out, v[0]);
            got[1] = nearest<channel_name::G>(&out, v[1]);
            got[2] = nearest<channel_name::B>(&out, v[2]);
            return out;
        } else {
            const uint32_t l = uint32_t(v[0]);
            destination_pixel_type out = paint_from_rgba<destination_pixel_type>(l << 24 | l << 16 | l << 8 | 0xFFu);
            got[0] = nearest<channel_name::L>(&out, v[0]);
            return out;
        }
    }
};
// And this one for palettes, whose colors can be anywhere, and for pixels of other
// color models, whose nearest color is what converting gives. An ordered color is
// a mix of 16 entries (as many different ones as it takes), each picked to make
// up for what the ones before it got wrong, so that together they average to
// the color. Sorted by brightness, they're laid out through the matrix. A mix
// goes over the palette 16 times, so the last few are kept, or a few hundred in
// a draw cache: a gradient has 256 colors at most.
template <typename Destination>
class dither_quantizer<Destination, true> final {
    using destination_pixel_type = typename Destination::pixel_type;
    using palette_type = typename Destination::palette_type;
    static constexpr bool indexed = destination_pixel_type::is_indexed;
    static constexpr size_t entries = palette_type::size;  // (0 when it isn't indexed)
    static constexpr size_t held = indexed && entries <= 16 ? entries : 1;
    static constexpr int parts = 16;
    // an index, or a pixel's value
    using entry_type = conditional_t<!indexed, typename destination_pixel_type::int_type, conditional_t<(entries <= 256), uint8_t, uint16_t>>;

   public:
    struct mix final {
        uint32_t color;  // (an opaque one ends in 0xFF, so 0 is none)
        entry_type part[size_t(parts)];
    };

   private:
    const Destination& m_dst;
    uint32_t m_colors[held];
    mix m_mixes[8];
    mix* m_more;         // in the draw's cache, or null
    unsigned m_shift;    // from a hash to one of them
    uint8_t m_turn;

    uint32_t color(size_t i) const {
        if constexpr (held == entries) {
            return m_colors[i];
        } else {
            return paint_to_rgba(m_dst, index_pixel<destination_pixel_type>(i));
        }
    }
    static destination_pixel_type pixel_of(entry_type e) {
        if constexpr (indexed) return index_pixel<destination_pixel_type>(e);
        else return destination_pixel_type::from_value(e);
    }
    static uint32_t level(int32_t v) { return uint32_t(v < 0 ? 0 : v > 255 ? 255 : v); }
    entry_type nearest(int32_t r, int32_t g, int32_t b, uint32_t* out_color) const {
        if constexpr (indexed) {
            return nearest_index(r, g, b, out_color);
        } else {
            const destination_pixel_type px = paint_from_rgba<destination_pixel_type>(level(r) << 24 | level(g) << 16 | level(b) << 8 | 0xFFu);
            *out_color = paint_to_rgba(m_dst, px);
            return px.value;
        }
    }
    entry_type nearest_index(int32_t r, int32_t g, int32_t b, uint32_t* out_color) const {
        size_t best = 0;
        uint32_t least = 0xFFFFFFFFu;
        for (size_t i = 0; i < entries; ++i) {
            const uint32_t c = color(i);
            const int32_t dr = int32_t(dither_red(c)) - r, dg = int32_t(dither_green(c)) - g, db = int32_t(dither_blue(c)) - b;
            const uint32_t d = uint32_t(dr * dr + dg * dg + db * db);
            if (d < least) {
                least = d;
                *out_color = c;
                best = i;
                if (d == 0) break;
            }
        }
        return entry_type(best);
    }
    void work_out(uint32_t c, mix* out_mix) const {
        out_mix->color = c;
        const int32_t r = int32_t(dither_red(c)), g = int32_t(dither_green(c)), b = int32_t(dither_blue(c));
        int32_t er = 0, eg = 0, eb = 0;
        uint16_t light[size_t(parts)];
        for (int n = 0; n < parts; ++n) {
            uint32_t got = 0;
            const entry_type i = nearest(r + er, g + eg, b + eb, &got);
            const int32_t gr = int32_t(dither_red(got)), gg = int32_t(dither_green(got)), gb = int32_t(dither_blue(got));
            er += r - gr;
            eg += g - gg;
            eb += b - gb;
            if (n == 0 && er == 0 && eg == 0 && eb == 0) {  // one of the destination's own
                for (int k = 0; k < parts; ++k) out_mix->part[k] = i;
                return;
            }
            // into its place by brightness
            const uint16_t l = uint16_t(gr * 2 + gg * 5 + gb);
            int k = n;
            for (; k > 0 && light[size_t(k - 1)] > l; --k) {
                light[size_t(k)] = light[size_t(k - 1)];
                out_mix->part[size_t(k)] = out_mix->part[size_t(k - 1)];
            }
            light[size_t(k)] = l;
            out_mix->part[k] = i;
        }
    }

   public:
    static constexpr int channels = 3;
    explicit dither_quantizer(const Destination& dst) : m_dst(dst), m_colors(), m_mixes(), m_more(nullptr), m_shift(29), m_turn(0) {
        if constexpr (indexed && entries <= 16) {
            for (size_t i = 0; i < entries; ++i) m_colors[i] = paint_to_rgba(dst, index_pixel<destination_pixel_type>(i));
        }
    }
    // somewhere to keep 2^(32 - shift) mixes, cleared
    void keep(mix* more, unsigned shift) {
        m_more = more;
        m_shift = shift;
    }
    destination_pixel_type ordered(uint32_t c, uint32_t t) {
        c |= 0xFFu;
        // one of four places from its hash; a new one takes them in turn
        mix* const set = (m_more != nullptr ? m_more : m_mixes) + ((((c >> 8) * 2654435769u) >> m_shift) & ~3u);
        for (int k = 0; k < 4; ++k) {
            if (set[k].color == c) return pixel_of(set[k].part[t >> 2]);
        }
        mix& p = set[m_turn++ & 3u];
        work_out(c, &p);
        return pixel_of(p.part[t >> 2]);
    }
    static void split(uint32_t c, int32_t* v) {
        v[0] = int32_t(dither_red(c));
        v[1] = int32_t(dither_green(c));
        v[2] = int32_t(dither_blue(c));
    }
    destination_pixel_type closest(const int32_t* v, int32_t* got) {
        uint32_t c = 0;
        const entry_type i = nearest(v[0], v[1], v[2], &c);
        split(c, got);
        return pixel_of(i);
    }
};

// ---- picking the pixels ----

// what turns a run of colors into pixels: pick(x, y, rgba) for each, left to
// right, and row by row down
template <typename Destination, dither_mode Mode>
class dither_picker;
template <typename Destination>
class dither_picker<Destination, dither_mode::bayer> final {
    using quantizer_type = dither_quantizer<Destination>;
    static constexpr bool mixes = dither_mixes<typename Destination::pixel_type>;
    quantizer_type m_q;
    draw_cache* m_cache;  // holding mixes, or null
    size_t m_at;
    unsigned m_shift;

   public:
    dither_picker(const Destination& dst, const srect16&, draw_cache* cache, bool one_color) : m_q(dst), m_cache(nullptr), m_at(0), m_shift(0) {
        if constexpr (mixes) {
            using mix = typename quantizer_type::mix;
            if (cache == nullptr || one_color) return;
            // 256 or 64 of them, but no more than a quarter of a fixed cache
            for (unsigned shift = 24; shift <= 26 && m_cache == nullptr; shift += 2) {
                const size_t bytes = (size_t(1) << (32 - shift)) * sizeof(mix);
                if (!cache->can_grow() && bytes > cache->size() / 4) continue;
                if (!cache->hold_more(bytes, &m_at)) continue;
                m_cache = cache;
                m_shift = shift;
                memset(static_cast<uint8_t*>(cache->front()) + m_at, 0, bytes);
            }
        } else {
            (void)cache;
            (void)one_color;
        }
    }
    dither_picker(const dither_picker&) = delete;
    dither_picker& operator=(const dither_picker&) = delete;
    ~dither_picker() {
        if (m_cache != nullptr) m_cache->release_to(m_at);
    }
    gfx_result begin() {
        if constexpr (mixes) {
            // (they move when the rasterizer makes the cache grow)
            if (m_cache != nullptr) m_q.keep(reinterpret_cast<typename quantizer_type::mix*>(static_cast<uint8_t*>(m_cache->front()) + m_at), m_shift);
        }
        return gfx_result::success;
    }
    GFX_FORCE_INLINE typename Destination::pixel_type pick(int x, int y, uint32_t c) { return m_q.ordered(c, bayer8(uint32_t(x), uint32_t(y))); }
};
// Floyd-Steinberg in one row of memory: each pixel's slot holds what the row
// above left it, until it's drawn, and then what the row below will get. The
// rasterizer goes down the rows and along each, however little memory it has,
// so nothing more is needed. Pixels it skips pass nothing on.
template <typename Destination>
class dither_picker<Destination, dither_mode::floyd_steinberg> final {
    using quantizer_type = dither_quantizer<Destination>;
    using destination_pixel_type = typename Destination::pixel_type;
    static constexpr int N = quantizer_type::channels;
    quantizer_type m_q;
    draw_cache* m_cache;
    size_t m_at;
    int m_left, m_width;
    int m_x, m_y;          // the last pixel drawn, m_x from m_left
    int16_t* m_row;        // good for one run
    int16_t m_right[size_t(N)];    // for the next pixel, in 16ths
    int16_t m_diagonal[size_t(N)];  // for the one under it

    void clear(int from, int to) {
        if (to > from) memset(m_row + size_t(from) * size_t(N), 0, size_t(to - from) * size_t(N) * sizeof(int16_t));
    }
    // what the last pixel left waiting for the slot after it
    void settle() {
        if (m_x + 1 < m_width) {
            for (int k = 0; k < N; ++k) m_row[size_t(m_x + 1) * size_t(N) + size_t(k)] = m_diagonal[k];
        }
    }
    // the next pixel isn't the one after the last
    void jump(int x, int y) {
        if (m_y != y) {
            if (m_y >= 0) {
                settle();
                clear(m_x + 2, m_width);
            }
            if (m_y != y - 1) clear(0, m_width);
            m_x = -1;
            m_y = y;
        } else {
            settle();
            clear(m_x + 2, x);
            m_x = x - 1;
            for (int k = 0; k < N; ++k) m_right[k] = m_diagonal[k] = 0;
            return;
        }
        clear(0, x);
        m_x = x - 1;
        for (int k = 0; k < N; ++k) m_right[k] = m_diagonal[k] = 0;
    }

   public:
    dither_picker(const Destination& dst, const srect16& clip, draw_cache* cache, bool)
        : m_q(dst), m_cache(nullptr), m_at(0), m_left(clip.x1), m_width(int(clip.x2) - clip.x1 + 1), m_x(-1), m_y(-1), m_row(nullptr), m_right(), m_diagonal() {
        const size_t bytes = size_t(m_width) * size_t(N) * sizeof(int16_t);
        if (cache == nullptr || !cache->hold_more(bytes, &m_at)) return;
        m_cache = cache;
        memset(static_cast<uint8_t*>(cache->front()) + m_at, 0, bytes);
    }
    dither_picker(const dither_picker&) = delete;
    dither_picker& operator=(const dither_picker&) = delete;
    ~dither_picker() {
        if (m_cache != nullptr) m_cache->release_to(m_at);
    }
    gfx_result begin() {
        if (m_cache == nullptr) return gfx_result::out_of_memory;
        // (it moves when the rasterizer makes the cache grow)
        m_row = reinterpret_cast<int16_t*>(static_cast<uint8_t*>(m_cache->front()) + m_at);
        return gfx_result::success;
    }
    destination_pixel_type pick(int x, int y, uint32_t c) {
        x -= m_left;
        if (y != m_y || x != m_x + 1) jump(x, y);
        int32_t v[size_t(N)], got[size_t(N)];
        quantizer_type::split(c, v);
        int16_t* const slot = m_row + x * N;
        for (int k = 0; k < N; ++k) {
            v[k] += (int32_t(slot[k]) + m_right[k] + 8) >> 4;
            v[k] = v[k] < 0 ? 0 : v[k] > 255 ? 255 : v[k];
        }
        const destination_pixel_type out = m_q.closest(v, got);
        for (int k = 0; k < N; ++k) {
            const int32_t e = v[k] - got[k];  // whole levels: e sixteenths go to each share
            m_right[k] = int16_t(e * 7);
            if (x > 0) slot[k - N] = int16_t(slot[k - N] + e * 3);
            slot[k] = int16_t(m_diagonal[k] + e * 5);
            m_diagonal[k] = int16_t(e);
        }
        m_x = x;
        return out;
    }
};

// Draws coverage runs in a dithered paint: rendered in rgba, blended there with
// what's under it, and then dithered.
template <typename Destination, typename Paint, dither_mode Mode>
class dithered_span_renderer final {
    using destination_pixel_type = typename Destination::pixel_type;
    using select_type = paint_context_select<paint_rgba, Paint>;
    using context_type = typename select_type::type;
    static constexpr bool readable = is_draw_source_v<Destination>;
    static constexpr bool mem = destination_pixel_type::byte_aligned && has_span_v<Destination>;
    Destination& m_dst;
    bool m_visible;
    srect16 m_clip;
    bool m_sharp;
    // (its row before a gradient's table, which can do without)
    dither_picker<Destination, Mode> m_pick;
    context_type m_ctx;

    static srect16 clipped(Destination& dst, const srect16* clip, bool* visible) {
        srect16 c;
        *visible = draw_clip(dst, clip, &c);
        return *visible ? c : srect16(0, 0, 0, 0);
    }
    gfx_result run(int x, int y, int len, const uint8_t* cov, uint8_t uni) {
        gfx_result r = m_pick.begin();
        if (r != gfx_result::success) return r;
        paint_rgba px[GFX_PAINT_CHUNK];
        uint8_t al[GFX_PAINT_CHUNK];
        while (len > 0) {
            const int n = len < GFX_PAINT_CHUNK ? len : GFX_PAINT_CHUNK;
            m_ctx.fill(x, y, n, px, al);
            row_writer<Destination, mem> wr{m_dst, nullptr};
            if (!wr.begin(x, y)) return gfx_result::invalid_state;
            for (int i = 0; i < n; ++i) {
                uint32_t a = cov != nullptr ? cov[i] : uni;
                if (m_sharp) a = a >= 128 ? 255 : 0;
                a = div255(a * al[i]);
                if (a == 0) continue;
                uint32_t c = uint32_t(px[i].logical_value());
                if constexpr (readable) {
                    if (a < 255) c = blend_rgba8888_px(c | 0xFFu, paint_to_rgba(m_dst, wr.get(x + i, y, i)) | 0xFFu, a);
                } else {
                    if (a < 128) continue;
                }
                r = wr.put(x + i, y, i, m_pick.pick(x + i, y, c));
                if (r != gfx_result::success) return r;
            }
            x += n;
            len -= n;
            if (cov != nullptr) cov += n;
        }
        return gfx_result::success;
    }

   public:
    template <typename Transform>
    dithered_span_renderer(Destination& dst, const dithered_paint<Paint, Mode>& paint, const srect16* clip, const Transform& xform, draw_cache* cache)
        : m_dst(dst), m_visible(false), m_clip(clipped(dst, clip, &m_visible)), m_sharp(paint.edges == dither_edges::threshold), m_pick(dst, m_clip, m_visible ? cache : nullptr, is_solid_paint_v<Paint>),
          m_ctx(select_type::make(paint.paint, xform, cache)) {
        m_visible = m_visible && m_ctx.valid();
    }
    bool visible() const { return m_visible; }
    const srect16& clip() const { return m_clip; }
    gfx_result cover(int x, int y, int len, const uint8_t* cov) { return run(x, y, len, cov, 255); }
    gfx_result solid(int x, int y, int len, uint8_t a) { return run(x, y, len, nullptr, a); }
};
// where there are colors enough: the paint itself
template <typename Destination, typename Paint>
class undithered_span_renderer final {
    span_renderer_t<Destination, Paint> m_inner;

   public:
    template <dither_mode Mode, typename Transform>
    undithered_span_renderer(Destination& dst, const dithered_paint<Paint, Mode>& paint, const srect16* clip, const Transform& xform, draw_cache* cache)
        : m_inner(dst, paint.paint, clip, xform, cache) {}
    bool visible() const { return m_inner.visible(); }
    const srect16& clip() const { return m_inner.clip(); }
    gfx_result cover(int x, int y, int len, const uint8_t* cov) { return m_inner.cover(x, y, len, cov); }
    gfx_result solid(int x, int y, int len, uint8_t a) { return m_inner.solid(x, y, len, a); }
};
template <typename Destination, typename Paint, dither_mode Mode>
struct span_renderer_select<Destination, dithered_paint<Paint, Mode>, void> {
    using type = conditional_t<dither_applies<typename Destination::pixel_type>, dithered_span_renderer<Destination, Paint, Mode>, undithered_span_renderer<Destination, Paint>>;
};

template <typename Destination, typename Source, dither_mode Mode, typename Transform, typename Clip>
gfx_result copy_dithered(Destination& destination, const coord_point& location, const dithered_paint<Source, Mode>& source, const rect16& source_rect, const Transform& xform,
                         resample_mode interpolation, draw_cache* cache, const Clip& clip) {
    static_assert(is_draw_source_v<Source>, "copy() takes a dithered draw source, such as a bitmap; draw a shape to fill it with another paint");
    const Source& src = source.paint;
    const rect16 sr = source_rect.normalize().crop(src.bounds());
    if (!sr.intersects(src.bounds())) return gfx_result::success;
    coord_rect dr;
    if (!copy_landing(location, int32_t(sr.width()), int32_t(sr.height()), &dr)) return gfx_result::success;
    const scalar_point offset(fixed16_16::from_raw(int32_t(uint32_t(location.x.raw - int32_t(sr.x1) * raster_one) << 8)),
                              fixed16_16::from_raw(int32_t(uint32_t(location.y.raw - int32_t(sr.y1) * raster_one) << 8)));
    if constexpr (!is_same_v<Transform, identity_matrix>) {
        srect16 snapped;
        if (copy_snap_bounds(make_raster_xform(xform), dr, &snapped)) {
            return raster_draw(destination, rounded_rectangle_edges(snapped, corner_radii()), dither<Mode>(copy_texture(src, offset, xform, interpolation, uint8_t(255)), source.edges),
                               fill_rule::non_zero, identity_matrix(), cache, clip);
        }
    }
    return raster_draw(destination, rounded_rectangle_edges(dr, corner_radii()), dither<Mode>(texture<Source>(src, offset, spread_method::pad, interpolation, uint8_t(255)), source.edges),
                       fill_rule::non_zero, xform, cache, clip);
}
}  // namespace helpers

namespace draw {
/// @brief Copies a dithered source: copy(dst, location, dither(photo)). Its alpha blends.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the source, from dither()
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Source, dither_mode Mode, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const coord_point& location, const dithered_paint<Source, Mode>& source,
                                                                   const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_dithered(destination, location, source, source.paint.bounds(), identity_matrix(), resample_mode::automatic, helpers::draw_scratch(scratch), clip);
}
/// @brief Copies a dithered source with a draw cache, which floyd_steinberg needs.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the source, from dither()
/// @param cache scratch memory for the draw
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Source, dither_mode Mode, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const coord_point& location, const dithered_paint<Source, Mode>& source,
                                                                   draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_dithered(destination, location, source, source.paint.bounds(), identity_matrix(), resample_mode::automatic, &cache, clip);
}
/// @brief Copies a rectangle of a dithered source through a transform.
/// @param destination the draw destination
/// @param location where the rectangle's top left lands, before the transform
/// @param source the source, from dither()
/// @param source_rect the part of the source to copy
/// @param xform matrix::identity (no cost), a matrix or a matrixr
/// @param interpolation how to resample
/// @param cache scratch memory for the draw (draw_cache_none for none)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Source, dither_mode Mode, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const coord_point& location,
                                                                                                  const dithered_paint<Source, Mode>& source, const rect16& source_rect,
                                                                                                  const Transform& xform, resample_mode interpolation, draw_cache& cache,
                                                                                                  const Clip& clip = Clip()) {
    return helpers::copy_dithered(destination, location, source, source_rect, xform, interpolation, &cache, clip);
}
}  // namespace draw
}  // namespace gfx
#endif  // GFX_DITHER_HPP
