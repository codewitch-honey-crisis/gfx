#ifndef GFX_AUTO_IMAGE_HPP
#define GFX_AUTO_IMAGE_HPP
/// @file gfx_auto_image.hpp
/// Images of a kind that isn't known until they're opened. gfx.hpp includes this, but a
/// program that doesn't use it doesn't pay for it: naming png_image_decoder or
/// svg_image_decoder links that one alone.
///
/// - any_image is an image of any kind. image::open() fills one in from a stream.
/// - auto_image_decoder reads whatever kind of image a stream turns out to hold: it's what
///   image::open() uses. It links every decoder.
/// - auto_raster_image_decoder does it for the kinds made of pixels, PNG and JPEG, and
///   links only those.
#include "gfx_compression.hpp"
#include "gfx_jpg_image.hpp"
#include "gfx_png_image.hpp"
#include "gfx_svg_image.hpp"
#include "gfx_tvg_image.hpp"
namespace gfx {
/// @brief Reads a PNG or a JPEG: whichever the stream turns out to hold. It links both.
class auto_raster_image_decoder final : public raster_image_decoder {
    stream* m_stream;
    allocator* m_alloc;
    raster_image_decoder* m_decoder;
    image_format m_format;
    // room for either. (A union, not bytes with alignas: MSVC warns about the padding, C4324)
    union either {
        png_image_decoder png;
        jpg_image_decoder jpg;
        either() {}
        ~either() {}  // (neither has anything to destroy)
    } m_either;

   public:
    /// @brief A decoder over a stream that can read and seek.
    /// @param source the stream (it must outlive the decoder)
    /// @param alloc where its memory comes from during a draw
    explicit auto_raster_image_decoder(stream& source, allocator& alloc = default_allocator())
        : m_stream(&source), m_alloc(&alloc), m_decoder(nullptr), m_format(image_format::unknown), m_either() {}
    /// @brief Not copyable.
    auto_raster_image_decoder(const auto_raster_image_decoder&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    auto_raster_image_decoder& operator=(const auto_raster_image_decoder&) = delete;
    /// @brief What kind of image the stream holds.
    /// @return the format, once initialize() has looked (even if it couldn't read it)
    image_format file_format() const { return m_format; }
    /// @brief Reads the file's headers. Call it before use: until it succeeds, the rest gives nothing.
    /// @return the result: not_supported for a kind of file it can't read
    [[nodiscard]] gfx_result initialize() override {
        if (initialized()) return gfx_result::success;
        m_format = detect_image(*m_stream);
        if (m_format == image_format::png) m_decoder = new (helpers::place{&m_either.png}) png_image_decoder(*m_stream, *m_alloc);
        else if (m_format == image_format::jpg) m_decoder = new (helpers::place{&m_either.jpg}) jpg_image_decoder(*m_stream, *m_alloc);
        else return gfx_result::not_supported;
        return m_decoder->initialize();
    }
    /// @brief True once initialize() has succeeded.
    /// @return true once initialize() has succeeded
    bool initialized() const override { return m_decoder != nullptr && m_decoder->initialized(); }
    /// @brief Forgets the file, and frees what was kept of it.
    void deinitialize() override { m_decoder = nullptr; }
    /// @brief Its size in pixels.
    /// @return the size
    size16 dimensions() const override { return initialized() ? m_decoder->dimensions() : size16(0, 0); }
    /// @brief What its pixels are.
    /// @return what its pixels are
    pixel_format format() const override { return initialized() ? m_decoder->format() : pixel_format::gray8; }
    /// @brief How many times it can halve the picture as it decodes it, for less
    /// work than decoding it whole. A picture halved n times is dimensions()
    /// divided by 2^n, rounded up.
    /// @return the most halvings (0: it can't)
    unsigned reductions() const override { return initialized() ? m_decoder->reductions() : 0; }
    /// @brief The most rows in its pieces, when several go side by side across the
    /// window. (One as wide as the window can have any number.)
    /// @param reduction how many times it's halved
    /// @return the rows, or 0 if every piece is as wide as the window
    uint16_t block_height(unsigned reduction) const override { return initialized() ? m_decoder->block_height(reduction) : uint16_t(0); }
    /// @brief Decodes the picture, or a window of it.
    /// @param reduction how many times to halve it (at most reductions())
    /// @param window the part that's wanted, in the halved picture
    /// @param sink receives it
    /// @return the result
    [[nodiscard]] gfx_result decode(unsigned reduction, const rect16& window, raster_image_sink& sink) const override {
        return initialized() ? m_decoder->decode(reduction, window, sink) : gfx_result::invalid_state;
    }
};

/// @brief Reads any kind of image there's a decoder for: whichever the stream turns out to
/// hold. It links them all. Once it's initialized, raster() or vector() is the decoder it
/// chose, for a raster_image or a vector_image; an any_image takes this as it is.
class auto_image_decoder final : public image_decoder {
    stream* m_stream;
    allocator* m_alloc;
    image_decoder* m_decoder;
    svg_image_decoder* m_svg;
    image_format m_format;
    bool m_lenient;
    union either {
        png_image_decoder png;
        jpg_image_decoder jpg;
        svg_image_decoder svg;
        tvg_image_decoder tvg;
        either() {}
        ~either() {}  // (deinitialize() does it)
    } m_either;

   public:
    /// @brief A decoder over a stream that can read and seek.
    /// @param source the stream (it must outlive the decoder)
    /// @param alloc where its memory comes from during a draw
    explicit auto_image_decoder(stream& source, allocator& alloc = default_allocator());
    /// @brief Not copyable.
    auto_image_decoder(const auto_image_decoder&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    auto_image_decoder& operator=(const auto_image_decoder&) = delete;
    /// @brief Frees what the decoder kept.
    ~auto_image_decoder() { deinitialize(); }
    /// @brief What kind of image the stream holds.
    /// @return the format, once initialize() has looked (even if it couldn't read it)
    image_format file_format() const { return m_format; }
    /// @brief The svg decoder, to set up what it does (its fonts, say) before the first
    /// draw, or to ask where an error was.
    /// @return the decoder, or null if the stream doesn't hold an svg (or initialize() hasn't looked)
    svg_image_decoder* svg() const { return m_svg; }
    /// @brief Sets svg_image_decoder::skip_unreadable(), for if it's an svg. Call it before initialize().
    /// @param value true to leave out attributes that can't be read
    void skip_unreadable(bool value) { m_lenient = value; }
    /// @brief Reads the file's headers. Call it before use: until it succeeds, the rest gives nothing.
    /// @return the result: not_supported for a kind of file it can't read
    [[nodiscard]] gfx_result initialize() override;
    /// @brief True once initialize() has succeeded.
    /// @return true once initialize() has succeeded
    bool initialized() const override { return m_decoder != nullptr && m_decoder->initialized(); }
    /// @brief Forgets the file, and frees what was kept of it.
    void deinitialize() override;
    /// @brief Its size in pixels.
    /// @return the size
    size16 dimensions() const override { return initialized() ? m_decoder->dimensions() : size16(0, 0); }
    /// @brief The image as a raster image, for its pixels.
    /// @return the image, or null if it isn't made of pixels
    const raster_image_decoder* raster() const override { return initialized() ? m_decoder->raster() : nullptr; }
    /// @brief The decoder as one for shapes, for vector_image.
    /// @return the decoder, or null if what it reads isn't made of shapes (or, for one that
    ///   has to look first, if it isn't initialized)
    const vector_image_decoder* vector() const override { return initialized() ? m_decoder->vector() : nullptr; }
};

/// @brief An image of any kind, to be filled in by image::open(). Until then, and after
/// close(), it's an image with no size, and draws nothing.
///
///     any_image img;
///     if (image::open(file, &img) == gfx_result::success) draw::fast_image(dst, spoint16(0, 0), img);
class any_image final : public image {
    friend class image;
    const image* m_image;
    auto_image_decoder* m_owned;  // null: the caller's
    allocator* m_alloc;
    union either {
        raster_image pixels;
        vector_image shapes;
        either() {}
        ~either() {}  // (neither has anything to destroy)
    } m_either;
    gfx_result set(image_decoder& decoder, allocator& alloc);

   public:
    /// @brief No image.
    any_image();
    /// @brief Closes the image.
    ~any_image() { close(); }
    /// @brief Lets go of the image, and frees the decoder if image::open() made it.
    void close();
    /// @brief True if there's an image.
    /// @return true after an image::open() that succeeded, until close()
    bool is_open() const { return m_image != nullptr; }
    /// @brief The decoder that image::open() made, for what it can say about the file.
    /// @return the decoder, or null if there's no image, or its decoder is your own
    auto_image_decoder* decoder() const { return m_owned; }
    /// @brief Its size in pixels.
    /// @return the size
    size16 dimensions() const override { return m_image != nullptr ? m_image->dimensions() : size16(0, 0); }
    /// @brief The image as a raster image, for its pixels.
    /// @return the image, or null if it isn't made of pixels
    const raster_image* raster() const override { return m_image != nullptr ? m_image->raster() : nullptr; }
    /// @brief Sets how the image is resized, if it's made of pixels (see raster_image::interpolation()).
    /// @param value how
    void interpolation(resample_mode value) {
        if (raster() != nullptr) m_either.pixels.interpolation(value);
    }
    /// @cond
    gfx_result draw_shapes(const helpers::shapes_draw& draw) const override { return m_image != nullptr ? m_image->draw_shapes(draw) : gfx_result::invalid_state; }
    /// @endcond
};
}  // namespace gfx
#endif  // GFX_AUTO_IMAGE_HPP
