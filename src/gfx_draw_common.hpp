#ifndef GFX_DRAW_COMMON_HPP
#define GFX_DRAW_COMMON_HPP
/// @file gfx_draw_common.hpp
/// Shared machinery for the draw routines: clipping, the row compositor that
/// blends a color over destination pixels, and the solid-color run writer.
/// Integer only.
#include "gfx_bitmap.hpp"
#include "gfx_palette.hpp"
#include "gfx_target.hpp"

namespace gfx {
/// @brief How the inside of a self-intersecting or multi-contour shape is decided.
enum struct fill_rule {
    /// @brief Inside where the winding number is non-zero.
    non_zero = 0,
    /// @brief Inside where the number of crossings is odd.
    even_odd
};

/// @brief The type of an absent clip, and the default of every draw's clip
/// argument. You never need to name it: leave the clip argument off.
struct no_clip final {};

namespace helpers {
// a clip a draw::fast_ routine takes: none, or a rectangle of any coordinate type
template <typename T>
struct is_rect_clip {
    static constexpr bool value = is_same_v<T, no_clip> || is_same_v<T, coord_rect> || is_same_v<T, pixel_rect>;
};
template <typename T>
struct is_rect_clip<rectx<T>> {
    static constexpr bool value = true;
};
// A draw's clip argument, as everything under draw:: has it: no_clip, an srect16
// or a shape_clip. (A rectangle of another type is converted, so it lasts as long
// as the call it's made in.)
template <typename Clip>
GFX_FORCE_INLINE const Clip& clip_arg(const Clip& clip) { return clip; }
GFX_FORCE_INLINE const srect16& clip_arg(const srect16& clip) { return clip; }
template <typename T>
GFX_FORCE_INLINE srect16 clip_arg(const rectx<T>& clip) { return pixel_rect(clip); }
GFX_FORCE_INLINE srect16 clip_arg(const coord_rect& clip) { return pixel_rect(clip); }
GFX_FORCE_INLINE srect16 clip_arg(const pixel_rect& clip) { return clip; }
template <typename T>
inline constexpr bool is_rect_clip_v = is_rect_clip<T>::value;
// a clip an anti-aliased draw takes: none, a rectangle, or a shape_clip
// (specialized in gfx_draw_raster.hpp)
template <typename T>
struct is_draw_clip {
    static constexpr bool value = is_rect_clip_v<T>;
};
template <typename T>
inline constexpr bool is_draw_clip_v = is_draw_clip<T>::value;
// the clip rectangle of a rect clip, or null
GFX_FORCE_INLINE const srect16* clip_rect(const no_clip&) { return nullptr; }
GFX_FORCE_INLINE const srect16* clip_rect(const srect16& clip) { return &clip; }
GFX_FORCE_INLINE const srect16* clip_rect(const srect16* clip) { return clip; }
// a target that can be partly unreachable (a surface hanging off its
// target's edges) says which part is real
template <typename T, typename = void>
struct has_visible_bounds_impl { static constexpr bool value = false; };
template <typename T>
inline constexpr bool has_visible_bounds_v = has_visible_bounds_impl<T>::value;
template <typename T>
struct has_visible_bounds_impl<T, void_t<decltype(declval_helper<const T&>().visible_bounds())>> { static constexpr bool value = true; };
template <typename T>
rect16 reachable_bounds(const T& t) {
    if constexpr (has_visible_bounds_v<T>) {
        return t.visible_bounds();
    } else {
        return t.bounds();
    }
}
// the area a draw may touch: what can be reached of the destination, cropped by clip if given.
// returns false when nothing is left.
template <typename Destination>
bool draw_clip(const Destination& dst, const srect16* clip, srect16* out_bounds) {
    const rect16 b = reachable_bounds(dst);
    if (b.x1 > b.x2 || b.y1 > b.y2) return false;    // (a surface that's all off its target)
    if (b.x2 > 32767 || b.y2 > 32767) return false;  // coordinates are 16-bit signed in draw::
    srect16 c((int16_t)b.x1, (int16_t)b.y1, (int16_t)b.x2, (int16_t)b.y2);
    if (clip != nullptr) {
        const srect16 k = clip->normalize();
        if (!k.intersects(c)) return false;
        c = k.crop(c);
    }
    *out_bounds = c;
    return true;
}

// ---------------------------------------------------------------------------
// compositing: blending a color over pixels already in a destination

// t / 255 rounded, for t <= 65535 + 127 (a product of two 8-bit values)
GFX_FORCE_INLINE uint32_t div255(uint32_t t) {
    t += 128;
    return (t + (t >> 8)) >> 8;
}
// each byte of x times a / 255, rounded
GFX_FORCE_INLINE uint32_t byte_mul32(uint32_t x, uint32_t a) {
    uint32_t t = (x & 0xff00ffu) * a;
    t = (t + ((t >> 8) & 0xff00ffu) + 0x800080u) >> 8;
    t &= 0xff00ffu;
    x = ((x >> 8) & 0xff00ffu) * a;
    x = (x + ((x >> 8) & 0xff00ffu) + 0x800080u);
    x &= 0xff00ff00u;
    return x | t;
}
// Porter-Duff "over" for straight (not premultiplied) rgba8888 held as
// R<<24|G<<16|B<<8|A. fg has A = 255 and a is its effective alpha (1..254).
// An opaque destination is the plain lerp; a transparent one takes the color
// with alpha a; anything else is the full composite (32-bit divides only).
GFX_FORCE_INLINE uint32_t rgba32_over(uint32_t fg, uint32_t bg, uint32_t a) {
    const uint32_t ba = bg & 0xFFu;
    if (ba == 255u) return byte_mul32(bg, 255u - a) + byte_mul32(fg, a);
    if (ba == 0u) return (fg & 0xFFFFFF00u) | a;
    const uint32_t fw = a * 255u;         // fg weight, x255
    const uint32_t bw = ba * (255u - a);  // bg weight, x255
    const uint32_t tw = fw + bw;          // out alpha, x255 (> 0)
    const uint32_t half = tw >> 1;
    uint32_t out = (tw + 127u) / 255u;
    for (int sh = 8; sh <= 24; sh += 8) {
        const uint32_t fc = (fg >> sh) & 0xFFu, bc = (bg >> sh) & 0xFFu;
        out |= ((fc * fw + bc * bw + half) / tw) << uint32_t(sh);
    }
    return out;
}

// one pixel's blend in each fast layout, on logical values. fg is opaque; a
// is its alpha, 1..254. Shared by blend_row (one color) and draw::copy (a
// color per pixel).
GFX_FORCE_INLINE uint32_t blend_rgb565_px(uint32_t fg, uint32_t bg, uint32_t a) {
    uint32_t a5 = (a + 4) >> 3;  // 32 levels: one multiply per pixel
    if (a5 > 31) a5 = 31;
    const uint32_t fg_s = (fg & 0xF81Fu) | ((fg & 0x07E0u) << 16);
    const uint32_t bg_s = (bg & 0xF81Fu) | ((bg & 0x07E0u) << 16);
    const uint32_t bl = (bg_s + (((fg_s - bg_s) * a5) >> 5)) & 0x07E0F81Fu;
    return (bl & 0xFFFFu) | (bl >> 16);
}
GFX_FORCE_INLINE uint32_t blend_rgb888_px(uint32_t fg, uint32_t bg, uint32_t a) { return byte_mul32(bg, 255u - a) + byte_mul32(fg, a); }
GFX_FORCE_INLINE uint32_t blend_rgba8888_px(uint32_t fg, uint32_t bg, uint32_t a) { return rgba32_over(fg | 0xFFu, bg, a); }
GFX_FORCE_INLINE uint32_t blend_gray8_px(uint32_t fg, uint32_t bg, uint32_t a) { return div255(fg * a + bg * (255u - a)); }

// pixel layouts the compositor has fast paths for (logical layout, either
// byte order in memory)
struct blend_rgb565 {};    // three channels of 5, 6 and 5 bits, whichever end red is at
struct blend_rgb888 {};    // color channels at the tops of their own bytes, in any order: 24 or 32 bits, rgb666 too
struct blend_rgba8888 {};  // the same in 32 bits, with alpha in the first or the last byte
struct blend_gray8 {};
struct blend_bits {};      // gray and monochrome of 1, 2 or 4 bits
struct blend_indexed {};
struct blend_generic {};

// the channel Name exists with this bit depth and shift
template <typename P, typename Name>
constexpr bool channel_at(size_t depth, size_t shift) {
    if constexpr (P::template channel_index_by_name_v<Name> < 0) {
        (void)depth;
        (void)shift;
        return false;
    } else {
        using c = typename P::template channel_by_name<Name>;
        return c::bit_depth == depth && c::shift == shift;
    }
}
// what the layouts above need to know of a pixel type's channels
template <typename P>
struct blend_lanes {
   private:
    template <size_t I>
    static constexpr bool is_nop() {
        return is_same_v<typename P::template channel_by_index<I>::name_type, channel_name::nop>;
    }
    // each color channel's bits are the top ones of a byte of its own
    template <size_t I = 0>
    static constexpr bool tops() {
        if constexpr (I == P::channels) {
            return true;
        } else {
            using c = typename P::template channel_by_index<I>;
            return (is_nop<I>() || (c::bit_depth >= 5 && c::bit_depth <= 8 && (c::shift + c::bit_depth) % 8 == 0)) && tops<I + 1>();
        }
    }
    template <size_t I = 0>
    static constexpr size_t used() {
        if constexpr (I == P::channels) return 0;
        else return (is_nop<I>() ? 0u : 1u) + used<I + 1>();
    }
    template <size_t I = 0>
    static constexpr uint32_t bits() {
        if constexpr (I == P::channels) return 0;
        else return (is_nop<I>() ? 0u : uint32_t(P::template channel_by_index<I>::channel_mask)) | bits<I + 1>();
    }

   public:
    static constexpr bool rgb = P::template channel_index_by_name_v<channel_name::R> >= 0 && P::template channel_index_by_name_v<channel_name::G> >= 0 &&
                                P::template channel_index_by_name_v<channel_name::B> >= 0;
    static constexpr bool bytes = rgb && (P::bit_depth == 24 || P::bit_depth == 32) && tops();
    static constexpr size_t count = used();
    static constexpr uint32_t mask = bits();
    static constexpr bool alpha_low = P::has_alpha && channel_at<P, channel_name::A>(8, 0);
    static constexpr bool alpha_high = P::has_alpha && P::bit_depth == 32 && channel_at<P, channel_name::A>(8, 24);
    static constexpr bool is565 = rgb && P::bit_depth == 16 && P::channels == 3 && channel_at<P, channel_name::G>(6, 5) &&
                                  ((channel_at<P, channel_name::R>(5, 11) && channel_at<P, channel_name::B>(5, 0)) ||
                                   (channel_at<P, channel_name::B>(5, 11) && channel_at<P, channel_name::R>(5, 0)));
};
template <typename Destination>
struct blend_tag {
   private:
    using pixel_type = typename Destination::pixel_type;
    using lanes_type = blend_lanes<pixel_type>;
    // the in-place paths need row memory
    static constexpr bool mem = pixel_type::byte_aligned && has_span_v<Destination> && !pixel_type::is_indexed;
    static constexpr bool is888 = mem && lanes_type::bytes && !pixel_type::has_alpha && lanes_type::count == 3;
    static constexpr bool is8888 = mem && lanes_type::bytes && pixel_type::bit_depth == 32 && lanes_type::count == 4 && (lanes_type::alpha_low || lanes_type::alpha_high);
    static constexpr bool isgray = pixel_type::channels == 1 && channel_at<pixel_type, channel_name::L>(pixel_type::bit_depth, 0);
    static constexpr bool isbits = isgray && !pixel_type::byte_aligned && (pixel_type::bit_depth == 1 || pixel_type::bit_depth == 2 || pixel_type::bit_depth == 4) && has_span_v<Destination>;

   public:
    using type = conditional_t<mem && lanes_type::is565, blend_rgb565,
                 conditional_t<is888, blend_rgb888,
                 conditional_t<is8888, blend_rgba8888,
                 conditional_t<mem && isgray && pixel_type::bit_depth == 8, blend_gray8,
#ifndef GFX_NO_DIRECT_ROWS
                 conditional_t<isbits, blend_bits,
#else
                 conditional_t<false, void,
#endif
                 conditional_t<pixel_type::is_indexed, blend_indexed, blend_generic>>>>>>;
};
// a pixel's value for the 8-bit layouts' math, with alpha (if any) in the low byte,
// and back
template <typename P>
GFX_FORCE_INLINE uint32_t blend_from(P px) {
    const uint32_t v = uint32_t(px.logical_value());
    if constexpr (blend_lanes<P>::alpha_high) return (v << 8) | (v >> 24);
    else return v;
}
template <typename P>
GFX_FORCE_INLINE P blend_to(uint32_t v) {
    using I = typename P::int_type;
    if constexpr (blend_lanes<P>::alpha_high) return P::from_logical(I((v >> 8) | (v << 24)));
    else if constexpr (blend_lanes<P>::bytes && blend_lanes<P>::mask != (P::bit_depth == 32 ? 0xFFFFFFFFu : 0xFFFFFFu)) return P::from_logical(I(v & blend_lanes<P>::mask));
    else return P::from_logical(I(v));
}

// calls op(pixel memory, i) for i in [0, width) along row y from x, through
// span() (which may end early, at a bitmap's or surface's edge)
template <typename Destination, typename Op>
GFX_FORCE_INLINE gfx_result for_each_pixel_mem(Destination& dst, int x, int y, int width, Op op) {
    constexpr size_t ps = Destination::pixel_type::packed_size;
    int i = 0;
    while (i < width) {
        const gfx_span s = dst.span(point16(uint16_t(x + i), uint16_t(y)));
        int n = int(s.length);
        if (s.data == nullptr || n == 0) return gfx_result::invalid_argument;  // outside the destination
        if (n > width - i) n = width - i;
        uint8_t* d = s.data;
        for (int k = 0; k < n; ++k, ++i, d += ps) op(d, i);
    }
    return gfx_result::success;
}
// the alpha of pixel i: alpha, times cov[i] / 255 when there is coverage
GFX_FORCE_INLINE uint32_t blend_alpha(const uint8_t* cov, int i, uint32_t alpha) {
    return cov == nullptr ? alpha : div255(uint32_t(cov[i]) * alpha);
}

// Replaces each memory sample s of pixels [x, x + width) of row y with op(s)
// (int_type in, int_type out). 2- and 4-byte pixels check their alignment
// once per span, not once per pixel, and then step a word pointer: the run
// paths are tight loops even when gcc doesn't inline them (-O2 on Xtensa).
template <typename Destination, typename Op>
GFX_FORCE_INLINE gfx_result for_each_sample(Destination& dst, int x, int y, int width, Op op) {
    using P = typename Destination::pixel_type;
    using I = typename P::int_type;
    using store = pixel_store<P>;
    constexpr size_t ps = P::packed_size;
    int i = 0;
    while (i < width) {
        const gfx_span s = dst.span(point16(uint16_t(x + i), uint16_t(y)));
        int n = int(s.length);
        if (s.data == nullptr || n == 0) return gfx_result::invalid_argument;  // outside the destination
        if (n > width - i) n = width - i;
        i += n;
        uint8_t* d = s.data;
        if constexpr (ps == 2 && sizeof(I) == 2) {
            if ((uintptr_t(d) & 1) == 0) {
                alias_u16* w = (alias_u16*)d;
                for (alias_u16* const e = w + n; w != e; ++w) *w = uint16_t(op(I(*w)));
                continue;
            }
        } else if constexpr (ps == 4 && sizeof(I) == 4) {
            if ((uintptr_t(d) & 3) == 0) {
                alias_u32* w = (alias_u32*)d;
                for (alias_u32* const e = w + n; w != e; ++w) *w = uint32_t(op(I(*w)));
                continue;
            }
        }
        for (uint8_t* const e = d + size_t(n) * ps; d != e; d += ps) {
            store::store(d, P::from_value(op(store::load(d).value)));
        }
    }
    return gfx_result::success;
}
// One color at one alpha over a run, in place. blend(logical bg) returns the
// logical result. The cache keys on the stored sample, so a run over one
// background blends once and never byte-swaps on a hit. It starts out holding
// the blend over px itself, so the loop has no "empty" state to test.
template <typename Destination, typename Blend>
GFX_FORCE_INLINE gfx_result blend_run_mem(Destination& dst, int x, int y, int width, typename Destination::pixel_type px, Blend blend) {
    using P = typename Destination::pixel_type;
    using I = typename P::int_type;
    I cache_bg = px.value;
    I cache_out = blend_to<P>(blend(blend_from(px))).value;
    return for_each_sample(dst, x, y, width, [&](I s) {
        if (s != cache_bg) {
            cache_bg = s;
            cache_out = blend_to<P>(blend(blend_from(P::from_value(s)))).value;
        }
        return cache_out;
    });
}
// Opaque px over a run (an alpha of 255 reaching a run path)
template <typename Destination>
GFX_FORCE_INLINE gfx_result store_run_mem(Destination& dst, int x, int y, int width, typename Destination::pixel_type px) {
    using I = typename Destination::pixel_type::int_type;
    const I v = px.value;
    return for_each_sample(dst, x, y, width, [v](I) { return v; });
}

// one alpha (1..254, or 255 for opaque) over the whole run: the fast_*
// translucent fills and the rasterizer's interior runs
template <typename P, typename Tag>
struct mem_blender;  // (below)
template <typename Destination>
using mem_blender_t = mem_blender<typename Destination::pixel_type, typename blend_tag<Destination>::type>;
template <typename Destination>
gfx_result blend_run_impl(blend_rgb565, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, uint8_t alpha) {
    if (alpha >= 255) return store_run_mem(dst, x, y, width, px);
    if (((uint32_t(alpha) + 4) >> 3) == 0) return gfx_result::success;  // under one 5-bit step
    using blender = mem_blender_t<Destination>;
    if constexpr (blender::available) {
        const gfx_span s = dst.span(point16(uint16_t(x), uint16_t(y)));
        if (s.data != nullptr && s.length >= uint32_t(width) && blender::ok(s.data)) {
            blender b(px);
            b.put_run(s.data, width, alpha);
            return gfx_result::success;
        }
    }
    const uint32_t fl = uint32_t(px.logical_value()), a = alpha;
    return blend_run_mem(dst, x, y, width, px, [fl, a](uint32_t bg) { return blend_rgb565_px(fl, bg, a); });
}
template <typename Destination>
gfx_result blend_run_impl(blend_rgb888, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, uint8_t alpha) {
    if (alpha >= 255) return store_run_mem(dst, x, y, width, px);
    const uint32_t fg = blend_from(px), a = alpha;
    return blend_run_mem(dst, x, y, width, px, [fg, a](uint32_t bg) { return blend_rgb888_px(fg, bg, a); });
}
template <typename Destination>
gfx_result blend_run_impl(blend_rgba8888, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, uint8_t alpha) {
    using P = typename Destination::pixel_type;
    const uint32_t fg = blend_from(px) | 0xFFu, a = alpha;
    const P opaque = blend_to<P>(fg);
    if (alpha >= 255) return store_run_mem(dst, x, y, width, opaque);
    return blend_run_mem(dst, x, y, width, opaque, [fg, a](uint32_t bg) { return blend_rgba8888_px(fg, bg, a); });
}
template <typename Destination>
gfx_result blend_run_impl(blend_gray8, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, uint8_t alpha) {
    if (alpha >= 255) return store_run_mem(dst, x, y, width, px);
    const uint32_t fg = uint32_t(px.logical_value()), a = alpha;
    return blend_run_mem(dst, x, y, width, px, [fg, a](uint32_t bg) { return blend_gray8_px(fg, bg, a); });
}
// indexed and generic: per pixel through point() either way, so the coverage
// path with no coverage is as good
template <typename Destination, typename Tag>
gfx_result blend_run_impl(Tag tag, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, uint8_t alpha) {
    return blend_row_impl(tag, dst, x, y, width, px, nullptr, alpha);
}

// with a coverage array (or none, through the template above): the
// anti-aliased edges
// 565 with coverage: Opaque when alpha is 255, so a pixel's alpha is its
// coverage (div255(c * 255) is c). Aligned spans step a word pointer.
template <bool Opaque, typename Destination>
GFX_FORCE_INLINE gfx_result blend_row_565(Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    using P = typename Destination::pixel_type;
    using I = typename P::int_type;
    using store = pixel_store<P>;
    const uint32_t fl = uint32_t(px.logical_value());
    const I pv = px.value;
    // run cache: (stored background, 5-bit alpha) -> stored result
    I cache_bg = 0;
    uint32_t cache_a5 = 0xFFFFFFFFu;
    I cache_out = pv;
    // the stored result for stored background s at alpha a (1..254); false
    // when a rounds to no change
    auto blend = [&](I s, uint32_t a, I* out) -> bool {
        uint32_t a5 = (a + 4) >> 3;  // the cache keys on the quantized alpha
        if (a5 > 31) a5 = 31;
        if (a5 == 0) return false;
        if (s != cache_bg || a5 != cache_a5) {
            cache_out = P::from_logical(I(blend_rgb565_px(fl, uint32_t(P::from_value(s).logical_value()), a))).value;
            cache_bg = s;
            cache_a5 = a5;
        }
        *out = cache_out;
        return true;
    };
    int i = 0;
    while (i < width) {
        const gfx_span sp = dst.span(point16(uint16_t(x + i), uint16_t(y)));
        int n = int(sp.length);
        if (sp.data == nullptr || n == 0) return gfx_result::invalid_argument;  // outside the destination
        if (n > width - i) n = width - i;
        const uint8_t* c = cov + i;
        i += n;
        if ((uintptr_t(sp.data) & 1) == 0) {
            alias_u16* w = (alias_u16*)sp.data;
            for (const uint8_t* const e = c + n; c != e; ++c, ++w) {
                const uint32_t a = Opaque ? uint32_t(*c) : div255(uint32_t(*c) * alpha);
                if (a == 0) continue;
                if (a >= 255) {
                    *w = uint16_t(pv);
                    continue;
                }
                I o;
                if (blend(I(*w), a, &o)) *w = uint16_t(o);
            }
        } else {
            uint8_t* d = sp.data;
            for (const uint8_t* const e = c + n; c != e; ++c, d += 2) {
                const uint32_t a = Opaque ? uint32_t(*c) : div255(uint32_t(*c) * alpha);
                if (a == 0) continue;
                if (a >= 255) {
                    store::store(d, px);
                    continue;
                }
                I o;
                if (blend(store::load(d).value, a, &o)) store::store(d, P::from_value(o));
            }
        }
    }
    return gfx_result::success;
}
template <typename Destination>
gfx_result blend_row_impl(blend_rgb565, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    using P = typename Destination::pixel_type;
    using store = pixel_store<P>;
    if (cov != nullptr && P::packed_size == 2 && sizeof(typename P::int_type) == 2) {
        if (alpha == 255) return blend_row_565<true>(dst, x, y, width, px, cov, alpha);
        return blend_row_565<false>(dst, x, y, width, px, cov, alpha);
    }
    const uint32_t fl = uint32_t(px.logical_value());
    // run cache: (background, 5-bit alpha) -> result
    uint32_t cache_bg = 0, cache_a5 = 0xFFFFFFFFu;
    P cache_out = px;
    return for_each_pixel_mem(dst, x, y, width, [&](uint8_t* d, int i) {
        const uint32_t a = blend_alpha(cov, i, alpha);
        if (a == 0) return;
        if (a >= 255) {
            store::store(d, px);
            return;
        }
        uint32_t a5 = (a + 4) >> 3;  // the cache keys on the quantized alpha
        if (a5 > 31) a5 = 31;
        if (a5 == 0) return;
        const uint32_t bg = uint32_t(store::load(d).logical_value());
        if (bg != cache_bg || a5 != cache_a5) {
            cache_out = P::from_logical(typename P::int_type(blend_rgb565_px(fl, bg, a)));
            cache_bg = bg;
            cache_a5 = a5;
        }
        store::store(d, cache_out);
    });
}
template <typename Destination>
gfx_result blend_row_impl(blend_rgb888, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    using P = typename Destination::pixel_type;
    using store = pixel_store<P>;
    const uint32_t fg = uint32_t(px.logical_value());
    uint32_t cache_bg = 0, cache_a = 0x100u;
    P cache_out = px;
    return for_each_pixel_mem(dst, x, y, width, [&](uint8_t* d, int i) {
        const uint32_t a = blend_alpha(cov, i, alpha);
        if (a == 0) return;
        if (a >= 255) {
            store::store(d, px);
            return;
        }
        const uint32_t bg = uint32_t(store::load(d).logical_value());
        if (bg != cache_bg || a != cache_a) {
            cache_out = blend_to<P>(blend_rgb888_px(fg, bg, a));
            cache_bg = bg;
            cache_a = a;
        }
        store::store(d, cache_out);
    });
}
template <typename Destination>
gfx_result blend_row_impl(blend_rgba8888, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    using P = typename Destination::pixel_type;
    using store = pixel_store<P>;
    const uint32_t fg = blend_from(px) | 0xFFu;
    uint32_t cache_bg = 0, cache_a = 0x100u;
    P cache_out = px;
    return for_each_pixel_mem(dst, x, y, width, [&](uint8_t* d, int i) {
        const uint32_t a = blend_alpha(cov, i, alpha);
        if (a == 0) return;
        if (a >= 255) {
            store::store(d, blend_to<P>(fg));
            return;
        }
        const uint32_t bg = blend_from(store::load(d));
        if (bg != cache_bg || a != cache_a) {
            cache_out = blend_to<P>(blend_rgba8888_px(fg, bg, a));
            cache_bg = bg;
            cache_a = a;
        }
        store::store(d, cache_out);
    });
}
template <typename Destination>
gfx_result blend_row_impl(blend_gray8, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    const uint32_t fg = uint32_t(px.logical_value());
    return for_each_pixel_mem(dst, x, y, width, [&](uint8_t* d, int i) {
        const uint32_t a = blend_alpha(cov, i, alpha);
        if (a == 0) return;
        *d = uint8_t(a >= 255 ? fg : blend_gray8_px(fg, uint32_t(*d), a));
    });
}
#ifndef GFX_NO_DIRECT_ROWS
// gray and monochrome of under a byte: in place, a shift and a mask a pixel. At 1 bit
// an alpha of half or more is the color, and less is nothing.
template <typename Destination>
gfx_result blend_row_impl(blend_bits, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    using P = typename Destination::pixel_type;
    constexpr unsigned bits = unsigned(P::bit_depth);
    constexpr uint32_t top = (1u << bits) - 1u;
    const gfx_span mem = dst.span(point16(uint16_t(x), uint16_t(y)));
    if (mem.data == nullptr || mem.length < uint32_t(width)) return gfx_result::invalid_argument;  // outside the destination
    uint8_t* p = mem.data;
    unsigned shift = 8u - bits - unsigned(mem.bit_offset);
    const uint32_t fg = uint32_t(px.logical_value()) & top;
    uint32_t b = *p;
    for (int i = 0; i < width; ++i) {
        const uint32_t a = blend_alpha(cov, i, alpha);
        if constexpr (bits == 1) {
            if (a >= 128) b = (b & ~(1u << shift)) | (fg << shift);
        } else if (a != 0) {
            const uint32_t v = a >= 255 ? fg : div255(fg * a + ((b >> shift) & top) * (255u - a));
            b = (b & ~(top << shift)) | (v << shift);
        }
        if (shift != 0) {
            shift -= bits;
        } else {
            *p++ = uint8_t(b);
            shift = 8u - bits;
            // (not past the row's last byte)
            if (i + 1 < width) b = *p;
        }
    }
    if (shift != 8u - bits) *p = uint8_t(b);
    return gfx_result::success;
}
#endif
// indexed: blend in rgba and map back to the nearest palette entry. The cache
// matters most here: a hit skips two palette lookups and a nearest search.
template <typename Destination>
gfx_result blend_row_impl(blend_indexed, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    using P = typename Destination::pixel_type;
    rgba_pixel<32> fgc;
    gfx_result r = convert_palette_to(dst, px, &fgc);
    if (r != gfx_result::success) return r;
    P cache_bg = px, cache_out = px;
    uint32_t cache_a = 0x100u;
    for (int i = 0; i < width; ++i) {
        const uint32_t a = blend_alpha(cov, i, alpha);
        if (a == 0) continue;
        const point16 p(uint16_t(x + i), uint16_t(y));
        if (a >= 255) {
            r = dst.point(p, px);
        } else {
            P bg;
            r = dst.point(p, &bg);
            if (r != gfx_result::success) return r;
            if (bg != cache_bg || a != cache_a) {
                rgba_pixel<32> bgc;
                r = convert_palette_to(dst, bg, &bgc);
                if (r != gfx_result::success) return r;
                r = convert_palette_from(dst, fgc.blend8(bgc, uint8_t(a)), &cache_out);
                if (r != gfx_result::success) return r;
                cache_bg = bg;
                cache_a = a;
            }
            r = dst.point(p, cache_out);
        }
        if (r != gfx_result::success) return r;
    }
    return gfx_result::success;
}
// anything else: through point(). A destination with its own alpha composites
// "over"; one without blends channel by channel (blend8).
template <typename Destination>
gfx_result blend_row_impl(blend_generic, Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    using P = typename Destination::pixel_type;
    P cache_bg = px, cache_out = px;
    uint32_t cache_a = 0x100u;
    for (int i = 0; i < width; ++i) {
        const uint32_t a = blend_alpha(cov, i, alpha);
        if (a == 0) continue;
        const point16 p(uint16_t(x + i), uint16_t(y));
        gfx_result r;
        if (a >= 255) {
            r = dst.point(p, px);
        } else {
            P bg;
            r = dst.point(p, &bg);
            if (r != gfx_result::success) return r;
            if (bg != cache_bg || a != cache_a) {
                if constexpr (P::has_alpha) {
                    cache_out = convert(px.opacity8(uint8_t(a)), bg);
                } else {
                    cache_out = px.blend8(bg, uint8_t(a));
                }
                cache_bg = bg;
                cache_a = a;
            }
            r = dst.point(p, cache_out);
        }
        if (r != gfx_result::success) return r;
    }
    return gfx_result::success;
}

// Blends px (an opaque color in the destination's pixel type) over pixels
// [x, x + width) of row y, which must lie inside the destination. Each pixel's
// alpha is alpha, times cov[i] / 255 when cov isn't null (coverage, for the
// anti-aliased draws). The destination must be readable.
//
// Fast paths blend in place through span() memory: rgb565, rgb888, rgba8888
// (composited "over") and 8-bit gray, in either byte order. Indexed
// destinations blend in rgba and map back to the palette. Anything else goes
// through point(). Each path caches its last result, so a run over a uniform
// background blends once.
// blend_row_cov (below) takes 1-, 2-, 4- and 8-bit coverage, packed, and can
// invert it: icons and font glyphs.
template <typename Destination>
gfx_result blend_row(Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, uint8_t alpha) {
    static_assert(is_draw_source_v<Destination>, "blending reads the destination: it must be a draw source too");
    if (width <= 0 || alpha == 0) return gfx_result::success;
    // decided once per row, so neither loop tests for coverage per pixel
    if (cov == nullptr) return blend_run_impl(typename blend_tag<Destination>::type{}, dst, x, y, width, px, alpha);
    return blend_row_impl(typename blend_tag<Destination>::type{}, dst, x, y, width, px, cov, alpha);
}

// reads packed coverage values of Bits bits (1, 2, 4 or 8), most significant
// bits first within each byte, as sub-byte bitmaps store pixels
template <unsigned Bits>
struct coverage_reader final {
    static_assert(Bits == 1 || Bits == 2 || Bits == 4 || Bits == 8, "coverage is 1, 2, 4 or 8 bits");
    static constexpr uint32_t max = (1u << Bits) - 1u;
    const uint8_t* p;
    uint8_t shift;  // the current value's shift within *p
    GFX_FORCE_INLINE coverage_reader(const uint8_t* data, unsigned bit_offset) : p(data + (bit_offset >> 3)), shift(uint8_t(8u - Bits - (bit_offset & 7u))) {}
    GFX_FORCE_INLINE uint32_t get() const {
        if constexpr (Bits == 8) {
            return *p;
        } else {
            return (uint32_t(*p) >> shift) & max;
        }
    }
    GFX_FORCE_INLINE void next() {
        if constexpr (Bits == 8) {
            ++p;
        } else {
            if (shift == 0) {
                shift = uint8_t(8u - Bits);
                ++p;
            } else {
                shift = uint8_t(shift - Bits);
            }
        }
    }
    // n values (xor flip) as 8-bit coverage into out, or-ing them into any
    // and and-ing them into all; a whole byte at a time once aligned
    GFX_FORCE_INLINE void decode(int n, uint32_t flip, uint8_t* out_coverage, uint32_t* any, uint32_t* all) {
        uint32_t a = *any, l = *all;
        int k = 0;
        if constexpr (Bits < 8) {
            constexpr int per = int(8u / Bits);
            while (k < n && shift != uint8_t(8u - Bits)) {
                const uint32_t v = get() ^ flip;
                next();
                a |= v;
                l &= v;
                out_coverage[k++] = expand(v);
            }
            const uint32_t fb = flip ? 0xFFu : 0u;
            for (; n - k >= per; k += per) {
                const uint32_t b = uint32_t(*p++) ^ fb;
                for (int j = 0; j < per; ++j) {
                    const uint32_t v = (b >> (8u - Bits * unsigned(j + 1))) & max;
                    a |= v;
                    l &= v;
                    out_coverage[k + j] = expand(v);
                }
            }
        }
        if (k < n) {
            // the first few of a byte (or, at 8 bits, all of them)
            if constexpr (Bits == 8) {
                for (; k < n; ++k) {
                    const uint32_t v = uint32_t(*p++) ^ flip;
                    a |= v;
                    l &= v;
                    out_coverage[k] = uint8_t(v);
                }
            } else {
                const uint32_t b = uint32_t(*p) ^ (flip ? 0xFFu : 0u);
                for (; k < n; ++k) {
                    const uint32_t v = (b >> shift) & max;
                    shift = uint8_t(shift - Bits);
                    a |= v;
                    l &= v;
                    out_coverage[k] = expand(v);
                }
            }
        }
        *any = a;
        *all = l;
    }
    // a value (0..max) as 8-bit coverage
    static GFX_FORCE_INLINE uint8_t expand(uint32_t v) {
        if constexpr (Bits == 1) return uint8_t(v ? 255u : 0u);
        else if constexpr (Bits == 2) return uint8_t(v * 85u);
        else if constexpr (Bits == 4) return uint8_t(v * 17u);
        else return uint8_t(v);
    }
};

/// @brief Pixels of partial coverage blend_row_cov expands per step, on the stack.
#ifndef GFX_COVERAGE_CHUNK
#define GFX_COVERAGE_CHUNK 32
#endif

// Blends px over pixels [x, x + width) of row y (inside the destination) by
// packed coverage: Bits bits per pixel (1, 2, 4 or 8), most significant bits
// first, starting bit_offset bits into cov (a multiple of Bits, as a bitmap's
// pixels are; 0..7 is enough: whole bytes move cov). Each pixel's alpha is
// alpha times its coverage; invert uses max minus the coverage. This is how
// icons and font glyphs reach blend_row's fast paths without a row expanded
// to 8 bits first:
// - uninverted 8-bit coverage is blend_row itself;
// - otherwise the row is decoded GFX_COVERAGE_CHUNK pixels at a time: an
//   all-clear chunk is skipped, an all-solid one is one blend_run_impl (a
//   store when alpha is 255), and any other goes to the per-pixel blender in
//   one call. (Splitting rows into runs instead cost a span lookup per run,
//   and glyph rows are mostly short runs: about 3x slower.)
// - a narrow row of 1-bit coverage in a solid color (a bitmap font's glyphs)
//   stores its set pixels straight into the row's memory.
// The destination must be readable.
template <unsigned Bits, typename Destination>
gfx_result blend_row_cov(Destination& dst, int x, int y, int width, typename Destination::pixel_type px, const uint8_t* cov, unsigned bit_offset, bool invert,
                         uint8_t alpha) {
    static_assert(is_draw_source_v<Destination>, "blending reads the destination: it must be a draw source too");
    using reader = coverage_reader<Bits>;
    using tag = typename blend_tag<Destination>::type;
    if (width <= 0 || alpha == 0) return gfx_result::success;
    if constexpr (Bits == 8) {
        if (!invert) return blend_row(dst, x, y, width, px, cov + (bit_offset >> 3), alpha);
    }
    using P = typename Destination::pixel_type;
    if constexpr (Bits == 1 && P::byte_aligned && has_span_v<Destination>) {
        if (alpha == 255 && width <= GFX_COVERAGE_CHUNK) {
            const gfx_span s = dst.span(point16(uint16_t(x), uint16_t(y)));
            if (s.data != nullptr && s.length >= uint32_t(width)) {
                const uint8_t* p = cov + (bit_offset >> 3);
                const uint32_t fb = invert ? 0xFFu : 0u;
                uint8_t* d = s.data;
                // each byte's pixels, the next one in bit 7
                uint32_t b = ((uint32_t(*p) ^ fb) << (bit_offset & 7u)) & 0xFFu;
                int have = 8 - int(bit_offset & 7u);
                for (;;) {
                    if (width < have) b &= 0xFF00u >> width;
                    for (uint8_t* q = d; b != 0; q += P::packed_size, b = (b << 1) & 0xFFu) {
                        if (b & 0x80u) pixel_store<P>::store(q, px);
                    }
                    width -= have;
                    if (width <= 0) return gfx_result::success;
                    d += size_t(have) * P::packed_size;
                    have = 8;
                    b = uint32_t(*++p) ^ fb;
                }
            }
        }
    }
    const uint32_t flip = invert ? reader::max : 0u;  // v ^ max is max - v
    reader rd(cov, bit_offset);
    uint8_t chunk[GFX_COVERAGE_CHUNK];
    int i = 0;
    while (i < width) {
        const int n = width - i < GFX_COVERAGE_CHUNK ? width - i : GFX_COVERAGE_CHUNK;
        uint32_t any = 0, all = reader::max;
        rd.decode(n, flip, chunk, &any, &all);
        if (any != 0) {
            const gfx_result r =
                all == reader::max ? blend_run_impl(tag{}, dst, x + i, y, n, px, alpha) : blend_row_impl(tag{}, dst, x + i, y, n, px, chunk, alpha);
            if (r != gfx_result::success) return r;
        }
        i += n;
    }
    return gfx_result::success;
}

// One opaque color blended into pixels in memory, a pixel at a time: what the
// loops that work straight in a destination's memory share (whole glyphs, and
// the rasterizer's rows). It keeps its last result, as blend_run_mem() does, and
// gives the values blend_row() gives. ok() is for the address of the first pixel:
// 2- and 4-byte pixels have to be aligned.
template <typename P, typename Tag>
struct mem_blender final {
    static constexpr bool available = false;
};
// GFX_NO_DIRECT_ROWS leaves those loops out, for flash (the default on AVR): draws
// go a run at a time through blend_row() instead, with the same pixels.
#if !defined(GFX_NO_DIRECT_ROWS) && defined(__AVR__) && !defined(GFX_DIRECT_ROWS)
#define GFX_NO_DIRECT_ROWS
#endif
#ifndef GFX_NO_DIRECT_ROWS
template <typename P, typename Tag>
struct mem_blender_base {
    using int_type = typename P::int_type;
    static constexpr bool available = true;
    static constexpr size_t ps = P::packed_size;
    static_assert(sizeof(int_type) == (ps == 3 ? 4 : ps), "a pixel's value is its memory");
    static bool ok(const uint8_t* p) { return ps == 2 ? (uintptr_t(p) & 1) == 0 : ps == 4 ? (uintptr_t(p) & 3) == 0 : true; }
    GFX_FORCE_INLINE static int_type load(const uint8_t* p) {
        if constexpr (ps == 1) return int_type(*p);
        else if constexpr (ps == 2) return int_type(*(const alias_u16*)(const void*)p);
        else if constexpr (ps == 4) return int_type(*(const alias_u32*)(const void*)p);
        else return pixel_store<P>::load(p).value;
    }
    GFX_FORCE_INLINE static void store(uint8_t* p, int_type v) {
        if constexpr (ps == 1) *p = uint8_t(v);
        else if constexpr (ps == 2) *(alias_u16*)(void*)p = uint16_t(v);
        else if constexpr (ps == 4) *(alias_u32*)(void*)p = uint32_t(v);
        else pixel_store<P>::store(p, P::from_value(v));
    }
    GFX_FORCE_INLINE static uint32_t logical(int_type v) { return blend_from(P::from_value(v)); }
    GFX_FORCE_INLINE static int_type stored(uint32_t v) { return blend_to<P>(v).value; }
};
// n pixels at one alpha (1..254): stretches of one background are blended once
template <typename Blender>
GFX_FORCE_INLINE void mem_put_run(Blender& b, uint8_t* p, int32_t n, uint32_t a) {
    using I = typename Blender::int_type;
    uint8_t* const e = p + size_t(n) * Blender::ps;
    while (p != e) {
        const I s = Blender::load(p);
        b.put(p, a);
        const I v = Blender::load(p);
        for (p += Blender::ps; p != e && Blender::load(p) == s; p += Blender::ps) Blender::store(p, v);
    }
}
template <typename P>
struct mem_blender<P, blend_rgb565> final : mem_blender_base<P, blend_rgb565> {
    using base_type = mem_blender_base<P, blend_rgb565>;
    using int_type = typename base_type::int_type;
    const int_type solid;
    const uint32_t fg;  // spread out, as blend_rgb565_px() has it
    int_type bg, out;
    uint32_t level;
    explicit mem_blender(P px) : solid(px.value), fg(spread(uint32_t(px.logical_value()))), bg(px.value), out(px.value), level(0) {}
    GFX_FORCE_INLINE static uint32_t spread(uint32_t v) { return (v & 0xF81Fu) | ((v & 0x07E0u) << 16); }
    // alpha a, 1..254
    GFX_FORCE_INLINE void put(uint8_t* p, uint32_t a) {
        uint32_t a5 = (a + 4) >> 3;
        if (a5 > 31) a5 = 31;
        if (a5 == 0) return;
        const int_type s = base_type::load(p);
        if (s != bg || a5 != level) {
            const uint32_t b = spread(base_type::logical(s));
            const uint32_t v = (b + (((fg - b) * a5) >> 5)) & 0x07E0F81Fu;
            out = base_type::stored((v & 0xFFFFu) | (v >> 16));
            bg = s;
            level = a5;
        }
        base_type::store(p, out);
    }
    // n pixels at one alpha. fg * a5 is the same for them all, so each is one multiply:
    // (bg * (32 - a5) + fg * a5) / 32 is what put() works out. Two at a time, and a
    // background that goes on is looked up rather than blended
    void put_run(uint8_t* p, int32_t n, uint32_t a) {
        uint32_t a5 = (a + 4) >> 3;
        if (a5 > 31) a5 = 31;
        if (a5 == 0 || n <= 0) return;
        const uint32_t rest = 32u - a5, add = fg * a5;
        const auto mix = [rest, add](uint32_t s) -> uint32_t {
            const uint32_t v = ((spread(base_type::logical(int_type(s))) * rest + add) >> 5) & 0x07E0F81Fu;
            return uint32_t(uint16_t(base_type::stored((v & 0xFFFFu) | (v >> 16))));
        };
        if ((uintptr_t(p) & 3u) != 0) {
            base_type::store(p, int_type(mix(uint32_t(base_type::load(p)))));
            p += 2;
            --n;
        }
        if (n >= 2) {
            alias_u32* w = (alias_u32*)(void*)p;
            alias_u32* const e = w + n / 2;
            do {
                const uint32_t s = *w, l = mix(s & 0xFFFFu);
                const uint32_t done = l | (s >> 16 == (s & 0xFFFFu) ? l : mix(s >> 16)) << 16;
                *w++ = done;
                for (; e - w >= 4 && w[0] == s && w[1] == s && w[2] == s && w[3] == s; w += 4) w[0] = w[1] = w[2] = w[3] = done;
                while (w != e && *w == s) *w++ = done;
            } while (w != e);
            p = (uint8_t*)(void*)w;
        }
        if ((n & 1) != 0) base_type::store(p, int_type(mix(uint32_t(base_type::load(p)))));
    }
};
template <typename P, typename Tag>
struct mem_blender8 : mem_blender_base<P, Tag> {
    using base_type = mem_blender_base<P, Tag>;
    using int_type = typename base_type::int_type;
    const uint32_t fg;
    const int_type solid;
    int_type bg, out;
    uint32_t level;
    explicit mem_blender8(uint32_t color) : fg(color), solid(base_type::stored(color)), bg(solid), out(solid), level(0) {}
    GFX_FORCE_INLINE void put(uint8_t* p, uint32_t a) {
        const int_type s = base_type::load(p);
        if (s != bg || a != level) {
            const uint32_t b = base_type::logical(s);
            uint32_t v;
            if constexpr (is_same_v<Tag, blend_rgb888>) v = blend_rgb888_px(fg, b, a);
            else if constexpr (is_same_v<Tag, blend_rgba8888>) v = blend_rgba8888_px(fg, b, a);
            else v = blend_gray8_px(fg, b, a);
            out = base_type::stored(v);
            bg = s;
            level = a;
        }
        base_type::store(p, out);
    }
    void put_run(uint8_t* p, int32_t n, uint32_t a) { mem_put_run(*this, p, n, a); }
};
template <typename P>
struct mem_blender<P, blend_rgb888> final : mem_blender8<P, blend_rgb888> {
    explicit mem_blender(P px) : mem_blender8<P, blend_rgb888>(blend_from(px)) {}
};
template <typename P>
struct mem_blender<P, blend_rgba8888> final : mem_blender8<P, blend_rgba8888> {
    explicit mem_blender(P px) : mem_blender8<P, blend_rgba8888>(blend_from(px) | 0xFFu) {}
};
template <typename P>
struct mem_blender<P, blend_gray8> final : mem_blender8<P, blend_gray8> {
    explicit mem_blender(P px) : mem_blender8<P, blend_gray8>(uint32_t(px.logical_value())) {}
};
#endif

// blend_row_cov() for a whole picture of packed coverage (a glyph, an icon), h
// rows of it stride bytes apart, uninverted: the destination's memory and the
// blender are found once, not once a row, which is most of what a glyph's
// short rows cost. False when the destination's memory isn't like that: nothing
// has been drawn.
template <unsigned Bits, typename Destination>
bool blend_cov_rect(Destination& dst, int x, int y, int w, int h, typename Destination::pixel_type px, const uint8_t* cov, unsigned bit_offset, ptrdiff_t stride,
                    uint8_t alpha) {
    using blender = mem_blender_t<Destination>;
    if constexpr (blender::available) {
        constexpr size_t ps = Destination::pixel_type::packed_size;
        const gfx_span s0 = dst.span(point16(uint16_t(x), uint16_t(y)));
        if (s0.data == nullptr || s0.length < uint32_t(w) || !blender::ok(s0.data)) return false;
        ptrdiff_t step = 0;
        if (h > 1) {
            const gfx_span s1 = dst.span(point16(uint16_t(x), uint16_t(y + 1)));
            if (s1.data == nullptr) return false;
            step = s1.data - s0.data;
            if (!blender::ok(s1.data)) return false;
        }
        blender b(px);
        uint8_t* row = s0.data;
        cov += bit_offset >> 3;
        bit_offset &= 7u;
        const uint32_t a = alpha;
        for (; h > 0; --h, row += step, cov += stride) {
            if constexpr (Bits == 1) {
                const uint8_t* c = cov;
                uint8_t* d = row;
                uint32_t v = (uint32_t(*c) << bit_offset) & 0xFFu;
                int have = 8 - int(bit_offset), left = w;
                for (;;) {
                    if (left < have) v &= 0xFF00u >> left;
                    if (a == 255) {
                        for (uint8_t* q = d; v != 0; q += ps, v = (v << 1) & 0xFFu) {
                            if (v & 0x80u) blender::store(q, b.solid);
                        }
                    } else {
                        for (uint8_t* q = d; v != 0; q += ps, v = (v << 1) & 0xFFu) {
                            if (v & 0x80u) b.put(q, a);
                        }
                    }
                    left -= have;
                    if (left <= 0) break;
                    d += size_t(have) * ps;
                    have = 8;
                    v = *++c;
                }
            } else {
                coverage_reader<Bits> rd(cov, bit_offset);
                uint8_t* d = row;
                for (uint8_t* const e = d + size_t(w) * ps; d != e; d += ps, rd.next()) {
                    uint32_t v = rd.get();
                    if (v == 0) continue;
                    v = coverage_reader<Bits>::expand(v);
                    if (a != 255) v = div255(v * a);
                    if (v >= 255) blender::store(d, b.solid);
                    else if (v != 0) b.put(d, v);
                }
            }
        }
        return true;
    } else if constexpr (is_same_v<typename blend_tag<Destination>::type, blend_bits>) {
        // gray or monochrome of under a byte
        constexpr unsigned depth = unsigned(Destination::pixel_type::bit_depth);
        constexpr uint32_t top = (1u << depth) - 1u;
        gfx_span mem = dst.span(point16(uint16_t(x), uint16_t(y)));
        // (every row is as long as the first)
        if (mem.data == nullptr || mem.length < uint32_t(w)) return false;
        // rows that all start at the same bit are stepped to, and others looked up
        const gfx_span below = h > 1 ? dst.span(point16(uint16_t(x), uint16_t(y + 1))) : mem;
        if (below.data == nullptr) return false;
        const ptrdiff_t step = below.data - mem.data;
        const bool level = below.bit_offset == mem.bit_offset;
        const uint32_t fg = uint32_t(px.logical_value()) & top;
        cov += bit_offset >> 3;
        bit_offset &= 7u;
        if constexpr (Bits == 1 && depth == 1) {
            // bits onto bits, a byte of them at a time
            if (alpha < 128) return true;
            for (;;) {
                uint8_t* d = mem.data;
                const unsigned o = mem.bit_offset;
                const uint8_t* c = cov;
                for (int left = w; left > 0; left -= 8, ++c, ++d) {
                    uint32_t v = uint32_t(c[0]) << 8;
                    // (the next byte only if some of its bits are wanted)
                    if (int(bit_offset) + left > 8) v |= c[1];
                    v = (v >> (8u - bit_offset)) & 0xFFu;
                    if (left < 8) v &= 0xFF00u >> left;
                    if (v == 0) continue;
                    const uint32_t hi = v >> o, lo = (v << (8u - o)) & 0xFFu;
                    if (fg != 0) {
                        d[0] = uint8_t(d[0] | hi);
                        if (lo != 0) d[1] = uint8_t(d[1] | lo);
                    } else {
                        d[0] = uint8_t(d[0] & ~hi);
                        if (lo != 0) d[1] = uint8_t(d[1] & ~lo);
                    }
                }
                if (--h <= 0) break;
                if (level) mem.data += step;
                else mem = dst.span(point16(uint16_t(x), uint16_t(++y)));
                cov += stride;
            }
        } else {
            for (;;) {
                uint8_t* d = mem.data;
                int shift = 8 - int(depth) - int(mem.bit_offset);
                coverage_reader<Bits> rd(cov, bit_offset);
                for (int i = 0; i < w; ++i) {
                    uint32_t v = rd.get();
                    rd.next();
                    if (v != 0) {
                        v = coverage_reader<Bits>::expand(v);
                        if (alpha != 255) v = div255(v * alpha);
                        const uint32_t b = *d;
                        const uint32_t n = v >= 255 ? fg : div255(fg * v + ((b >> shift) & top) * (255u - v));
                        *d = uint8_t((b & ~(top << shift)) | (n << shift));
                    }
                    shift -= int(depth);
                    if (shift < 0) {
                        shift = 8 - int(depth);
                        ++d;
                    }
                }
                if (--h <= 0) break;
                if (level) mem.data += step;
                else mem = dst.span(point16(uint16_t(x), uint16_t(++y)));
                cov += stride;
            }
        }
        return true;
    } else {
        (void)dst, (void)x, (void)y, (void)w, (void)h, (void)px, (void)cov, (void)bit_offset, (void)stride, (void)alpha;
        return false;
    }
}

// whether blend_cov_rect() can work in a destination's memory
template <typename Destination>
struct has_cov_rect {
    static constexpr bool value = mem_blender_t<Destination>::available || is_same_v<typename blend_tag<Destination>::type, blend_bits>;
};
template <typename Destination>
inline constexpr bool has_cov_rect_v = has_cov_rect<Destination>::value;

// Writes one solid color to a destination, clipped. The color is converted to
// the destination's pixel type (through its palette if indexed) once. A color
// with partial alpha is blended over what is already there (blend_row) when
// the destination can be read; otherwise it is drawn opaque. Fully transparent
// colors draw nothing.
//
// Single rows, single columns and single pixels of an opaque color go straight
// into row memory when the destination has span() and byte-aligned pixels, so
// the many short runs of an outline cost little. Larger rectangles go through
// the destination's fill().
template <typename Destination, typename PixelType>
class solid_writer final {
    static_assert(is_pixel_v<PixelType>, "fast_* draws take a single color (a pixel type). Gradients and textures are for the rasterized draws.");
    using destination_pixel_type = typename Destination::pixel_type;
    static constexpr bool can_blend = PixelType::has_alpha && is_draw_source_v<Destination>;
    static constexpr bool direct = destination_pixel_type::byte_aligned && has_span_v<Destination>;

    Destination& m_dst;
    srect16 m_clip;
    destination_pixel_type m_px;
    uint8_t m_alpha;
    bool m_visible;
    bool m_blend;
    // the last row's memory, from the clip's left edge: outlines write two
    // runs per row, and the second reuses it
    int m_row_y;
    uint8_t* m_row;
    uint32_t m_row_len;  // pixels
    // from that row to the next: rows are drawn in order, so their memory is
    // looked up twice and then stepped to (0: not known yet)
    ptrdiff_t m_stride;

    GFX_NOINLINE void find_row(int y) {
        if constexpr (direct) {
            const gfx_span s = m_dst.span(point16(uint16_t(m_clip.x1), uint16_t(y)));
            if (y == m_row_y + 1 && m_row != nullptr && s.data != nullptr) m_stride = s.data - m_row;
            m_row = s.data;
            m_row_len = s.length;
            m_row_y = y;
        } else {
            (void)y;
        }
    }
    // one row of an opaque color, straight into memory; false if the span
    // couldn't hold it (the caller falls back to fill)
    GFX_FORCE_INLINE bool direct_row(int x1, int x2, int y) {
        if constexpr (direct) {
            if (y != m_row_y) {
                if (y == m_row_y + 1 && m_stride != 0) {
                    m_row += m_stride;
                    m_row_y = y;
                } else {
                    find_row(y);
                }
            }
            const size_t n = size_t(x2 - x1 + 1);
            if (m_row == nullptr || uint32_t(x2 - m_clip.x1) >= m_row_len) return false;
            const size_t off = size_t(x1 - m_clip.x1) * destination_pixel_type::packed_size;
            if (n == 1) {
                pixel_store<destination_pixel_type>::store(m_row + off, m_px);
            } else {
                fill_packed(m_row + off, n, m_px);
            }
            return true;
        } else {
            (void)x1;
            (void)x2;
            (void)y;
            return false;
        }
    }
    gfx_result run(int x1, int y1, int x2, int y2) {
        // already normalized and clipped
        if (m_blend) {
            if constexpr (can_blend) {
                for (int y = y1; y <= y2; ++y) {
                    const gfx_result r = blend_row(m_dst, x1, y, x2 - x1 + 1, m_px, nullptr, m_alpha);
                    if (r != gfx_result::success) return r;
                }
            }
            return gfx_result::success;
        }
        if constexpr (direct) {
            if (y1 != y2 && x1 == x2) {
                // a column: find the row stride from two spans, then step a pointer
                const gfx_span s0 = m_dst.span(point16(uint16_t(x1), uint16_t(y1)));
                const gfx_span s1 = m_dst.span(point16(uint16_t(x1), uint16_t(y1 + 1)));
                if (s0.data != nullptr && s1.data != nullptr && s0.length >= 1 && s1.data > s0.data) {
                    const size_t stride = size_t(s1.data - s0.data);
                    uint8_t* p = s0.data;
                    for (int y = y1; y <= y2; ++y, p += stride) pixel_store<destination_pixel_type>::store(p, m_px);
                    return gfx_result::success;
                }
            }
        }
        return helpers::fill_rect(m_dst, rect16(uint16_t(x1), uint16_t(y1), uint16_t(x2), uint16_t(y2)), m_px);
    }

   public:
    solid_writer(Destination& dst, PixelType color, const srect16* clip)
        : m_dst(dst), m_clip(), m_px(), m_alpha(color.opacity8()), m_visible(false), m_blend(false), m_row_y(-2), m_row(nullptr), m_row_len(0), m_stride(0) {
        if (!draw_clip(dst, clip, &m_clip)) return;
        if (m_alpha == 0) return;
        if constexpr (can_blend) m_blend = m_alpha < 255;
        if (convert_palette_from(dst, color.opacity8(255), &m_px) != gfx_result::success) return;
        m_visible = true;
    }
    // false if nothing can be drawn (fully clipped, transparent, or no palette)
    bool visible() const { return m_visible; }
    const srect16& clip() const { return m_clip; }
    // the color in the destination's pixel type, made opaque
    const destination_pixel_type& color() const { return m_px; }
    // the color's alpha, 0..255
    uint8_t alpha() const { return m_alpha; }
    // a horizontal run, endpoints in either order, inclusive
    gfx_result hline(int xa, int xb, int y) {
        if (!m_visible || y < m_clip.y1 || y > m_clip.y2) return gfx_result::success;
        int lo = xa < xb ? xa : xb, hi = xa < xb ? xb : xa;
        if (lo < m_clip.x1) lo = m_clip.x1;
        if (hi > m_clip.x2) hi = m_clip.x2;
        if (lo > hi) return gfx_result::success;
        if constexpr (direct) {
            if (!m_blend && direct_row(lo, hi, y)) return gfx_result::success;
        }
        return run(lo, y, hi, y);
    }
    // a vertical run, endpoints in either order, inclusive
    gfx_result vline(int x, int ya, int yb) {
        if (!m_visible || x < m_clip.x1 || x > m_clip.x2) return gfx_result::success;
        int lo = ya < yb ? ya : yb, hi = ya < yb ? yb : ya;
        if (lo < m_clip.y1) lo = m_clip.y1;
        if (hi > m_clip.y2) hi = m_clip.y2;
        if (lo > hi) return gfx_result::success;
        return run(x, lo, x, hi);
    }
    // a filled rectangle, corners in either order, inclusive
    gfx_result rect(int xa, int ya, int xb, int yb) {
        if (!m_visible) return gfx_result::success;
        int x1 = xa < xb ? xa : xb, x2 = xa < xb ? xb : xa;
        int y1 = ya < yb ? ya : yb, y2 = ya < yb ? yb : ya;
        if (x1 < m_clip.x1) x1 = m_clip.x1;
        if (x2 > m_clip.x2) x2 = m_clip.x2;
        if (y1 < m_clip.y1) y1 = m_clip.y1;
        if (y2 > m_clip.y2) y2 = m_clip.y2;
        if (x1 > x2 || y1 > y2) return gfx_result::success;
        return run(x1, y1, x2, y2);
    }
    // a single pixel
    GFX_FORCE_INLINE gfx_result pixel(int x, int y) {
        if (!m_visible || x < m_clip.x1 || x > m_clip.x2 || y < m_clip.y1 || y > m_clip.y2) return gfx_result::success;
        if constexpr (direct) {
            if (!m_blend) {
                // straight to the pixel's own memory: no row cache to set up
                const gfx_span s = m_dst.span(point16(uint16_t(x), uint16_t(y)));
                if (s.data != nullptr && s.length >= 1) {
                    pixel_store<destination_pixel_type>::store(s.data, m_px);
                    return gfx_result::success;
                }
            }
        }
        return run(x, y, x, y);
    }
};
}  // namespace helpers
}  // namespace gfx
#endif
