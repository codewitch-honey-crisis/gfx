#ifndef GFX_TEXT_HPP
#define GFX_TEXT_HPP
/// @file gfx_text.hpp
/// Text and how it's laid out: text_info says what to write and in which
/// font, a text_layout decides where each glyph goes. draw::fast_text() and
/// draw::text() (gfx_draw_text.hpp) take both.
#include "gfx_font.hpp"
namespace gfx {
/// @brief The space to leave inside each edge of a rectangle.
using margins16 = rect16;
/// @brief The space to leave inside each edge of a rectangle (negative reaches outside it).
using smargins16 = srect16;
/// @brief Where text sits in its rectangle.
enum struct text_justify : uint8_t {
    /// @brief Top, left.
    top_left,
    /// @brief Top, each line centered.
    top_center,
    /// @brief Top, right.
    top_right,
    /// @brief Halfway down, left.
    center_left,
    /// @brief Halfway down, each line centered.
    center,
    /// @brief Halfway down, right.
    center_right,
    /// @brief Bottom, left.
    bottom_left,
    /// @brief Bottom, each line centered.
    bottom_center,
    /// @brief Bottom, right.
    bottom_right
};
/// @brief How lines too long for the rectangle are broken.
enum struct text_wrap : uint8_t {
    /// @brief They aren't.
    none,
    /// @brief At the last character that fits.
    character,
    /// @brief After the last word that fits (a word too long for a line breaks at a character).
    word
};

/// @brief Some text and the font it's in. It holds pointers: the text and the
/// font must outlive it.
struct text_info final {
    /// @brief The text, encoded.
    const void* text;
    /// @brief Its length in bytes.
    size_t text_byte_count;
    /// @brief The font.
    const font* text_font;
    /// @brief The font's size in pixels. 0 lets the layout choose: the largest size that fits.
    fixed24_8 font_size;
    /// @brief How the text is encoded.
    const text_encoder* encoding;

    /// @brief No text.
    text_info() : text(nullptr), text_byte_count(0), text_font(nullptr), font_size(), encoding(&text_encoding::utf8) {}
    /// @brief Text of a known length.
    /// @param text_ the text
    /// @param byte_count its length in bytes
    /// @param font_ the font
    /// @param size the font's size in pixels: any number (0: the largest that fits)
    /// @param encoding_ how it's encoded
    text_info(const void* text_, size_t byte_count, const font& font_, coord size = 0, const text_encoder& encoding_ = text_encoding::utf8)
        : text(text_), text_byte_count(byte_count), text_font(&font_), font_size(size), encoding(&encoding_) {}
    /// @brief Null-terminated text.
    /// @param text_ the text
    /// @param font_ the font
    /// @param size the font's size in pixels: any number (0: the largest that fits)
    /// @param encoding_ how it's encoded
    text_info(const char* text_, const font& font_, coord size = 0, const text_encoder& encoding_ = text_encoding::utf8)
        : text(text_), text_byte_count(0), text_font(&font_), font_size(size), encoding(&encoding_) {
        set_text(text_);
    }
    /// @brief Changes the text.
    /// @param value the new text, null-terminated, or null for none
    void set_text(const char* value) {
        text = value;
        text_byte_count = value != nullptr && encoding != nullptr ? encoding->byte_length(value) : 0;
    }
    /// @brief Changes the size.
    /// @param size the size in pixels: any number (0: the largest that fits)
    void set_font_size(coord size) { font_size = size; }
};

/// @brief A glyph a layout has placed.
struct text_glyph final {
    /// @brief The glyph.
    font_glyph glyph;
    /// @brief The codepoint it stands for.
    int32_t codepoint;
    /// @brief Where that codepoint starts in the text, in bytes.
    size_t position;
    /// @brief The top left of the glyph's picture, as it's turned, on the destination.
    spoint16 location;
    /// @brief How it's turned.
    rotation turned;
    /// @brief The pen on the baseline before it's rounded to whole pixels, on the destination.
    pointfx pen;
};
/// @brief Receives a layout's glyphs, in order. Anything but success stops the layout, which returns it.
using text_glyph_callback = gfx_result (*)(const text_glyph& glyph, void* state);

/// @brief A line that a layout has broken text into: what text_layout::lines() finds. Positions are bytes from the start of the text.
struct text_line final {
    /// @brief Which line it is, from 0.
    size_t index;
    /// @brief Where it starts.
    size_t start;
    /// @brief The end of what's written on it. The spaces or the newline that it was broken at come after this.
    size_t end;
    /// @brief Where the next line starts, or the end of the text.
    size_t next;
    /// @brief How far along the rectangle it begins, in pixels: more than 0 if it's centered or right justified.
    fixed24_8 left;
    /// @brief Its width in pixels, without any spaces at its end.
    fixed24_8 width;
    /// @brief True if there's another line after it.
    bool more;
    /// @brief True if it was broken in the middle of a word.
    bool split;
};
/// @brief Receives a layout's lines, in order. Anything but success stops the layout, which returns it.
using text_line_callback = gfx_result (*)(const text_line& line, void* state);

/// @brief Decides where text goes. Derive from it for a layout of your own:
/// every draw takes any text_layout.
class text_layout {
   protected:
    ~text_layout() = default;

   public:
    /// @brief Places text, a glyph at a time.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param callback receives each glyph
    /// @param state passed to callback
    /// @return the result
    virtual gfx_result layout(const text_info& info, const srect16& bounds, text_glyph_callback callback, void* state) const = 0;
    /// @brief layout() for a draw that only shows part of the destination, as each strip of
    /// a back buffer does. Glyphs wholly outside visible may be left out, so a layout can
    /// skip the lines there. By default nothing is.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param visible the part of the destination that shows
    /// @param callback receives each glyph
    /// @param state passed to callback
    /// @return the result
    virtual gfx_result layout_visible(const text_info& info, const srect16& bounds, const srect16& visible, text_glyph_callback callback, void* state) const {
        (void)visible;
        return layout(info, bounds, callback, state);
    }
    /// @brief Measures text: the smallest rectangle around its lines, where they'd be written.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param out_area receives the area
    /// @param out_font_size receives the font size the text would be drawn at, in pixels, if not null: the size that text_info asks for, or the one the layout chose when it asks for 0 (the largest that fits). It's not how much room the text takes: that's out_area
    /// @return the result; canceled if there's nothing to write
    virtual gfx_result measure(const text_info& info, const srect16& bounds, srect16* out_area, fixed24_8* out_font_size = nullptr) const = 0;

    /// @brief Finds the lines that text is broken into, from the top. It's for editing text, and for whatever else has to know what's
    /// where. No text at all is one empty line. How many lines fit in the rectangle doesn't matter, so its height isn't used (but
    /// for a font size of 0).
    ///
    /// Each line is laid out from its own start, whatever was before it, so a long text can be taken up again from any line's start.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param callback receives each line
    /// @param state passed to callback
    /// @return the result; not_supported from a layout that can't say, as one of an app's own can't unless it overrides this
    virtual gfx_result lines(const text_info& info, const srect16& bounds, text_line_callback callback, void* state) const {
        (void)info, (void)bounds, (void)callback, (void)state;
        return gfx_result::not_supported;
    }
    /// @brief How far along its line a position in the text is: where a caret goes.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param line the line, from lines()
    /// @param position the position in bytes, from line.start to line.next. It has to be where a character starts, or the end
    /// @param out_offset receives the distance in pixels from the start of the rectangle, inside the margins, the way that the text reads
    /// @return the result; not_supported from a layout that can't say
    virtual gfx_result offset_at(const text_info& info, const srect16& bounds, const text_line& line, size_t position, fixed24_8* out_offset) const {
        (void)info, (void)bounds, (void)line, (void)position, (void)out_offset;
        return gfx_result::not_supported;
    }
    /// @brief The place between two characters of a line that's nearest to a point: where a touch puts a caret.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param line the line, from lines()
    /// @param offset how far along the line the point is, as offset_at() gives it
    /// @param out_position receives the position in bytes, from line.start to line.end
    /// @return the result; not_supported from a layout that can't say
    virtual gfx_result position_at(const text_info& info, const srect16& bounds, const text_line& line, fixed24_8 offset, size_t* out_position) const {
        (void)info, (void)bounds, (void)line, (void)offset, (void)out_position;
        return gfx_result::not_supported;
    }
};

/// @brief Remembers what a font said about glyphs, so a layout that goes over
/// the text more than once doesn't go back to the font. It holds a fixed
/// number, each new one replacing whichever had its place, and can be shared
/// by any layouts and fonts. Not thread safe.
class text_layout_cache final {
    struct slot final {
        uint32_t font;
        int32_t size, codepoint;
        font_glyph glyph;
    };
    // two codepoints (21 bits each) with 22 bits of the font and size: 12 bytes, so more of
    // them fit. Text has more pairs than letters
    struct pair final {
        uint32_t a, b;
        fixed24_8 kern;
    };
    static constexpr size_t ways = 3;  // places a pair can be
    allocator* m_alloc;
    slot* m_slots;
    pair* m_pairs;  // ways times as many, once there's a font that kerns
    size_t m_count;
    fixed24_8 kern(const font& f, const font_glyph& glyph, int32_t codepoint, int32_t next_codepoint);

   public:
    /// @brief An empty cache. It takes its memory when it's first used.
    /// @param slots how many glyphs to hold, rounded up to a power of two (about 60 bytes each,
    /// and 36 more for the pairs of a font with kerning)
    /// @param alloc where its memory comes from (it must outlive the cache)
    explicit text_layout_cache(size_t slots = 64, allocator& alloc = default_allocator());
    /// @brief Not copyable.
    text_layout_cache(const text_layout_cache&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    text_layout_cache& operator=(const text_layout_cache&) = delete;
    /// @brief Gives back its memory.
    ~text_layout_cache() { clear(true); }
    /// @brief A font's glyph, from memory or from the font.
    /// @param f the font
    /// @param size the size in pixels
    /// @param codepoint the codepoint
    /// @param next_codepoint the one after it (0: none)
    /// @param out_glyph receives the glyph
    /// @return the font's result
    gfx_result glyph(const font& f, fixed24_8 size, int32_t codepoint, int32_t next_codepoint, font_glyph* out_glyph);
    /// @brief Forgets everything. Its memory is kept, for what's next, unless you say.
    /// @param release true to give back the memory taken from the allocator too
    void clear(bool release = false);
};

/// @brief Left to right lines from the top down, broken, justified and turned
/// by quarter turns as asked. Newlines, carriage returns and tabs work as
/// expected. Set it up once and use it for any text:
///
///   default_text_layout centered(text_justify::center);
///   centered.margins = {4, 2, 4, 2};
///
/// A turned layout reads in the direction it's turned: under rotate90 the lines
/// run down and stack to the left, and "left" is the top.
class default_text_layout final : public text_layout {
    struct frame;
    struct line;
    frame make_frame(const text_info& info, const srect16& bounds) const;
    gfx_result get(const frame& f, int32_t codepoint, int32_t next, font_glyph* out_glyph) const;
    gfx_result next_line(const frame& f, size_t start, line* out_line) const;
    gfx_result extent(const frame& f, int32_t* out_width, uint32_t* out_lines, bool* out_split) const;
    gfx_result prepare(frame* f) const;
    gfx_result place(const text_info& info, const srect16& bounds, const srect16* visible, text_glyph_callback callback, void* state) const;
    template <typename Visit>
    gfx_result walk(const frame& f, const text_line& on, size_t end, int32_t* out_x, const Visit& visit) const;

   public:
    /// @brief Where the text sits.
    text_justify justify;
    /// @brief How long lines are broken.
    text_wrap wrap;
    /// @brief Which way the text is turned.
    rotation turned;
    /// @brief The width of a tab, in capital Ms.
    uint8_t tab_width;
    /// @brief The space to leave at each edge: left, top, right and bottom of the rectangle, whichever way the text is turned.
    smargins16 margins;
    /// @brief Optional: remembers measurements. Worth it for text that's wrapped or centered, which is gone over more than once.
    text_layout_cache* cache;

    /// @brief A layout: words wrapped, from the top left, unless you say otherwise.
    /// @param justify_ where the text sits
    /// @param wrap_ how long lines are broken
    /// @param turned_ which way the text is turned
    /// @param margins_ the space to leave at each edge
    explicit default_text_layout(text_justify justify_ = text_justify::top_left, text_wrap wrap_ = text_wrap::word, rotation turned_ = rotation::none,
                                 const smargins16& margins_ = smargins16())
        : justify(justify_), wrap(wrap_), turned(turned_), tab_width(4), margins(margins_), cache(nullptr) {}
    /// @brief Places text, a glyph at a time.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param callback receives each glyph
    /// @param state passed to callback
    /// @return the result
    gfx_result layout(const text_info& info, const srect16& bounds, text_glyph_callback callback, void* state) const override;
    /// @brief layout() for a draw that only shows part of the destination, as each strip of
    /// a back buffer does. Glyphs wholly outside visible may be left out, so a layout can
    /// skip the lines there. By default nothing is.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param visible the part of the destination that shows
    /// @param callback receives each glyph
    /// @param state passed to callback
    /// @return the result
    gfx_result layout_visible(const text_info& info, const srect16& bounds, const srect16& visible, text_glyph_callback callback, void* state) const override;
    /// @brief Measures text: the smallest rectangle around its lines, where they'd be written.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param out_area receives the area
    /// @param out_font_size receives the font size the text would be drawn at, in pixels, if not null: the size that text_info asks for, or the one the layout chose when it asks for 0 (the largest that fits). It's not how much room the text takes: that's out_area
    /// @return the result; canceled if there's nothing to write
    gfx_result measure(const text_info& info, const srect16& bounds, srect16* out_area, fixed24_8* out_font_size = nullptr) const override;

    /// @brief Finds the lines that text is broken into, from the top. It's for editing text, and for whatever else has to know what's
    /// where. No text at all is one empty line. How many lines fit in the rectangle doesn't matter, so its height isn't used (but
    /// for a font size of 0).
    ///
    /// Each line is laid out from its own start, whatever was before it, so a long text can be taken up again from any line's start.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param callback receives each line
    /// @param state passed to callback
    /// @return the result
    gfx_result lines(const text_info& info, const srect16& bounds, text_line_callback callback, void* state) const override;
    /// @brief How far along its line a position in the text is: where a caret goes.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param line the line, from lines()
    /// @param position the position in bytes, from line.start to line.next. It has to be where a character starts, or the end
    /// @param out_offset receives the distance in pixels from the start of the rectangle, inside the margins, the way that the text reads
    /// @return the result
    gfx_result offset_at(const text_info& info, const srect16& bounds, const text_line& line, size_t position, fixed24_8* out_offset) const override;
    /// @brief The place between two characters of a line that's nearest to a point: where a touch puts a caret.
    /// @param info the text (with a font)
    /// @param bounds the rectangle to write in
    /// @param line the line, from lines()
    /// @param offset how far along the line the point is, as offset_at() gives it
    /// @param out_position receives the position in bytes, from line.start to line.end
    /// @return the result
    gfx_result position_at(const text_info& info, const srect16& bounds, const text_line& line, fixed24_8 offset, size_t* out_position) const override;
};
}  // namespace gfx
#endif  // GFX_TEXT_HPP
