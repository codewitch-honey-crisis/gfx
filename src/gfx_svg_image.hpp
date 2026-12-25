#ifndef GFX_SVG_IMAGE_HPP
#define GFX_SVG_IMAGE_HPP
/// @file gfx_svg_image.hpp
/// SVG images.
#include <io_lex_source.hpp>

#include "gfx_vector_font.hpp"
#include "gfx_vector_image.hpp"
namespace gfx {
/// @brief A place in a text file: line and column from 1, position (in characters)
/// and byte_position from 0.
using text_location = io::text_location;
/// @cond
namespace helpers {
// what reads embedded files, so that only a program that asks for one links it
// a font for text: outlines, or pictures and what draws those
struct svg_glyph final {
    const font* from;
    int32_t codepoint;
    int32_t x, y, size;  // the pen and the size, 24.8, in the shape's coordinates
};
struct svg_font final {
    const vector_font_decoder* outlines;  // one of these is null, or both
    const font* pictures;
    gfx_result (*draw)(const svg_glyph& glyph, vector_image_sink& sink, const vector_paint& paint, allocator& scratch);
    void* held;  // the opener's own
};
struct svg_fonts final {
    // false for one it can't read
    bool (*open)(stream& in, allocator& alloc, svg_font* out_font, gfx_result* out_result);
    void (*close)(const svg_font& font, allocator& alloc);
};
struct svg_images final {
    // (scratch: for while it's drawn)
    vector_picture* (*open)(stream& in, allocator& alloc, allocator& scratch, gfx_result* out_result);
    void (*close)(vector_picture* picture, allocator& alloc);
};
}  // namespace helpers
/// @endcond
/// @brief Reads SVG images, in one pass over the file for each draw.
///
/// It's a peephole parser: the markup comes 64 bytes at a time, a shape is drawn as
/// its element ends and then forgotten, and text a piece at a time. What it has to
/// remember is what the file refers back to: gradients, clips, style rules and fonts.
/// So those have to come before what uses them, as they do in nearly every file. What a
/// use element names can be anywhere: it's read again from the file for each use.
///
/// It reads:
/// - svg (nested too, though not clipped), g, a, defs, path, rect, circle, ellipse,
///   line, polyline, polygon, linearGradient, radialGradient, clipPath, use, symbol,
///   text, tspan and style
/// - every fill and stroke property, dashes (the first 8 lengths) and transforms
/// - style sheets with tag, .class, #id and tag.class selectors, and style attributes
/// - if they're asked for, fonts embedded with @font-face (see enable_embedded_fonts()
///   and enable_embedded_raster_fonts())
///   and images embedded in image elements (see enable_embedded_images())
///
/// It doesn't read mask, pattern, marker, filter or textPath, or any other file: they're
/// skipped. A group's opacity is applied to each of its shapes. Only the first of a list
/// of x, y, dx or dy places text. Clips don't add up: the innermost one counts. A clip's
/// shapes share the first one's transform, and one in objectBoundingBox units is ignored.
///
/// Nothing is in floating point. Coordinates have 20 fraction bits as they're read, and
/// a shape's are kept as finely as a geometry can for its size in the picture.
///
/// A draw takes about 2 KB, about 200 bytes for each level of nesting, and 4 for each
/// coordinate of the biggest shape and of each clip. Embedded fonts and images are
/// unpacked by the first draw and kept, as they were in the file, until deinitialize(),
/// so the ones after don't read them again. A file with use elements is gone over twice
/// more by the first draw, to find what they name (40 bytes each, kept too), and each
/// use takes about 1 KB while it's drawn.
class svg_image_decoder final : public vector_image_decoder {
    struct run;
    struct face;
    struct photo;
    struct links;
    stream* m_stream;
    allocator* m_alloc;
    allocator* m_embed_alloc;
    const helpers::svg_fonts* m_fonts;    // null: not asked for
    const helpers::svg_fonts* m_raster_fonts;
    const helpers::svg_images* m_images;
    helpers::svg_font m_fallback;
    size16 m_size;
    uint16_t m_dpi;
    bool m_lenient;
    // found by draws, which are const
    mutable face* m_faces;
    mutable photo* m_photos;
    mutable links* m_links;
    mutable bool m_whole;  // a draw has read all of it, so what's embedded is here
    mutable bool m_failed;
    mutable text_location m_location;
    void free_embedded() const;
    void free_links() const;

   public:
    /// @brief A decoder over a stream that can read and seek.
    /// @param source the stream (it must outlive the decoder)
    /// @param alloc where its memory comes from during a draw
    explicit svg_image_decoder(stream& source, allocator& alloc = default_allocator()) : svg_image_decoder(source, alloc, alloc) {}
    /// @brief A decoder with embedded fonts and images in memory of their own.
    /// @param source the stream (it must outlive the decoder)
    /// @param alloc where its memory comes from during a draw
    /// @param embed_allocator where they go, whole: external RAM, say. Reading one can
    ///   take twice its size, or three times if the allocator can't grow a block in place
    svg_image_decoder(stream& source, allocator& alloc, allocator& embed_allocator)
        : m_stream(&source), m_alloc(&alloc), m_embed_alloc(&embed_allocator), m_fonts(nullptr), m_raster_fonts(nullptr), m_images(nullptr), m_fallback(), m_size(0, 0), m_dpi(96), m_lenient(false), m_faces(nullptr), m_photos(nullptr), m_links(nullptr),
          m_whole(false), m_failed(false), m_location() {}
    /// @brief Not copyable.
    svg_image_decoder(const svg_image_decoder&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    svg_image_decoder& operator=(const svg_image_decoder&) = delete;
    /// @brief Frees what it kept.
    ~svg_image_decoder() {
        free_embedded();
        free_links();
    }
    /// @brief Reads the file's headers. Call it before use: until it succeeds, the rest gives nothing.
    /// @return the result: not_supported for a kind of file it can't read
    [[nodiscard]] gfx_result initialize() override;
    /// @brief True once initialize() has succeeded.
    /// @return true once initialize() has succeeded
    bool initialized() const override { return m_size.width != 0; }
    /// @brief Forgets the file, and frees what was kept of it.
    void deinitialize() override;
    /// @brief Its size in pixels.
    /// @return the size
    size16 dimensions() const override { return m_size; }
    /// @brief Decodes the picture.
    /// @param sink receives its shapes
    /// @return the result
    [[nodiscard]] gfx_result decode(vector_image_sink& sink) const override;

    /// @brief Reads the fonts a file has in it: TrueType and OpenType, as base64. Until this
    /// is called they're passed over, and a program that never calls it doesn't link what
    /// reads them. Call it before drawing.
    void enable_embedded_fonts();
    /// @brief Reads raster fonts a file has in it too: .fon, .fnt and .vlw, as base64. It's
    /// apart from enable_embedded_fonts(), so a program can link either, both or neither.
    /// Call it before drawing.
    void enable_embedded_raster_fonts();
    /// @brief Draws the images a file has in it: PNG and JPEG, as base64. Until this is
    /// called they're passed over, and a program that never calls it doesn't link what reads
    /// them. Call it before drawing.
    void enable_embedded_images();
    /// @brief Whether attributes it can't read are left out instead of stopping the draw.
    /// @return true if they're left out
    bool skip_unreadable() const { return m_lenient; }
    /// @brief Sets whether an attribute whose value can't be read is left out, and the
    /// rest of the picture drawn, as browsers do. By default the draw stops there with
    /// invalid_format, which finds mistakes sooner. A path keeps what comes before
    /// the part that can't be read. Set it before initialize().
    ///
    /// Elements it doesn't know, or doesn't support, are passed over either way.
    /// Markup that's broken, or a file that ends early, still stops it.
    /// @param value true to leave them out
    void skip_unreadable(bool value) { m_lenient = value; }
    /// @brief True if the last initialize() or draw came to something it couldn't read.
    /// Its result was invalid_format or not_supported, and what came before has been drawn;
    /// or with skip_unreadable(), that was left out, and the result can be success.
    /// @return true if there's an error_location()
    bool has_error() const { return m_failed; }
    /// @brief Where in the file that was (the first, if there were several): the character it couldn't use, or the start of
    /// the tag or attribute when that's what is wrong.
    /// @return the location (the start of the file if there was no error)
    const text_location& error_location() const { return m_location; }
    /// @brief The font for text whose own isn't in the file. Without one, the file's first
    /// embedded font does, and if there's none the text isn't drawn.
    /// @param value the font's decoder, initialized (it must outlive this decoder)
    void fallback_font(const vector_font_decoder& value) { m_fallback = helpers::svg_font{&value, nullptr, nullptr, nullptr}; }
    /// @brief The same, with any font: a raster_font works as well. Its glyphs take any fill,
    /// clip and transform, but having no outlines they can't be stroked. font-size is the
    /// height of its cell, as a font's size is everywhere in gfx, and it's sharpest where that
    /// comes to one of its own sizes in pixels.
    /// @param value the font (it must outlive this decoder)
    void fallback_font(const font& value);
    /// @brief The pixels in an inch, for lengths in physical units.
    /// @return the pixels in an inch
    uint16_t dpi() const { return m_dpi; }
    /// @brief Sets the pixels in an inch, for lengths in physical units (96 by default,
    /// CSS's). Set it before initialize().
    /// @param value the pixels in an inch
    void dpi(uint16_t value) { m_dpi = value == 0 ? uint16_t(96) : value; }
};
}  // namespace gfx
#endif  // GFX_SVG_IMAGE_HPP
