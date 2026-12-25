#ifndef GFX_DRAW_COPY_HPP
#define GFX_DRAW_COPY_HPP
/// @file gfx_draw_copy.hpp
/// draw::copy: copies a rectangle of any draw source to any draw destination,
/// 1:1, converting and blending as needed. Scaled copies come with the
/// texture paint (phase 3b).
///
/// The path is chosen at compile time where it can be, so a copy only pulls in
/// the code it can use:
///  * A destination with copy_from() (a display driver's DMA blit, a 2D
///    engine) gets the copy first whenever nothing needs blending; it can
///    return not_supported to hand it back.
///  * Same pixel type and palette, nothing to blend: rows are moved with
///    memcpy (memmove where a row overlaps itself) when both sides expose row memory (span()/cspan()); sub-byte
///    bitmaps are copied a row of bits at a time; else pixel by pixel.
///  * Different pixel types: converted row by row (through palettes when
///    indexed), with the last conversion cached for runs of one color.
///  * A source with alpha over a readable destination, in blend mode: each
///    pixel composited by its own alpha, in place in row memory for rgb565,
///    rgb888, rgba8888 and 8-bit gray destinations; indexed destinations blend
///    in rgba and map back; anything else composites through point().
///
/// Source and destination may be the same bitmap, or surfaces over one bitmap,
/// with overlapping rectangles: the copy runs in whichever direction doesn't
/// overwrite source pixels it hasn't read yet.
#include "gfx_draw_common.hpp"

namespace gfx {
/// @brief How draw::copy treats source pixels that have alpha.
enum struct copy_mode {
    /// @brief Composite each source pixel over the destination by its alpha, when the
    /// destination can be read (otherwise the source is written opaque).
    blend = 0,
    /// @brief Write source pixels as they are, alpha included (converted if the
    /// types differ). For example, restoring a saved region of an RGBA layer
    /// (under a cursor or a tooltip) exactly, or copying a source whose alpha
    /// byte isn't really alpha (XRGB data from a decoder or a 32-bit BMP).
    replace
};

namespace helpers {
// what dither() makes (gfx_dither.hpp), which has copies of its own
template <typename T>
struct is_dithered {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool is_dithered_v = is_dithered<T>::value;
}  // namespace helpers
namespace helpers {
// pixel access along one row of a target: through row memory when it has
// it, else point(). begin(y) is called once per row.
template <typename Target, bool Mem>
struct row_reader;
template <typename Target>
struct row_reader<Target, true> {
    using pixel_type = typename Target::pixel_type;
    const Target& t;
    const uint8_t* row;
    explicit row_reader(const Target& target) : t(target), row(nullptr) {}
    bool begin(int x, int y) {
        const gfx_cspan s = t.cspan(point16(uint16_t(x), uint16_t(y)));
        row = s.cdata;
        return row != nullptr;
    }
    GFX_FORCE_INLINE pixel_type get(int, int, int i) const { return pixel_store<pixel_type>::load(row + size_t(i) * pixel_type::packed_size); }
};
template <typename Target>
struct row_reader<Target, false> {
    using pixel_type = typename Target::pixel_type;
    const Target& t;
    const uint8_t* row;
    explicit row_reader(const Target& target) : t(target), row(nullptr) {}
    bool begin(int, int) { return true; }
    GFX_FORCE_INLINE pixel_type get(int x, int y, int) const {
        pixel_type px;
        (void)t.point(point16(uint16_t(x), uint16_t(y)), &px);  // in bounds: can't fail
        return px;
    }
};
// a row of a source in PROGMEM: read through a small window, so a row costs
// one memcpy_P per window rather than one per pixel. Pixels are asked for
// left to right (different types never overlap, so never backward).
template <typename Target>
struct progmem_row_reader {
    using pixel_type = typename Target::pixel_type;
    static constexpr size_t window = 64 / pixel_type::packed_size * pixel_type::packed_size;
    const Target& t;
    progmem_address row;
    size_t length;
    size_t start;
    size_t filled;
    alignas(alignof(uint32_t)) uint8_t buf[window];
    explicit progmem_row_reader(const Target& target) : t(target), row(nullptr), length(0), start(0), filled(0), buf() {}
    bool begin(int x, int y) {
        const auto s = t.pspan(point16(uint16_t(x), uint16_t(y)));
        row = s.pdata;
        length = size_t(s.length) * pixel_type::packed_size;
        start = 0;
        filled = 0;
        return row != nullptr;
    }
    GFX_FORCE_INLINE pixel_type get(int, int, int i) {
        const size_t off = size_t(i) * pixel_type::packed_size;
        if (off < start || off + pixel_type::packed_size > start + filled) {
            start = off;
            filled = (length - off) < window ? (length - off) : window;
            progmem_copy(buf, row + off, filled);
        }
        return pixel_store<pixel_type>::load(buf + (off - start));
    }
};
template <typename Target, bool Mem>
struct row_writer;
template <typename Target>
struct row_writer<Target, true> {
    using pixel_type = typename Target::pixel_type;
    Target& t;
    uint8_t* row;
    bool begin(int x, int y) {
        const gfx_span s = t.span(point16(uint16_t(x), uint16_t(y)));
        row = s.data;
        return row != nullptr;
    }
    GFX_FORCE_INLINE pixel_type get(int, int, int i) const { return pixel_store<pixel_type>::load(row + size_t(i) * pixel_type::packed_size); }
    GFX_FORCE_INLINE gfx_result put(int, int, int i, pixel_type px) {
        pixel_store<pixel_type>::store(row + size_t(i) * pixel_type::packed_size, px);
        return gfx_result::success;
    }
};
template <typename Target>
struct row_writer<Target, false> {
    using pixel_type = typename Target::pixel_type;
    Target& t;
    uint8_t* row;
    bool begin(int, int) { return true; }
    GFX_FORCE_INLINE pixel_type get(int x, int y, int) const {
        pixel_type px;
        if constexpr (is_draw_source_v<Target>) {
            (void)t.point(point16(uint16_t(x), uint16_t(y)), &px);  // in bounds: can't fail
        } else {
            (void)x;
            (void)y;
        }
        return px;
    }
    GFX_FORCE_INLINE gfx_result put(int x, int y, int, pixel_type px) { return t.point(point16(uint16_t(x), uint16_t(y)), px); }
};

// blends fg (opaque, in the destination's type) over bg by a (1..254), for
// the destination's blend tag. Generic destinations use blend8 or, with their
// own alpha, the Q16 "over" composite.
template <typename P>
GFX_FORCE_INLINE P blend_px(blend_rgb565, P fg, P bg, uint32_t a) {
    return P::from_logical(typename P::int_type(blend_rgb565_px(uint32_t(fg.logical_value()), uint32_t(bg.logical_value()), a)));
}
template <typename P>
GFX_FORCE_INLINE P blend_px(blend_rgb888, P fg, P bg, uint32_t a) {
    return blend_to<P>(blend_rgb888_px(blend_from(fg), blend_from(bg), a));
}
template <typename P>
GFX_FORCE_INLINE P blend_px(blend_rgba8888, P fg, P bg, uint32_t a) {
    return blend_to<P>(blend_rgba8888_px(blend_from(fg), blend_from(bg), a));
}
template <typename P>
GFX_FORCE_INLINE P blend_px(blend_gray8, P fg, P bg, uint32_t a) {
    return P::from_logical(typename P::int_type(blend_gray8_px(uint32_t(fg.logical_value()), uint32_t(bg.logical_value()), a)));
}
template <typename P>
GFX_FORCE_INLINE P blend_px(blend_bits, P fg, P bg, uint32_t a) {
    return P::from_logical(typename P::int_type(div255(uint32_t(fg.logical_value()) * a + uint32_t(bg.logical_value()) * (255u - a))));
}
template <typename P>
GFX_FORCE_INLINE P blend_px(blend_generic, P fg, P bg, uint32_t a) {
    if constexpr (P::has_alpha) {
        return convert(fg.opacity8(uint8_t(a)), bg);
    } else {
        return fg.blend8(bg, uint8_t(a));
    }
}

// one pixel to the destination's type: a direct (inlinable) convert when
// neither side is indexed, else through the palettes
template <typename Destination, typename Source>
GFX_FORCE_INLINE gfx_result copy_convert(const Destination& dst, const Source& src, typename Source::pixel_type s, typename Destination::pixel_type* out_pixel) {
    using S = typename Source::pixel_type;
    using D = typename Destination::pixel_type;
    if constexpr (!S::is_indexed && !D::is_indexed) {
        (void)dst;
        (void)src;
        *out_pixel = convert<D>(s);
        return gfx_result::success;
    } else {
        return convert_palette(dst, src, s, out_pixel);
    }
}

// the copy itself: dr and sr are the same size, cropped to their targets and
// the clip
// Fade: compiled with an opacity (the draw::copy overloads that take one), so
// copies without one keep their code exactly as it was
template <bool Fade, typename Destination, typename Source>
gfx_result copy_impl(Destination& dst, const rect16& dr, const Source& src, const rect16& sr, copy_mode mode, uint8_t opacity) {
    using S = typename Source::pixel_type;
    using D = typename Destination::pixel_type;
    constexpr bool s_mem = S::byte_aligned && has_cspan_v<Source>;
    // a source in PROGMEM: rows read with memcpy_P (false without GFX_HAS_PROGMEM)
    constexpr bool s_pgm = S::byte_aligned && has_pspan_v<Source>;
    constexpr bool d_mem = D::byte_aligned && has_span_v<Destination>;
    constexpr bool same = is_same_v<S, D> && is_same_v<typename Source::palette_type, typename Destination::palette_type>;
    constexpr bool can_blend = (S::has_alpha || Fade) && is_draw_source_v<Destination>;
    const bool blend = can_blend && mode == copy_mode::blend && (S::has_alpha || opacity < 255);
    if constexpr (Fade && !is_draw_source_v<Destination>) {
        // a destination that can't be read can't be blended: under half
        // opacity draws nothing, at least half draws the pixels (the
        // rasterizer's rule for write-only targets)
        if (mode == copy_mode::blend && opacity < 128) return gfx_result::success;
    }
    (void)opacity;
    const int w = int(sr.width()), h = int(sr.height());

    // overlap: run backward (bottom up, right to left) when the destination
    // comes after the source in memory (or, without memory, is the same
    // object placed further on). Harmless when they're unrelated.
    bool back = false;  // a compile-time false unless the types match
    if constexpr (!same) {
        // different types can't share memory
    } else if constexpr (has_cspan_v<Source> && has_span_v<Destination>) {
        // byte addresses (sub-byte pixels too: the byte holding the pixel);
        // within one byte, by position
        const gfx_cspan s0 = src.cspan(sr.point1());
        const gfx_span d0 = dst.span(dr.point1());
        back = uintptr_t(d0.data) > uintptr_t(s0.cdata) || (d0.data == s0.cdata && (dr.y1 > sr.y1 || (dr.y1 == sr.y1 && dr.x1 > sr.x1)));
    } else {
        back = (const void*)&src == (const void*)&dst && (dr.y1 > sr.y1 || (dr.y1 == sr.y1 && dr.x1 > sr.x1));
    }

    // the destination's own copy (a driver's DMA, a 2D engine), when there's
    // nothing to blend; not_supported hands it back
    if constexpr (has_copy_from_v<Destination, Source>) {
        if (!blend) {
            const gfx_result r = dst.copy_from(sr, src, dr.point1());
            if (r != gfx_result::not_supported) return r;
        }
    }

    // same type, nothing to blend: raw copies
    if constexpr (same) {
        bool same_palette = true;
        if constexpr (S::is_indexed) {
            if constexpr (Source::palette_type::writable) same_palette = palette_of(src) == palette_of(dst);
        }
        if (!blend && same_palette) {
            if constexpr (s_mem && d_mem) {
                const size_t bytes = size_t(w) * S::packed_size;
                // row strides from the first two rows, then step pointers
                const gfx_cspan s0 = src.cspan(sr.point1());
                const gfx_span d0 = dst.span(dr.point1());
                if (s0.cdata == nullptr || d0.data == nullptr) return gfx_result::invalid_state;
                ptrdiff_t ss = 0, ds = 0;
                if (h > 1) {
                    const gfx_cspan s1 = src.cspan(point16(sr.x1, uint16_t(sr.y1 + 1)));
                    const gfx_span d1 = dst.span(point16(dr.x1, uint16_t(dr.y1 + 1)));
                    if (s1.cdata == nullptr || d1.data == nullptr) return gfx_result::invalid_state;
                    ss = s1.cdata - s0.cdata;
                    ds = d1.data - d0.data;
                }
                const uint8_t* sp = s0.cdata;
                uint8_t* dp = d0.data;
                if (back) {
                    sp += ss * (h - 1);
                    dp += ds * (h - 1);
                    ss = -ss;
                    ds = -ds;
                }
                // memcpy unless a row really overlaps itself (a sideways scroll
                // within one row): some libcs (ESP32-S3's, it seems) have a much
                // slower memmove, and rows a scroll moves down or up don't overlap
                for (int i = 0; i < h; ++i, sp += ss, dp += ds) {
                    if (uintptr_t(dp) + bytes <= uintptr_t(sp) || uintptr_t(sp) + bytes <= uintptr_t(dp)) {
                        memcpy(dp, sp, bytes);
                    } else {
                        memmove(dp, sp, bytes);
                    }
                }
                return gfx_result::success;
            } else if constexpr (s_pgm && d_mem) {
                // out of PROGMEM: one memcpy_P per row (flash and RAM can't overlap)
                const size_t bytes = size_t(w) * S::packed_size;
                for (int y = 0; y < h; ++y) {
                    const auto s = src.pspan(point16(sr.x1, uint16_t(sr.y1 + y)));
                    const gfx_span d = dst.span(point16(dr.x1, uint16_t(dr.y1 + y)));
                    if (s.pdata == nullptr || d.data == nullptr) return gfx_result::invalid_state;
                    progmem_copy(d.data, s.pdata, bytes);
                }
                return gfx_result::success;
            } else if constexpr (!S::byte_aligned && has_cspan_v<Source> && has_span_v<Destination>) {
                // pixels under a byte: a row of bits at a time, unless source and
                // destination memory overlap (then pixel by pixel, below)
                const gfx_cspan s0 = src.cspan(sr.point1()), s1 = src.cspan(point16(sr.x1, sr.y2));
                const gfx_span d0 = dst.span(dr.point1()), d1 = dst.span(point16(dr.x1, dr.y2));
                if (s0.cdata != nullptr && s1.cdata != nullptr && d0.data != nullptr && d1.data != nullptr) {
                    const index_t bits = index_t(w) * S::bit_depth;
                    // (from the lower of the first and last rows to the end of the other)
                    const uintptr_t sa = uintptr_t(s0.cdata), sz = uintptr_t(s1.cdata), da = uintptr_t(d0.data), dz = uintptr_t(d1.data);
                    const uintptr_t row = uintptr_t((bits + 14) / 8);
                    const bool overlap = (da < dz ? da : dz) < (sa < sz ? sz : sa) + row && (sa < sz ? sa : sz) < (da < dz ? dz : da) + row;
                    if (!overlap) {
                        for (int y = 0; y < h; ++y) {
                            const gfx_cspan a = src.cspan(point16(sr.x1, uint16_t(sr.y1 + y)));
                            const gfx_span b = dst.span(point16(dr.x1, uint16_t(dr.y1 + y)));
                            copy_bits(b.data, b.bit_offset, a.cdata, a.bit_offset, bits);
                        }
                        return gfx_result::success;
                    }
                }
            }
            if constexpr (!((s_mem || s_pgm) && d_mem)) {
                for (int i = 0; i < h; ++i) {
                    const int y = back ? h - 1 - i : i;
                    for (int j = 0; j < w; ++j) {
                        const int x = back ? w - 1 - j : j;
                        S px;
                        gfx_result r = src.point(point16(uint16_t(sr.x1 + x), uint16_t(sr.y1 + y)), &px);
                        if (r == gfx_result::success) r = dst.point(point16(uint16_t(dr.x1 + x), uint16_t(dr.y1 + y)), px);
                        if (r != gfx_result::success) return r;
                    }
                }
                return gfx_result::success;
            }
        }
    }

    conditional_t<s_pgm, progmem_row_reader<Source>, row_reader<Source, s_mem>> rd{src};
    row_writer<Destination, d_mem> wr{dst, nullptr};

    if (!blend) {
        // convert (or copy across palettes), one row at a time. With a palette
        // on either side (a nearest-color search), the last conversion is
        // cached for runs of one color; direct conversions are cheaper than
        // the cache's compare.
        constexpr bool cached = S::is_indexed || D::is_indexed;
        S last_s = S();
        D last_d = D();
        bool have_last = false;
        for (int i = 0; i < h; ++i) {
            const int y = back ? h - 1 - i : i;
            const int sy = sr.y1 + y, dy = dr.y1 + y;
            if (!rd.begin(sr.x1, sy) || !wr.begin(dr.x1, dy)) return gfx_result::invalid_state;
            for (int j = 0; j < w; ++j) {
                const int x = back ? w - 1 - j : j;
                const S s = rd.get(sr.x1 + x, sy, x);
                if (!cached || !have_last || !(s == last_s)) {
                    D out;
                    if constexpr (S::has_alpha && !D::has_alpha) {
                        // replace (or an unreadable destination): opaque
                        const gfx_result r = copy_convert(dst, src, s.opacity8(255), &out);
                        if (r != gfx_result::success) return r;
                    } else {
                        const gfx_result r = copy_convert(dst, src, s, &out);
                        if (r != gfx_result::success) return r;
                    }
                    last_s = s;
                    last_d = out;
                    have_last = true;
                }
                const gfx_result r = wr.put(dr.x1 + x, dy, x, last_d);
                if (r != gfx_result::success) return r;
            }
        }
    } else if constexpr (can_blend) {
        // composite each pixel over the destination by its own alpha
        using tag = typename blend_tag<Destination>::type;
        for (int i = 0; i < h; ++i) {
            const int y = back ? h - 1 - i : i;
            const int sy = sr.y1 + y, dy = dr.y1 + y;
            if (!rd.begin(sr.x1, sy) || !wr.begin(dr.x1, dy)) return gfx_result::invalid_state;
            if constexpr (s_mem && d_mem && !s_pgm && is_same_v<tag, blend_rgb565> && S::packed_size == 4 && mem_blender_t<Destination>::available) {
                // (a picture with alpha onto a panel's pixels: the loop that matters most, with
                // both rows' memory walked and the color spread out as it's blended)
                using blender = mem_blender_t<Destination>;
                if (!back && blender::ok(wr.row)) {
                    const uint8_t* p = rd.row;
                    uint8_t* q = wr.row;
                    for (const uint8_t* const e = p + size_t(w) * 4u; p != e; p += 4, q += 2) {
                        const S s = pixel_store<S>::load(p);
                        uint32_t a = s.opacity8();
                        if constexpr (Fade) {
                            if (opacity < 255) a = div255(a * opacity);
                        }
                        if (a == 0) continue;
                        const D fg = convert<D>(s);
                        if (a >= 255) {
                            blender::store(q, fg.value);
                            continue;
                        }
                        uint32_t a5 = (a + 4) >> 3;
                        if (a5 > 31) a5 = 31;
                        const uint32_t f = blender::spread(uint32_t(fg.logical_value())), b = blender::spread(blender::logical(blender::load(q)));
                        const uint32_t v = (b + (((f - b) * a5) >> 5)) & 0x07E0F81Fu;
                        blender::store(q, blender::stored((v & 0xFFFFu) | (v >> 16)));
                    }
                    continue;
                }
            }
            for (int j = 0; j < w; ++j) {
                const int x = back ? w - 1 - j : j;
                const S s = rd.get(sr.x1 + x, sy, x);
                uint32_t a = s.opacity8();
                if constexpr (Fade) {
                    if (opacity < 255) a = div255(a * opacity);
                }
                if (a == 0) continue;
                D out;
                if constexpr (is_same_v<tag, blend_indexed>) {
                    // blend in rgba, then back to the nearest palette entry
                    rgba_pixel<32> fgc;
                    gfx_result r = convert_palette_to(src, s, &fgc);
                    if (r != gfx_result::success) return r;
                    if (a < 255) {
                        rgba_pixel<32> bgc;
                        r = convert_palette_to(dst, wr.get(dr.x1 + x, dy, x), &bgc);
                        if (r != gfx_result::success) return r;
                        fgc = fgc.opacity8(255).blend8(bgc, uint8_t(a));
                    }
                    r = convert_palette_from(dst, fgc.opacity8(255), &out);
                    if (r != gfx_result::success) return r;
                } else {
                    // the color without its alpha: a destination without alpha
                    // drops it in conversion, and the 8888 blend makes it opaque
                    D fg;
                    gfx_result r;
                    if constexpr (D::has_alpha && !is_same_v<tag, blend_rgba8888>) {
                        r = copy_convert(dst, src, s.opacity8(255), &fg);
                    } else {
                        r = copy_convert(dst, src, s, &fg);
                    }
                    if (r != gfx_result::success) return r;
                    out = a >= 255 ? fg : blend_px(tag{}, fg, wr.get(dr.x1 + x, dy, x), a);
                }
                const gfx_result r = wr.put(dr.x1 + x, dy, x, out);
                if (r != gfx_result::success) return r;
            }
        }
    }
    // one return for both branches above (a return in each left this one
    // unreachable when can_blend: MSVC C4702)
    return gfx_result::success;
}
}  // namespace helpers

namespace helpers {
// crops a copy to the clip, the destination and the source: false if nothing
// is left, else the destination and source rectangles (the same size)
template <typename Destination, typename Source>
bool copy_rects(Destination& destination, spoint16 location, const Source& source, const rect16& source_rect, const srect16* clip, rect16* out_dr,
                rect16* out_sr) {
    srect16 c;
    if (!draw_clip(destination, clip, &c)) return false;
    // only the part of the destination that exists (a surface may hang off its target)
    const rect16 dv = reachable_bounds(destination);
    if (dv.x1 > dv.x2 || dv.y1 > dv.y2) return false;
    if (c.x1 < int32_t(dv.x1)) c.x1 = int16_t(dv.x1);
    if (c.y1 < int32_t(dv.y1)) c.y1 = int16_t(dv.y1);
    if (c.x2 > int32_t(dv.x2)) c.x2 = int16_t(dv.x2);
    if (c.y2 > int32_t(dv.y2)) c.y2 = int16_t(dv.y2);
    if (c.x1 > c.x2 || c.y1 > c.y2) return false;
    // and of the source
    const rect16 sv = reachable_bounds(source);
    if (sv.x1 > sv.x2 || sv.y1 > sv.y2) return false;
    const rect16 asked = source_rect.normalize();
    if (!asked.intersects(sv)) return false;
    const rect16 sr0 = asked.crop(sv);
    // where the cropped source lands, in 32-bit (location may be far out)
    int32_t dx1 = int32_t(location.x) + (sr0.x1 - asked.x1), dy1 = int32_t(location.y) + (sr0.y1 - asked.y1);
    int32_t dx2 = dx1 + sr0.width() - 1, dy2 = dy1 + sr0.height() - 1;
    int32_t sx1 = sr0.x1, sy1 = sr0.y1;
    if (dx1 < c.x1) {
        sx1 += c.x1 - dx1;
        dx1 = c.x1;
    }
    if (dy1 < c.y1) {
        sy1 += c.y1 - dy1;
        dy1 = c.y1;
    }
    if (dx2 > c.x2) dx2 = c.x2;
    if (dy2 > c.y2) dy2 = c.y2;
    if (dx1 > dx2 || dy1 > dy2) return false;
    *out_dr = rect16{uint16_t(dx1), uint16_t(dy1), uint16_t(dx2), uint16_t(dy2)};
    *out_sr = rect16(point16(uint16_t(sx1), uint16_t(sy1)), out_dr->dimensions());
    return true;
}
}  // namespace helpers

namespace draw {
/// @brief Copies a rectangle of a source to a destination, 1:1. Pixels are converted
/// when the types differ (through palettes when indexed), and a source with
/// alpha is composited over the destination in blend mode. Source and
/// destination may overlap (the same bitmap, or surfaces over one).
/// @param destination the draw destination
/// @param location where the source rectangle's top left lands; may be partly
///   or wholly outside the destination
/// @param source the draw source (a bitmap, a surface, ...)
/// @param source_rect the part of the source to copy (corners in any order;
///   cropped to the source)
/// @param mode blend (the default) or replace; see copy_mode
/// @param clip an optional clipping rectangle, in destination coordinates (a
///   clip shape from clip_to() works too: see gfx_draw_paint.hpp)
/// @return the result of the draw
template <typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_rect_clip_v<Clip> && !helpers::is_dithered_v<Source>, gfx_result> copy(Destination& destination, spoint16 location, const Source& source, const rect16& source_rect, copy_mode mode = copy_mode::blend,
                const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    static_assert(is_draw_source_v<Source>, "source must be a draw source (see gfx_target.hpp)");
    rect16 dr, sr;
    if (!helpers::copy_rects(destination, location, source, source_rect, helpers::clip_rect(clip), &dr, &sr)) return gfx_result::success;
    return helpers::copy_impl<false>(destination, dr, source, sr, mode, uint8_t(255));
}
/// @brief Copies all of a source to a destination, 1:1. See the overload with a
/// source rectangle.
/// @param destination the draw destination
/// @param location where the source's top left lands
/// @param source the draw source
/// @param mode blend or replace; see copy_mode
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_rect_clip_v<Clip> && !helpers::is_dithered_v<Source>, gfx_result> copy(Destination& destination, spoint16 location, const Source& source, copy_mode mode = copy_mode::blend, const Clip& clip = Clip()) {
    return copy(destination, location, source, source.bounds(), mode, clip);
}
/// @brief copy() to an unsigned location, with a source rectangle.
/// @param destination the draw destination
/// @param location where the source's top left lands
/// @param source the draw source
/// @param source_rect the part of the source to copy
/// @param mode blend or replace; see copy_mode
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_rect_clip_v<Clip> && !helpers::is_dithered_v<Source>, gfx_result> copy(Destination& destination, point16 location, const Source& source, const rect16& source_rect, copy_mode mode = copy_mode::blend,
                const Clip& clip = Clip()) {
    return copy(destination, (spoint16)location, source, source_rect, mode, clip);
}
/// @brief copy() of all of a source to an unsigned location.
/// @param destination the draw destination
/// @param location where the source's top left lands
/// @param source the draw source
/// @param mode blend or replace; see copy_mode
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_rect_clip_v<Clip> && !helpers::is_dithered_v<Source>, gfx_result> copy(Destination& destination, point16 location, const Source& source, copy_mode mode = copy_mode::blend, const Clip& clip = Clip()) {
    return copy(destination, (spoint16)location, source, source.bounds(), mode, clip);
}

/// @brief Copies a rectangle of a source to a destination, 1:1, at an opacity: each
/// source pixel's alpha is scaled by it (a source without alpha becomes
/// uniformly translucent), then blended as copy() blends. Used for layers
/// composited at a group's opacity. Opacity applies in blend mode; replace
/// writes the pixels as they are. A destination that can't be read gets the
/// pixels at an opacity of 128 or more, and nothing below. Copies without an
/// opacity don't carry this code.
/// @param destination the draw destination
/// @param location where the source rectangle's top left lands
/// @param source the draw source
/// @param source_rect the part of the source to copy
/// @param mode blend or replace; see copy_mode
/// @param opacity 0 (invisible) to 255 (as copy() without one)
/// @param clip an optional clipping rectangle, in destination coordinates (a
///   clip shape from clip_to() works too: see gfx_draw_paint.hpp)
/// @return the result of the draw
template <typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_rect_clip_v<Clip> && !helpers::is_dithered_v<Source>, gfx_result> copy(Destination& destination, spoint16 location, const Source& source, const rect16& source_rect, copy_mode mode, uint8_t opacity,
                const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    static_assert(is_draw_source_v<Source>, "source must be a draw source (see gfx_target.hpp)");
    if (opacity == 0 && mode == copy_mode::blend) return gfx_result::success;
    rect16 dr, sr;
    if (!helpers::copy_rects(destination, location, source, source_rect, helpers::clip_rect(clip), &dr, &sr)) return gfx_result::success;
    return helpers::copy_impl<true>(destination, dr, source, sr, mode, opacity);
}
/// @brief Copies all of a source at an opacity. See the overload with a source rectangle.
/// @param destination the draw destination
/// @param location where the source's top left lands
/// @param source the draw source
/// @param mode blend or replace; see copy_mode
/// @param opacity the opacity, 0 to 255
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_rect_clip_v<Clip> && !helpers::is_dithered_v<Source>, gfx_result> copy(Destination& destination, spoint16 location, const Source& source, copy_mode mode, uint8_t opacity, const Clip& clip = Clip()) {
    return copy(destination, location, source, source.bounds(), mode, opacity, clip);
}
/// @brief copy() at an opacity to an unsigned location, with a source rectangle.
/// @param destination the draw destination
/// @param location where the source's top left lands
/// @param source the draw source
/// @param source_rect the part of the source to copy
/// @param mode blend or replace; see copy_mode
/// @param opacity the opacity, 0 to 255
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_rect_clip_v<Clip> && !helpers::is_dithered_v<Source>, gfx_result> copy(Destination& destination, point16 location, const Source& source, const rect16& source_rect, copy_mode mode, uint8_t opacity,
                const Clip& clip = Clip()) {
    return copy(destination, (spoint16)location, source, source_rect, mode, opacity, clip);
}
/// @brief copy() of all of a source at an opacity to an unsigned location.
/// @param destination the draw destination
/// @param location where the source's top left lands
/// @param source the draw source
/// @param mode blend or replace; see copy_mode
/// @param opacity the opacity, 0 to 255
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename Source, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_rect_clip_v<Clip> && !helpers::is_dithered_v<Source>, gfx_result> copy(Destination& destination, point16 location, const Source& source, copy_mode mode, uint8_t opacity, const Clip& clip = Clip()) {
    return copy(destination, (spoint16)location, source, source.bounds(), mode, opacity, clip);
}
}  // namespace draw
}  // namespace gfx
#endif
