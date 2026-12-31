#ifndef GFX_DRAW_PAINT_HPP
#define GFX_DRAW_PAINT_HPP
/// @file gfx_draw_paint.hpp
/// Paints for the anti-aliased draws: textures over any draw source,
/// gradients (linear, radial with SVG's focal point, and conic), and solid
/// colors with their own palette.
///
/// Every anti-aliased draw takes its paint in the color slot. A pixel is one
/// color and draws exactly as it did before paints existed. A paint (a
/// texture, a gradient, a solid_paint) is drawn through paint_span_renderer.
/// A draw source passed directly (a bitmap) is a texture at its own origin.
///
/// The paint follows the draw's matrix, as SVG's fill does: the element's
/// transform moves the shape and its fill. A paint's own matrix (a gradient's
/// gradientTransform, a texture's placement) sits on top of that. Clips stay
/// in destination coordinates.
///
/// All of it is integer and fixed point, 32-bit on the hot paths: no 64-bit
/// multiplies or divides (both are library calls on Xtensa and Cortex-M0).
/// Floats exist only in constructors and matrixr, compiled out under
/// GFX_NO_FLOATING_POINT.
#include "gfx_draw_copy.hpp"
#include "gfx_geometry.hpp"
#include "gfx_memory.hpp"

/// @brief Pixels a paint renders per step, on the stack (colors plus alphas).
#ifndef GFX_PAINT_CHUNK
#define GFX_PAINT_CHUNK 32
#endif

namespace gfx {
/// @brief What a paint does outside its own extent: a texture past its source's
/// edges, a gradient past its 0 to 1 range.
enum struct spread_method {
    /// @brief The edge continues (SVG's default for gradients).
    pad = 0,
    /// @brief The paint tiles (SVG patterns).
    repeat,
    /// @brief The paint tiles, every other tile mirrored.
    reflect,
    /// @brief Nothing is drawn outside (transparent): an image through a shape.
    none
};

namespace helpers {
// ---------------------------------------------------------------------------
// colors: the paints work in straight (not premultiplied) rgba8888 held as
// its logical value, R<<24 | G<<16 | B<<8 | A

using paint_rgba = rgba_pixel<32>;

// a pixel of a target (a source, a gradient: anything with pixel_type,
// palette_type and palette()) as rgba, through the palette when indexed
template <typename Target>
GFX_FORCE_INLINE uint32_t paint_to_rgba(const Target& t, typename Target::pixel_type px) {
    using S = typename Target::pixel_type;
    if constexpr (S::is_indexed) {
        paint_rgba out;
        if (convert_palette_to(t, px, &out) != gfx_result::success) return 0;
        return uint32_t(out.logical_value());
    } else {
        (void)t;
        return uint32_t(convert<paint_rgba>(px).logical_value());
    }
}
// the color of an rgba value, opaque, in W (a non-indexed pixel type)
template <typename W>
GFX_FORCE_INLINE W paint_from_rgba(uint32_t c) {
    const paint_rgba p = paint_rgba::from_logical(typename paint_rgba::int_type(c | 0xFFu));
    if constexpr (is_same_v<W, paint_rgba>) {
        return p;
    } else {
        return convert<W>(p);
    }
}
// c0 to c1 by f (0..256), every byte
GFX_FORCE_INLINE uint32_t paint_lerp(uint32_t c0, uint32_t c1, uint32_t f) {
    const uint32_t a0 = c0 & 0x00FF00FFu, a1 = c1 & 0x00FF00FFu;
    const uint32_t b0 = (c0 >> 8) & 0x00FF00FFu, b1 = (c1 >> 8) & 0x00FF00FFu;
    const uint32_t a = (a0 + (((a1 - a0) * f) >> 8)) & 0x00FF00FFu;
    const uint32_t b = (b0 + (((b1 - b0) * f) >> 8)) & 0x00FF00FFu;
    return a | (b << 8);
}

// the work type a paint renders in for a destination: its own pixel type, or
// rgba for indexed destinations (blended in rgba, then mapped to the palette)
template <typename Destination>
using paint_work_t = conditional_t<Destination::pixel_type::is_indexed, paint_rgba, typename Destination::pixel_type>;

// ---------------------------------------------------------------------------
// placement: the inverse of (paint placement, then the draw's matrix), from
// destination pixels to paint space, as a 16.16 matrix

#ifndef GFX_NO_FLOATING_POINT
inline matrixr paint_to_float(const matrix& xform) {
    constexpr float k = 1.0f / 65536.0f;
    return matrixr(float(xform.a.raw) * k, float(xform.b.raw) * k, float(xform.c.raw) * k, float(xform.d.raw) * k, float(xform.e.raw) * k, float(xform.f.raw) * k);
}
inline int32_t paint_float_raw(float v) {
    v *= 65536.0f;
    if (v > 2147418112.0f) return int32_t(2147418112);
    if (v < -2147418112.0f) return -int32_t(2147418112);
    return int32_t(v < 0 ? v - 0.5f : v + 0.5f);
}
#endif
inline bool paint_inverse(const matrix& place, const identity_matrix&, matrix* out_matrix) { return matrix::invert(place, out_matrix); }
inline bool paint_inverse(const matrix& place, const matrix& xform, matrix* out_matrix) { return matrix::invert(place * xform, out_matrix); }
#ifndef GFX_NO_FLOATING_POINT
inline bool paint_inverse(const matrix& place, const matrixr& xform, matrix* out_matrix) {
    matrixr inv;
    if (!matrixr::invert(paint_to_float(place) * xform, &inv)) return false;
    *out_matrix = matrix::from_raw(paint_float_raw(inv.a), paint_float_raw(inv.b), paint_float_raw(inv.c), paint_float_raw(inv.d), paint_float_raw(inv.e),
                            paint_float_raw(inv.f));
    return true;
}
#endif

// destination pixel centers to paint space (16.16), stepping along a row
struct paint_mapper final {
    int32_t a, b, c, d, e, f;  // the inverse, raw 16.16
    void set(const matrix& inv) {
        a = inv.a.raw;
        b = inv.b.raw;
        c = inv.c.raw;
        d = inv.d.raw;
        e = inv.e.raw;
        f = inv.f.raw;
    }
    // paint space at the center of destination pixel (x, y)
    GFX_FORCE_INLINE void at(int x, int y, int32_t* u, int32_t* v) const {
        const int32_t X = int32_t(x) * 65536 + 32768, Y = int32_t(y) * 65536 + 32768;
        *u = fx16_mul(a, X) + fx16_mul(c, Y) + e;
        *v = fx16_mul(b, X) + fx16_mul(d, Y) + f;
    }
    // one pixel to the right moves (a, b)
    bool is_translation() const { return a == 65536 && b == 0 && c == 0 && d == 65536; }
    // paint pixels per destination pixel, at most (16.16)
    uint32_t max_step() const {
        uint32_t m = math::uabs(a) + math::uabs(b);
        const uint32_t n = math::uabs(c) + math::uabs(d);
        return m > n ? m : n;
    }
};

// ---------------------------------------------------------------------------
// spread

// index i of n under the spread, or -1 for none's outside
GFX_FORCE_INLINE int32_t paint_spread_index(int32_t i, int32_t n, spread_method s) {
    if (uint32_t(i) < uint32_t(n)) return i;
    switch (s) {
        case spread_method::pad:
            return i < 0 ? 0 : n - 1;
        case spread_method::repeat: {
            int32_t m = i % n;
            return m < 0 ? m + n : m;
        }
        case spread_method::reflect: {
            const int32_t p = 2 * n;
            int32_t m = i % p;
            if (m < 0) m += p;
            return m < n ? m : p - 1 - m;
        }
        default:
            return -1;
    }
}
// a gradient position (Q16, 65536 = 1) under the spread, into [0, 65536], or
// -1 for none's outside
GFX_FORCE_INLINE int32_t paint_spread_t(int32_t t, spread_method s) {
    if (uint32_t(t) <= 65536u) return t;
    switch (s) {
        case spread_method::pad:
            return t < 0 ? 0 : 65536;
        case spread_method::repeat:
            return t & 0xFFFF;
        case spread_method::reflect: {
            const int32_t m = t & 0x1FFFF;
            return m > 65536 ? 131072 - m : m;
        }
        default:
            return -1;
    }
}

// ---------------------------------------------------------------------------
// reading source pixels

}  // namespace helpers

namespace helpers {
// one pixel of a source in range: through row memory when it has it
template <typename Source>
GFX_FORCE_INLINE typename Source::pixel_type paint_read(const Source& src, int32_t x, int32_t y) {
    using S = typename Source::pixel_type;
    if constexpr (S::byte_aligned && has_cspan_v<Source>) {
        const gfx_cspan s = src.cspan(point16(uint16_t(x), uint16_t(y)));
        if (s.cdata != nullptr) return pixel_store<S>::load(s.cdata);
    }
    S px;
    (void)src.point(point16(uint16_t(x), uint16_t(y)), &px);
    return px;
}
// a source pixel as rgba under the spread (0, transparent, for none outside)
template <typename Source>
GFX_FORCE_INLINE uint32_t paint_texel(const Source& src, int32_t x, int32_t y, int32_t w, int32_t h, spread_method s) {
    x = paint_spread_index(x, w, s);
    y = paint_spread_index(y, h, s);
    if (x < 0 || y < 0) return 0;
    return paint_to_rgba(src, paint_read(src, x, y));
}
// straight rgba to premultiplied channels
GFX_FORCE_INLINE void paint_premul(uint32_t c, int32_t* ch) {
    const uint32_t a = c & 0xFFu;
    ch[0] = int32_t(div255((c >> 24) * a));
    ch[1] = int32_t(div255(((c >> 16) & 0xFFu) * a));
    ch[2] = int32_t(div255(((c >> 8) & 0xFFu) * a));
    ch[3] = int32_t(a);
}
// premultiplied channels (clamped) back to straight rgba
GFX_FORCE_INLINE uint32_t paint_unpremul(int32_t r, int32_t g, int32_t b, int32_t a) {
    if (a <= 0) return 0;
    if (a > 255) a = 255;
    auto cl = [a](int32_t v) -> uint32_t { return uint32_t(v < 0 ? 0 : (v > a ? a : v)); };
    const uint32_t ur = cl(r), ug = cl(g), ub = cl(b), ua = uint32_t(a);
    if (ua == 255) return (ur << 24) | (ug << 16) | (ub << 8) | 255u;
    const uint32_t inv = (uint32_t(255) << 16) / ua;  // c * inv fits: c <= a
    return (((ur * inv + 32768u) >> 16) << 24) | (((ug * inv + 32768u) >> 16) << 16) | (((ub * inv + 32768u) >> 16) << 8) | ua;
}

// the samplers, at a point in source pixels (16.16; pixel i's center is
// i + 0.5), returning straight rgba
template <typename Source>
GFX_FORCE_INLINE uint32_t paint_sample_nearest(const Source& src, int32_t u, int32_t v, int32_t w, int32_t h, spread_method s) {
    return paint_texel(src, u >> 16, v >> 16, w, h, s);
}
template <typename Source>
inline uint32_t paint_sample_bilinear(const Source& src, int32_t u, int32_t v, int32_t w, int32_t h, spread_method s) {
    u -= 32768;
    v -= 32768;
    const int32_t x0 = u >> 16, y0 = v >> 16;
    const uint32_t fx = (uint32_t(u) >> 8) & 0xFFu, fy = (uint32_t(v) >> 8) & 0xFFu;
    if (fx == 0 && fy == 0) return paint_texel(src, x0, y0, w, h, s);
    const uint32_t wx[2] = {256u - fx, fx}, wy[2] = {256u - fy, fy};
    int32_t acc[4] = {0, 0, 0, 0};
    for (int j = 0; j < 2; ++j) {
        if (wy[j] == 0) continue;
        for (int i = 0; i < 2; ++i) {
            const uint32_t wt = wx[i] * wy[j];
            if (wt == 0) continue;
            int32_t ch[4];
            paint_premul(paint_texel(src, x0 + i, y0 + j, w, h, s), ch);
            for (int k = 0; k < 4; ++k) acc[k] += ch[k] * int32_t(wt);
        }
    }
    for (int k = 0; k < 4; ++k) acc[k] = (acc[k] + 32768) >> 16;
    return paint_unpremul(acc[0], acc[1], acc[2], acc[3]);
}
// Catmull-Rom weights for t (0..255, Q8) in Q16; they sum to 65536
GFX_FORCE_INLINE void paint_cubic_weights(uint32_t t8, int32_t* w) {
    const int32_t t = int32_t(t8) * 256;                     // Q16
    const int32_t t2 = int32_t(t8 * t8);                     // Q16
    const int32_t t3 = int32_t((t8 * t8 * t8) >> 8);         // Q16
    w[0] = (-t3 + 2 * t2 - t) / 2;
    w[1] = (3 * t3 - 5 * t2 + 2 * 65536) / 2;
    w[2] = (-3 * t3 + 4 * t2 + t) / 2;
    w[3] = 65536 - w[0] - w[1] - w[2];
}
template <typename Source>
inline uint32_t paint_sample_bicubic(const Source& src, int32_t u, int32_t v, int32_t w, int32_t h, spread_method s) {
    u -= 32768;
    v -= 32768;
    const int32_t x0 = u >> 16, y0 = v >> 16;
    const uint32_t fx = (uint32_t(u) >> 8) & 0xFFu, fy = (uint32_t(v) >> 8) & 0xFFu;
    if (fx == 0 && fy == 0) return paint_texel(src, x0, y0, w, h, s);
    int32_t wx[4], wy[4];
    paint_cubic_weights(fx, wx);
    paint_cubic_weights(fy, wy);
    int32_t acc[4] = {0, 0, 0, 0};
    for (int j = 0; j < 4; ++j) {
        if (wy[j] == 0) continue;
        int32_t row[4] = {0, 0, 0, 0};
        for (int i = 0; i < 4; ++i) {
            if (wx[i] == 0) continue;
            int32_t ch[4];
            paint_premul(paint_texel(src, x0 - 1 + i, y0 - 1 + j, w, h, s), ch);
            for (int k = 0; k < 4; ++k) row[k] += ch[k] * wx[i];  // < 2^25
        }
        // rows to Q6, times Q12 column weights: under 2^31 summed
        for (int k = 0; k < 4; ++k) acc[k] += ((row[k] + 512) >> 10) * (wy[j] >> 4);
    }
    for (int k = 0; k < 4; ++k) acc[k] = (acc[k] + (int32_t(1) << 17)) >> 18;
    return paint_unpremul(acc[0], acc[1], acc[2], acc[3]);
}
// ---------------------------------------------------------------------------
// filtering in the destination's own channels. When a source and the
// destination share an opaque channel layout (rgb565 in either byte order,
// rgb888, gray8, ...: the same channels at the same bits of the logical
// value, no alpha, none wider than 8 bits), bilinear and bicubic samples are
// filtered in those channels and stored as they are: no trip through rgba8888,
// and no premultiplying (the source is opaque).
//
// GFX_PAINT_SMALL (on by default on AVR; GFX_PAINT_NO_SMALL turns it off)
// leaves these filters out for flash: every texture filters through rgba. It
// also leaves out the focal radial's fast form (radial_eval::focal_fast(),
// about 2.7 KB on AVR): focal gradients then take the general solver.
#if !defined(GFX_PAINT_SMALL) && defined(__AVR__) && !defined(GFX_PAINT_NO_SMALL)
#define GFX_PAINT_SMALL
#endif

template <typename A, typename B, size_t I = 0>
constexpr bool paint_channels_match() {
    if constexpr (I == A::channels) {
        return true;
    } else {
        using ca = typename A::template channel_by_index<I>;
        using cb = typename B::template channel_by_index<I>;
        return is_same_v<typename ca::name_type, typename cb::name_type> && ca::bit_depth == cb::bit_depth && ca::shift == cb::shift && ca::min == cb::min &&
               ca::max == cb::max && ca::bit_depth <= 8 && paint_channels_match<A, B, I + 1>();
    }
}
template <typename S, typename W>
constexpr bool paint_same_opaque_layout() {
#ifdef GFX_PAINT_SMALL
    if constexpr (true) {
        return false;
    } else
#endif
    if constexpr (S::is_indexed || W::is_indexed || S::has_alpha || W::has_alpha || S::bit_depth != W::bit_depth || S::channels != W::channels ||
                  S::bit_depth > 32) {
        return false;
    } else {
        return paint_channels_match<S, W>();
    }
}
// a logical value's channels, by index
template <typename P, size_t I = 0>
GFX_FORCE_INLINE void paint_unpack(uint32_t lv, int32_t* ch) {
    if constexpr (I < P::channels) {
        using c = typename P::template channel_by_index<I>;
        ch[I] = int32_t((lv >> c::shift) & uint32_t(c::value_mask));
        paint_unpack<P, I + 1>(lv, ch);
    } else {
        (void)lv;
        (void)ch;
    }
}
// channels (clamped to their ranges) back to a logical value
template <typename P, size_t I = 0>
GFX_FORCE_INLINE uint32_t paint_pack(const int32_t* ch) {
    if constexpr (I < P::channels) {
        using c = typename P::template channel_by_index<I>;
        int32_t v = ch[I];
        if (v < int32_t(c::min)) v = int32_t(c::min);
        if (v > int32_t(c::max)) v = int32_t(c::max);
        return (uint32_t(v) << c::shift) | paint_pack<P, I + 1>(ch);
    } else {
        (void)ch;
        return 0;
    }
}
template <typename Source>
GFX_FORCE_INLINE uint32_t paint_texel_logical(const Source& src, int32_t x, int32_t y, int32_t w, int32_t h, spread_method s) {
    return uint32_t(paint_read(src, paint_spread_index(x, w, s), paint_spread_index(y, h, s)).logical_value());
}
// bilinear in the source's channels (spread is not none: every tap exists)
template <typename Source>
inline uint32_t paint_filter_bilinear(const Source& src, int32_t u, int32_t v, int32_t w, int32_t h, spread_method s) {
    using S = typename Source::pixel_type;
    u -= 32768;
    v -= 32768;
    const int32_t x0 = u >> 16, y0 = v >> 16;
    const uint32_t fx = (uint32_t(u) >> 8) & 0xFFu, fy = (uint32_t(v) >> 8) & 0xFFu;
    if (fx == 0 && fy == 0) return paint_texel_logical(src, x0, y0, w, h, s);
    const uint32_t wx[2] = {256u - fx, fx}, wy[2] = {256u - fy, fy};
    int32_t acc[S::channels] = {};
    for (int j = 0; j < 2; ++j) {
        if (wy[j] == 0) continue;
        for (int i = 0; i < 2; ++i) {
            const uint32_t wt = wx[i] * wy[j];
            if (wt == 0) continue;
            int32_t ch[S::channels];
            paint_unpack<S>(paint_texel_logical(src, x0 + i, y0 + j, w, h, s), ch);
            for (size_t k = 0; k < S::channels; ++k) acc[k] += ch[k] * int32_t(wt);
        }
    }
    for (size_t k = 0; k < S::channels; ++k) acc[k] = (acc[k] + 32768) >> 16;
    return paint_pack<S>(acc);
}
// bicubic (Catmull-Rom) in the source's channels
template <typename Source>
inline uint32_t paint_filter_bicubic(const Source& src, int32_t u, int32_t v, int32_t w, int32_t h, spread_method s) {
    using S = typename Source::pixel_type;
    u -= 32768;
    v -= 32768;
    const int32_t x0 = u >> 16, y0 = v >> 16;
    const uint32_t fx = (uint32_t(u) >> 8) & 0xFFu, fy = (uint32_t(v) >> 8) & 0xFFu;
    if (fx == 0 && fy == 0) return paint_texel_logical(src, x0, y0, w, h, s);
    int32_t wx[4], wy[4];
    paint_cubic_weights(fx, wx);
    paint_cubic_weights(fy, wy);
    int32_t acc[S::channels] = {};
    for (int j = 0; j < 4; ++j) {
        if (wy[j] == 0) continue;
        int32_t row[S::channels] = {};
        for (int i = 0; i < 4; ++i) {
            if (wx[i] == 0) continue;
            int32_t ch[S::channels];
            paint_unpack<S>(paint_texel_logical(src, x0 - 1 + i, y0 - 1 + j, w, h, s), ch);
            for (size_t k = 0; k < S::channels; ++k) row[k] += ch[k] * wx[i];  // < 2^25
        }
        for (size_t k = 0; k < S::channels; ++k) acc[k] += ((row[k] + 512) >> 10) * (wy[j] >> 4);
    }
    for (size_t k = 0; k < S::channels; ++k) acc[k] = (acc[k] + (int32_t(1) << 17)) >> 18;
    return paint_pack<S>(acc);
}
template <typename T, typename = void>
struct paint_is_fixed {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool paint_is_fixed_v = paint_is_fixed<T>::value;
template <typename T>
struct paint_is_fixed<T, void_t<decltype(T::frac_bits)>> {
    static constexpr bool value = true;
};
// a coordinate of any kind as a 16.16 raw: an integer, a math::fixed of any
// precision, or a float
template <typename Coord>
GFX_FORCE_INLINE int32_t paint_coord_raw(Coord c) {
    if constexpr (paint_is_fixed_v<Coord>) {
        return int32_t(math::fx_rescale<Coord::frac_bits, 16>(int32_t(c.raw)));
#ifndef GFX_NO_FLOATING_POINT
    } else if constexpr (is_same_v<Coord, float> || is_same_v<Coord, double>) {
        return paint_float_raw(float(c));
#endif
    } else {
        return int32_t(c) * 65536;
    }
}
}  // namespace helpers

/// @brief Samples a draw source at a point, with any interpolation and spread: the same
/// resampling the textures use, for code of your own (fonts, scalers).
/// Coordinates are in source pixels, where pixel i covers [i, i + 1) and its
/// center is i + 0.5; they can be integers, any math::fixed, or floats.
/// resample_mode::automatic is bilinear here (there's no scale to judge).
/// @param source the draw source
/// @param x the horizontal position
/// @param y the vertical position
/// @param out_pixel receives the sample, converted to OutPixel (not indexed)
/// @param interpolation how to resample
/// @param spread what lies outside the source
/// @return gfx_result::success, or an error
template <typename Source, typename Coord, typename OutPixel>
gfx_result sample(const Source& source, Coord x, Coord y, OutPixel* out_pixel, resample_mode interpolation = resample_mode::bilinear,
                  spread_method spread = spread_method::pad) {
    static_assert(is_draw_source_v<Source>, "source must be a draw source (see gfx_target.hpp)");
    static_assert(is_pixel_v<OutPixel> && !OutPixel::is_indexed, "the sample's pixel type must be a non-indexed pixel");
    if (out_pixel == nullptr) return gfx_result::invalid_argument;
    const size16 dim = source.dimensions();
    if (dim.width == 0 || dim.height == 0) return gfx_result::invalid_state;
    const int32_t u = helpers::paint_coord_raw(x), v = helpers::paint_coord_raw(y);
    uint32_t c;
    switch (interpolation) {
        case resample_mode::nearest:
            c = helpers::paint_sample_nearest(source, u, v, dim.width, dim.height, spread);
            break;
        case resample_mode::bicubic:
            c = helpers::paint_sample_bicubic(source, u, v, dim.width, dim.height, spread);
            break;
        default:
            c = helpers::paint_sample_bilinear(source, u, v, dim.width, dim.height, spread);
            break;
    }
    *out_pixel = convert<OutPixel>(helpers::paint_rgba::from_logical(typename helpers::paint_rgba::int_type(c)));
    return gfx_result::success;
}

// ---------------------------------------------------------------------------
// textures

/// @brief A paint that draws any draw source (a bitmap, a surface, a gradient, later
/// an image), in the source's own pixel type and palette,
/// converted to the destination's as it's drawn. The source is held by
/// reference: it must outlive the texture.
///
/// Placement maps texture pixels to the shape's coordinates: an offset or a
/// matrix (whose rotation and scale resample the source). The draw's own
/// matrix applies on top, as SVG's element transform does.
template <typename Source>
class texture final {
    static_assert(is_draw_source_v<Source>, "a texture's source must be a draw source (see gfx_target.hpp)");

   public:
    /// @brief Marks paint types.
    static constexpr bool is_paint = true;
    /// @brief The source's type.
    using source_type = Source;
    /// @brief The source's pixel type.
    using pixel_type = typename Source::pixel_type;
    /// @brief The source's palette type.
    using palette_type = typename Source::palette_type;

    /// @brief The source.
    const Source& source;
    /// @brief Texture pixels to the shape's coordinates.
    matrix placement;
    /// @brief What lies past the source's edges.
    spread_method spread;
    /// @brief How the source is resampled.
    resample_mode interpolation;
    /// @brief The paint's opacity, 0 to 255 (SVG's fill-opacity).
    uint8_t opacity;

    /// @brief A texture at the shape's origin.
    /// @param src the source
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param interpolation_mode how to resample
    /// @param opacity_ the opacity, 0 to 255
    texture(const Source& src, spread_method spread_ = spread_method::repeat, resample_mode interpolation_mode = resample_mode::automatic, uint8_t opacity_ = 255)
        : source(src), placement(matrix::create_translate(fixed16_16(0), fixed16_16(0))), spread(spread_), interpolation(interpolation_mode), opacity(opacity_) {}
    /// @brief A texture whose top left is at offset in the shape's coordinates.
    /// @param src the source
    /// @param offset the shape coordinates of the texture's top left
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param interpolation_mode how to resample
    /// @param opacity_ the opacity, 0 to 255
    texture(const Source& src, scalar_point offset, spread_method spread_ = spread_method::repeat, resample_mode interpolation_mode = resample_mode::automatic,
            uint8_t opacity_ = 255)
        : source(src),
          placement(matrix::create_translate(offset.x, offset.y)),
          spread(spread_),
          interpolation(interpolation_mode),
          opacity(opacity_) {}
    /// @brief A texture placed by a matrix (texture pixels to the shape's coordinates).
    /// @param src the source
    /// @param placement_ the placement (texture pixels to the shape's coordinates)
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param interpolation_mode how to resample
    /// @param opacity_ the opacity, 0 to 255
    texture(const Source& src, const matrix& placement_, spread_method spread_ = spread_method::repeat, resample_mode interpolation_mode = resample_mode::automatic,
            uint8_t opacity_ = 255)
        : source(src), placement(placement_), spread(spread_), interpolation(interpolation_mode), opacity(opacity_) {}
#ifndef GFX_NO_FLOATING_POINT
    /// @brief A texture placed by a float matrix (held as 16.16).
    /// @param src the source
    /// @param placement_ the placement (texture pixels to the shape's coordinates)
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param interpolation_mode how to resample
    /// @param opacity_ the opacity, 0 to 255
    texture(const Source& src, const matrixr& placement_, spread_method spread_ = spread_method::repeat,
            resample_mode interpolation_mode = resample_mode::automatic, uint8_t opacity_ = 255)
        : source(src),
          placement(matrix::from_raw(helpers::paint_float_raw(placement_.a), helpers::paint_float_raw(placement_.b), helpers::paint_float_raw(placement_.c),
                                     helpers::paint_float_raw(placement_.d), helpers::paint_float_raw(placement_.e), helpers::paint_float_raw(placement_.f))),
          spread(spread_),
          interpolation(interpolation_mode),
          opacity(opacity_) {}
#endif
    /// @brief A texture mapping the source rectangle src_rect onto dst_rect in the
    /// shape's coordinates (pixel corners: the rectangles' outer edges meet).
    /// @param src the source
    /// @param src_rect the source rectangle
    /// @param dst_rect the destination rectangle
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param interpolation_mode how to resample
    /// @param opacity_ the opacity, 0 to 255
    texture(const Source& src, const source_area& src_rect, const coord_rect& dst_rect, spread_method spread_ = spread_method::pad,
            resample_mode interpolation_mode = resample_mode::automatic, uint8_t opacity_ = 255)
        : source(src), placement(), spread(spread_), interpolation(interpolation_mode), opacity(opacity_) {
        const coord_rect d = dst_rect.normalize();
        const source_area& s = src_rect;
        const int32_t sw = s.x2 - s.x1 + 1, sh = s.y2 - s.y1 + 1;
        const int32_t dw = d.x2.raw - d.x1.raw + 256, dh = d.y2.raw - d.y1.raw + 256;  // 24.8
        // scale = dw / sw in 16.16, from a 32-bit long division
        const int32_t kx = int32_t(math::div_shift(uint32_t(dw), uint32_t(sw), 8, 0x7FFFFFFFu));
        const int32_t ky = int32_t(math::div_shift(uint32_t(dh), uint32_t(sh), 8, 0x7FFFFFFFu));
        // x' = (x - s.x1) * kx + d.x1
        placement = matrix::from_raw(kx, 0, 0, ky, scalar(d.x1).raw - helpers::fx16_mul(kx, s.x1 * 65536),
                                     scalar(d.y1).raw - helpers::fx16_mul(ky, s.y1 * 65536));
    }
};

// ---------------------------------------------------------------------------
// gradients

/// @brief A gradient's color stop: a position from 0 to 1 along the gradient, and a
/// color. Every stop of a gradient has the same pixel type.
template <typename PixelType>
struct gradient_stop final {
    static_assert(is_pixel_v<PixelType>, "a stop's color must be a pixel");
    /// @brief The pixel type.
    using pixel_type = PixelType;
    /// @brief The position, Q16: 65536 is 1.0.
    uint32_t offset;
    /// @brief The color.
    PixelType color;
    /// @brief A stop at 0 in the pixel type's default color.
    constexpr gradient_stop() : offset(0), color() {}
    /// @brief A stop at a fixed-point position (0 to 1, clamped).
    /// @param offset_ the stop's position along the gradient, 0 to 1
    /// @param color_ the stop's color
    constexpr gradient_stop(ufixed16_16 offset_, PixelType color_) : offset(offset_.raw > 65536u ? 65536u : offset_.raw), color(color_) {}
#ifndef GFX_NO_FLOATING_POINT
    /// @brief A stop at a position from 0 to 1 (clamped).
    /// @param offset_ the stop's position along the gradient, 0 to 1
    /// @param color_ the stop's color
    constexpr gradient_stop(float offset_, PixelType color_)
        : offset(offset_ <= 0.0f ? 0u : (offset_ >= 1.0f ? 65536u : uint32_t(offset_ * 65536.0f + 0.5f))), color(color_) {}
    /// @brief A stop at a position from 0 to 1 (clamped).
    /// @param offset_ the stop's position along the gradient, 0 to 1
    /// @param color_ the stop's color
    constexpr gradient_stop(double offset_, PixelType color_) : gradient_stop(float(offset_), color_) {}
#endif
    /// @brief A stop at 0 or 1 (other integers clamp).
    /// @param offset_ the stop's position along the gradient, 0 to 1
    /// @param color_ the stop's color
    constexpr gradient_stop(int offset_, PixelType color_) : offset(offset_ <= 0 ? 0u : 65536u), color(color_) {}
};

/// @brief What all gradients share: the stops (a caller array, never copied; RAM or
/// PROGMEM), the stops' palette when indexed, the spread, the gradient's own
/// matrix (SVG's gradientTransform, from gradient space to the shape's
/// coordinates), the opacity, and the size it has as a draw source.
///
/// A gradient is a paint: pass it as any anti-aliased draw's color. It is a
/// draw source too (point() computes each color), so it works anywhere a
/// source does: texture(gradient, m) draws it placed, through the gradient's
/// own fast path. Its stops are interpolated in straight
/// rgba, as SVG 1.1 does; stops out of order are moved up to the one before,
/// as SVG says.
template <typename Derived, typename PixelType, typename PaletteType, memory_space Space>
class gradient_base {
   public:
    /// @brief Marks paint types.
    static constexpr bool is_paint = true;
    /// @brief Marks gradients.
    static constexpr bool is_gradient = true;
    /// @brief The stops' pixel type.
    using pixel_type = PixelType;
    /// @brief The stops' palette type.
    using palette_type = PaletteType;
    /// @brief A stop.
    using stop_type = gradient_stop<PixelType>;
    /// @brief How the stops are held: a pointer, or a flash address for PROGMEM.
    using stops_pointer_type = typename helpers::memory_pointer<Space, stop_type>::type;

    /// @brief The stops.
    stops_pointer_type stops;
    /// @brief How many stops.
    size_t stops_count;
    /// @brief The stops' palette (indexed pixel types), else null.
    const palette_type* stops_palette;
    /// @brief What lies past 0 and 1.
    spread_method spread;
    /// @brief Gradient space to the shape's coordinates.
    matrix transform;
    /// @brief The paint's opacity, 0 to 255.
    uint8_t opacity;
    /// @brief The size as a draw source (pixels from 0, 0).
    size16 size;

    /// @brief The stops' palette.
    /// @return the stops' palette
    const palette_type* palette() const { return stops_palette; }
    /// @brief The size as a draw source.
    /// @return the size as a draw source
    size16 dimensions() const { return size; }
    /// @brief The bounds as a draw source.
    /// @return the bounds as a draw source
    rect16 bounds() const { return size.bounds(); }
    /// @brief The color at a pixel's center, in the gradient's own space (its
    /// transform applied): the slow, general draw source path.
    /// @param location the location
    /// @param out_pixel receives the pixel
    /// @return gfx_result::success, or an error
    gfx_result point(point16 location, pixel_type* out_pixel) const;

    /// @brief Sets the gradient's matrix (copy).
    /// @param xform the transform
    /// @return a copy of the gradient with the matrix
    [[nodiscard]] Derived transformed(const matrix& xform) const {
        Derived d(static_cast<const Derived&>(*this));
        d.transform = xform;
        return d;
    }

   protected:
    /// @brief What the gradients' constructors share.
    /// @param stops_ the stops
    /// @param count how many
    /// @param pal their palette, or null
    /// @param spread_ what lies past 0 and 1
    gradient_base(stops_pointer_type stops_, size_t count, const palette_type* pal, spread_method spread_)
        : stops(stops_),
          stops_count(count),
          stops_palette(pal),
          spread(spread_),
          transform(matrix::create_translate(fixed16_16(0), fixed16_16(0))),
          opacity(255),
          size(32767, 32767) {}
};

/// @brief A linear gradient from (x1, y1), where it is 0, to (x2, y2), where it is
/// 1, in gradient space. The two points are a rectangle's corners, of any coordinate
/// type, as draw::line()'s are: linear_gradient(bounds, stops) runs from the top left of
/// bounds to its bottom right. Swap the corners to turn it round.
template <typename PixelType, typename PaletteType = palette_none<PixelType>, memory_space Space = memory_space::ram>
class linear_gradient final : public gradient_base<linear_gradient<PixelType, PaletteType, Space>, PixelType, PaletteType, Space> {
    using base_type = gradient_base<linear_gradient<PixelType, PaletteType, Space>, PixelType, PaletteType, Space>;

   public:
    /// @brief The start, across, 16.16 raw.
    int32_t x1;
    /// @brief The start, down, 16.16 raw.
    int32_t y1;
    /// @brief The end, across, 16.16 raw.
    int32_t x2;
    /// @brief The end, down, 16.16 raw.
    int32_t y2;
    /// @brief A gradient over a caller array of stops (count stops).
    /// @param line its two ends: (x1, y1) is offset 0, and (x2, y2) offset 1
    /// @param stops_ the stops (a view: they must outlive the gradient)
    /// @param count the number of elements
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param palette the palette (null: none)
    linear_gradient(const scalar_rect& line, typename base_type::stops_pointer_type stops_, size_t count,
                    spread_method spread_ = spread_method::pad, const PaletteType* palette = nullptr)
        : base_type(stops_, count, palette, spread_), x1(line.x1.raw), y1(line.y1.raw), x2(line.x2.raw), y2(line.y2.raw) {}
    /// @brief A gradient along a line, over an array of stops.
    /// @param line its two ends: (x1, y1) is offset 0, and (x2, y2) offset 1
    /// @param stops_ the stops (a view: they must outlive the gradient)
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param palette the palette (null: none)
    template <size_t N, memory_space S = Space, typename = helpers::enable_if_t<S == memory_space::ram>>
    linear_gradient(const scalar_rect& line, const gradient_stop<PixelType> (&stops_)[N], spread_method spread_ = spread_method::pad,
                    const PaletteType* palette = nullptr)
        : linear_gradient(line, &stops_[0], N, spread_, palette) {}
};

/// @brief A radial gradient as SVG draws one: 0 at the focal circle (fx, fy, fr), 1
/// at the circle (cx, cy, r), and the circles between interpolated. With the
/// focal point at the center and fr 0 it's the plain radial, which has a fast
/// path. A focal circle outside the outer one makes a cone, as in SVG 2;
/// pixels no circle reaches are transparent.
template <typename PixelType, typename PaletteType = palette_none<PixelType>, memory_space Space = memory_space::ram>
class radial_gradient final : public gradient_base<radial_gradient<PixelType, PaletteType, Space>, PixelType, PaletteType, Space> {
    using base_type = gradient_base<radial_gradient<PixelType, PaletteType, Space>, PixelType, PaletteType, Space>;

   public:
    /// @brief The outer circle's center, across, 16.16 raw.
    int32_t cx;
    /// @brief The outer circle's center, down, 16.16 raw.
    int32_t cy;
    /// @brief The outer circle's radius, 16.16 raw.
    int32_t r;
    /// @brief The focal circle's center, across, 16.16 raw.
    int32_t fx;
    /// @brief The focal circle's center, down, 16.16 raw.
    int32_t fy;
    /// @brief The focal circle's radius, 16.16 raw.
    int32_t fr;
    /// @brief SVG's full form, over a caller array of stops.
    /// @param center the outer circle's center
    /// @param radius the outer circle's radius
    /// @param focus the focal circle's center
    /// @param focal_radius the focal circle's radius
    /// @param stops_ the stops (a view: they must outlive the gradient)
    /// @param count the number of elements
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param palette the palette (null: none)
    radial_gradient(scalar_point center, scalar radius, scalar_point focus, scalar focal_radius,
                    typename base_type::stops_pointer_type stops_, size_t count, spread_method spread_ = spread_method::pad, const PaletteType* palette = nullptr)
        : base_type(stops_, count, palette, spread_), cx(center.x.raw), cy(center.y.raw), r(radius.raw), fx(focus.x.raw), fy(focus.y.raw), fr(focal_radius.raw) {}
    /// @brief A plain radial gradient (focal point at the center).
    /// @param center the center
    /// @param radius the radius
    /// @param stops_ the stops (a view: they must outlive the gradient)
    /// @param count the number of elements
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param palette the palette (null: none)
    radial_gradient(scalar_point center, scalar radius, typename base_type::stops_pointer_type stops_, size_t count,
                    spread_method spread_ = spread_method::pad, const PaletteType* palette = nullptr)
        : radial_gradient(center, radius, center, scalar(0), stops_, count, spread_, palette) {}
    /// @brief A plain radial gradient over an array of stops.
    /// @param center the center
    /// @param radius the radius
    /// @param stops_ the stops (a view: they must outlive the gradient)
    /// @param spread_ what lies outside the paint (see spread_method)
    /// @param palette the palette (null: none)
    template <size_t N, memory_space S = Space, typename = helpers::enable_if_t<S == memory_space::ram>>
    radial_gradient(scalar_point center, scalar radius, const gradient_stop<PixelType> (&stops_)[N], spread_method spread_ = spread_method::pad,
                    const PaletteType* palette = nullptr)
        : radial_gradient(center, radius, &stops_[0], N, spread_, palette) {}
};

/// @brief A conic (sweep) gradient around (cx, cy): 0 at start_angle, rising
/// clockwise on screen to 1 a full turn later (0 degrees is east, as gfx's
/// arcs). Not in SVG; for gauges and color wheels.
template <typename PixelType, typename PaletteType = palette_none<PixelType>, memory_space Space = memory_space::ram>
class conic_gradient final : public gradient_base<conic_gradient<PixelType, PaletteType, Space>, PixelType, PaletteType, Space> {
    using base_type = gradient_base<conic_gradient<PixelType, PaletteType, Space>, PixelType, PaletteType, Space>;

   public:
    /// @brief The center, across, 16.16 raw.
    int32_t cx;
    /// @brief The center, down, 16.16 raw.
    int32_t cy;
    /// @brief The start angle, Q16 degrees.
    int32_t start;
    /// @brief A conic gradient over a caller array of stops.
    /// @param center the center
    /// @param start_angle the start, in degrees
    /// @param stops_ the stops (a view: they must outlive the gradient)
    /// @param count the number of elements
    /// @param palette the palette (null: none)
    conic_gradient(scalar_point center, angle start_angle, typename base_type::stops_pointer_type stops_, size_t count,
                   const PaletteType* palette = nullptr)
        : base_type(stops_, count, palette, spread_method::pad), cx(center.x.raw), cy(center.y.raw), start(start_angle.raw) {}
    /// @brief A conic gradient over an array of stops, start angle in whole degrees.
    /// @param center the center
    /// @param start_angle the start, in degrees
    /// @param stops_ the stops (a view: they must outlive the gradient)
    /// @param palette the palette (null: none)
    template <size_t N, memory_space S = Space, typename = helpers::enable_if_t<S == memory_space::ram>>
    conic_gradient(scalar_point center, angle start_angle, const gradient_stop<PixelType> (&stops_)[N], const PaletteType* palette = nullptr)
        : conic_gradient(center, start_angle, &stops_[0], N, palette) {}
};

// deduction from an array of stops
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, size_t N>
linear_gradient(scalar_rect, const gradient_stop<P> (&)[N]) -> linear_gradient<P>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, size_t N>
linear_gradient(scalar_rect, const gradient_stop<P> (&)[N], spread_method) -> linear_gradient<P>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, size_t N, typename Pal>
linear_gradient(scalar_rect, const gradient_stop<P> (&)[N], spread_method, const Pal*) -> linear_gradient<P, Pal>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, size_t N>
radial_gradient(scalar_point, scalar, const gradient_stop<P> (&)[N]) -> radial_gradient<P>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, size_t N>
radial_gradient(scalar_point, scalar, const gradient_stop<P> (&)[N], spread_method) -> radial_gradient<P>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, size_t N, typename Pal>
radial_gradient(scalar_point, scalar, const gradient_stop<P> (&)[N], spread_method, const Pal*) -> radial_gradient<P, Pal>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, size_t N>
conic_gradient(scalar_point, angle, const gradient_stop<P> (&)[N]) -> conic_gradient<P>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, size_t N, typename Pal>
conic_gradient(scalar_point, angle, const gradient_stop<P> (&)[N], const Pal*) -> conic_gradient<P, Pal>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, typename... Rest>
linear_gradient(scalar_rect, const gradient_stop<P>*, size_t, Rest...) -> linear_gradient<P>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, typename... Rest>
radial_gradient(scalar_point, scalar, scalar_point, scalar, const gradient_stop<P>*, size_t, Rest...)
    -> radial_gradient<P>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, typename... Rest>
radial_gradient(scalar_point, scalar, const gradient_stop<P>*, size_t, Rest...) -> radial_gradient<P>;
/// @brief Deduces the gradient's pixel type (and palette type) from its stops.
template <typename P, typename... Rest>
conic_gradient(scalar_point, angle, const gradient_stop<P>*, size_t, Rest...) -> conic_gradient<P>;

#ifdef GFX_HAS_PROGMEM
/// @brief A linear gradient whose stops are in PROGMEM.
template <typename P, typename Pal = palette_none<P>>
using progmem_linear_gradient = linear_gradient<P, Pal, memory_space::progmem>;
/// @brief A radial gradient whose stops are in PROGMEM.
template <typename P, typename Pal = palette_none<P>>
using progmem_radial_gradient = radial_gradient<P, Pal, memory_space::progmem>;
/// @brief A conic gradient whose stops are in PROGMEM.
template <typename P, typename Pal = palette_none<P>>
using progmem_conic_gradient = conic_gradient<P, Pal, memory_space::progmem>;
#else
template <typename P, typename Pal = palette_none<P>>
using progmem_linear_gradient = linear_gradient<P, Pal>;
template <typename P, typename Pal = palette_none<P>>
using progmem_radial_gradient = radial_gradient<P, Pal>;
template <typename P, typename Pal = palette_none<P>>
using progmem_conic_gradient = conic_gradient<P, Pal>;
#endif

namespace helpers {
template <typename T, typename = void>
struct is_gradient_impl {
    static constexpr bool value = false;
};
template <typename T>
struct is_gradient_impl<T, void_t<decltype(T::is_gradient)>> {
    static constexpr bool value = T::is_gradient;
};
template <typename T>
inline constexpr bool is_gradient_v = is_gradient_impl<T>::value;
template <typename T, typename = void>
struct is_paint_impl {
    static constexpr bool value = false;
};
template <typename T>
struct is_paint_impl<T, void_t<decltype(T::is_paint)>> {
    static constexpr bool value = T::is_paint;
};
template <typename T>
inline constexpr bool is_paint_v = is_paint_impl<T>::value;

// ---------------------------------------------------------------------------
// gradient evaluation

// the stops as a ramp: positions (Q16) to straight rgba. The segment in use
// is cached, so a run that stays in one segment reads no stops.
template <typename Gradient>
class gradient_ramp final {
    using stop_type = typename Gradient::stop_type;
    const Gradient& m_g;
    int32_t m_o0, m_o1;  // the segment, Q16
    uint32_t m_c0, m_c1;
    uint32_t m_recip;  // 2^24 / (o1 - o0)
    bool m_have;

    uint32_t color_of(size_t i) const { return paint_to_rgba(m_g, helpers::memory_at<stop_type>(m_g.stops, index_t(i)).color); }
    void find(int32_t t) {
        const size_t n = m_g.stops_count;
        // positions clamped to the one before, as SVG says
        int32_t prev = int32_t(helpers::memory_at<stop_type>(m_g.stops, 0).offset);
        if (t < prev) {
            m_o0 = -1;
            m_o1 = prev;
            m_c0 = m_c1 = color_of(0);
            m_recip = 0;
            m_have = true;
            return;
        }
        for (size_t i = 1; i < n; ++i) {
            int32_t o = int32_t(helpers::memory_at<stop_type>(m_g.stops, index_t(i)).offset);
            if (o < prev) o = prev;
            if (t < o) {
                m_o0 = prev;
                m_o1 = o;
                m_c0 = color_of(i - 1);
                m_c1 = color_of(i);
                m_recip = (uint32_t(1) << 24) / uint32_t(o - prev);
                m_have = true;
                return;
            }
            prev = o;
        }
        m_o0 = prev;
        m_o1 = 65537;
        m_c0 = m_c1 = color_of(n - 1);
        m_recip = 0;
        m_have = true;
    }

   public:
    explicit gradient_ramp(const Gradient& g) : m_g(g), m_o0(0), m_o1(0), m_c0(0), m_c1(0), m_recip(0), m_have(false) {}
    // the color at t (0..65536)
    GFX_FORCE_INLINE uint32_t at(int32_t t) {
        if (!m_have || t < m_o0 || t >= m_o1) find(t);
        if (m_recip == 0) return m_c0;
        const uint32_t f = (uint32_t(t - m_o0) * m_recip + 32768u) >> 16;  // 0..256
        return paint_lerp(m_c0, m_c1, f > 256u ? 256u : f);
    }
};

// positions along a linear gradient: t (Q16) is affine in paint space
struct linear_eval final {
    int32_t x1, y1;    // 24.8
    int32_t ex, ey;    // Q24 per pixel of paint space (d / |d|^2)
    bool degenerate;   // the ends are the same point: SVG paints the last stop
    template <typename G>
    void set(const G& g) {
        x1 = g.x1 >> 8;
        y1 = g.y1 >> 8;
        const int32_t dx = (g.x2 >> 8) - x1, dy = (g.y2 >> 8) - y1;
        const uint32_t ax = math::uabs(dx), ay = math::uabs(dy);
        degenerate = ax == 0 && ay == 0;
        if (degenerate) {
            ex = ey = 0;
            return;
        }
        // d / |d|^2 in 32-bit: the direction normalized by its larger
        // component (Q15), then scaled back
        const uint32_t s = ax > ay ? ax : ay;
        const uint32_t nx = math::div_shift(ax, s, 15, 32768u), ny = math::div_shift(ay, s, 15, 32768u);
        const uint32_t w = (nx * nx + ny * ny) >> 15;  // |n|^2, Q15, in [2^15, 2^16]
        const uint32_t rx = (nx << 15) / w, ry = (ny << 15) / w;
        const uint32_t cap = uint32_t(1) << 30;
        ex = int32_t(math::div_shift(rx, s, 17, cap));
        ey = int32_t(math::div_shift(ry, s, 17, cap));
        if (dx < 0) ex = -ex;
        if (dy < 0) ey = -ey;
    }
    // t at paint-space point (u, v) (16.16)
    GFX_FORCE_INLINE int32_t at(int32_t u, int32_t v) const {
        if (degenerate) return 65536;
        return math::mul16_sat((u >> 8) - x1, ex) + math::mul16_sat((v >> 8) - y1, ey);
    }
    // t over destination pixels as an exact integer affine form in Q20,
    // t(x, y) = t0 + tx x + ty y (wrapping mod 2^32 like the hardware), so
    // a pixel's value never depends on where its run started. false where it
    // can't hold every pixel of a 32767 x 32767 target in range (gradients a
    // few pixels long): those compute each pixel from paint space.
    int32_t t0, tx, ty;
    bool bind(const paint_mapper& m) {
        if (degenerate) {
            t0 = 65536 * 16;
            tx = ty = 0;
            return true;
        }
        const int32_t ax = math::mul16_sat(m.a, ex) + math::mul16_sat(m.b, ey);  // Q24
        const int32_t ay = math::mul16_sat(m.c, ex) + math::mul16_sat(m.d, ey);
        tx = (ax + 8) >> 4;
        ty = (ay + 8) >> 4;
        int32_t u, v;
        m.at(0, 0, &u, &v);
        const int32_t z = at(u, v);  // Q16
        const uint32_t span = (math::uabs(tx) + math::uabs(ty)) >> 4;  // Q16 per pixel, both axes
        if (math::uabs(z) >= (uint32_t(1) << 26) || span >= (uint32_t(1) << 11)) return false;
        // |t| stays under 2^27 + 2^11 * 2^15 in Q16 = 2^31 in Q20 over the target
        t0 = z * 16;
        return true;
    }
    GFX_FORCE_INLINE int32_t affine(int x, int y) const { return int32_t(uint32_t(t0) + uint32_t(tx) * uint32_t(x) + uint32_t(ty) * uint32_t(y)); }
};

// positions on a radial gradient. Coordinates are normalized so the outer
// radius is 4096 (Q12), relative to the focal point.
struct radial_eval final {
    int32_t fx, fy;  // the focal point, 24.8
    int32_t k;       // 24.8 to Q12 units of r: 2^28 / r (24.8)
    int32_t r8_;     // r, 24.8
    bool simple;     // focal point at the center, fr 0
    bool degenerate;
    // the focal form, Q12 and Q24
    int32_t cdx, cdy, frq, dr, A;
    template <typename G>
    void set(const G& g) {
        const int32_t r8 = g.r >> 8;
        r8_ = r8;
        degenerate = r8 <= 0;
        if (degenerate) return;
        k = int32_t((uint32_t(1) << 28) / uint32_t(r8));
        fx = g.fx >> 8;
        fy = g.fy >> 8;
        simple = g.fx == g.cx && g.fy == g.cy && g.fr <= 0;
        cdx = math::mul16_sat((g.cx >> 8) - fx, k);
        cdy = math::mul16_sat((g.cy >> 8) - fy, k);
        // keep the focal form's products in 32 bits
        const int32_t lim = int32_t(1) << 14;
        if (cdx > lim) cdx = lim;
        if (cdx < -lim) cdx = -lim;
        if (cdy > lim) cdy = lim;
        if (cdy < -lim) cdy = -lim;
        frq = math::mul16_sat(g.fr > 0 ? (g.fr >> 8) : 0, k);
        if (frq > lim) frq = lim;
        dr = 4096 - frq;
        A = cdx * cdx + cdy * cdy - dr * dr;
        // The common SVG form (fr 0, the focal point inside the circle and not
        // too near its edge) has one root in 32 bits: see focal_fast(). A is
        // then negative; |A| in Q14 is at least 1/16 of r^2.
        aq = uint32_t(-(A >> 10));
#ifdef GFX_PAINT_SMALL
        fast = false;
#else
        fast = frq == 0 && A < 0 && aq >= 1024u;
#endif
        inv_aq = fast ? 0xFFFFFFFFu / aq : 0u;
    }
    // the fast focal form: |A| in Q14 and 2^32 / it
    uint32_t aq, inv_aq;
    bool fast;
    // The focal-relative point as an exact integer affine form over
    // destination pixels, Q16 units of r: nu(x, y) = u0 + ux x + uy y, and
    // likewise nv. Stepped by adds along a row, so a pixel's value never
    // depends on where its run started. false for radii of a few pixels or
    // less (those normalize each pixel instead).
    int32_t u0, ux, uy, v0, vx, vy;
    bool bind(const paint_mapper& m) {
        if (degenerate) return false;
        const uint32_t r8 = uint32_t(r8_);
        // a 24.8 delta d is d * 65536 / r8 in Q16 units of r; a 16.16 slope
        // s is s * 256 / r8
        auto slope = [r8](int32_t s, int32_t* out_values) {
            const uint32_t q = math::div_shift(math::uabs(s), r8, 8, uint32_t(1) << 14);
            *out_values = s < 0 ? -int32_t(q) : int32_t(q);
            return q < (uint32_t(1) << 14);
        };
        auto delta = [r8](int32_t d, int32_t* out_values) {
            const uint32_t q = math::div_shift(math::uabs(d), r8, 16, uint32_t(1) << 29);
            *out_values = d < 0 ? -int32_t(q) : int32_t(q);
            return q < (uint32_t(1) << 29);
        };
        int32_t u, v;
        m.at(0, 0, &u, &v);
        // the slopes sum under 2^14 and 32767 pixels, so |nu| stays under 2^30
        return slope(m.a, &ux) && slope(m.c, &uy) && slope(m.b, &vx) && slope(m.d, &vy) && math::uabs(ux) + math::uabs(uy) < (uint32_t(1) << 14) &&
               math::uabs(vx) + math::uabs(vy) < (uint32_t(1) << 14) && delta((u >> 8) - fx, &u0) && delta((v >> 8) - fy, &v0);
    }
    // the focal-relative point in Q12, from paint space (16.16)
    GFX_FORCE_INLINE void norm(int32_t u, int32_t v, int32_t* nu, int32_t* nv) const {
        *nu = math::mul16_sat((u >> 8) - fx, k);
        *nv = math::mul16_sat((v >> 8) - fy, k);
    }
    // t (Q16) at normalized (nu, nv) (Q12), or false where no circle
    // reaches. hint is the last root (simple form), for isqrt32_near; pad
    // makes anything past the outer circle exactly 1 without a root.
    GFX_FORCE_INLINE bool at(int32_t nu, int32_t nv, int32_t* t, uint32_t* hint, bool pad) const {
        if (simple) {
            uint32_t ax = math::uabs(nu), ay = math::uabs(nv);
            if ((ax | ay) < 32768u) {
                const uint32_t d2 = ax * ax + ay * ay;  // Q24, under 2^31
                if (pad && d2 >= (uint32_t(4096) * 4096u)) {
                    *t = 65536;
                    return true;
                }
                *hint = math::isqrt32_near(d2, *hint);
                *t = int32_t(*hint << 4);
                return true;
            }
            int sh = 0;
            while ((ax | ay) >= 32768u) {
                ax >>= 1;
                ay >>= 1;
                ++sh;
            }
            const uint32_t q = math::isqrt32(ax * ax + ay * ay) << sh;  // Q12
            *t = q > (uint32_t(1) << 26) ? int32_t(1) << 30 : int32_t(q << 4);
            return true;
        }
#ifndef GFX_PAINT_SMALL
        if (fast) return focal_fast(nu, nv, t, hint, pad);
#endif
        return focal(nu, nv, t);
    }
    // focal() for fr 0 and A <= -1/16 (set() decides), all 32-bit. Past the
    // outer circle t is above 1: padded, that's 1 with no root. Inside it the
    // point is within two radii of the focal point, and the larger root is
    // (s - B) / |A| with s = sqrt(B^2 + |A| C): one square root (from the last
    // pixel's, one divide) and a multiply by 2^32 / |A|. B and C are scaled
    // per pixel from C's own size (Q(24 - a), a from 5 to 11), so B^2 and
    // |A| C stay under 2^28 and points near the focal point keep their
    // precision. Within about an entry (of 256) of the exact root.
    GFX_FORCE_INLINE bool focal_fast(int32_t nu, int32_t nv, int32_t* t, uint32_t* hint, bool pad) const {
        const uint32_t adx = math::uabs(nu - cdx), ady = math::uabs(nv - cdy);
        if ((adx | ady) >= 32768u || adx * adx + ady * ady >= uint32_t(4096) * 4096u) {
            if (pad) {
                *t = 65536;
                return true;
            }
            return focal(nu, nv, t);
        }
        const uint32_t C24 = uint32_t(nu * nu + nv * nv);  // Q24, under 2^26
        int a = (math::bit_length(C24) - 3) >> 1;
        if (a < 5) a = 5;
        const int32_t B = (nu * cdx + nv * cdy) >> a;       // Q(24 - a), under 2^14
        const uint32_t C = C24 >> (2 * a - 10);             // with |A| (Q14): Q(48 - 2a)
        const uint32_t bb = math::uabs(B);
        const uint32_t D = bb * bb + aq * C;                // Q(48 - 2a), under 2^29
        // the hint carries its own scale in the top byte
        const int ha = int(*hint >> 24);
        uint32_t g = *hint & 0xFFFFFFu;
        g = ha > a ? (g << (ha - a)) : (g >> (a - ha));
        const uint32_t s = math::isqrt32_near(D, g);        // Q(24 - a)
        *hint = s | (uint32_t(a) << 24);
        const int32_t q = math::mul16(int32_t(uint32_t(int32_t(s) - B)), int32_t(inv_aq));  // s >= |B|
        *t = a < 10 ? (q >> (10 - a)) : (q * (int32_t(1) << (a - 10)));
        return true;
    }
    // SVG's two circles: the largest t with r(t) >= 0 where the point lies on
    // the circle at t. A t^2 - 2 B t + C = 0.
    bool focal(int32_t nu, int32_t nv, int32_t* t) const {
        const int32_t lim = 23170;  // keeps C under 2^31
        if (nu > lim) nu = lim;
        if (nu < -lim) nu = -lim;
        if (nv > lim) nv = lim;
        if (nv < -lim) nv = -lim;
        const int32_t B = nu * cdx + nv * cdy + frq * dr;   // Q24
        const int32_t C = nu * nu + nv * nv - frq * frq;    // Q24
        int32_t best = 0;
        bool found = false;
        auto consider = [&](int32_t tc) {
            // r(t) = fr + t * dr >= 0 (Q12)
            if (frq + math::mul16_sat(tc, dr) < 0) return;
            if (!found || tc > best) {
                best = tc;
                found = true;
            }
        };
        // num / den as Q16, signed, saturating
        auto qdiv = [](int32_t num, int32_t den) -> int32_t {
            const bool neg = (num < 0) != (den < 0);
            const uint32_t q = math::div_shift(math::uabs(num), math::uabs(den), 16, uint32_t(1) << 30);
            return neg ? -int32_t(q) : int32_t(q);
        };
        if (A == 0) {
            if (B == 0) return false;
            consider(qdiv(C, 2 * B));
        } else {
            // B^2 - A C, wide
            const math::u64_parts bb = math::umul_wide(math::uabs(B), math::uabs(B));
            const math::u64_parts ac = math::umul_wide(math::uabs(A), math::uabs(C));
            const bool ac_neg = (A < 0) != (C < 0);
            math::u64_parts disc;
            if (ac_neg) {
                disc = math::wide_add(bb, ac);
            } else {
                if (math::wide_less(bb, ac)) return false;
                disc = math::wide_sub(bb, ac);
            }
            const uint32_t s = math::isqrt_wide(disc);  // Q24
            const int32_t sq = s > 0x7FFFFFFFu ? 0x7FFFFFFF : int32_t(s);
            // B +- s may pass 2^31: halve both numerator and denominator
            const int32_t hb = B / 2, hs = sq / 2, ha = A / 2 != 0 ? A / 2 : A;
            if (ha == A) {
                consider(qdiv(B + sq, A));
                consider(qdiv(B - sq, A));
            } else {
                consider(qdiv(hb + hs, ha));
                consider(qdiv(hb - hs, ha));
            }
        }
        if (!found) return false;
        *t = best;
        return true;
    }
};

// positions on a conic gradient
struct conic_eval final {
    int32_t cx, cy;  // 24.8
    uint32_t start;  // Q16 turns
    template <typename G>
    void set(const G& g) {
        cx = g.cx >> 8;
        cy = g.cy >> 8;
        // Q16 degrees to Q16 turns: 11930465 is 2^32 / 360
        int32_t a = g.start % (int32_t(360) << 16);
        if (a < 0) a += int32_t(360) << 16;
        start = uint32_t(math::mul16(a >> 4, 11930465) >> 12);
    }
    GFX_FORCE_INLINE int32_t at(int32_t u, int32_t v) const {
        return int32_t((math::atan2_turn((v >> 8) - cy, (u >> 8) - cx) - start) & 0xFFFFu);
    }
};

template <typename G>
struct gradient_eval_of;
template <typename P, typename Pal, memory_space S>
struct gradient_eval_of<linear_gradient<P, Pal, S>> {
    using type = linear_eval;
};
template <typename P, typename Pal, memory_space S>
struct gradient_eval_of<radial_gradient<P, Pal, S>> {
    using type = radial_eval;
};
template <typename P, typename Pal, memory_space S>
struct gradient_eval_of<conic_gradient<P, Pal, S>> {
    using type = conic_eval;
};

// a gradient's colors along a row of destination pixels, through a mapper
// (destination pixels to gradient space), as straight rgba (0 where nothing is
// painted). Every pixel's color is a function of its own position only, so
// runs, bands and tiles never change it.
template <typename G>
class gradient_walker final {
    using eval_type = typename gradient_eval_of<G>::type;
    const G& m_g;
    paint_mapper m_map;
    eval_type m_e;
    gradient_ramp<G> m_ramp;
    bool m_empty;
    bool m_affine;

   public:
    // Colors come from 256 positions, entry k at k / 255 (a draw cache holds
    // them as a table; without one each pixel computes its entry), except
    // the entries next to a hard stop (two stops at one position), whose
    // pixels are computed exactly. Every path quantizes the same way, so
    // copies, cached and uncached draws all agree.
    static constexpr int entries = 256;
    static GFX_FORCE_INLINE uint32_t index_of(int32_t t) { return (uint32_t(t) * 255u + 32768u) >> 16; }
    static GFX_FORCE_INLINE int32_t t_of(uint32_t k) { return int32_t((k * 65536u + 127u) / 255u); }
    GFX_FORCE_INLINE bool hard(uint32_t k) const { return ((m_hard[k >> 5] >> (k & 31)) & 1u) != 0; }
    // the square of entry k's upper bound on a radial gradient, (k + 0.5) / 255
    // of the radius, in the normalized Q12 units squared (Q24): 2056 / 256 is
    // 2048 / 255 to within 0.002%
    static GFX_FORCE_INLINE uint32_t radial_bound(int k) {
        const uint32_t b = (uint32_t(2 * k + 1) * 2056u) >> 8;
        return b * b;
    }
    // run_t() reports a pixel already placed in entry k (not a hard one) as
    // -2 - k: positions are never negative, and -1 is "nothing painted"
    static GFX_FORCE_INLINE int32_t entry_code(int k) { return -2 - int32_t(k); }
    static GFX_FORCE_INLINE bool is_entry(int32_t v) { return v <= -2; }
    static GFX_FORCE_INLINE uint32_t entry_of(int32_t v) { return uint32_t(-2 - v); }
    // the position a pixel at t takes its color from
    GFX_FORCE_INLINE int32_t quantized(int32_t t) const {
        const uint32_t k = index_of(t);
        return hard(k) ? t : t_of(k);
    }

   private:
    uint32_t m_hard[entries / 32];
    void mark_hard(int32_t t) {
        const int k = int(index_of(t));
        for (int j = k - 1; j <= k + 1; ++j) {
            if (j >= 0 && j < entries) m_hard[j >> 5] |= uint32_t(1) << (j & 31);
        }
    }
    void mark_hard_stops() {
        using stop = typename G::stop_type;
        // positions clamped up to the one before, as the ramp does
        int32_t prev = int32_t(helpers::memory_at<stop>(m_g.stops, 0).offset);
        uint32_t prev_c = paint_to_rgba(m_g, helpers::memory_at<stop>(m_g.stops, 0).color);
        for (size_t i = 1; i < m_g.stops_count; ++i) {
            const stop st = helpers::memory_at<stop>(m_g.stops, index_t(i));
            const int32_t o = int32_t(st.offset) < prev ? prev : int32_t(st.offset);
            const uint32_t c = paint_to_rgba(m_g, st.color);
            if (o == prev && c != prev_c) mark_hard(o);
            prev = o;
            prev_c = c;
        }
    }

   public:
    gradient_walker(const G& g, const paint_mapper& map) : m_g(g), m_map(map), m_e(), m_ramp(g), m_empty(g.stops_count == 0), m_affine(false), m_hard() {
        if (m_empty) return;
        mark_hard_stops();
        m_e.set(g);
        if constexpr (is_same_v<eval_type, linear_eval> || is_same_v<eval_type, radial_eval>) m_affine = m_e.bind(m_map);
    }
    // true if a row is all one color: a linear gradient straight up or down
    bool level() const {
        // (a gradient under 32 pixels long isn't affine, but it can be level all the same)
        if constexpr (is_same_v<eval_type, linear_eval>) return !m_empty && (m_affine ? m_e.tx == 0 : m_e.ex == 0 && m_map.b == 0);
        else return false;
    }
    bool any_hard() const {
        uint32_t any = 0;
        for (const uint32_t h : m_hard) any |= h;
        return any != 0;
    }
    // true if every pixel has a position (given a spread): a focal radial gradient
    // whose focal point is on or outside its circle leaves some out
    bool everywhere() const {
        if constexpr (is_same_v<eval_type, radial_eval>) return !m_empty && (m_e.degenerate || m_e.simple || m_e.fast);
        else return !m_empty;
    }
    // true if every row is the same: a linear gradient straight across
    bool upright() const {
        if constexpr (is_same_v<eval_type, linear_eval>) return !m_empty && (m_affine ? m_e.ty == 0 : m_e.ey == 0 && m_map.c == 0);
        else return false;
    }
    // positions along the gradient (Q16, 0 to 65536, spread applied), -1
    // where nothing is painted, or an entry_code() for n pixels from (x, y)
    void run_t(int x, int y, int n, int32_t* out_values) {
        if (m_empty) {
            for (int i = 0; i < n; ++i) out_values[i] = -1;
            return;
        }
        const spread_method sp = m_g.spread;
        int32_t u = 0, v = 0;
        if (!m_affine) m_map.at(x, y, &u, &v);
        if constexpr (is_same_v<eval_type, linear_eval>) {
            if (m_affine) {
                int32_t t = m_e.affine(x, y);
                for (int i = 0; i < n; ++i, t = int32_t(uint32_t(t) + uint32_t(m_e.tx))) {
                    const int32_t s = paint_spread_t((t + 8) >> 4, sp);
                    out_values[i] = s;
                }
            } else {
                for (int i = 0; i < n; ++i, u += m_map.a, v += m_map.b) {
                    const int32_t s = paint_spread_t(m_e.at(u, v), sp);
                    out_values[i] = s;
                }
            }
        } else if constexpr (is_same_v<eval_type, radial_eval>) {
            if (m_e.degenerate) {
                // r 0: SVG paints the last stop
                for (int i = 0; i < n; ++i) out_values[i] = 65536;
                return;
            }
            const bool pad = sp == spread_method::pad;
            uint32_t hint = 0;
            if (m_affine && m_e.simple) {
                // Inside the circle a pixel only needs its entry k: the one
                // whose squared bounds hold its squared distance, found from
                // the last pixel's in a few multiply-and-compares (no root).
                // Pixels at hard-stop entries, and past the circle unless
                // padded, take an exact root. Each k is the unique one for its
                // distance, so it depends on the pixel alone.
                int32_t nu = int32_t(uint32_t(m_e.u0) + uint32_t(m_e.ux) * uint32_t(x) + uint32_t(m_e.uy) * uint32_t(y));
                int32_t nv = int32_t(uint32_t(m_e.v0) + uint32_t(m_e.vx) * uint32_t(x) + uint32_t(m_e.vy) * uint32_t(y));
                int k = -1;
                uint32_t lo = 0, hi = 0;  // entry k's squared bounds
                for (int i = 0; i < n; ++i, nu += m_e.ux, nv += m_e.vx) {
                    const uint32_t ax = math::uabs(nu >> 4), ay = math::uabs(nv >> 4);
                    if ((ax | ay) < 32768u) {
                        const uint32_t d2 = ax * ax + ay * ay;  // Q24
                        if (d2 < uint32_t(4096) * 4096u) {
                            if (k < 0) {
                                k = int(index_of(int32_t(math::isqrt32(d2) << 4)));
                                lo = k > 0 ? radial_bound(k - 1) : 0u;
                                hi = k < entries - 1 ? radial_bound(k) : 0xFFFFFFFFu;
                            }
                            while (d2 >= hi) {
                                ++k;
                                lo = hi;
                                hi = k < entries - 1 ? radial_bound(k) : 0xFFFFFFFFu;
                            }
                            while (d2 < lo) {
                                --k;
                                hi = lo;
                                lo = k > 0 ? radial_bound(k - 1) : 0u;
                            }
                            if (!hard(uint32_t(k))) {
                                out_values[i] = entry_code(k);
                                continue;
                            }
                        } else if (pad) {
                            out_values[i] = 65536;
                            continue;
                        }
                    }
                    int32_t t;
                    if (!m_e.at(nu >> 4, nv >> 4, &t, &hint, pad)) {
                        out_values[i] = -1;
                        continue;
                    }
                    out_values[i] = paint_spread_t(t, sp);
                }
            } else if (m_affine) {
                int32_t nu = int32_t(uint32_t(m_e.u0) + uint32_t(m_e.ux) * uint32_t(x) + uint32_t(m_e.uy) * uint32_t(y));
                int32_t nv = int32_t(uint32_t(m_e.v0) + uint32_t(m_e.vx) * uint32_t(x) + uint32_t(m_e.vy) * uint32_t(y));
                for (int i = 0; i < n; ++i, nu += m_e.ux, nv += m_e.vx) {
                    int32_t t;
                    if (!m_e.at(nu >> 4, nv >> 4, &t, &hint, pad)) {
                        out_values[i] = -1;
                        continue;
                    }
                    const int32_t s = paint_spread_t(t, sp);
                    out_values[i] = s;
                }
            } else {
                for (int i = 0; i < n; ++i, u += m_map.a, v += m_map.b) {
                    int32_t nu, nv, t;
                    m_e.norm(u, v, &nu, &nv);
                    if (!m_e.at(nu, nv, &t, &hint, pad)) {
                        out_values[i] = -1;
                        continue;
                    }
                    const int32_t s = paint_spread_t(t, sp);
                    out_values[i] = s;
                }
            }
        } else {
            (void)sp;  // a conic gradient covers one turn: nothing to spread
            for (int i = 0; i < n; ++i, u += m_map.a, v += m_map.b) out_values[i] = m_e.at(u, v);
        }
    }
    // the exact color (straight rgba) at a position
    GFX_FORCE_INLINE uint32_t color(int32_t t) { return t < 0 ? 0 : m_ramp.at(t); }
    // the color a pixel gets, from run_t()'s value
    GFX_FORCE_INLINE uint32_t pixel_color(int32_t t) {
        if (is_entry(t)) return m_ramp.at(t_of(entry_of(t)));
        return t < 0 ? 0 : m_ramp.at(quantized(t));
    }
    // colors for n pixels (at most GFX_PAINT_CHUNK) from (x, y)
    void run(int x, int y, int n, uint32_t* out_values) {
        int32_t ts[GFX_PAINT_CHUNK];
        run_t(x, y, n, ts);
        for (int i = 0; i < n; ++i) out_values[i] = pixel_color(ts[i]);
    }
};
}  // namespace helpers

template <typename Derived, typename P, typename Pal, memory_space Space>
gfx_result gradient_base<Derived, P, Pal, Space>::point(point16 location, pixel_type* out_pixel) const {
    if (out_pixel == nullptr) return gfx_result::invalid_argument;
    matrix inv;
    if (!matrix::invert(transform, &inv)) return gfx_result::invalid_state;
    helpers::paint_mapper mp;
    mp.set(inv);
    helpers::gradient_walker<Derived> w(static_cast<const Derived&>(*this), mp);
    uint32_t c;
    w.run(location.x, location.y, 1, &c);
    const helpers::paint_rgba px = helpers::paint_rgba::from_logical(typename helpers::paint_rgba::int_type(c));
    if constexpr (P::is_indexed) {
        return convert_palette_from(*this, px, out_pixel);
    } else {
        *out_pixel = convert<P>(px);
        return gfx_result::success;
    }
}

/// @brief One color as a paint, with its own palette when indexed (a bare pixel
/// passed as a color is taken to be in the destination's palette).
template <typename PixelType, typename PaletteType = palette_none<PixelType>>
struct solid_paint final {
    /// @brief Marks paint types.
    static constexpr bool is_paint = true;
    /// @brief The color's pixel type.
    using pixel_type = PixelType;
    /// @brief The color's palette type.
    using palette_type = PaletteType;
    /// @brief The color.
    PixelType color;
    /// @brief Its palette when indexed, else null.
    const PaletteType* color_palette;
    /// @brief The paint's opacity, 0 to 255.
    uint8_t opacity;
    /// @brief Constructs a solid paint.
    /// @param color_ the color
    /// @param palette_ the color's palette when it is indexed, else null
    /// @param opacity_ the paint's opacity, 0 to 255
    constexpr solid_paint(PixelType color_, const PaletteType* palette_ = nullptr, uint8_t opacity_ = 255)
        : color(color_), color_palette(palette_), opacity(opacity_) {}
    /// @brief The palette.
    /// @return the palette
    const PaletteType* palette() const { return color_palette; }
};

namespace helpers {
// ---------------------------------------------------------------------------
// per-draw paint contexts: fill(x, y, n, colors, alphas) renders n
// destination pixels from (x, y) as opaque colors in W plus alphas (0..255)

// rgba values to W colors and alphas, caching the last conversion, times an
// opacity
template <typename W>
GFX_FORCE_INLINE void paint_emit(const uint32_t* c, int n, W* px, uint8_t* al, uint8_t opacity, uint32_t& last_c, W& last_w) {
    for (int i = 0; i < n; ++i) {
        const uint32_t v = c[i];
        const uint32_t a = v & 0xFFu;
        al[i] = uint8_t(opacity == 255 ? a : div255(a * opacity));
        if (a == 0) continue;
        if ((v | 0xFFu) != last_c) {
            last_c = v | 0xFFu;
            last_w = paint_from_rgba<W>(v);
        }
        px[i] = last_w;
    }
}

// A gradient for one draw. With a draw cache, the stops are baked into a
// table of 256 colors in the destination's type (plus an alpha per entry when
// a stop is translucent) held at the cache's front for the draw: one lookup
// per pixel. Entries next to a hard stop (two stops at one position) are
// marked and those pixels computed exactly, so hard stops stay sharp. Without
// a cache, every pixel is computed from the stops: no table, no stack, no heap.
template <typename W, typename Gradient>
class gradient_context final {
    static constexpr int table_size = 256;
    bool m_valid;  // first: set while m_walk is built
    gradient_walker<Gradient> m_walk;
    uint8_t m_opacity;
    uint32_t m_last_c;
    W m_last_w;
    // the table is held at the cache's front; it moves if the cache grows
    // during the draw, so it's found through the cache on every chunk
    draw_cache* m_cache;  // holding the table, or null
    size_t m_at;          // where, in what the cache holds
    bool m_tab_alpha;     // the table has alphas after its colors
    bool m_opaque;
    using walker_type = gradient_walker<Gradient>;
    void* table() const { return static_cast<uint8_t*>(m_cache->front()) + m_at; }

    void build(const Gradient& g, draw_cache* cache, bool rows) {
        using stop = typename Gradient::stop_type;
        if (!m_valid || g.stops_count == 0) return;
        bool translucent = false;
        for (size_t i = 0; i < g.stops_count; ++i) {
            if ((paint_to_rgba(g, helpers::memory_at<stop>(g.stops, index_t(i)).color) & 0xFFu) != 0xFFu) translucent = true;
        }
#ifndef GFX_NO_DIRECT_ROWS
        m_opaque = !translucent && m_opacity == 255 && g.spread != spread_method::none && m_walk.everywhere();
#endif
        // (a renderer that knows rows works out a color a row, or one row: fewer than the table has)
        if (rows && (m_walk.level() || (m_opaque && m_walk.upright()))) return;
        if (cache == nullptr || !cache->hold_more(size_t(table_size) * sizeof(W) + (translucent ? size_t(table_size) : 0u), &m_at)) return;
        m_cache = cache;
        m_tab_alpha = translucent;
        W* const tab = static_cast<W*>(table());
        uint8_t* const tab_a = translucent ? reinterpret_cast<uint8_t*>(tab + table_size) : nullptr;
        for (uint32_t i = 0; i < uint32_t(table_size); ++i) {
            const uint32_t c = m_walk.color(walker_type::t_of(i));
            tab[i] = paint_from_rgba<W>(c);
            if (tab_a != nullptr) tab_a[i] = uint8_t(div255((c & 0xFFu) * m_opacity));
        }
    }

   public:
    template <typename Xf>
    gradient_context(const Gradient& g, const matrix& outer, uint8_t opacity, const Xf& m, draw_cache* cache, bool rows = false)
        : m_valid(false),
          m_walk(g, mapper_for(g, outer, m, &m_valid)),
          m_opacity(uint8_t(div255(uint32_t(g.opacity) * opacity))),
          m_last_c(0xFFu),
          m_last_w(paint_from_rgba<W>(0)),
          m_cache(nullptr),
          m_at(0),
          m_tab_alpha(false),
          m_opaque(false) {
        if (m_opacity == 0) m_valid = false;
        build(g, cache, rows);
    }
    /// @brief Not copyable.
    gradient_context(const gradient_context&) = delete;
    /// @brief Not copyable.
    /// @return *this
    gradient_context& operator=(const gradient_context&) = delete;
    ~gradient_context() {
        if (m_cache != nullptr) m_cache->release_to(m_at);
    }
    template <typename Xf>
    static paint_mapper mapper_for(const Gradient& g, const matrix& outer, const Xf& m, bool* valid) {
        paint_mapper mp{};
        matrix inv;
        *valid = paint_inverse(g.transform * outer, m, &inv);
        if (*valid) mp.set(inv);
        return mp;
    }
    bool valid() const { return m_valid; }
    bool level() const { return m_walk.level(); }
    bool alike() const { return m_opaque && m_walk.upright(); }
    bool opaque() const { return m_opaque; }
    void fill(int x, int y, int n, W* px, uint8_t* al) {
        int32_t ts[GFX_PAINT_CHUNK];
        m_walk.run_t(x, y, n, ts);
        W* const tab = m_cache != nullptr ? static_cast<W*>(table()) : nullptr;
        const uint8_t* const tab_a = tab != nullptr && m_tab_alpha ? reinterpret_cast<const uint8_t*>(tab + table_size) : nullptr;
        if (tab == nullptr) {
            // no table: each pixel at its entry's position, as the table would
            // give it (so a cache changes the speed, never the pixels)
            // (the last color in locals: al's bytes could be the members', for all
            // the compiler knows)
            uint32_t last_c = m_last_c;
            W last_w = m_last_w;
            const uint8_t opacity = m_opacity;
            for (int i = 0; i < n; ++i) {
                const uint32_t c = m_walk.pixel_color(ts[i]);
                paint_emit(&c, 1, px + i, al + i, opacity, last_c, last_w);
            }
            m_last_c = last_c;
            m_last_w = last_w;
            return;
        }
#ifndef GFX_NO_DIRECT_ROWS
        if (m_opaque && !m_walk.any_hard()) {
            // (a spread that paints everywhere, so no position is -1)
            for (int i = 0; i < n; ++i) {
                const int32_t t = ts[i];
                px[i] = tab[walker_type::is_entry(t) ? walker_type::entry_of(t) : walker_type::index_of(t)];
            }
            memset(al, 255, size_t(n));
            return;
        }
#endif
        for (int i = 0; i < n; ++i) {
            const int32_t t = ts[i];
            uint32_t k;
            if (walker_type::is_entry(t)) {
                k = walker_type::entry_of(t);
            } else if (t < 0) {
                al[i] = 0;
                continue;
            } else {
                k = walker_type::index_of(t);
            }
            if (!walker_type::is_entry(t) && m_walk.hard(k)) {
                const uint32_t c = m_walk.color(t);
                paint_emit(&c, 1, px + i, al + i, m_opacity, m_last_c, m_last_w);
                continue;
            }
            px[i] = tab[k];
            const uint8_t a = tab_a != nullptr ? tab_a[k] : m_opacity;
            al[i] = a;
        }
    }
};

template <typename W, typename Source>
class texture_context final {
    using source_pixel_type = typename Source::pixel_type;
    const Source& m_src;
    paint_mapper m_map;
    int32_t m_w, m_h;
    spread_method m_spread;
    resample_mode m_sampler;
    uint8_t m_opacity;
    bool m_valid;
    bool m_shift;           // a whole-pixel move: read pixels directly
    int32_t m_dx, m_dy;     // the move, when m_shift
    uint32_t m_last_c;
    W m_last_w;
    source_pixel_type m_last_s;
    uint8_t m_last_a;
    bool m_have_s;

    // a source pixel to a color and alpha, the last cached
    GFX_FORCE_INLINE void direct(source_pixel_type s, W* out_pixels, uint8_t* a) {
        if (m_have_s && s == m_last_s) {
            *out_pixels = m_last_w;
            *a = m_last_a;
            return;
        }
        if constexpr (!source_pixel_type::is_indexed && !is_same_v<W, paint_rgba>) {
            uint8_t sa = 255;
            source_pixel_type o = s;
            if constexpr (source_pixel_type::has_alpha) {
                sa = s.opacity8();
                o = s.opacity8(255);
            }
            m_last_w = convert<W>(o);
            m_last_a = sa;
        } else {
            const uint32_t c = paint_to_rgba(m_src, s);
            m_last_w = paint_from_rgba<W>(c);
            m_last_a = uint8_t(c & 0xFFu);
        }
        m_last_s = s;
        m_have_s = true;
        *out_pixels = m_last_w;
        *a = m_last_a;
    }

    // bilinear from rows in memory, in W's own channels: the pixels paint_filter_bilinear()
    // gives. Enlarging, a column of the source is under several pixels, so each is mixed
    // down once; turned, each pixel has two of its own.
    bool bilinear_rows(int32_t u, int32_t v, int n, W* px) {
#ifndef GFX_NO_DIRECT_ROWS
        if constexpr (source_pixel_type::byte_aligned && has_cspan_v<Source>) {
            // (S::channels and not a constexpr local: MSVC can't size an array in a lambda by one)
            u -= 32768;
            v -= 32768;
            const uint8_t *top = nullptr, *bottom = nullptr;
            int32_t row = v >> 16;
            const auto find = [&]() -> bool {
                const gfx_cspan a = m_src.cspan(point16(0, uint16_t(paint_spread_index(row, m_h, m_spread))));
                const gfx_cspan b = m_src.cspan(point16(0, uint16_t(paint_spread_index(row + 1, m_h, m_spread))));
                top = a.cdata;
                bottom = b.cdata;
                return top != nullptr && bottom != nullptr && a.length >= uint32_t(m_w) && b.length >= uint32_t(m_w);
            };
            if (!find()) return false;
            const bool still = m_map.b == 0;
            uint32_t fy = (uint32_t(v) >> 8) & 0xFFu;
            // column i of the source at fy, times 256
            const auto column = [&](int32_t i, uint32_t* out_values) {
                const size_t at = size_t(paint_spread_index(i, m_w, m_spread)) * source_pixel_type::packed_size;
                int32_t a[source_pixel_type::channels], b[source_pixel_type::channels];
                paint_unpack<source_pixel_type>(uint32_t(pixel_store<source_pixel_type>::load(top + at).logical_value()), a);
                paint_unpack<source_pixel_type>(uint32_t(pixel_store<source_pixel_type>::load(bottom + at).logical_value()), b);
                for (size_t k = 0; k < source_pixel_type::channels; ++k) out_values[k] = uint32_t(a[k]) * (256u - fy) + uint32_t(b[k]) * fy;
            };
            uint32_t l[source_pixel_type::channels], r[source_pixel_type::channels];
            int32_t have = u >> 16;
            column(have, l);
            column(have + 1, r);
            for (int i = 0;;) {
                const uint32_t fx = (uint32_t(u) >> 8) & 0xFFu;
                int32_t ch[source_pixel_type::channels];
                for (size_t k = 0; k < source_pixel_type::channels; ++k) ch[k] = int32_t((l[k] * (256u - fx) + r[k] * fx + 32768u) >> 16);
                px[i] = W::from_logical(typename W::int_type(paint_pack<source_pixel_type>(ch)));
                if (++i == n) break;
                u += m_map.a;
                const int32_t x = u >> 16;
                if (still) {
                    if (x == have) continue;
                    if (x == have + 1) {
                        for (size_t k = 0; k < source_pixel_type::channels; ++k) l[k] = r[k];
                    } else {
                        column(x, l);
                    }
                } else {
                    v += m_map.b;
                    fy = (uint32_t(v) >> 8) & 0xFFu;
                    if ((v >> 16) != row) {
                        row = v >> 16;
                        if (!find()) return false;
                    }
                    column(x, l);
                }
                column(x + 1, r);
                have = x;
            }
            return true;
        } else
#endif
        {
            (void)u, (void)v, (void)n, (void)px;
            return false;
        }
    }

   public:
    template <typename Xf>
    texture_context(const texture<Source>& t, const Xf& m, draw_cache* = nullptr)
        : m_src(t.source),
          m_map(),
          m_w(t.source.dimensions().width),
          m_h(t.source.dimensions().height),
          m_spread(t.spread),
          m_sampler(t.interpolation),
          m_opacity(t.opacity),
          m_valid(false),
          m_shift(false),
          m_dx(0),
          m_dy(0),
          m_last_c(0),
          m_last_w(),
          m_last_s(),
          m_last_a(0),
          m_have_s(false) {
        matrix inv;
        m_valid = m_w > 0 && m_h > 0 && m_opacity != 0 && paint_inverse(t.placement, m, &inv);
        if (!m_valid) return;
        m_map.set(inv);
        // a whole-pixel move samples the same with every interpolation
        m_shift = m_map.is_translation() && (m_map.e & 0xFFFF) == 0 && (m_map.f & 0xFFFF) == 0;
        m_dx = m_map.e >> 16;
        m_dy = m_map.f >> 16;
        if (m_sampler == resample_mode::automatic) {
            m_sampler = m_shift ? resample_mode::nearest : (m_map.max_step() > 65536u ? resample_mode::bilinear : resample_mode::bicubic);
        } else if (m_sampler == resample_mode::bicubic && m_map.max_step() > 65536u) {
            m_sampler = resample_mode::bilinear;  // shrinking: bicubic rings, no sharper
        }
        m_last_c = 0xFFu;
        m_last_w = paint_from_rgba<W>(0);
    }
    bool valid() const { return m_valid; }
    bool level() const { return false; }
    bool alike() const { return false; }
    bool opaque() const {
#ifndef GFX_NO_DIRECT_ROWS
        return m_valid && !source_pixel_type::has_alpha && !source_pixel_type::is_indexed && m_opacity == 255 && m_spread != spread_method::none;
#else
        return false;
#endif
    }
    void fill(int x, int y, int n, W* px, uint8_t* al) {
        if (m_shift) {
            const int32_t sy = paint_spread_index(y + m_dy, m_h, m_spread);
            if (sy < 0) {
                for (int i = 0; i < n; ++i) al[i] = 0;
                return;
            }
            for (int i = 0; i < n; ++i) {
                const int32_t ix = paint_spread_index(x + i + m_dx, m_w, m_spread);
                if (ix < 0) {
                    al[i] = 0;
                    continue;
                }
                direct(paint_read(m_src, ix, sy), px + i, al + i);
            }
            if (m_opacity != 255) {
                for (int k = 0; k < n; ++k) al[k] = uint8_t(div255(uint32_t(al[k]) * m_opacity));
            }
            return;
        }
        int32_t u, v;
        m_map.at(x, y, &u, &v);
        if (m_sampler == resample_mode::nearest) {
            // the source pixel itself, converted straight to W (cached)
            for (int i = 0; i < n; ++i, u += m_map.a, v += m_map.b) {
                const int32_t ix = paint_spread_index(u >> 16, m_w, m_spread), iy = paint_spread_index(v >> 16, m_h, m_spread);
                if (ix < 0 || iy < 0) {
                    al[i] = 0;
                    continue;
                }
                direct(paint_read(m_src, ix, iy), px + i, al + i);
            }
            if (m_opacity != 255) {
                for (int k = 0; k < n; ++k) al[k] = uint8_t(div255(uint32_t(al[k]) * m_opacity));
            }
            return;
        }
        if constexpr (paint_same_opaque_layout<source_pixel_type, W>()) {
            // filtered in W's own channels: every tap exists unless the
            // spread is none
            if (m_spread != spread_method::none) {
                if (m_sampler == resample_mode::bicubic) {
                    for (int i = 0; i < n; ++i, u += m_map.a, v += m_map.b) px[i] = W::from_logical(typename W::int_type(paint_filter_bicubic(m_src, u, v, m_w, m_h, m_spread)));
                } else if (!bilinear_rows(u, v, n, px)) {
                    for (int i = 0; i < n; ++i, u += m_map.a, v += m_map.b) px[i] = W::from_logical(typename W::int_type(paint_filter_bilinear(m_src, u, v, m_w, m_h, m_spread)));
                }
                for (int k = 0; k < n; ++k) al[k] = m_opacity;
                return;
            }
        }
        // (a color at a time, not a chunk of them: the stack is short here)
        const bool cubic = m_sampler == resample_mode::bicubic;
        uint32_t last_c = m_last_c;
        W last_w = m_last_w;
        const uint8_t opacity = m_opacity;
        for (int i = 0; i < n; ++i, u += m_map.a, v += m_map.b) {
            const uint32_t c = cubic ? paint_sample_bicubic(m_src, u, v, m_w, m_h, m_spread) : paint_sample_bilinear(m_src, u, v, m_w, m_h, m_spread);
            paint_emit(&c, 1, px + i, al + i, opacity, last_c, last_w);
        }
        m_last_c = last_c;
        m_last_w = last_w;
    }
};

template <typename W, typename P, typename Pal>
class solid_paint_context final {
    W m_c;
    uint8_t m_a;

   public:
    template <typename Xf>
    solid_paint_context(const solid_paint<P, Pal>& p, const Xf&, draw_cache* = nullptr) : m_c(), m_a(0) {
        const uint32_t c = paint_to_rgba(p, p.color);
        m_c = paint_from_rgba<W>(c);
        m_a = uint8_t(div255((c & 0xFFu) * p.opacity));
    }
    bool valid() const { return m_a != 0; }
    bool level() const { return true; }
    bool alike() const { return false; }
    bool opaque() const { return m_a == 255; }
    void fill(int, int, int n, W* px, uint8_t* al) {
        for (int i = 0; i < n; ++i) {
            px[i] = m_c;
            al[i] = m_a;
        }
    }
};

// the context for a paint argument
template <typename W, typename Paint, typename = void>
struct paint_context_select;
template <typename W, typename G>
struct paint_context_select<W, G, enable_if_t<is_gradient_v<G>>> {
    using type = gradient_context<W, G>;
    template <typename Xf>
    static type make(const G& g, const Xf& m, draw_cache* cache, bool rows = false) {
        return type(g, matrix::create_translate(fixed16_16(0), fixed16_16(0)), 255, m, cache, rows);
    }
};
template <typename W, typename Source>
struct paint_context_select<W, texture<Source>, enable_if_t<!is_gradient_v<Source>>> {
    using type = texture_context<W, Source>;
    template <typename Xf>
    static type make(const texture<Source>& t, const Xf& m, draw_cache* cache, bool rows = false) {
        (void)rows;
        return type(t, m, cache);
    }
};
// a texture over a gradient: the gradient placed by the texture, so it keeps
// its fast path under any matrix (a texture's spread and interpolation don't apply
// to a gradient, which has its own spread and needs no resampling)
template <typename W, typename G>
struct paint_context_select<W, texture<G>, enable_if_t<is_gradient_v<G>>> {
    using type = gradient_context<W, G>;
    template <typename Xf>
    static type make(const texture<G>& t, const Xf& m, draw_cache* cache, bool rows = false) {
        return type(t.source, t.placement, t.opacity, m, cache, rows);
    }
};
template <typename W, typename P, typename Pal>
struct paint_context_select<W, solid_paint<P, Pal>, void> {
    using type = solid_paint_context<W, P, Pal>;
    template <typename Xf>
    static type make(const solid_paint<P, Pal>& p, const Xf& m, draw_cache* cache, bool rows = false) {
        (void)rows;
        return type(p, m, cache);
    }
};
// a draw source passed directly: a texture at its own origin
template <typename W, typename Source>
struct paint_context_select<W, Source, enable_if_t<!is_paint_v<Source> && is_draw_source_v<Source>>> {
    using type = texture_context<W, Source>;
    template <typename Xf>
    static type make(const Source& s, const Xf& m, draw_cache* cache, bool rows = false) {
        (void)rows;
        return type(texture<Source>(s), m, cache);
    }
};

// true for a context with level() (a row is one color), alike() (every row is the
// same, and opaque) and opaque() (every pixel is painted, at an alpha of 255)
template <typename T, typename = void>
struct paint_knows_rows {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool paint_knows_rows_v = paint_knows_rows<T>::value;
template <typename T>
struct paint_knows_rows<T, void_t<decltype(declval_helper<const T&>().alike())>> {
    static constexpr bool value = true;
};

// Draws coverage runs in a paint. Each run is rendered GFX_PAINT_CHUNK pixels
// at a time into stack buffers, then composited: blended by coverage times
// the paint's alpha where the destination can be read (indexed destinations
// in rgba, mapped back to the palette), else written where that is at least
// half.
template <typename Destination, typename Paint>
class paint_span_renderer final {
    using destination_pixel_type = typename Destination::pixel_type;
    using work_pixel_type = paint_work_t<Destination>;
    using select_type = paint_context_select<work_pixel_type, Paint>;
    using context_type = typename select_type::type;
    static constexpr bool readable = is_draw_source_v<Destination>;
    static constexpr bool mem = destination_pixel_type::byte_aligned && has_span_v<Destination>;
    Destination& m_dst;
    context_type m_ctx;
    srect16 m_clip;
    bool m_visible;
    // what the context said of its rows, and the last solid run it filled
    bool m_level, m_alike, m_opaque;
    int m_last_x, m_last_y, m_last_n;
    // where rows are level, the last one's color: a row is drawn in up to three pieces
    int m_row;
    work_pixel_type m_row_color;
    uint8_t m_row_alpha;

    void find_row(int x, int y) {
        if (y == m_row) return;
        m_ctx.fill(x, y, 1, &m_row_color, &m_row_alpha);
        m_row = y;
    }

    // A solid run without working out each pixel, where the paint allows it: one
    // color along the row, or the row above over again. False when it doesn't
    bool easy_run(int x, int y, int len, uint8_t uni) {
        if constexpr (readable && mem_blender_t<Destination>::available) {
            using blender = mem_blender_t<Destination>;
            constexpr size_t ps = destination_pixel_type::packed_size;
            if (!m_level && !(m_alike && uni == 255 && len > 4)) return false;
            const gfx_span s = m_dst.span(point16(uint16_t(x), uint16_t(y)));
            if (s.data == nullptr || s.length < uint32_t(len) || !blender::ok(s.data)) return false;
            if (m_level) {
                find_row(x, y);
                const uint32_t a = uni == 255 ? m_row_alpha : div255(uint32_t(m_row_alpha) * uni);
                if (a >= 255) {
                    fill_packed(s.data, size_t(len), m_row_color);
                } else if (a != 0) {
                    blender b(m_row_color);
                    b.put_run(s.data, len, a);
                }
                return true;
            }
            // what the last run has of this one is copied, and only the rest worked out
            const int lx = m_last_x, le = m_last_x + m_last_n, e = x + len;
            const int from = x > lx ? x : lx, to = e < le ? e : le;
            const gfx_span up = to - from > 4 && m_last_y != y ? m_dst.span(point16(uint16_t(from), uint16_t(m_last_y))) : gfx_span{nullptr, 0};
            if (m_last_y < 0 || to - from < len || len > m_last_n) {
                m_last_x = x;
                m_last_y = y;
                m_last_n = len;
            }
            if (up.data == nullptr || up.length < uint32_t(to - from)) return false;
            memcpy(s.data + size_t(from - x) * ps, up.data, size_t(to - from) * ps);
            if (from > x) (void)run_each(x, y, from - x, nullptr, 255);
            if (to < e) (void)run_each(to, y, e - to, nullptr, 255);
            return true;
        } else {
            (void)x, (void)y, (void)len, (void)uni;
            return false;
        }
    }
    gfx_result run(int x, int y, int len, const uint8_t* cov, uint8_t uni) {
        if constexpr (mem_blender_t<Destination>::available) {
            if (cov == nullptr && (m_level || m_alike) && easy_run(x, y, len, uni)) return gfx_result::success;
            if constexpr (readable) {
                if (cov != nullptr && m_level) {
                    find_row(x, y);
                    return m_row_alpha == 0 ? gfx_result::success : blend_row(m_dst, x, y, len, m_row_color, cov, m_row_alpha);
                }
            }
        }
        return run_each(x, y, len, cov, uni);
    }
    gfx_result run_each(int x, int y, int len, const uint8_t* cov, uint8_t uni) {
        work_pixel_type px[GFX_PAINT_CHUNK];
        uint8_t al[GFX_PAINT_CHUNK];
        while (len > 0) {
            const int n = len < GFX_PAINT_CHUNK ? len : GFX_PAINT_CHUNK;
            m_ctx.fill(x, y, n, px, al);
            const gfx_result r = composite(x, y, n, px, al, cov, uni);
            if (r != gfx_result::success) return r;
            x += n;
            len -= n;
            if (cov != nullptr) cov += n;
        }
        return gfx_result::success;
    }
    gfx_result composite(int x, int y, int n, const work_pixel_type* px, const uint8_t* al, const uint8_t* cov, uint8_t uni) {
        if constexpr (readable && mem_blender_t<Destination>::available) {
            if (m_opaque && cov == nullptr && uni == 255) {
                using blender = mem_blender_t<Destination>;
                const gfx_span s = m_dst.span(point16(uint16_t(x), uint16_t(y)));
                if (s.data != nullptr && s.length >= uint32_t(n) && blender::ok(s.data)) {
                    uint8_t* p = s.data;
                    for (int i = 0; i < n; ++i, p += destination_pixel_type::packed_size) blender::store(p, px[i].value);
                    return gfx_result::success;
                }
            }
        }
        row_writer<Destination, mem> wr{m_dst, nullptr};
        if (!wr.begin(x, y)) return gfx_result::invalid_state;
        for (int i = 0; i < n; ++i) {
            uint32_t a = al[i];
            if (cov != nullptr) {
                a = div255(a * cov[i]);
            } else if (uni != 255) {
                a = div255(a * uni);
            }
            if (a == 0) continue;
            gfx_result r = gfx_result::success;
            if constexpr (!readable) {
                if (a < 128) continue;
                if constexpr (destination_pixel_type::is_indexed) {
                    destination_pixel_type o;
                    r = convert_palette_from(m_dst, px[i], &o);
                    if (r == gfx_result::success) r = wr.put(x + i, y, i, o);
                } else {
                    r = wr.put(x + i, y, i, px[i]);
                }
            } else if constexpr (destination_pixel_type::is_indexed) {
                paint_rgba fg = px[i];
                if (a < 255) {
                    paint_rgba bg;
                    r = convert_palette_to(m_dst, wr.get(x + i, y, i), &bg);
                    if (r != gfx_result::success) return r;
                    fg = fg.blend8(bg, uint8_t(a));
                }
                destination_pixel_type o;
                r = convert_palette_from(m_dst, fg, &o);
                if (r == gfx_result::success) r = wr.put(x + i, y, i, o);
            } else {
                using tag = typename blend_tag<Destination>::type;
                r = wr.put(x + i, y, i, a >= 255 ? px[i] : blend_px(tag{}, px[i], wr.get(x + i, y, i), a));
            }
            if (r != gfx_result::success) return r;
        }
        return gfx_result::success;
    }

   public:
    template <typename Transform>
    paint_span_renderer(Destination& dst, const Paint& paint, const srect16* clip, const Transform& xform, draw_cache* cache)
        : m_dst(dst), m_ctx(select_type::make(paint, xform, cache, readable && mem_blender_t<Destination>::available)), m_clip(), m_visible(false), m_level(false), m_alike(false), m_opaque(false), m_last_x(0), m_last_y(-2), m_last_n(0), m_row(-1), m_row_color(), m_row_alpha(0) {
        m_visible = m_ctx.valid() && draw_clip(dst, clip, &m_clip);
        if constexpr (paint_knows_rows_v<context_type> && mem_blender_t<Destination>::available) {
            m_level = m_visible && m_ctx.level();
            m_alike = m_visible && m_ctx.alike();
            m_opaque = m_visible && m_ctx.opaque();
        }
    }
    static constexpr bool any_order = true;
    bool visible() const { return m_visible; }
    const srect16& clip() const { return m_clip; }
    // len pixels from x, each at its own coverage
    gfx_result cover(int x, int y, int len, const uint8_t* cov) { return run(x, y, len, cov, 255); }
    // len pixels from x, all at coverage a (1..255)
    gfx_result solid(int x, int y, int len, uint8_t a) { return run(x, y, len, nullptr, a); }
    // a row and its mirror image, where it's one color
    static constexpr bool draws_mirrored = readable && mem_blender_t<Destination>::available;
    bool mirrored(int x, int y, int w, const uint8_t* cov, int n, uint8_t a) {
        if constexpr (draws_mirrored) {
            if (!m_level) return false;
            find_row(x, y);
            return m_row_alpha == 0 || blend_mirrored(m_dst, x, y, w, cov, n, a, m_row_color, m_row_alpha);
        } else {
            (void)x, (void)y, (void)w, (void)cov, (void)n, (void)a;
            return false;
        }
    }
    bool cropped(const raster_mirrored_row& d) {
        if constexpr (draws_mirrored) {
            if (!m_level) return false;
            for (int k = 0; k < d.count; ++k) {
                find_row(d.x, d.ys[k]);
                if (m_row_alpha == 0) continue;
                mem_blender_t<Destination> b(m_row_color);
                if (!blend_cropped(m_dst, d, d.ys[k], b, m_row_color, m_row_alpha)) return false;
            }
            return true;
        } else {
            (void)d;
            return false;
        }
    }
};

// paints (and draw sources passed as paints) take the paint renderer
template <typename Destination, typename Paint>
struct span_renderer_select<Destination, Paint, enable_if_t<!is_pixel_v<Paint> && (is_paint_v<Paint> || is_draw_source_v<Paint>)>> {
    using type = paint_span_renderer<Destination, Paint>;
};
}  // namespace helpers

namespace helpers {
template <typename W, typename P, typename Pal>
class any_paint_context;
}
/// @brief A draw source of one pixel type whose own type has been forgotten.
///
/// A draw source is anything pixels can be read from: a bitmap, a surface, a display that
/// reads back (see gfx_target.hpp). Here one is what a texture takes its colors from,
/// as gradients take theirs from stops. Each kind of source is a type of its own, so a
/// texture<bitmap<...>> and a texture<surface<...>> are different types, and one
/// variable can't hold either. This is the common type: it keeps a pointer to the source
/// and to the functions that read it, so that the choice can be made at run time.
///
///     erased_source<rgb_pixel<16>> icon(night ? erased_source<rgb_pixel<16>>(moon_surface)
///                                             : erased_source<rgb_pixel<16>>(sun_bitmap));
///
/// any_paint holds its texture this way, and that's its main use: you only name it
/// yourself to hold a source outside of one. It costs a call for each row, or
/// for each pixel of a source with no cspan(). The source isn't copied, so it must outlive this.
/// @tparam PixelType the source's pixel type (the one thing about it that isn't forgotten)
/// @tparam PaletteType the source's palette type
template <typename PixelType, typename PaletteType = palette_none<PixelType>>
class erased_source final {
   public:
    /// @brief The pixel type.
    using pixel_type = PixelType;
    /// @brief The palette type.
    using palette_type = PaletteType;
    /// @brief An empty source (reads nothing).
    erased_source() : m_obj(nullptr), m_point(nullptr), m_cspan(nullptr), m_dim(0, 0), m_pal(nullptr) {}
    /// @brief Erases a draw source of this pixel and palette type.
    /// @param src the source (it must outlive this)
    template <typename Source>
    explicit erased_source(const Source& src) : m_obj(&src), m_point(&point_of<Source>), m_cspan(&cspan_of<Source>), m_dim(src.dimensions()), m_pal(palette_of(src)) {
        static_assert(is_draw_source_v<Source>, "source must be a draw source (see gfx_target.hpp)");
        static_assert(helpers::is_same_v<typename Source::pixel_type, PixelType> && helpers::is_same_v<typename Source::palette_type, PaletteType>,
                      "the source's pixel and palette types must be the erased source's");
    }
    /// @brief The size.
    /// @return the size
    size16 dimensions() const { return m_dim; }
    /// @brief The bounds.
    /// @return the bounds
    rect16 bounds() const { return m_dim.bounds(); }
    /// @brief The palette.
    /// @return the palette
    const palette_type* palette() const { return m_pal; }
    /// @brief A pixel.
    /// @param location the location
    /// @param out_pixel receives the pixel
    /// @return gfx_result::success, or an error
    gfx_result point(point16 location, pixel_type* out_pixel) const {
        if (m_obj == nullptr) return gfx_result::invalid_state;
        return m_point(m_obj, location, out_pixel);
    }
    /// @brief Row memory, when the source has it (else empty).
    /// @param location the location
    /// @return the pixels from location to the end of its row, or an empty span
    gfx_cspan cspan(point16 location) const {
        if (m_obj == nullptr) return gfx_cspan{nullptr, 0};
        return m_cspan(m_obj, location);
    }

   private:
    template <typename Source>
    static gfx_result point_of(const void* o, point16 location, pixel_type* out_pixel) {
        return static_cast<const Source*>(o)->point(location, out_pixel);
    }
    template <typename Source>
    static gfx_cspan cspan_of(const void* o, point16 location) {
        if constexpr (has_cspan_v<Source>) {
            return static_cast<const Source*>(o)->cspan(location);
        } else {
            (void)o;
            (void)location;
            return gfx_cspan{nullptr, 0};
        }
    }
    const void* m_obj;
    gfx_result (*m_point)(const void*, point16, pixel_type*);
    gfx_cspan (*m_cspan)(const void*, point16);
    size16 m_dim;
    const palette_type* m_pal;
};

/// @brief A paint chosen at runtime, with no heap: one color, a linear, radial or
/// conic gradient, or a texture over any draw source, all of pixel type
/// PixelType and palette PaletteType. For an SVG renderer reading fill="red"
/// or fill="url(#g)". Draws switch on its kind once per span, not per pixel.
/// Gradient stops and texture sources are held by reference, as in the
/// paints themselves; the any_paint must outlive the draws it's passed to.
template <typename PixelType, typename PaletteType = palette_none<PixelType>>
class any_paint final {
   public:
    /// @brief Marks paint types.
    static constexpr bool is_paint = true;
    /// @brief The pixel type.
    using pixel_type = PixelType;
    /// @brief The palette type.
    using palette_type = PaletteType;
    /// @brief What the paint holds.
    enum struct kind {
        /// @brief Nothing: it draws nothing.
        none = 0,
        /// @brief One color.
        solid,
        /// @brief A linear gradient.
        linear,
        /// @brief A radial gradient.
        radial,
        /// @brief A conic gradient.
        conic,
        /// @brief A draw source: a texture.
        texture
    };

    /// @brief No paint: draws nothing.
    any_paint() : m_kind(kind::none), m_none() {}
    /// @brief One color (with its palette when indexed).
    /// @param color the color
    /// @param palette the palette (null: none)
    /// @param opacity the opacity, 0 to 255
    any_paint(PixelType color, const PaletteType* palette = nullptr, uint8_t opacity = 255) : m_kind(kind::solid), m_solid(color, palette, opacity) {}
    /// @brief A linear gradient.
    /// @param g the green channel
    any_paint(const linear_gradient<PixelType, PaletteType>& g) : m_kind(kind::linear), m_linear(g) {}
    /// @brief A radial gradient.
    /// @param g the green channel
    any_paint(const radial_gradient<PixelType, PaletteType>& g) : m_kind(kind::radial), m_radial(g) {}
    /// @brief A conic gradient.
    /// @param g the green channel
    any_paint(const conic_gradient<PixelType, PaletteType>& g) : m_kind(kind::conic), m_conic(g) {}
    /// @brief A texture over any source of this pixel and palette type.
    /// @param t the value
    /// @return a texture over any source of this pixel and palette type
    template <typename Source>
    any_paint(const texture<Source>& t) : m_kind(kind::texture), m_tex(t) {}
    /// @brief A draw source at its own origin.
    /// @param src the source
    template <typename Source, typename = helpers::enable_if_t<is_draw_source_v<Source> && !helpers::is_paint_v<Source>>>
    any_paint(const Source& src) : m_kind(kind::texture), m_tex(texture<Source>(src)) {}

    /// @brief What it holds.
    /// @return the kind of paint held
    kind which() const { return m_kind; }

   private:
    struct tex_data {
        erased_source<PixelType, PaletteType> source;
        matrix placement;
        spread_method spread;
        resample_mode interpolation;
        uint8_t opacity;
        template <typename Source>
        explicit tex_data(const texture<Source>& t) : source(t.source), placement(t.placement), spread(t.spread), interpolation(t.interpolation), opacity(t.opacity) {}
    };
    kind m_kind;
    /// @cond
    // (Doxygen takes what's in a private union for public)
    union {
        char m_none;
        solid_paint<PixelType, PaletteType> m_solid;
        linear_gradient<PixelType, PaletteType> m_linear;
        radial_gradient<PixelType, PaletteType> m_radial;
        conic_gradient<PixelType, PaletteType> m_conic;
        tex_data m_tex;
    };
    /// @endcond
    template <typename W, typename P, typename Pal>
    friend class helpers::any_paint_context;
};

namespace helpers {
// the context for an any_paint: the one for its kind, built in place
template <typename W, typename P, typename Pal>
class any_paint_context final {
    using any_paint_type = any_paint<P, Pal>;
    using kind_type = typename any_paint_type::kind;
    using texture_source_type = erased_source<P, Pal>;
    struct solid_tag {};
    struct linear_tag {};
    struct radial_tag {};
    struct conic_tag {};
    struct tex_tag {};
    // the context for each kind, built in place by its tag's constructor (a
    // prvalue returned from make() initializes m_c directly: no copy, and no
    // placement new, which needs <new>)
    union ctx {
        char none;
        solid_paint_context<W, P, Pal> solid;
        gradient_context<W, linear_gradient<P, Pal>> linear;
        gradient_context<W, radial_gradient<P, Pal>> radial;
        gradient_context<W, conic_gradient<P, Pal>> conic;
        texture_context<W, texture_source_type> tex;
        ctx() : none() {}
        template <typename Xf>
        ctx(solid_tag, const any_paint_type& p, const Xf& m, draw_cache* c) : solid(p.m_solid, m, c) {}
        template <typename Xf>
        ctx(linear_tag, const any_paint_type& p, const Xf& m, draw_cache* c, bool rows) : linear(p.m_linear, unplaced(), 255, m, c, rows) {}
        template <typename Xf>
        ctx(radial_tag, const any_paint_type& p, const Xf& m, draw_cache* c) : radial(p.m_radial, unplaced(), 255, m, c) {}
        template <typename Xf>
        ctx(conic_tag, const any_paint_type& p, const Xf& m, draw_cache* c) : conic(p.m_conic, unplaced(), 255, m, c) {}
        template <typename Xf>
        ctx(tex_tag, const any_paint_type& p, const Xf& m, draw_cache* c)
            : tex(texture<texture_source_type>(p.m_tex.source, p.m_tex.placement, p.m_tex.spread, p.m_tex.interpolation, p.m_tex.opacity), m, c) {}
        ~ctx() {}
    };
    static matrix unplaced() { return matrix::create_translate(fixed16_16(0), fixed16_16(0)); }
    template <typename Xf>
    static ctx make(const any_paint_type& p, const Xf& m, draw_cache* c, bool rows) {
        switch (p.m_kind) {
            case kind_type::solid: return ctx(solid_tag(), p, m, c);
            case kind_type::linear: return ctx(linear_tag(), p, m, c, rows);
            case kind_type::radial: return ctx(radial_tag(), p, m, c);
            case kind_type::conic: return ctx(conic_tag(), p, m, c);
            case kind_type::texture: return ctx(tex_tag(), p, m, c);
            default: return ctx();
        }
    }
    kind_type m_kind;
    ctx m_c;

   public:
    template <typename Xf>
    any_paint_context(const any_paint_type& p, const Xf& m, draw_cache* c, bool rows = false) : m_kind(p.m_kind), m_c(make(p, m, c, rows)) {}
    /// @brief Not copyable.
    any_paint_context(const any_paint_context&) = delete;
    /// @brief Not copyable.
    /// @return *this
    any_paint_context& operator=(const any_paint_context&) = delete;
    // the union doesn't know which context it holds: a gradient's gives back
    // its table
    ~any_paint_context() {
        switch (m_kind) {
            case kind_type::linear: m_c.linear.~gradient_context(); break;
            case kind_type::radial: m_c.radial.~gradient_context(); break;
            case kind_type::conic: m_c.conic.~gradient_context(); break;
            default: break;
        }
    }
    bool valid() const {
        switch (m_kind) {
            case kind_type::solid: return m_c.solid.valid();
            case kind_type::linear: return m_c.linear.valid();
            case kind_type::radial: return m_c.radial.valid();
            case kind_type::conic: return m_c.conic.valid();
            case kind_type::texture: return m_c.tex.valid();
            default: return false;
        }
    }
    bool level() const { return m_kind == kind_type::solid || (m_kind == kind_type::linear && m_c.linear.level()); }
    bool alike() const { return m_kind == kind_type::linear && m_c.linear.alike(); }
    bool opaque() const {
        switch (m_kind) {
            case kind_type::solid: return m_c.solid.opaque();
            case kind_type::linear: return m_c.linear.opaque();
            case kind_type::radial: return m_c.radial.opaque();
            default: return false;
        }
    }
    void fill(int x, int y, int n, W* px, uint8_t* al) {
        switch (m_kind) {
            case kind_type::solid: m_c.solid.fill(x, y, n, px, al); break;
            case kind_type::linear: m_c.linear.fill(x, y, n, px, al); break;
            case kind_type::radial: m_c.radial.fill(x, y, n, px, al); break;
            case kind_type::conic: m_c.conic.fill(x, y, n, px, al); break;
            case kind_type::texture: m_c.tex.fill(x, y, n, px, al); break;
            default:
                for (int i = 0; i < n; ++i) al[i] = 0;
                break;
        }
    }
};
template <typename W, typename P, typename Pal>
struct paint_context_select<W, any_paint<P, Pal>, void> {
    using type = any_paint_context<W, P, Pal>;
    template <typename Xf>
    static type make(const any_paint<P, Pal>& p, const Xf& m, draw_cache* cache, bool rows = false) {
        return type(p, m, cache, rows);
    }
};
}  // namespace helpers

namespace helpers {
// a source with its alpha ignored: copy_mode::replace under a clip shape
template <typename Source>
struct opaque_source;
template <typename T>
struct is_opaque_source {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool is_opaque_source_v = is_opaque_source<T>::value;
template <typename S>
struct is_opaque_source<opaque_source<S>> {
    static constexpr bool value = true;
};
template <typename Source>
struct opaque_source final {
    using pixel_type = typename Source::pixel_type;
    using palette_type = typename Source::palette_type;
    const Source& src;
    size16 dimensions() const { return src.dimensions(); }
    rect16 bounds() const { return src.bounds(); }
    const palette_type* palette() const { return palette_of(src); }
    gfx_result point(point16 location, pixel_type* out_pixel) const {
        const gfx_result r = src.point(location, out_pixel);
        if (r == gfx_result::success) out_pixel->opacity8_in_place(255);
        return r;
    }
};
// the texture of a copy: the source moved by whole pixels, then placed by xform
// (when the copy's rectangle is drawn untransformed at m's snapped bounds)
template <typename Source>
GFX_FORCE_INLINE texture<Source> copy_texture(const Source& src, scalar_point offset, const matrix& xform, resample_mode rs, uint8_t op) {
    return texture<Source>(src, matrix::create_translate(offset.x, offset.y) * xform, spread_method::pad, rs, op);
}
#ifndef GFX_NO_FLOATING_POINT
template <typename Source>
GFX_FORCE_INLINE texture<Source> copy_texture(const Source& src, scalar_point offset, const matrixr& xform, resample_mode rs, uint8_t op) {
    return texture<Source>(src, matrixr::create_translate(fixed16_16(offset.x).to_float(), fixed16_16(offset.y).to_float()) * xform, spread_method::pad, rs, op);
}
#endif
// where w x h source pixels land from location; false if off every target
inline bool copy_landing(const coord_point& location, int32_t w, int32_t h, coord_rect* out_bounds) {
    const int32_t x2 = location.x.raw + (w - 1) * raster_one, y2 = location.y.raw + (h - 1) * raster_one;
    if (x2 < -coord::raw_limit || y2 < -coord::raw_limit || location.x.raw >= coord::raw_limit || location.y.raw >= coord::raw_limit) return false;
    *out_bounds = coord_rect(location.x, location.y, fixed24_8::from_raw(x2), fixed24_8::from_raw(y2));  // saturates
    return true;
}
// where the part of a source that's there lands, when at is where all that was asked for does
inline coord_point copy_moved(const coord_point& at, const source_area& asked, const rect16& part) {
    const int32_t dx = int32_t(part.x1) - asked.x1, dy = int32_t(part.y1) - asked.y1;
    if (dx == 0 && dy == 0) return at;
    return coord_point(fixed24_8::from_raw(at.x.raw + dx * raster_one), fixed24_8::from_raw(at.y.raw + dy * raster_one));
}
// a scale-and-move transform takes the copy's rectangle (pixel corners) to
// one whose corners lie within 1/64 px of whole pixels: those snapped bounds
// (a stretch's destination rectangle), drawn untransformed so its edges are
// exact. False for rotations, skews and fractional placements.
template <typename Xform>
bool copy_snap_bounds(const Xform& x, const coord_rect& r, srect16* out_bounds) {
    if (x.b != 0 || x.c != 0) return false;
    int32_t px[2], py[2];
    x.map(r.x1.raw, r.y1.raw, &px[0], &py[0]);
    x.map(r.x2.raw + raster_one, r.y2.raw + raster_one, &px[1], &py[1]);
    int32_t v[4] = {px[0], py[0], px[1], py[1]};
    for (int i = 0; i < 4; ++i) {
        const int32_t w = (v[i] + raster_one / 2) & ~int32_t(raster_one - 1);
        if (v[i] - w > 4 || w - v[i] > 4) return false;
        if (w < -32768 * raster_one || w > 32768 * raster_one) return false;
        v[i] = w / raster_one;
    }
    const int32_t x1 = v[0] < v[2] ? v[0] : v[2], x2 = v[0] < v[2] ? v[2] : v[0];
    const int32_t y1 = v[1] < v[3] ? v[1] : v[3], y2 = v[1] < v[3] ? v[3] : v[1];
    if (x2 <= x1 || y2 <= y1) return false;
    *out_bounds = srect16(int16_t(x1), int16_t(y1), int16_t(x2 - 1), int16_t(y2 - 1));
    return true;
}
// What copy() does when it can't move whole pixels to whole pixels: copy() calls it by itself
// for a clip shape, a transform or a fractional location, and does the rest with row copies
// (gfx_draw_copy.hpp). It's never faster, so there's nothing to choose. The landing rectangle drawn with the source
// as a texture moved by whole pixels, then through xform (identity_matrix: read
// directly, no resampling) and clip (any clip: a rect or a clip shape). The
// spread is pad, so a resampled copy's edges stay opaque.
template <typename Destination, typename Source, typename Transform, typename Clip>
gfx_result copy_raster(Destination& destination, const coord_point& at, const Source& source, const source_area& source_rect, copy_mode mode, uint8_t opacity,
                       const Transform& xform, resample_mode interpolation, draw_cache* cache, const Clip& clip) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    static_assert(is_draw_source_v<Source>, "source must be a draw source (see gfx_target.hpp)");
    if (opacity == 0 && mode == copy_mode::blend) return gfx_result::success;
    rect16 sr;
    if (!source_rect.crop(source.bounds(), &sr)) return gfx_result::success;
    const coord_point location = copy_moved(at, source_rect, sr);
    coord_rect dr;
    if (!copy_landing(location, int32_t(sr.width()), int32_t(sr.height()), &dr)) return gfx_result::success;
    // source pixel (sx, sy) lands at (sx + dx, sy + dy), before xform
    const scalar_point offset(fixed16_16::from_raw(int32_t(uint32_t(location.x.raw - int32_t(sr.x1) * raster_one) << 8)),
                              fixed16_16::from_raw(int32_t(uint32_t(location.y.raw - int32_t(sr.y1) * raster_one) << 8)));
    const uint8_t op = mode == copy_mode::replace ? uint8_t(255) : opacity;
    if constexpr (Source::pixel_type::has_alpha && !is_opaque_source_v<Source>) {
        if (mode == copy_mode::replace) {
            const opaque_source<Source> os{source};
            return copy_raster(destination, at, os, source_rect, copy_mode::blend, op, xform, interpolation, cache, clip);
        }
    }
    if constexpr (!is_same_v<Transform, identity_matrix>) {
        // a stretch: exact edges at the snapped destination rectangle
        srect16 snapped;
        if (copy_snap_bounds(make_raster_xform(xform), dr, &snapped)) {
            const texture<Source> t = copy_texture(source, offset, xform, interpolation, op);
            return raster_draw(destination, rounded_rectangle_edges(snapped, corner_radii()), t, fill_rule::non_zero, identity_matrix(), cache, clip);
        }
    }
    const texture<Source> t(source, offset, spread_method::pad, interpolation, op);
    return raster_draw(destination, rounded_rectangle_edges(dr, corner_radii()), t, fill_rule::non_zero, xform, cache, clip);
}
// how a dithered source is copied (gfx_dither.hpp has it)
template <typename Source>
struct dithered_copier;
// all of a source
template <typename Source>
source_area copy_bounds(const Source& source) {
    if constexpr (is_dithered_v<Source>) return source.paint.bounds();
    else return source.bounds();
}
// what every copy that isn't a plain one comes to. One that turns out to be, as its location
// has no fraction and there's no transform and no clip shape, is done as one: the pixels
// are the same whatever type the location is
template <bool Fade, typename Destination, typename Location, typename Source, typename Transform, typename Clip>
gfx_result copy_xf(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode, uint8_t opacity,
                   const Transform& xform, resample_mode interpolation, draw_cache* cache, const Clip& clip) {
    if constexpr (is_dithered_v<Source>) {
        return dithered_copier<Source>::copy(destination, location, source, source_rect, mode, opacity, xform, interpolation, cache, clip);
    } else if constexpr (is_same_v<Transform, identity_matrix> && is_rect_clip_v<Clip>) {
        (void)xform;
        if constexpr (is_whole_point_v<Location>) {
            (void)cache;
            (void)interpolation;
            return copy_plain<Fade>(destination, pixel_point(location), source, source_rect, mode, opacity, clip_rect(clip));
        } else {
            const coord_point at(location);
            if (((at.x.raw | at.y.raw) & (raster_one - 1)) == 0) return copy_plain<Fade>(destination, pixel_point(at), source, source_rect, mode, opacity, clip_rect(clip));
            return copy_raster(destination, at, source, source_rect, mode, opacity, xform, interpolation, cache, clip);
        }
    } else {
        return copy_raster(destination, location, source, source_rect, mode, opacity, xform, interpolation, cache, clip);
    }
}
}  // namespace helpers

namespace draw {
// The copies that aren't plain (see gfx_draw_copy.hpp for those, and for the order that all
// of them have their arguments in). A location with a fraction, a clip shape and a transform
// go through the rasterizer (the source as a texture), so edges are anti-aliased against
// the clip shape and the transformed rectangle. In replace mode the source's alpha is
// ignored then, and edge pixels blend by their coverage. A transform moves the copied
// rectangle and its pixels together (location is before the transform).
//
// A stretch (gfx 2.x's scaled draw::bitmap) is a copy through a fit matrix:
//   draw::copy(dst, spoint16(0, 0), src, src_rect, copy_mode::blend,
//              matrix::create_fit_to(ssize16(w, h), bounds), resample_mode::bilinear);
// where w and h are src_rect's size. Its edges land exactly on bounds.

/// @brief Copies a rectangle of a source to a location with a fraction, or inside a clip shape.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param source_rect the part of the source to copy, in any coordinate type (corners in any order; what's outside the source is left out)
/// @param mode blend (the default) or replace; see copy_mode
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip> && !helpers::is_plain_copy_v<Location, Source, Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode = copy_mode::blend, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_xf<false>(destination, location, source, source_rect, mode, uint8_t(255), identity_matrix(), resample_mode::automatic, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Copies a rectangle of a source, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param source_rect the part of the source to copy, in any coordinate type (corners in any order; what's outside the source is left out)
/// @param mode blend (the default) or replace; see copy_mode
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<false>(destination, location, source, source_rect, mode, uint8_t(255), identity_matrix(), resample_mode::automatic, &cache, helpers::clip_arg(clip));
}
/// @brief Copies all of a source to a location with a fraction, or inside a clip shape.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param mode blend (the default) or replace; see copy_mode
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip> && !helpers::is_plain_copy_v<Location, Source, Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, copy_mode mode = copy_mode::blend, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_xf<false>(destination, location, source, helpers::copy_bounds(source), mode, uint8_t(255), identity_matrix(), resample_mode::automatic, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Copies all of a source, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param mode blend (the default) or replace; see copy_mode
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, copy_mode mode, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<false>(destination, location, source, helpers::copy_bounds(source), mode, uint8_t(255), identity_matrix(), resample_mode::automatic, &cache, helpers::clip_arg(clip));
}
/// @brief Copies a rectangle of a source at an opacity, to a location with a fraction or inside a clip shape.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param source_rect the part of the source to copy, in any coordinate type (corners in any order; what's outside the source is left out)
/// @param mode blend (the default) or replace; see copy_mode
/// @param opacity 0 (invisible) to 255. It scales each pixel's alpha in blend mode; replace writes the pixels as they are
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip> && !helpers::is_plain_copy_v<Location, Source, Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode, uint8_t opacity, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_xf<true>(destination, location, source, source_rect, mode, opacity, identity_matrix(), resample_mode::automatic, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Copies a rectangle of a source at an opacity, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param source_rect the part of the source to copy, in any coordinate type (corners in any order; what's outside the source is left out)
/// @param mode blend (the default) or replace; see copy_mode
/// @param opacity 0 (invisible) to 255. It scales each pixel's alpha in blend mode; replace writes the pixels as they are
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode, uint8_t opacity, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<true>(destination, location, source, source_rect, mode, opacity, identity_matrix(), resample_mode::automatic, &cache, helpers::clip_arg(clip));
}
/// @brief Copies all of a source at an opacity, to a location with a fraction or inside a clip shape.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param mode blend (the default) or replace; see copy_mode
/// @param opacity 0 (invisible) to 255. It scales each pixel's alpha in blend mode; replace writes the pixels as they are
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip> && !helpers::is_plain_copy_v<Location, Source, Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, copy_mode mode, uint8_t opacity, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_xf<true>(destination, location, source, helpers::copy_bounds(source), mode, opacity, identity_matrix(), resample_mode::automatic, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Copies all of a source at an opacity, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param mode blend (the default) or replace; see copy_mode
/// @param opacity 0 (invisible) to 255. It scales each pixel's alpha in blend mode; replace writes the pixels as they are
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, copy_mode mode, uint8_t opacity, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<true>(destination, location, source, helpers::copy_bounds(source), mode, opacity, identity_matrix(), resample_mode::automatic, &cache, helpers::clip_arg(clip));
}
/// @brief Copies a rectangle of a source through a transform.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param source_rect the part of the source to copy, in any coordinate type (corners in any order; what's outside the source is left out)
/// @param mode blend (the default) or replace; see copy_mode
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the pixels, and not the clip
/// @param interpolation how to resample (automatic: nearest for whole-pixel moves, bilinear shrinking, bicubic enlarging)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode, const Transform& xform, resample_mode interpolation = resample_mode::automatic, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_xf<false>(destination, location, source, source_rect, mode, uint8_t(255), xform, interpolation, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Copies a rectangle of a source through a transform, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param source_rect the part of the source to copy, in any coordinate type (corners in any order; what's outside the source is left out)
/// @param mode blend (the default) or replace; see copy_mode
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the pixels, and not the clip
/// @param interpolation how to resample (automatic: nearest for whole-pixel moves, bilinear shrinking, bicubic enlarging)
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode, const Transform& xform, resample_mode interpolation, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<false>(destination, location, source, source_rect, mode, uint8_t(255), xform, interpolation, &cache, helpers::clip_arg(clip));
}
/// @brief Copies all of a source through a transform.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param mode blend (the default) or replace; see copy_mode
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the pixels, and not the clip
/// @param interpolation how to resample (automatic: nearest for whole-pixel moves, bilinear shrinking, bicubic enlarging)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, copy_mode mode, const Transform& xform, resample_mode interpolation = resample_mode::automatic, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_xf<false>(destination, location, source, helpers::copy_bounds(source), mode, uint8_t(255), xform, interpolation, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Copies all of a source through a transform, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param mode blend (the default) or replace; see copy_mode
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the pixels, and not the clip
/// @param interpolation how to resample (automatic: nearest for whole-pixel moves, bilinear shrinking, bicubic enlarging)
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, copy_mode mode, const Transform& xform, resample_mode interpolation, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<false>(destination, location, source, helpers::copy_bounds(source), mode, uint8_t(255), xform, interpolation, &cache, helpers::clip_arg(clip));
}
/// @brief Copies a rectangle of a source at an opacity, through a transform.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param source_rect the part of the source to copy, in any coordinate type (corners in any order; what's outside the source is left out)
/// @param mode blend (the default) or replace; see copy_mode
/// @param opacity 0 (invisible) to 255. It scales each pixel's alpha in blend mode; replace writes the pixels as they are
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the pixels, and not the clip
/// @param interpolation how to resample (automatic: nearest for whole-pixel moves, bilinear shrinking, bicubic enlarging)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode, uint8_t opacity, const Transform& xform, resample_mode interpolation = resample_mode::automatic, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_xf<true>(destination, location, source, source_rect, mode, opacity, xform, interpolation, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Copies a rectangle of a source at an opacity, through a transform, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param source_rect the part of the source to copy, in any coordinate type (corners in any order; what's outside the source is left out)
/// @param mode blend (the default) or replace; see copy_mode
/// @param opacity 0 (invisible) to 255. It scales each pixel's alpha in blend mode; replace writes the pixels as they are
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the pixels, and not the clip
/// @param interpolation how to resample (automatic: nearest for whole-pixel moves, bilinear shrinking, bicubic enlarging)
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, const source_area& source_rect, copy_mode mode, uint8_t opacity, const Transform& xform, resample_mode interpolation, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<true>(destination, location, source, source_rect, mode, opacity, xform, interpolation, &cache, helpers::clip_arg(clip));
}
/// @brief Copies all of a source at an opacity, through a transform.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param mode blend (the default) or replace; see copy_mode
/// @param opacity 0 (invisible) to 255. It scales each pixel's alpha in blend mode; replace writes the pixels as they are
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the pixels, and not the clip
/// @param interpolation how to resample (automatic: nearest for whole-pixel moves, bilinear shrinking, bicubic enlarging)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, copy_mode mode, uint8_t opacity, const Transform& xform, resample_mode interpolation = resample_mode::automatic, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::copy_xf<true>(destination, location, source, helpers::copy_bounds(source), mode, opacity, xform, interpolation, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Copies all of a source at an opacity, through a transform, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param mode blend (the default) or replace; see copy_mode
/// @param opacity 0 (invisible) to 255. It scales each pixel's alpha in blend mode; replace writes the pixels as they are
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the pixels, and not the clip
/// @param interpolation how to resample (automatic: nearest for whole-pixel moves, bilinear shrinking, bicubic enlarging)
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, copy_mode mode, uint8_t opacity, const Transform& xform, resample_mode interpolation, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<true>(destination, location, source, helpers::copy_bounds(source), mode, opacity, xform, interpolation, &cache, helpers::clip_arg(clip));
}
/// @brief Copies all of a source in blend mode, with a draw cache: copy(dst, location, dither(photo), cache).
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param source the draw source (a bitmap, a surface, dither() of one...)
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Location = spoint16, typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> copy(Destination& destination, const Location& location, const Source& source, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::copy_xf<false>(destination, location, source, helpers::copy_bounds(source), copy_mode::blend, uint8_t(255), identity_matrix(), resample_mode::automatic, &cache, helpers::clip_arg(clip));
}
}  // namespace draw
}  // namespace gfx
#endif
