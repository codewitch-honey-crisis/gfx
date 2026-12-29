#ifndef GFX_VECTOR_FONT_HPP
#define GFX_VECTOR_FONT_HPP
/// @file gfx_vector_font.hpp
/// Fonts whose glyphs are outlines: vector_font over a vector_font_decoder
/// (ttf_font_decoder), and the edges of their glyphs and text.
///
/// Outlines come from the decoder a curve at a time and are cut into lines for
/// the size they're drawn at, as the rasterizer asks. None is ever held in
/// memory, so big shapes are read more than once: give the font a draw_cache
/// with scratch(), or the draw one, and most glyphs are read only once.
#include "gfx_draw_cache.hpp"
#include "gfx_draw_raster.hpp"
#include "gfx_draw_stroke.hpp"
#include "gfx_font.hpp"
#include "gfx_text.hpp"

namespace gfx {
/// @brief A vector font's measurements, in its own units.
struct vector_font_metrics final {
    /// @brief The units in an em: the nominal size of the letters.
    uint16_t units_per_em;
    /// @brief From the top of the cell to the baseline.
    int16_t ascent;
    /// @brief From the baseline to the bottom of the cell (positive).
    int16_t descent;
    /// @brief The gap between lines, beyond ascent and descent.
    int16_t line_gap;
    /// @brief True if every glyph advances the same.
    bool monospace;
    /// @brief True if some pairs of glyphs are kerned.
    bool kerning;
};
/// @brief A glyph's measurements, in font units, y upward from the baseline.
struct vector_glyph final {
    /// @brief How far the pen moves.
    int32_t advance;
    /// @brief The left of the box around its outline.
    int16_t x_min;
    /// @brief The bottom of the box.
    int16_t y_min;
    /// @brief The right of the box.
    int16_t x_max;
    /// @brief The top of the box.
    int16_t y_max;
};
/// @brief Receives a glyph's outline from a decoder. Points are in font units
/// with 8 fraction bits, y upward from the baseline. Each move starts a new
/// contour, and contours are closed for you. A call that returns false means
/// stop: no more is wanted.
class vector_outline_sink {
   protected:
    ~vector_outline_sink() = default;

   public:
    /// @brief Starts a contour.
    /// @param x where it starts, across
    /// @param y where it starts, up
    /// @return false if no more is wanted
    virtual bool move(int32_t x, int32_t y) = 0;
    /// @brief A line from where the last one ended.
    /// @param x its end, across
    /// @param y its end, up
    /// @return false if no more is wanted
    virtual bool line(int32_t x, int32_t y) = 0;
    /// @brief A quadratic Bézier with one control point.
    /// @param x1 the control point, across
    /// @param y1 the control point, up
    /// @param x its end, across
    /// @param y its end, up
    /// @return false if no more is wanted
    virtual bool quad(int32_t x1, int32_t y1, int32_t x, int32_t y) = 0;
    /// @brief A cubic Bézier with two control points.
    /// @param x1 the first control point, across
    /// @param y1 the first control point, up
    /// @param x2 the second control point, across
    /// @param y2 the second control point, up
    /// @param x its end, across
    /// @param y its end, up
    /// @return false if no more is wanted
    virtual bool cubic(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x, int32_t y) = 0;
};
/// @brief A decoder for fonts whose glyphs are outlines.
class vector_font_decoder : public font_decoder {
   protected:
    ~vector_font_decoder() = default;

   public:
    /// @brief The font's measurements.
    /// @return the measurements
    virtual vector_font_metrics metrics() const = 0;
    /// @brief The glyph for a codepoint.
    /// @param codepoint the Unicode codepoint
    /// @return the glyph's index (0, the font's "missing" glyph, if it has none)
    virtual uint32_t index(int32_t codepoint) const = 0;
    /// @brief Measures a glyph.
    /// @param index the glyph
    /// @param out_glyph receives the measurements
    /// @return the result
    virtual gfx_result glyph(uint32_t index, vector_glyph* out_glyph) const = 0;
    /// @brief How much closer (negative) or farther two glyphs sit than their advances say.
    /// @param left the glyph on the left
    /// @param right the glyph after it
    /// @return the difference in font units
    virtual int32_t kern(uint32_t left, uint32_t right) const {
        (void)left;
        (void)right;
        return 0;
    }
    /// @brief Decodes a glyph's outline.
    /// @param index the glyph
    /// @param sink receives it
    /// @return the result (success if the sink stopped it)
    virtual gfx_result decode(uint32_t index, vector_outline_sink& sink) const = 0;
};

/// @brief A font whose glyphs are outlines: sharp at any size, fractions
/// included. Its size is the height of its cell, as every font's is (ascent
/// plus descent); em_size() gives the size for so many pixels to the em.
///
/// draw::fast_text() draws its glyphs as pictures at whole pixels, from a
/// font_glyph_cache if it has one. draw::text() does the same when it has a
/// glyph cache and no transform. Otherwise it rasterizes the outlines, with
/// fractional spacing and through the transform.
class vector_font final : public font {
    vector_font_decoder* m_decoder;
    draw_cache* m_scratch;
    font_bit_depth m_depth;

    gfx_result render_in(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride, draw_cache* scratch) const;

   public:
    /// @brief A font over a decoder.
    /// @param decoder the decoder, initialized (it must outlive the font)
    explicit vector_font(vector_font_decoder& decoder) : m_decoder(&decoder), m_scratch(nullptr), m_depth(font_bit_depth::alpha8) {}
    /// @brief The decoder.
    /// @return the decoder
    const vector_font_decoder& decoder() const { return *m_decoder; }
    /// @brief The bits per pixel of its glyphs' pictures.
    /// @return the bits per pixel
    font_bit_depth depth() const { return m_depth; }
    /// @brief Sets the bits per pixel of its glyphs' pictures: 4 halves what a
    /// glyph cache holds, and 1 isn't anti-aliased. Outlines aren't affected.
    /// @param value the depth
    void depth(font_bit_depth value) { m_depth = value; }
    /// @brief Gives render() memory to work in, so it reads each outline once.
    /// Without it, it uses GFX_DRAW_CACHE_STACK_SIZE bytes of stack.
    /// @param cache the memory (it must outlive the font). Its own: not one
    ///   that's passed to draws, which can be using it when they need a glyph
    void scratch(draw_cache& cache) { m_scratch = &cache; }
    /// @brief The size at which an em is so many pixels: CSS's font-size.
    /// @param pixels the pixels per em
    /// @return the size to ask for
    fixed24_8 em_size(coord pixels) const;

    /// @brief The font's measurements at a size.
    /// @param size the size in pixels
    /// @param out_metrics receives the measurements
    /// @return the result
    gfx_result metrics(fixed24_8 size, font_metrics* out_metrics) const override;
    /// @brief Finds a glyph (or what the font draws for ones it doesn't have).
    /// @param size the size in pixels
    /// @param codepoint the Unicode codepoint
    /// @param next_codepoint the one after it, for kerning (0: none)
    /// @param out_glyph receives the glyph
    /// @return the result
    gfx_result glyph(fixed24_8 size, int32_t codepoint, int32_t next_codepoint, font_glyph* out_glyph) const override;
    /// @brief Renders part of a glyph: packed coverage at the glyph's depth, most
    /// significant bit first, each row starting on a byte.
    /// @param glyph the glyph, from glyph()
    /// @param window the part to render; its left edge must fall on a byte
    /// @param out_rows receives the rows
    /// @param stride the bytes from one row to the next in out_rows
    /// @return the result
    gfx_result render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const override;
    // (its own scratch() memory comes first, if it has some)
    /// @brief render() with memory to work in, for fonts that need some: it takes
    /// less stack, and reads an outline fewer times. font_glyph_cache uses it.
    /// @param glyph the glyph, from glyph()
    /// @param window the part to render; its left edge must fall on a byte
    /// @param out_rows receives the rows
    /// @param stride the bytes from one row to the next in out_rows
    /// @param scratch the memory
    /// @return the result
    gfx_result render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride, draw_cache& scratch) const override;
    /// @brief How much a glyph's advance changes for the one after it: what glyph()
    /// adds when it's given both.
    /// @param glyph the glyph, from glyph()
    /// @param next_codepoint the codepoint after it
    /// @return the change in pixels, usually negative
    fixed24_8 kern(const font_glyph& glyph, int32_t next_codepoint) const override;
    /// @brief True if a glyph's advance depends on the one after it.
    /// @return true if a glyph's advance depends on the one after it
    bool kerning() const override { return m_decoder->metrics().kerning; }
    /// @brief The font as a vector font, for its outlines.
    /// @return the font, or null if its glyphs are pictures
    const vector_font* outlines() const override { return this; }
};

/// @brief One glyph's outline as an edge source, for draw::rasterize(),
/// clip_to(), transform() and flatten_edges(). Fill it non-zero.
class glyph_edges final {
    const vector_font* m_font;
    uint32_t m_index;
    int32_t m_x, m_y;    // the pen, 24.8
    int32_t m_size;      // 24.8
    uint32_t m_scale;    // how far a transform stretches it, 16.16
    srect16 m_bounds;
    rotation m_turned;
    void walk(const helpers::raster_sink_ref* sink, const helpers::stroke_pen_ref* contour, int32_t top, int32_t bottom) const;

   public:
    /// @brief A glyph where a layout put it.
    /// @param f the font
    /// @param glyph the glyph, from the font
    /// @param pen the pen, on the baseline
    /// @param turned how it's turned about the pen
    glyph_edges(const vector_font& f, const font_glyph& glyph, const coord_point& pen, rotation turned = rotation::none);
    /// @brief The pixels the shape can touch.
    /// @param out_bounds receives the result
    /// @return false when there is nothing to draw
    bool bounds(srect16* out_bounds) const {
        *out_bounds = m_bounds;
        return m_bounds.x2 >= m_bounds.x1;
    }
    /// @brief Cuts curves finer, for a transform that stretches the shape.
    /// @param scale how far, 16.16
    void scale_steps(uint32_t scale) { m_scale = scale > 65536u ? scale : 65536u; }
    /// @brief Calls sink.line(x0, y0, x1, y1) (24.8) for each edge.
    /// @param sink receives the edges
    template <typename Sink>
    void edges(Sink& sink) const {
        const helpers::raster_sink_ref r = helpers::make_raster_sink(sink);
        walk(&r, nullptr, r.top, r.bottom);
    }
    /// @cond
    // the contours, for strokes (see stroke())
    bool raw_bounds(int32_t* out_x1, int32_t* out_y1, int32_t* out_x2, int32_t* out_y2) const {
        srect16 b;
        if (!bounds(&b)) return false;
        *out_x1 = int32_t(b.x1) * 256;
        *out_y1 = int32_t(b.y1) * 256;
        *out_x2 = (int32_t(b.x2) + 1) * 256;
        *out_y2 = (int32_t(b.y2) + 1) * 256;
        return true;
    }
    void contours(const helpers::stroke_pen_ref& pen, int32_t top, int32_t bottom) const { walk(nullptr, &pen, top, bottom); }
    /// @endcond
};

/// @brief The outlines of laid out text as one edge source: fill it, stroke it
/// with stroke(), clip to it, move it through a matrix, or keep its lines
/// with flatten_edges(). Make it after the font's decoder is initialized: the text
/// is measured here, once, so a global one stays empty. Nothing is held: glyphs stream from the font on every
/// walk, only those in the band the rasterizer is on. Fill it non-zero. It needs a vector font (see status()). The text, its font and
/// the layout must outlive it.
///
///   draw::rasterize(dst, text_edges(bounds, info, layout), paint);
///   draw::rasterize(dst, stroke(text_edges(bounds, info, layout), stroke_style(2)), paint);
///   draw::copy(dst, spoint16(0, 0), photo, copy_mode::blend, clip_to(text_edges(bounds, info, layout)));
///
/// Each walk lays the text out again: a layout with a text_layout_cache
/// helps, and so does flattening. Text streams, but the rasterizer adds up
/// coverage in the draw's cache, and one that can grow asks for enough to do
/// the whole shape at once: hundreds of kilobytes for a paragraph. On a small
/// heap give the cache a limit (32 KB does well), and it's drawn in bands.
class text_edges final {
    text_info m_info;
    const text_layout* m_layout;
    srect16 m_rect;
    srect16 m_bounds;
    uint32_t m_scale;
    gfx_result m_status;
    bool m_any;
    void walk(const helpers::raster_sink_ref* sink, const helpers::stroke_pen_ref* contour, int32_t top, int32_t bottom) const;

   public:
    /// @brief The edges of laid out text.
    /// @param bounds the rectangle to lay it out in (it doesn't clip)
    /// @param info the text (with a vector font)
    /// @param layout how it's laid out
    text_edges(const srect16& bounds, const text_info& info, const text_layout& layout);
    /// @brief Whether it could be laid out.
    /// @return not_supported if the font has no outlines, or the layout's result; the shape is empty unless it's success
    gfx_result status() const { return m_status; }
    /// @brief The pixels the shape can touch.
    /// @param out_bounds receives the result
    /// @return false when there is nothing to draw
    bool bounds(srect16* out_bounds) const {
        *out_bounds = m_bounds;
        return m_any;
    }
    /// @brief Cuts curves finer, for a transform that stretches the shape.
    /// @param scale how far, 16.16
    void scale_steps(uint32_t scale) { m_scale = scale > 65536u ? scale : 65536u; }
    /// @brief Calls sink.line(x0, y0, x1, y1) (24.8) for each edge.
    /// @param sink receives the edges
    template <typename Sink>
    void edges(Sink& sink) const {
        const helpers::raster_sink_ref r = helpers::make_raster_sink(sink);
        walk(&r, nullptr, r.top, r.bottom);
    }
    /// @cond
    // the contours, for strokes (see stroke())
    bool raw_bounds(int32_t* out_x1, int32_t* out_y1, int32_t* out_x2, int32_t* out_y2) const {
        srect16 b;
        if (!bounds(&b)) return false;
        *out_x1 = int32_t(b.x1) * 256;
        *out_y1 = int32_t(b.y1) * 256;
        *out_x2 = (int32_t(b.x2) + 1) * 256;
        *out_y2 = (int32_t(b.y2) + 1) * 256;
        return true;
    }
    void contours(const helpers::stroke_pen_ref& pen, int32_t top, int32_t bottom) const { walk(nullptr, &pen, top, bottom); }
    /// @endcond
};
/// @brief The stroke of text's outlines as an edge source, for rasterize(),
/// clip_to(), transform() or flatten_edges(). Fill it non-zero.
/// @param text the text; what it needs must outlive the result, and so must a dash array
/// @param style the width, caps, joins and dashes
/// @return the stroke
inline stroke_edges<text_edges> stroke(const text_edges& text, const stroke_style& style) { return stroke_edges<text_edges>(text, helpers::stroke_params(style)); }
/// @brief The stroke of a glyph's outline as an edge source.
/// @param glyph the glyph; its font must outlive the result, and so must a dash array
/// @param style the width, caps, joins and dashes
/// @return the stroke
inline stroke_edges<glyph_edges> stroke(const glyph_edges& glyph, const stroke_style& style) { return stroke_edges<glyph_edges>(glyph, helpers::stroke_params(style)); }
}  // namespace gfx
#endif  // GFX_VECTOR_FONT_HPP
