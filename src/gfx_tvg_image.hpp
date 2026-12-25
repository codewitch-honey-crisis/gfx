#ifndef GFX_TVG_IMAGE_HPP
#define GFX_TVG_IMAGE_HPP
/// @file gfx_tvg_image.hpp
/// TinyVG images.
#include "gfx_vector_image.hpp"
namespace gfx {
/// @brief Reads TinyVG 1.0 images (https://tinyvg.tech): every command, 8, 16 and 32-bit
/// coordinates at every scale, and every color format but the custom one.
///
/// Coordinates stay in fixed point from the file to the rasterizer: exact for scales
/// up to 1/256, which is what a geometry holds, and for finer ones as far as the
/// picture's size leaves room. Gradients blend their colors as they're
/// stored, as gfx's own do, where TinyVG asks for linear light. A path whose line
/// width changes along the way is stroked in pieces, each at its own width.
///
/// A draw takes about 1 KB, 4 bytes for each color in the file's table, and 4 for each
/// coordinate of the biggest shape.
class tvg_image_decoder final : public vector_image_decoder {
    struct run;
    stream* m_stream;
    allocator* m_alloc;
    size16 m_size;
    uint8_t m_scale;      // the fraction bits in a coordinate
    uint8_t m_colors;     // the color format
    uint8_t m_bytes;      // in a coordinate
    uint8_t m_doublings;

   public:
    /// @brief A decoder over a stream that can read and seek.
    /// @param source the stream (it must outlive the decoder)
    /// @param alloc where its memory comes from during a draw
    explicit tvg_image_decoder(stream& source, allocator& alloc = default_allocator())
        : m_stream(&source), m_alloc(&alloc), m_size(0, 0), m_scale(0), m_colors(0), m_bytes(0), m_doublings(0) {}
    /// @brief Not copyable.
    tvg_image_decoder(const tvg_image_decoder&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    tvg_image_decoder& operator=(const tvg_image_decoder&) = delete;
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
    /// @brief How many times its shapes' coordinates are doubled, to keep fractions finer
    /// than a geometry's 1/256: they're 2^n times those of dimensions().
    /// @return how many times
    unsigned doublings() const override { return m_doublings; }
    /// @brief Decodes the picture.
    /// @param sink receives its shapes
    /// @return the result
    [[nodiscard]] gfx_result decode(vector_image_sink& sink) const override;
};
}  // namespace gfx
#endif  // GFX_TVG_IMAGE_HPP
