#ifndef GFX_PNG_IMAGE_HPP
#define GFX_PNG_IMAGE_HPP
/// @file gfx_png_image.hpp
/// PNG images.
#include "gfx_image.hpp"
namespace gfx {
/// @brief Reads PNG images: every color type and depth, transparency and
/// interlacing. 16-bit channels are cut to 8. Color profiles, gamma and
/// checksums are ignored, and an animated PNG is its still picture.
///
/// A draw takes about 4 KB for tables, two rows of the file, and DEFLATE's
/// window: 32 KB for most pictures, less for small ones (or for files
/// compressed with a smaller window). An interlaced picture can't be given from the top
/// down, so the part being drawn is held whole.
class png_image_decoder final : public raster_image_decoder {
    struct run;
    stream* m_stream;
    allocator* m_alloc;
    size16 m_size;
    uint8_t m_depth, m_type;
    bool m_interlaced, m_keyed;

    unsigned bits_per_pixel() const;
    size_t block_size(uint32_t row, uint32_t out) const;

   public:
    /// @brief A decoder over a stream that can read and seek.
    /// @param source the stream (it must outlive the decoder)
    /// @param alloc where its memory comes from during a draw
    explicit png_image_decoder(stream& source, allocator& alloc = default_allocator())
        : m_stream(&source), m_alloc(&alloc), m_size(0, 0), m_depth(0), m_type(0), m_interlaced(false), m_keyed(false) {}
    /// @brief Not copyable.
    png_image_decoder(const png_image_decoder&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    png_image_decoder& operator=(const png_image_decoder&) = delete;
    /// @brief Reads the file's headers. Call it before use: until it succeeds, the rest gives nothing.
    /// @return the result: not_supported for a kind of file it can't read
    [[nodiscard]] gfx_result initialize() override;
    /// @brief True once initialize() has succeeded.
    /// @return true once initialize() has succeeded
    bool initialized() const override { return m_size.width != 0; }
    /// @brief Forgets the file, and frees what was kept of it.
    void deinitialize() override { m_size = size16(0, 0); }
    /// @brief Its size in pixels.
    /// @return the size
    size16 dimensions() const override { return m_size; }
    /// @brief What its pixels are.
    /// @return what its pixels are
    pixel_format format() const override;
    /// @brief Decodes the picture, or a window of it.
    /// @param reduction how many times to halve it (at most reductions())
    /// @param window the part that's wanted, in the halved picture
    /// @param sink receives it
    /// @return the result
    [[nodiscard]] gfx_result decode(unsigned reduction, const rect16& window, raster_image_sink& sink) const override;
};
}  // namespace gfx
#endif  // GFX_PNG_IMAGE_HPP
