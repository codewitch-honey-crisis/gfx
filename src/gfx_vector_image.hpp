#ifndef GFX_VECTOR_IMAGE_HPP
#define GFX_VECTOR_IMAGE_HPP
/// @file gfx_vector_image.hpp
/// Images made of shapes: vector_image, over a vector_image_decoder
/// (tvg_image_decoder, svg_image_decoder).
///
/// A decoder reads its file once for each draw and hands over a shape at a time,
/// which is drawn and forgotten, so a picture's memory is its biggest shape's and
/// not its own. draw::fast_image() and draw::image() draw one as they do any other
/// image, always anti-aliased: at any size it's drawn from its outlines, not
/// resampled.
///
/// The drawing isn't a template, so there's one copy of it however many kinds of
/// destination there are, and a program that never names vector_image doesn't link it.
#include "gfx_draw_cache.hpp"
#include "gfx_draw_paint.hpp"
#include "gfx_draw_stroke.hpp"
#include "gfx_geometry.hpp"
#include "gfx_image.hpp"

/// @brief The most memory a vector image takes to rasterize in when the draw isn't
/// given a cache, in bytes. Bigger shapes are drawn in bands within it.
#ifndef GFX_VECTOR_IMAGE_CACHE_SIZE
#ifdef __AVR__
#define GFX_VECTOR_IMAGE_CACHE_SIZE 1024
#else
#define GFX_VECTOR_IMAGE_CACHE_SIZE 16384
#endif
#endif

namespace gfx {
/// @brief What a vector image's shape is filled or stroked with: a color or a gradient,
/// in the shape's coordinates.
struct vector_paint final {
    /// @brief The color, when there's no gradient.
    rgba_pixel<32> color;
    /// @brief A linear gradient, or null.
    const linear_gradient<rgba_pixel<32>>* linear;
    /// @brief A radial gradient, or null.
    const radial_gradient<rgba_pixel<32>>* radial;
    /// @brief One color.
    /// @param value the color
    explicit vector_paint(rgba_pixel<32> value) : color(value), linear(nullptr), radial(nullptr) {}
    /// @brief A linear gradient.
    /// @param value the gradient (it and its stops must last until the shape is drawn)
    explicit vector_paint(const linear_gradient<rgba_pixel<32>>& value) : color(), linear(&value), radial(nullptr) {}
    /// @brief A radial gradient.
    /// @param value the gradient (it and its stops must last until the shape is drawn)
    explicit vector_paint(const radial_gradient<rgba_pixel<32>>& value) : color(), linear(nullptr), radial(&value) {}
};
namespace helpers {
struct picture_draw;  // (see gfx_draw_image.hpp)
}
/// @brief A picture made of pixels, inside a vector image.
class vector_picture {
   protected:
    ~vector_picture() = default;

   public:
    /// @brief Its size in pixels.
    /// @return the size
    virtual size16 dimensions() const = 0;
    /// @brief Gives it at a size, from the top down (see raster_image::render()).
    /// @param size the size in pixels, in any proportion
    /// @param window the part that's wanted, at that size
    /// @param sink receives it
    /// @return the result
    virtual gfx_result render(size16 size, const rect16& window, raster_image_sink& sink) const = 0;
    /// @cond
    // draws it through any transform (its own, so that only what has pictures links it)
    virtual gfx_result draw_through(const helpers::picture_draw& draw) const = 0;
    /// @endcond
};
/// @brief Something drawn as coverage and not as an outline, inside a vector image: a
/// raster font's glyph.
class vector_mask {
   protected:
    ~vector_mask() = default;

   public:
    /// @brief Gets ready to be drawn.
    /// @param xform the coordinates it's in to the destination's
    /// @param out_area receives the pixels it can touch (left empty, x2 below x1, for none)
    /// @return the result
    virtual gfx_result place(const matrix& xform, srect16* out_area) = 0;
    /// @brief Multiplies a run of coverage by its own.
    /// @param x the first pixel, on the destination
    /// @param y the row
    /// @param count how many
    /// @param in_out_coverage the coverage, 0 to 255 for each
    virtual void apply(int x, int y, int count, uint8_t* in_out_coverage) const = 0;
};
/// @brief Takes a vector image's shapes as they're read, from the back to the front.
/// Anything but success stops the decoding, and is what it returns.
class vector_image_sink {
   protected:
    ~vector_image_sink() = default;

   public:
    /// @brief Moves the shapes from here on, and their gradients and strokes. Until it's
    /// called, their coordinates are the picture's.
    /// @param value the shapes' coordinates to the picture's
    /// @param doublings how many times a, b, c and d have been doubled, to keep more of a
    ///   small scale than 16.16 does (up to 23)
    virtual void transform(const matrix& value, unsigned doublings = 0) = 0;
    /// @brief Cuts off what comes after this outside a shape, instead of the last one.
    /// @param shape the shape, where transform() has it now (it must last until the next
    ///   call), or null for no clip. An upright rectangle is cut at whole pixels, and costs nothing
    /// @param rule how its overlaps are decided
    /// @return the result: not_supported if the image is being drawn through a shape
    ///   already and this isn't an upright rectangle
    virtual gfx_result clip(const geometry* shape, fill_rule rule) = 0;
    /// @brief A picture, from 0, 0 to its size where transform() has them. Upright or at a
    /// quarter turn it lands on whole pixels; through any other transform it's sampled.
    /// @param picture the picture
    /// @param from the top left of the part that shows, in its own pixels
    /// @param to the bottom right corner of that part
    /// @param opacity how opaque it is
    /// @return the result
    virtual gfx_result picture(const vector_picture& picture, const coord_point& from, const coord_point& to, uint8_t opacity) = 0;
    /// @brief Fills a mask, where transform() has it.
    /// @param mask the mask
    /// @param paint what fills it, in the same coordinates as a shape's would be
    /// @return the result
    virtual gfx_result mask(vector_mask& mask, const vector_paint& paint) = 0;
    /// @brief A filled shape, good until this returns.
    /// @param shape the shape
    /// @param paint what fills it
    /// @param rule how its overlaps are decided
    /// @return the result
    virtual gfx_result fill(const geometry& shape, const vector_paint& paint, fill_rule rule) = 0;
    /// @brief A stroked shape, good until this returns.
    /// @param shape the shape
    /// @param paint what it's stroked with
    /// @param style the stroke. A width of 0 is the thinnest line that shows: a pixel, at any scale
    /// @return the result
    virtual gfx_result stroke(const geometry& shape, const vector_paint& paint, const stroke_style& style) = 0;
};
/// @brief A decoder for images made of shapes.
class vector_image_decoder : public image_decoder {
   protected:
    ~vector_image_decoder() = default;

   public:
    /// @brief The decoder as one for shapes, for vector_image.
    /// @return the decoder, or null if what it reads isn't made of shapes (or, for one that
    ///   has to look first, if it isn't initialized)
    const vector_image_decoder* vector() const final { return this; }
    /// @brief How many times its shapes' coordinates are doubled, to keep fractions finer
    /// than a geometry's 1/256: they're 2^n times those of dimensions().
    /// @return how many times
    virtual unsigned doublings() const { return 0; }
    /// @brief Decodes the picture.
    /// @param sink receives its shapes
    /// @return the result
    [[nodiscard]] virtual gfx_result decode(vector_image_sink& sink) const = 0;
};
/// @brief An image made of shapes, sharp at any size.
///
/// What it draws outside its own bounds is cut off at them when it's upright, and at
/// the box around them when it's rotated or skewed.
class vector_image final : public image {
    const vector_image_decoder* m_decoder;
    allocator* m_alloc;

   public:
    /// @brief An image over a decoder.
    /// @param decoder the decoder, initialized (it must outlive the image)
    /// @param alloc where a draw's memory comes from: under 1 KB, and
    ///   GFX_VECTOR_IMAGE_CACHE_SIZE at most when the draw has no cache of its own
    explicit vector_image(const vector_image_decoder& decoder, allocator& alloc = default_allocator()) : m_decoder(&decoder), m_alloc(&alloc) {}
    /// @brief Its size in pixels.
    /// @return the size
    size16 dimensions() const override { return m_decoder->initialized() ? m_decoder->dimensions() : size16(0, 0); }
    /// @brief The decoder.
    /// @return the decoder
    const vector_image_decoder& decoder() const { return *m_decoder; }
    /// @cond
    gfx_result draw_shapes(const helpers::shapes_draw& draw) const override;
    /// @endcond
};
}  // namespace gfx
#endif  // GFX_VECTOR_IMAGE_HPP
