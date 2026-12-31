#ifndef GFX_DRAW_TEXT_HPP
#define GFX_DRAW_TEXT_HPP
/// @file gfx_draw_text.hpp
/// Drawing text: draw::fast_text() in one color at whole pixels, and
/// draw::text() in any paint, through any transform and clip. Each draws the
/// glyphs a text_layout places, one at a time: no picture of the text is made.
///
/// Pass a font_glyph_cache when text is drawn more than once. Without one, or
/// for a glyph it has no room for, glyphs are read from the font through a
/// GFX_GLYPH_STACK_SIZE stack buffer, so a draw never needs a heap.
///
/// A vector font's glyphs are drawn the same way by fast_text(), and by text()
/// when it has a glyph cache and no transform. Otherwise text() rasterizes
/// their outlines, placed to a fraction of a pixel along the line: sharp
/// under any transform, and evenly spaced at small sizes.
#include "gfx_draw_icon.hpp"
#include "gfx_text.hpp"
#include "gfx_vector_font.hpp"
namespace gfx {
namespace helpers {
// what one text draw carries from glyph to glyph
template <typename Draw>
struct text_run final {
    const font* f;
    font_glyph_cache* glyphs;
    const vector_font* outlines;  // when they're what's drawn
    srect16 visible;  // glyphs outside it aren't rendered
    bool cull;
    Draw draw;  // gfx_result(const glyph_source& or an alpha bitmap, spoint16, rotation)

    static gfx_result load(const void* c, const rect16& window, uint8_t* out_rows, size_t stride) {
        const text_run& r = *static_cast<const text_run*>(c);
        return r.render(*r.current, window, out_rows, stride);
    }
    draw_cache* scratch;  // for the font to render in, or null
    const font_glyph* current;
    gfx_result render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const {
        return scratch != nullptr ? f->render(glyph, window, out_rows, stride, *scratch) : f->render(glyph, window, out_rows, stride);
    }
    static gfx_result glyph(const text_glyph& g, void* state) {
        text_run& r = *static_cast<text_run*>(state);
        if (g.glyph.dimensions.width == 0 || g.glyph.dimensions.height == 0) return gfx_result::success;
        if (r.cull) {
            const size16 d = rotate_size(g.glyph.dimensions, g.turned);
            const int32_t x2 = int32_t(g.location.x) + d.width - 1, y2 = int32_t(g.location.y) + d.height - 1;
            // (an outline's fraction can take it a pixel either way)
            const int32_t slack = r.outlines != nullptr ? 1 : 0;
            if (g.location.x - slack > r.visible.x2 || g.location.y - slack > r.visible.y2 || x2 + slack < r.visible.x1 || y2 + slack < r.visible.y1)
                return gfx_result::success;
        }
        if constexpr (Draw::draws_outlines) {
            if (r.outlines != nullptr) return r.draw.outline(glyph_edges(*r.outlines, g.glyph, g.pen, g.turned));
        }
        if (r.glyphs != nullptr) {
            const font_glyph_cache::entry* const e = r.glyphs->get(*r.f, g.glyph, g.turned);
            // (an entry kept turned is drawn as it is)
            if (e != nullptr) return r.draw.packed(e->data(), e->dimensions(), e->depth(), g.location, e->turned() == g.turned ? rotation::none : g.turned);
        }
        return uncached(g, r);
    }
    // (not inlined: a kept glyph doesn't need the buffer)
    GFX_NOINLINE static gfx_result uncached(const text_glyph& g, text_run& r) {
        uint8_t buffer[GFX_GLYPH_STACK_SIZE];
        const size16 d = g.glyph.dimensions;
        const size_t stride = coverage_stride(d.width, g.glyph.depth);
        if (stride * d.height <= sizeof(buffer)) {
            // the whole glyph, drawn as a kept one is
            const gfx_result res = r.render(g.glyph, d.bounds(), buffer, stride);
            return res != gfx_result::success ? res : r.draw.packed(buffer, d, g.glyph.depth, g.location, g.turned);
        }
        // or a piece of it at a time
        r.current = &g.glyph;
        coverage_window w(&r, &text_run::load, buffer, sizeof(buffer), g.glyph.dimensions, g.glyph.depth);
        const gfx_result res = r.draw(glyph_source(nullptr, &w, g.glyph.dimensions, g.glyph.depth, g.turned), g.location, rotation::none);
        return w.status != gfx_result::success ? w.status : res;
    }
};
// one color, whole pixels
template <typename Destination, typename PixelType>
struct fast_text_draw final {
    static constexpr bool draws_outlines = false;
    // glyphs go straight from their packed bits into the destination's memory
    static constexpr bool direct = is_draw_source_v<Destination> && has_cov_rect_v<Destination>;
    Destination& destination;
    PixelType color;
    srect16 clip;
    typename Destination::pixel_type solid;  // color in the destination's type, opaque, and its alpha: once for all the glyphs
    uint8_t alpha;
    fast_text_draw(Destination& dst, PixelType c, const srect16& k) : destination(dst), color(c), clip(k), solid(), alpha(0) {
        if constexpr (direct) {
            if (convert_palette_from(dst, c.opacity8(255), &solid) == gfx_result::success) alpha = c.opacity8();
        }
    }
    template <typename Source>
    gfx_result operator()(const Source& source, spoint16 location, rotation rot) const {
        return fast_icon_impl(destination, location, source, source.bounds(), color, rot, false, &clip);
    }
    // a whole glyph, as the bitmap it is, so its rows go straight to the blenders
    gfx_result packed(const uint8_t* bits, size16 size, uint8_t depth, spoint16 location, rotation rot) const {
        if constexpr (direct) {
            if (rot == rotation::none) {
                int x1, y1, x2, y2;
                if (alpha == 0 || !icon_visible(location, size, clip, &x1, &y1, &x2, &y2)) return gfx_result::success;
                const size_t stride = coverage_stride(size.width, depth), bit = size_t(x1 - location.x) * depth;
                const uint8_t* const at = bits + size_t(y1 - location.y) * stride + (bit >> 3);
                const int w = x2 - x1 + 1, h = y2 - y1 + 1;
                const unsigned o = unsigned(bit & 7u);
                const bool done = depth == 8   ? blend_cov_rect<8>(destination, x1, y1, w, h, solid, at, o, ptrdiff_t(stride), alpha)
                                  : depth == 1 ? blend_cov_rect<1>(destination, x1, y1, w, h, solid, at, o, ptrdiff_t(stride), alpha)
                                               : blend_cov_rect<4>(destination, x1, y1, w, h, solid, at, o, ptrdiff_t(stride), alpha);
                if (done) return gfx_result::success;
            }
            // turned and not kept that way, or memory that isn't in one piece: a pixel at a time
            return (*this)(glyph_source(bits, nullptr, size, depth, rot), location, rotation::none);
        } else switch (depth) {
            case 1: return (*this)(const_bitmap<alpha_pixel<1>, palette_none<alpha_pixel<1>>, 1>(size, bits), location, rot);
            case 4: return (*this)(const_bitmap<alpha_pixel<4>, palette_none<alpha_pixel<4>>, 1>(size, bits), location, rot);
            default: return (*this)(const_bitmap<alpha_pixel<8>>(size, bits), location, rot);
        }
    }
};
// any paint, transform and clip
template <typename Destination, typename Paint, typename Transform, typename Clip>
struct text_draw final {
    static constexpr bool draws_outlines = true;
    Destination& destination;
    const Paint& paint;
    const Transform& xform;
    resample_mode interpolation;
    draw_cache* cache;
    const Clip& clip;
    gfx_result outline(const glyph_edges& edges) const { return raster_draw(destination, edges, paint, fill_rule::non_zero, xform, cache, clip); }
    gfx_result operator()(const glyph_source& source, spoint16 location, rotation) const {
        return icon_draw(destination, location, source, source.bounds(), paint, xform, interpolation, false, cache, clip);
    }
    gfx_result packed(const uint8_t* bits, size16 size, uint8_t depth, spoint16 location, rotation rot) const {
        return (*this)(glyph_source(bits, nullptr, size, depth, rot), location, rotation::none);
    }
};
template <typename Destination, typename PixelType>
gfx_result fast_text_impl(Destination& destination, const srect16& bounds, const text_info& info, const text_layout& layout, PixelType color,
                          font_glyph_cache* glyphs, draw_cache* scratch, const srect16* clip) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    // text that doesn't fit stops at its rectangle
    srect16 c = bounds.normalize();
    srect16 all;
    if (!draw_clip(destination, nullptr, &all) || !c.intersects(all)) return gfx_result::success;
    c = c.crop(all);
    if (clip != nullptr) {
        const srect16 k = clip->normalize();
        if (!c.intersects(k)) return gfx_result::success;
        c = c.crop(k);
    }
    using draw_type = fast_text_draw<Destination, PixelType>;
    text_run<draw_type> run{info.text_font, glyphs, nullptr, c, true, draw_type(destination, color, c), scratch, nullptr};
    return layout.layout_visible(info, bounds, c, &text_run<draw_type>::glyph, &run);
}
// the rectangle a clip has, if it has one
template <typename Clip>
const srect16* visible_rect(const Clip& clip) {
    if constexpr (is_shape_clip_v<Clip>) return clip.rect_ptr();
    else return clip_rect(clip);
}
template <typename Destination, typename Paint, typename Transform, typename Clip>
gfx_result text_impl(Destination& destination, const srect16& bounds, const text_info& info, const text_layout& layout, const Paint& paint, const Transform& xform,
                     resample_mode interpolation, font_glyph_cache* glyphs, draw_cache* cache, const Clip& clip) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    using draw_type = text_draw<Destination, Paint, Transform, Clip>;
    constexpr bool still = is_same_v<Transform, identity_matrix>;
    const vector_font* const outlines = info.text_font == nullptr || (still && glyphs != nullptr) ? nullptr : info.text_font->outlines();
    srect16 reach;
    if (!draw_clip(destination, nullptr, &reach)) return gfx_result::success;
    text_run<draw_type> run{info.text_font, glyphs, outlines, reach, still,
                            draw_type{destination, paint, xform, interpolation, cache, clip}, nullptr, nullptr};
    if (still) {
        const srect16* const rect = visible_rect(clip);
        const srect16 k = rect == nullptr ? run.visible : rect->normalize();
        if (!k.intersects(run.visible)) return gfx_result::success;
        run.visible = k.crop(run.visible);
        return layout.layout_visible(info, bounds, run.visible, &text_run<draw_type>::glyph, &run);
    }
    return layout.layout(info, bounds, &text_run<draw_type>::glyph, &run);
}
}  // namespace helpers

namespace draw {
// text() and fast_text() take the same arguments in the same order, so one can be changed for
// the other (fast_text() has no transform, as it draws whole pixels):
//
//   text(destination, bounds, info [, layout], paint [, xform [, interpolation]] [, glyphs],
//        then clip and an allocator, or a cache and clip)

/// @brief Writes text in one color at whole pixels: the fast way for user interfaces.
/// Glyphs a cache holds go straight to the blenders. Text that doesn't fit its
/// rectangle is clipped to it.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
helpers::enable_if_t<is_pixel_v<PixelType> && helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, PixelType color, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::fast_text_impl(destination, bounds, info, layout, color, nullptr, helpers::draw_scratch(scratch), helpers::clip_rect(helpers::clip_arg(clip)));
}
/// @brief fast_text() with a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param color the color, in any pixel type
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
helpers::enable_if_t<is_pixel_v<PixelType> && helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, PixelType color, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::fast_text_impl(destination, bounds, info, layout, color, nullptr, &cache, helpers::clip_rect(helpers::clip_arg(clip)));
}
/// @brief fast_text() with a glyph cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param color the color, in any pixel type
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param clip an optional clipping rectangle
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
helpers::enable_if_t<is_pixel_v<PixelType> && helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, PixelType color, font_glyph_cache& glyphs, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::fast_text_impl(destination, bounds, info, layout, color, &glyphs, helpers::draw_scratch(scratch), helpers::clip_rect(helpers::clip_arg(clip)));
}
/// @brief fast_text() with a glyph cache and a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param color the color, in any pixel type
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
helpers::enable_if_t<is_pixel_v<PixelType> && helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, PixelType color, font_glyph_cache& glyphs, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::fast_text_impl(destination, bounds, info, layout, color, &glyphs, &cache, helpers::clip_rect(helpers::clip_arg(clip)));
}
/// @brief fast_text() laid out as default_text_layout does: from the top left, wrapping between words.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one
/// @param info the text, its font and size
/// @param color the color, in any pixel type
/// @param clip an optional clipping rectangle
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
helpers::enable_if_t<is_pixel_v<PixelType> && helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    PixelType color, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::fast_text_impl(destination, bounds, info, default_text_layout(), color, nullptr, helpers::draw_scratch(scratch), helpers::clip_rect(helpers::clip_arg(clip)));
}
/// @brief fast_text() laid out as default_text_layout does: from the top left, wrapping between words, with a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one
/// @param info the text, its font and size
/// @param color the color, in any pixel type
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
helpers::enable_if_t<is_pixel_v<PixelType> && helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    PixelType color, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::fast_text_impl(destination, bounds, info, default_text_layout(), color, nullptr, &cache, helpers::clip_rect(helpers::clip_arg(clip)));
}
/// @brief fast_text() laid out as default_text_layout does: from the top left, wrapping between words, with a glyph cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one
/// @param info the text, its font and size
/// @param color the color, in any pixel type
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param clip an optional clipping rectangle
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
helpers::enable_if_t<is_pixel_v<PixelType> && helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    PixelType color, font_glyph_cache& glyphs, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::fast_text_impl(destination, bounds, info, default_text_layout(), color, &glyphs, helpers::draw_scratch(scratch), helpers::clip_rect(helpers::clip_arg(clip)));
}
/// @brief fast_text() laid out as default_text_layout does: from the top left, wrapping between words, with a glyph cache and a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one
/// @param info the text, its font and size
/// @param color the color, in any pixel type
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename PixelType, typename Clip = no_clip>
helpers::enable_if_t<is_pixel_v<PixelType> && helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    PixelType color, font_glyph_cache& glyphs, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::fast_text_impl(destination, bounds, info, default_text_layout(), color, &glyphs, &cache, helpers::clip_rect(helpers::clip_arg(clip)));
}
/// @brief Writes text in any paint, anti-aliased. The paint lies across the whole text
/// in the bounds' coordinates, so a gradient or texture runs from one glyph to
/// the next.
///
/// The text may overhang the rectangle it's laid out in: an italic's or a swash's ends, or
/// lines that don't fit. (fast_text() cuts them off.) To cut them off here too, pass the
/// rectangle as the clip. Like every draw, it never leaves the destination.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, const Paint& paint, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::text_impl(destination, bounds, info, layout, paint, identity_matrix(), resample_mode::automatic, nullptr, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief text() with a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, const Paint& paint, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::text_impl(destination, bounds, info, layout, paint, identity_matrix(), resample_mode::automatic, nullptr, &cache, helpers::clip_arg(clip));
}
/// @brief text() with a glyph cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, const Paint& paint, font_glyph_cache& glyphs, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::text_impl(destination, bounds, info, layout, paint, identity_matrix(), resample_mode::automatic, &glyphs, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief text() with a glyph cache and a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, const Paint& paint, font_glyph_cache& glyphs, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::text_impl(destination, bounds, info, layout, paint, identity_matrix(), resample_mode::automatic, &glyphs, &cache, helpers::clip_arg(clip));
}
/// @brief text() laid out as default_text_layout does: from the top left, wrapping between words.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const Paint& paint, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::text_impl(destination, bounds, info, default_text_layout(), paint, identity_matrix(), resample_mode::automatic, nullptr, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief text() laid out as default_text_layout does: from the top left, wrapping between words, with a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const Paint& paint, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::text_impl(destination, bounds, info, default_text_layout(), paint, identity_matrix(), resample_mode::automatic, nullptr, &cache, helpers::clip_arg(clip));
}
/// @brief text() laid out as default_text_layout does: from the top left, wrapping between words, with a glyph cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const Paint& paint, font_glyph_cache& glyphs, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::text_impl(destination, bounds, info, default_text_layout(), paint, identity_matrix(), resample_mode::automatic, &glyphs, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief text() laid out as default_text_layout does: from the top left, wrapping between words, with a glyph cache and a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const Paint& paint, font_glyph_cache& glyphs, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::text_impl(destination, bounds, info, default_text_layout(), paint, identity_matrix(), resample_mode::automatic, &glyphs, &cache, helpers::clip_arg(clip));
}
/// @brief text() through a transform.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the text and its paint, and not the clip
/// @param interpolation how a raster font's glyphs are resampled under xform
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, const Paint& paint, const Transform& xform, resample_mode interpolation = resample_mode::automatic, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::text_impl(destination, bounds, info, layout, paint, xform, interpolation, nullptr, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief text() through a transform, with a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the text and its paint, and not the clip
/// @param interpolation how a raster font's glyphs are resampled under xform
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, const Paint& paint, const Transform& xform, resample_mode interpolation, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::text_impl(destination, bounds, info, layout, paint, xform, interpolation, nullptr, &cache, helpers::clip_arg(clip));
}
/// @brief text() through a transform, with a glyph cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the text and its paint, and not the clip
/// @param interpolation how a raster font's glyphs are resampled under xform
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, const Paint& paint, const Transform& xform, resample_mode interpolation, font_glyph_cache& glyphs, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::text_impl(destination, bounds, info, layout, paint, xform, interpolation, &glyphs, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief text() through a transform, with a glyph cache and a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param layout how it is laid out
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the text and its paint, and not the clip
/// @param interpolation how a raster font's glyphs are resampled under xform
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const text_layout& layout, const Paint& paint, const Transform& xform, resample_mode interpolation, font_glyph_cache& glyphs, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::text_impl(destination, bounds, info, layout, paint, xform, interpolation, &glyphs, &cache, helpers::clip_arg(clip));
}
/// @brief text() laid out as default_text_layout does: from the top left, wrapping between words, through a transform.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the text and its paint, and not the clip
/// @param interpolation how a raster font's glyphs are resampled under xform
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const Paint& paint, const Transform& xform, resample_mode interpolation = resample_mode::automatic, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::text_impl(destination, bounds, info, default_text_layout(), paint, xform, interpolation, nullptr, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief text() laid out as default_text_layout does: from the top left, wrapping between words, through a transform, with a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the text and its paint, and not the clip
/// @param interpolation how a raster font's glyphs are resampled under xform
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const Paint& paint, const Transform& xform, resample_mode interpolation, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::text_impl(destination, bounds, info, default_text_layout(), paint, xform, interpolation, nullptr, &cache, helpers::clip_arg(clip));
}
/// @brief text() laid out as default_text_layout does: from the top left, wrapping between words, through a transform, with a glyph cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the text and its paint, and not the clip
/// @param interpolation how a raster font's glyphs are resampled under xform
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const Paint& paint, const Transform& xform, resample_mode interpolation, font_glyph_cache& glyphs, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::text_impl(destination, bounds, info, default_text_layout(), paint, xform, interpolation, &glyphs, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief text() laid out as default_text_layout does: from the top left, wrapping between words, through a transform, with a glyph cache and a draw cache.
/// @param destination the draw destination
/// @param bounds the rectangle to write in, in any coordinate type. Text is laid out in whole pixels, so a fraction goes to
///   the nearest one (to move text by less, pass a matrix)
/// @param info the text, its font and size
/// @param paint a color in any pixel type, or a paint; it lies across the whole text
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the text and its paint, and not the clip
/// @param interpolation how a raster font's glyphs are resampled under xform
/// @param glyphs keeps rendered glyphs from one draw to the next
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> text(Destination& destination, const pixel_rect& bounds, const text_info& info,
    const Paint& paint, const Transform& xform, resample_mode interpolation, font_glyph_cache& glyphs, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::text_impl(destination, bounds, info, default_text_layout(), paint, xform, interpolation, &glyphs, &cache, helpers::clip_arg(clip));
}
}  // namespace draw
}  // namespace gfx
#endif  // GFX_DRAW_TEXT_HPP
