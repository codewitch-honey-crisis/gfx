#ifndef GFX_IMAGE_HPP
#define GFX_IMAGE_HPP
/// @file gfx_image.hpp
/// Images: what draw::fast_image() and draw::image() draw.
///
/// - An image is what an app passes around. It answers for its size, and it's
///   decoded each time it's drawn: it holds no pixels.
/// - A decoder reads one kind of file from a stream. raster_image takes a
///   raster_image_decoder (png_image_decoder, jpg_image_decoder), and vector_image a
///   vector_image_decoder (tvg_image_decoder; see gfx_vector_image.hpp).
///
/// Each kind of file is a header of its own, so a program only links the ones
/// it names. When a file could be any kind, image::open() opens it as an any_image
/// (gfx_auto_image.hpp), detect_image() says which it is, and auto_image_decoder reads
/// whichever it is.
///
/// initialize() reads a file's headers only, so an image's dimensions() cost
/// little. Decoding goes from the top down, skips what isn't drawn, and stops
/// at the last row that is. Its memory comes from allocators and goes back
/// when the draw ends.
///
/// Nothing here is thread safe: threads need an image, a decoder and a stream
/// each.
#include "gfx_core.hpp"
#include "gfx_memory.hpp"
#include "gfx_positioning.hpp"

namespace gfx {
/// @brief A kind of image file.
enum struct image_format : uint8_t {
    /// @brief Not one of these.
    unknown = 0,
    /// @brief PNG.
    png,
    /// @brief JPEG.
    jpg,
    /// @brief SVG.
    svg,
    /// @brief TinyVG.
    tvg
};
/// @brief Looks at a stream's first bytes for the kind of image it holds.
/// @param source the stream (it must seek; it's left at its start)
/// @return the format, or unknown
image_format detect_image(stream& source);

/// @brief The pixels a raster decoder gives, a byte to a channel.
enum struct pixel_format : uint8_t {
    /// @brief A byte of gray.
    gray8 = 1,
    /// @brief Red, green, blue.
    rgb888 = 3,
    /// @brief Red, green, blue, and alpha that isn't multiplied in.
    rgba8888 = 4
};
/// @brief A piece of a decoded picture.
struct image_block final {
    /// @brief Where it goes in the picture.
    rect16 bounds;
    /// @brief Its top left pixel.
    const uint8_t* data;
    /// @brief The bytes from one row to the next.
    size_t stride;
    /// @brief What its pixels are.
    pixel_format format;
};
/// @brief Takes the pieces of a picture as they're decoded: from the top down,
/// and left to right in each band. A piece can reach outside the window that
/// was asked for.
class raster_image_sink {
   protected:
    ~raster_image_sink() = default;

   public:
    /// @brief A piece of the picture, good until this returns.
    /// @param block the piece
    /// @return anything but success stops the decoding, and is what it returns
    virtual gfx_result block(const image_block& block) = 0;
};

class raster_image_decoder;
class vector_image_decoder;
/// @brief What every image decoder does. initialize() reads the headers, which say how big
/// the picture is. decode() (each kind of decoder has its own) reads the picture and hands it
/// to a sink a piece at a time, as it's too big to hold. It's const, and can be called again.
class image_decoder {
   protected:
    ~image_decoder() = default;

   public:
    /// @brief Reads the file's headers. Call it before use: until it succeeds, the rest gives nothing.
    /// @return the result: not_supported for a kind of file it can't read
    [[nodiscard]] virtual gfx_result initialize() = 0;
    /// @brief True once initialize() has succeeded.
    /// @return true once initialize() has succeeded
    virtual bool initialized() const = 0;
    /// @brief Forgets the file, and frees what was kept of it.
    virtual void deinitialize() = 0;
    /// @brief The picture's size in pixels.
    /// @return the size ({0, 0} before initialize())
    virtual size16 dimensions() const = 0;
    /// @brief The decoder as one for pixels, for raster_image.
    /// @return the decoder, or null if what it reads isn't made of pixels (or, for one that
    ///   has to look first, if it isn't initialized)
    virtual const raster_image_decoder* raster() const { return nullptr; }
    /// @brief The decoder as one for shapes, for vector_image.
    /// @return the decoder, or null if what it reads isn't made of shapes (or, for one that
    ///   has to look first, if it isn't initialized)
    virtual const vector_image_decoder* vector() const { return nullptr; }
};
/// @brief A decoder for images made of pixels.
class raster_image_decoder : public image_decoder {
   protected:
    ~raster_image_decoder() = default;

   public:
    /// @brief The image as a raster image, for its pixels.
    /// @return the image, or null if it isn't made of pixels
    const raster_image_decoder* raster() const final { return this; }
    /// @brief What its pixels are.
    /// @return what its pixels are
    virtual pixel_format format() const = 0;
    /// @brief How many times it can halve the picture as it decodes it, for less
    /// work than decoding it whole. A picture halved n times is dimensions()
    /// divided by 2^n, rounded up.
    /// @return the most halvings (0: it can't)
    virtual unsigned reductions() const { return 0; }
    /// @brief The most rows in its pieces, when several go side by side across the
    /// window. (One as wide as the window can have any number.)
    /// @param reduction how many times it's halved
    /// @return the rows, or 0 if every piece is as wide as the window
    virtual uint16_t block_height(unsigned reduction) const {
        (void)reduction;
        return 0;
    }
    /// @brief Decodes the picture, or a window of it.
    /// @param reduction how many times to halve it (at most reductions())
    /// @param window the part that's wanted, in the halved picture
    /// @param sink receives it
    /// @return the result
    [[nodiscard]] virtual gfx_result decode(unsigned reduction, const rect16& window, raster_image_sink& sink) const = 0;
};

class raster_image;
class any_image;
namespace helpers {
struct shapes_draw;  // (see gfx_draw_image.hpp)
}
/// @brief The base of every image: what draws and controls take.
class image {
   protected:
    image() = default;
    ~image() = default;

   public:
    /// @brief Marks images.
    static constexpr bool is_image = true;
    /// @brief Not copyable.
    image(const image&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    image& operator=(const image&) = delete;
    /// @brief Opens an image of any kind there's a decoder for: png, jpg, svg or tvg. It's defined in
    /// gfx_auto_image.hpp's source, and links all of their decoders.
    ///
    ///     any_image img;
    ///     if (image::open(file, &img) == gfx_result::success) draw::fast_image(dst, spoint16(0, 0), img);
    ///
    /// @param source a stream that can read and seek (it must outlive the image)
    /// @param out_image receives the image (what it held before is closed)
    /// @param alloc where the decoder goes (under 1 KB, until the image is closed), and where a
    ///   draw's memory comes from. It must outlive the image
    /// @return not_supported if it isn't an image there's a decoder for, or the decoder's
    ///   result. Unless it's success the image is left closed
    [[nodiscard]] static gfx_result open(stream& source, any_image* out_image, allocator& alloc = default_allocator());
    /// @brief Opens an image with a decoder of your own, so that only that one is linked, or to
    /// set it up first. The decoder has the stream already.
    ///
    ///     svg_image_decoder svg(file);
    ///     svg.enable_embedded_fonts();
    ///     any_image img;
    ///     gfx_result r = image::open(svg, &img);
    ///
    /// @param decoder the decoder. It's initialized if it hasn't been. It must outlive the image
    /// @param out_image receives the image (what it held before is closed)
    /// @param alloc where a draw's memory comes from. It must outlive the image
    /// @return the decoder's result. Unless it's success the image is left closed
    [[nodiscard]] static gfx_result open(image_decoder& decoder, any_image* out_image, allocator& alloc = default_allocator());
    /// @brief The image's own size in pixels, from its headers.
    /// @return the size ({0, 0} if its decoder isn't initialized)
    virtual size16 dimensions() const = 0;
    /// @brief The image's rectangle, at 0, 0.
    /// @return the rectangle
    rect16 bounds() const { return dimensions().bounds(); }
    /// @brief The image as a raster image, for its pixels.
    /// @return the image, or null if it isn't made of pixels
    virtual const raster_image* raster() const { return nullptr; }
    /// @cond
    // Draws one that's made of shapes. (A virtual, so that only a program with such an
    // image in it links the drawing.)
    virtual gfx_result draw_shapes(const helpers::shapes_draw& draw) const {
        (void)draw;
        return gfx_result::not_supported;
    }
    /// @endcond
};

/// @brief An image made of pixels, at any size. To shrink, it has the decoder halve
/// the picture as far as it can without distorting it, then averages what each pixel covers. It
/// enlarges bilinearly. Either way the picture streams through a few rows.
class raster_image final : public image {
    const raster_image_decoder* m_decoder;
    allocator* m_alloc;
    resample_mode m_interpolation;

   public:
    /// @brief An image over a decoder.
    /// @param decoder the decoder, initialized (it must outlive the image)
    /// @param alloc where the rows for resizing and transforms go, during a draw
    explicit raster_image(const raster_image_decoder& decoder, allocator& alloc = default_allocator())
        : m_decoder(&decoder), m_alloc(&alloc), m_interpolation(resample_mode::automatic) {}
    /// @brief Its size in pixels.
    /// @return the size
    size16 dimensions() const override { return m_decoder->initialized() ? m_decoder->dimensions() : size16(0, 0); }
    /// @brief The image as a raster image, for its pixels.
    /// @return the image, or null if it isn't made of pixels
    const raster_image* raster() const override { return this; }
    /// @brief What its pixels are.
    /// @return what its pixels are
    pixel_format format() const { return m_decoder->format(); }
    /// @brief Where its memory comes from during a draw.
    /// @return the allocator
    allocator& memory() const { return *m_alloc; }
    /// @brief How the image is resized.
    /// @return how the image is resized
    resample_mode interpolation() const { return m_interpolation; }
    /// @brief Sets how the image is resized. nearest keeps hard edges (for pixel
    /// art). The others average shrinking, and are bilinear enlarging.
    /// @param value how
    void interpolation(resample_mode value) { m_interpolation = value; }
    /// @brief The most rows render() gives in pieces narrower than the window.
    /// @param size the size to render at
    /// @return the rows, or 0 if every piece is as wide as the window
    uint16_t block_height(size16 size) const;
    /// @brief Gives the picture at a size, from the top down.
    /// @param size the size in pixels, in any proportion
    /// @param window the part that's wanted, at that size
    /// @param sink receives it
    /// @return the result: out_of_memory if there's no room for the rows it
    ///   resizes through (its own size, and what the decoder halves to, need none)
    [[nodiscard]] gfx_result render(size16 size, const rect16& window, raster_image_sink& sink) const { return render(size, window, sink, m_interpolation); }
    /// @brief render() resized some other way than interpolation() says.
    /// @param size the size in pixels, in any proportion
    /// @param window the part that's wanted, at that size
    /// @param sink receives it
    /// @param how nearest, or anything else for averaging and bilinear
    /// @return the result
    [[nodiscard]] gfx_result render(size16 size, const rect16& window, raster_image_sink& sink, resample_mode how) const;
};
}  // namespace gfx
#endif  // GFX_IMAGE_HPP
