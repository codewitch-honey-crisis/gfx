#ifndef GFX_VLW_FONT_HPP
#define GFX_VLW_FONT_HPP
/// @file gfx_vlw_font.hpp
/// VLW fonts: Processing's smooth fonts, as TFT_eSPI uses them.
#include "gfx_font.hpp"
namespace gfx {
/// @brief Reads VLW fonts: one size, with 256 levels of coverage.
class vlw_font_decoder final : public raster_font_decoder {
    // where the scan for a glyph starts, every k_step glyphs
    struct mark final {
        int32_t codepoint;
        uint32_t data;
    };
    static constexpr uint32_t k_step = 16;
    stream* m_stream;
    allocator* m_alloc;
    mark* m_marks;
    uint32_t m_count;  // glyphs
    raster_strike m_info;
    bool m_sorted;
    int16_t m_space;

    size_t marks() const { return size_t((m_count + k_step - 1) / k_step); }

   public:
    /// @brief A decoder over a stream that can read and seek.
    /// @param source the stream (it must outlive the decoder)
    /// @param alloc where its lookup table goes (8 bytes for every 16 glyphs)
    explicit vlw_font_decoder(stream& source, allocator& alloc = default_allocator())
        : m_stream(&source), m_alloc(&alloc), m_marks(nullptr), m_count(0), m_info(), m_sorted(true), m_space(0) {}
    /// @brief Not copyable.
    vlw_font_decoder(const vlw_font_decoder&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    vlw_font_decoder& operator=(const vlw_font_decoder&) = delete;
    /// @brief Frees its table.
    ~vlw_font_decoder() { deinitialize(); }
    /// @brief Reads the file's headers. Call it before use: until it succeeds, the rest gives nothing.
    /// @return the result: not_supported for a kind of file it can't read
    [[nodiscard]] gfx_result initialize() override;
    /// @brief True once initialize() has succeeded.
    /// @return true once initialize() has succeeded
    bool initialized() const override { return m_marks != nullptr; }
    /// @brief Forgets the file, and frees what was kept of it.
    void deinitialize() override;
    /// @brief How many strikes (sizes) the file holds.
    /// @return the number of strikes
    size_t strikes() const override { return initialized() ? 1 : 0; }
    /// @brief Describes a strike.
    /// @param index which strike (below strikes())
    /// @return the strike
    raster_strike strike(size_t index) const override {
        (void)index;
        return m_info;
    }
    /// @brief Finds a glyph.
    /// @param strike which strike
    /// @param codepoint the Unicode codepoint
    /// @param out_glyph receives the glyph
    /// @return invalid_argument if the strike doesn't have it
    gfx_result glyph(size_t strike, int32_t codepoint, raster_glyph* out_glyph) const override;
    /// @brief The glyph drawn for codepoints a strike doesn't have.
    /// @param strike which strike
    /// @param out_glyph receives the glyph
    /// @return the result
    gfx_result default_glyph(size_t strike, raster_glyph* out_glyph) const override;
    /// @brief Decodes a glyph's picture, or part of it, into a buffer: packed coverage at the strike's
    /// depth, most significant bit first, each row starting on a byte.
    /// @param strike which strike
    /// @param glyph the glyph, from glyph() or default_glyph()
    /// @param window the part to read; its left edge must fall on a byte
    /// @param out_rows receives the rows
    /// @param stride the bytes from one row to the next in out_rows
    /// @return the result
    gfx_result decode(size_t strike, const raster_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const override;
};
}  // namespace gfx
#endif  // GFX_VLW_FONT_HPP
