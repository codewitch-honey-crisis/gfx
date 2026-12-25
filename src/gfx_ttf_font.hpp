#ifndef GFX_TTF_FONT_HPP
#define GFX_TTF_FONT_HPP
/// @file gfx_ttf_font.hpp
/// TrueType and OpenType fonts: .ttf, .otf and .ttc files.
#include "gfx_vector_font.hpp"
namespace gfx {
/// @brief Reads TrueType and OpenType fonts, with TrueType (glyf) or PostScript
/// (CFF) outlines. Everything is read from the stream as it's asked for, through
/// small stack buffers: the only memory it takes is a short list of the
/// font's kerning tables.
///
/// Kerning comes from the font's GPOS "kern" feature, or its kern table when it
/// has none. There's no hinting, and a variable font draws as its default.
/// Text isn't shaped: no ligatures, and no joined or reordered scripts.
class ttf_font_decoder final : public vector_font_decoder {
    struct table final {
        uint32_t offset, size;
    };
    // a CFF INDEX: a list of variable sized objects
    struct cff_index final {
        uint32_t offsets, data;  // where they are; object 0 starts at data + 1
        uint16_t count;
        uint8_t offset_size;
    };
    // a pair adjustment subtable, and which lookup it's in
    struct pair_table final {
        uint32_t offset;
        uint16_t lookup;
    };
    struct cff_run;
    struct cff_cursor;
    // (glyf isn't a typo: 'glyf' is the tag, in the TrueType spec, of the table of outlines)
    struct glyf_cursor;
    struct placing;

    stream* m_stream;
    allocator* m_alloc;
    pair_table* m_pairs;
    size_t m_pair_count;
    size_t m_font_index;
    vector_font_metrics m_metrics;
    table m_loca, m_glyf, m_hmtx, m_cmap, m_kern;
    uint32_t m_glyphs;
    uint16_t m_advances;  // in hmtx
    uint16_t m_cmap_format;
    bool m_long_loca, m_cff, m_symbol, m_ascii, m_cid;
    bool m_ready;
    uint32_t m_cff_base, m_fd_select;
    cff_index m_chars, m_global, m_local, m_fonts;

    bool read_at(uint32_t position, void* out, size_t size) const;
    uint16_t u16(uint32_t position) const;
    uint32_t u32(uint32_t position) const;
    table find(uint32_t directory, uint32_t tag) const;
    bool choose_cmap(const table& t);
    uint32_t lookup(uint32_t codepoint) const;
    gfx_result find_pairs(const table& gpos);
    gfx_result add_pairs(uint32_t lookup, uint16_t id, size_t* capacity);
    int32_t coverage(uint32_t offset, uint32_t glyph) const;
    uint32_t glyph_class(uint32_t offset, uint32_t glyph) const;
    bool pair(uint32_t offset, uint32_t left, uint32_t right, int32_t* out_values) const;

    int16_t bearing(uint32_t index) const;
    bool locate(uint32_t index, uint32_t* out_offset, uint32_t* out_size) const;
    bool glyf_outline(uint32_t index, const placing& at, int depth, int* budget, vector_outline_sink& sink, gfx_result* result) const;
    bool glyf_parts(uint32_t p, uint32_t end, const placing& at, int depth, int* budget, vector_outline_sink& sink, gfx_result* result) const;
    uint32_t glyf_part(uint32_t p, uint32_t end, const placing& at, uint16_t* out_part, placing* out_to, bool* out_more, gfx_result* result) const;
    bool glyf_lists(uint32_t first_flag, uint32_t end, uint32_t points, uint32_t* out_x, uint32_t* out_y) const;
    bool glyf_simple(uint32_t position, uint32_t end, int contours, const placing& at, vector_outline_sink& sink, gfx_result* result) const;

    bool read_index(uint32_t position, cff_index* out_index, uint32_t* out_end) const;
    bool object(const cff_index& index, uint32_t i, uint32_t* out_offset, uint32_t* out_size) const;
    bool dict(uint32_t offset, uint32_t size, uint16_t key, int32_t* out_values, int* in_out_count) const;
    void private_subrs(uint32_t offset, uint32_t size, cff_index* out_index) const;
    gfx_result open_cff(const table& t);
    bool cff_outline(cff_run& run, uint32_t offset, uint32_t size, int depth) const;
    gfx_result cff_glyph(uint32_t index, vector_outline_sink& sink) const;

   public:
    /// @brief A decoder over a stream that can read and seek.
    /// @param source the stream (it must outlive the decoder)
    /// @param font_index which font, in a collection (.ttc)
    /// @param alloc where its list of kerning tables goes (8 bytes each, usually a few)
    explicit ttf_font_decoder(stream& source, size_t font_index = 0, allocator& alloc = default_allocator());
    /// @brief Not copyable.
    ttf_font_decoder(const ttf_font_decoder&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    ttf_font_decoder& operator=(const ttf_font_decoder&) = delete;
    /// @brief Frees its list.
    ~ttf_font_decoder() { deinitialize(); }
    /// @brief Reads the file's headers. Call it before use: until it succeeds, the rest gives nothing.
    /// @return the result: not_supported for a kind of file it can't read
    [[nodiscard]] gfx_result initialize() override;
    /// @brief True once initialize() has succeeded.
    /// @return true once initialize() has succeeded
    bool initialized() const override { return m_ready; }
    /// @brief Forgets the file, and frees what was kept of it.
    void deinitialize() override;
    /// @brief The font's measurements.
    /// @return the measurements
    vector_font_metrics metrics() const override { return m_metrics; }
    /// @brief The glyph for a codepoint.
    /// @param codepoint the Unicode codepoint
    /// @return the glyph's index (0, the font's "missing" glyph, if it has none)
    uint32_t index(int32_t codepoint) const override;
    /// @brief Measures a glyph.
    /// @param index the glyph
    /// @param out_glyph receives the measurements
    /// @return the result
    gfx_result glyph(uint32_t index, vector_glyph* out_glyph) const override;
    /// @brief How much closer (negative) or farther two glyphs sit than their advances say.
    /// @param left the glyph on the left
    /// @param right the glyph after it
    /// @return the difference in font units
    int32_t kern(uint32_t left, uint32_t right) const override;
    /// @brief Decodes a glyph's outline.
    /// @param index the glyph
    /// @param sink receives it
    /// @return the result (success if the sink stopped it)
    gfx_result decode(uint32_t index, vector_outline_sink& sink) const override;
    /// @brief How many glyphs the font has.
    /// @return the number of glyphs
    uint32_t glyphs() const { return m_glyphs; }
};
}  // namespace gfx
#endif  // GFX_TTF_FONT_HPP
