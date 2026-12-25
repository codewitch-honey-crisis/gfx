#ifndef GFX_FONT_HPP
#define GFX_FONT_HPP
/// @file gfx_font.hpp
/// Fonts: what draw::fast_text(), draw::text() and the text layouts read
/// glyphs from.
///
/// - A font is what an app passes around. It answers for its metrics and
///   glyphs at any size, and renders a glyph's coverage. It holds no glyphs.
/// - A decoder reads one kind of file from a stream, as it's asked, keeping
///   only small lookup tables. raster_font takes raster_font_decoders
///   (win_font_decoder, vlw_font_decoder), and vector_font
///   (gfx_vector_font.hpp) a vector_font_decoder (ttf_font_decoder).
/// - A font_glyph_cache keeps rendered glyphs, for every font an app has.
///   It's optional: without one, glyphs are read from the stream through a
///   small stack buffer each time.
///
/// A font's size is the height of its cell in pixels (ascent plus descent).
/// Nothing here is thread safe: threads need a cache, a font and a stream each.
/// They can all be making fonts at once, though: ids stay distinct wherever the
/// compiler has atomic operations. On a chip without them that still runs
/// threads (both cores of an RP2040, say), define GFX_ATOMIC_INCREMENT(p) in
/// gfx_conf.h: it adds 1 to the uint32_t at p, atomically, and gives the result.
#include "gfx_core.hpp"
#include "gfx_math.hpp"
#include "gfx_memory.hpp"
#include "gfx_palette.hpp"
#include "gfx_pixel.hpp"
#include "gfx_positioning.hpp"

/// The stack buffer an uncached glyph is read through, in bytes. A glyph that
/// doesn't fit is read a piece at a time.
#ifndef GFX_GLYPH_STACK_SIZE
#ifdef __AVR__
#define GFX_GLYPH_STACK_SIZE 64
#else
#define GFX_GLYPH_STACK_SIZE 256
#endif
#endif

namespace gfx {
/// @brief The bits per pixel of a glyph's coverage.
enum struct font_bit_depth : uint8_t {
    /// @brief On or off.
    alpha1 = 1,
    /// @brief 16 levels.
    alpha4 = 4,
    /// @brief 256 levels.
    alpha8 = 8
};
/// @brief A font's measurements at a size, in pixels.
struct font_metrics final {
    /// @brief From the top of the cell to the baseline.
    fixed24_8 ascent;
    /// @brief From the baseline to the bottom of the cell (positive).
    fixed24_8 descent;
    /// @brief From one baseline to the next.
    fixed24_8 line_advance;
    /// @brief True if every glyph advances the same.
    bool monospace;
};

/// @brief One of a raster font file's tables of glyphs: a size it was drawn at.
struct raster_strike final {
    /// @brief The cell's height in pixels: the strike's size.
    uint16_t height;
    /// @brief From the top of the cell to the baseline.
    uint16_t ascent;
    /// @brief The gap between lines, beyond the height.
    uint16_t leading;
    /// @brief The bits per pixel of its glyphs: 1, 4 or 8.
    uint8_t depth;
    /// @brief True if every glyph advances the same.
    bool monospace;
};
/// @brief A glyph in a raster strike, in the strike's own pixels.
struct raster_glyph final {
    /// @brief The size of its picture.
    size16 dimensions;
    /// @brief The picture's top left, from the pen on the baseline (y grows downward, so it's usually negative).
    spoint16 offset;
    /// @brief How far the pen moves.
    int16_t advance;
    /// @brief Where the decoder finds it. Distinct for each glyph of a strike.
    uint32_t data;
};

/// @brief A kind of font file.
enum struct font_format : uint8_t {
    /// @brief Not one of these.
    unknown = 0,
    /// @brief TrueType or OpenType, one font or a collection: ttf_font_decoder reads it.
    ttf,
    /// @brief A Windows .fon or .fnt: win_font_decoder reads it.
    win,
    /// @brief A Processing .vlw: vlw_font_decoder reads it.
    vlw,
    /// @brief WOFF. (Nothing here reads it yet.)
    woff,
    /// @brief WOFF2. (Nothing here reads it yet.)
    woff2
};
/// @brief Looks at a stream's first bytes for the kind of font it holds.
/// @param source the stream (it must seek; it's left at its start)
/// @return the format, or unknown
font_format detect_font(stream& source);

/// @brief What every font decoder does. initialize() reads the headers, which say what's in
/// the font. decode() (each kind of decoder has its own) reads one glyph: a picture goes into
/// a buffer, as it's small and its size is known, and an outline to a sink. It's const, and
/// can be called again.
class font_decoder {
   protected:
    ~font_decoder() = default;

   public:
    /// @brief Reads the file's headers. Call it before use: until it succeeds, the rest gives nothing.
    /// @return the result: not_supported for a kind of file it can't read
    [[nodiscard]] virtual gfx_result initialize() = 0;
    /// @brief True once initialize() has succeeded.
    /// @return true once initialize() has succeeded
    virtual bool initialized() const = 0;
    /// @brief Forgets the file, and frees what was kept of it.
    virtual void deinitialize() = 0;
};
/// @brief A decoder for fonts whose glyphs are pictures.
class raster_font_decoder : public font_decoder {
   protected:
    ~raster_font_decoder() = default;

   public:
    /// @brief How many strikes (sizes) the file holds.
    /// @return the number of strikes
    virtual size_t strikes() const = 0;
    /// @brief Describes a strike.
    /// @param index which strike (below strikes())
    /// @return the strike
    virtual raster_strike strike(size_t index) const = 0;
    /// @brief Finds a glyph.
    /// @param strike which strike
    /// @param codepoint the Unicode codepoint
    /// @param out_glyph receives the glyph
    /// @return invalid_argument if the strike doesn't have it
    virtual gfx_result glyph(size_t strike, int32_t codepoint, raster_glyph* out_glyph) const = 0;
    /// @brief The glyph drawn for codepoints a strike doesn't have.
    /// @param strike which strike
    /// @param out_glyph receives the glyph
    /// @return the result
    virtual gfx_result default_glyph(size_t strike, raster_glyph* out_glyph) const = 0;
    /// @brief Decodes a glyph's picture, or part of it, into a buffer: packed coverage at the strike's
    /// depth, most significant bit first, each row starting on a byte.
    /// @param strike which strike
    /// @param glyph the glyph, from glyph() or default_glyph()
    /// @param window the part to read; its left edge must fall on a byte
    /// @param out_rows receives the rows
    /// @param stride the bytes from one row to the next in out_rows
    /// @return the result
    virtual gfx_result decode(size_t strike, const raster_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const = 0;
};

/// @brief A font's glyph at a size, ready to place and render.
struct font_glyph final {
    /// @brief The size of its picture.
    size16 dimensions;
    /// @brief The picture's top left, from the pen on the baseline.
    spoint16 offset;
    /// @brief How far the pen moves.
    fixed24_8 advance;
    /// @brief The size it's rendered at.
    fixed24_8 size;
    /// @brief The bits per pixel render() gives: 1, 4 or 8.
    uint8_t depth;
    /// @brief The font's own: which table it came from.
    uint16_t table;
    /// @brief The font's own: the glyph in that table.
    raster_glyph source;
};

class draw_cache;
class vector_font;
/// @brief The base of every font: what draws, layouts and controls take.
class font {
    uint32_t m_id;
    static uint32_t next_id();

   protected:
    font() : m_id(next_id()) {}
    ~font() = default;
    /// @brief Gives the font a new id, when its glyphs change.
    void renew() { m_id = next_id(); }

   public:
    /// @brief Not copyable: its id names it in caches.
    font(const font&) = delete;
    /// @brief Not copyable: its id names it in caches.
    /// @return nothing
    font& operator=(const font&) = delete;
    /// @brief A number no other font in this run of the program has: what caches know it by.
    /// @return the id
    uint32_t id() const { return m_id; }
    /// @brief The font's measurements at a size.
    /// @param size the size in pixels
    /// @param out_metrics receives the measurements
    /// @return the result
    virtual gfx_result metrics(fixed24_8 size, font_metrics* out_metrics) const = 0;
    /// @brief Finds a glyph (or what the font draws for ones it doesn't have).
    /// @param size the size in pixels
    /// @param codepoint the Unicode codepoint
    /// @param next_codepoint the one after it, for kerning (0: none)
    /// @param out_glyph receives the glyph
    /// @return the result
    virtual gfx_result glyph(fixed24_8 size, int32_t codepoint, int32_t next_codepoint, font_glyph* out_glyph) const = 0;
    /// @brief Renders part of a glyph: packed coverage at the glyph's depth, most
    /// significant bit first, each row starting on a byte.
    /// @param glyph the glyph, from glyph()
    /// @param window the part to render; its left edge must fall on a byte
    /// @param out_rows receives the rows
    /// @param stride the bytes from one row to the next in out_rows
    /// @return the result
    virtual gfx_result render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const = 0;
    /// @brief render() with memory to work in, for fonts that need some: it takes
    /// less stack, and reads an outline fewer times. font_glyph_cache uses it.
    /// @param glyph the glyph, from glyph()
    /// @param window the part to render; its left edge must fall on a byte
    /// @param out_rows receives the rows
    /// @param stride the bytes from one row to the next in out_rows
    /// @param scratch the memory
    /// @return the result
    virtual gfx_result render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride, draw_cache& scratch) const {
        (void)scratch;
        return render(glyph, window, out_rows, stride);
    }
    /// @brief How many sizes the font looks best at.
    /// @return the number of sizes (0: any size is as good as another)
    virtual size_t sizes() const { return 0; }
    /// @brief One of those sizes.
    /// @param index which (below sizes())
    /// @return the size in pixels
    virtual fixed24_8 size_at(size_t index) const {
        (void)index;
        return fixed24_8();
    }
    /// @brief How much a glyph's advance changes for the one after it: what glyph()
    /// adds when it's given both.
    /// @param glyph the glyph, from glyph()
    /// @param next_codepoint the codepoint after it
    /// @return the change in pixels, usually negative
    virtual fixed24_8 kern(const font_glyph& glyph, int32_t next_codepoint) const {
        (void)glyph;
        (void)next_codepoint;
        return fixed24_8();
    }
    /// @brief True if a glyph's advance depends on the one after it.
    /// @return true if a glyph's advance depends on the one after it
    virtual bool kerning() const { return false; }
    /// @brief The font as a vector font, for its outlines.
    /// @return the font, or null if its glyphs are pictures
    virtual const vector_font* outlines() const { return nullptr; }
};

/// @brief A font whose glyphs are pictures, from one decoder or several. Asked for a
/// size it doesn't have, it shrinks the next larger one, and enlarges its largest
/// only when there is none.
///
/// A typeface whose sizes are in separate files, as .vlw ones always are, is one
/// font over all of them. sizes() has every strike of every file, in the order given, and
/// each draw takes the best fit. The kinds can be mixed:
///
///     vlw_font_decoder small(file12), large(file24);
///     win_font_decoder tiny(fon);
///     raster_font_decoder* const files[] = {&tiny, &small, &large};
///     // (initialize() each first)
///     raster_font face(files);
class raster_font final : public font {
    raster_font_decoder* m_one;
    raster_font_decoder* const* m_decoders;
    size_t m_count;
    resample_mode m_interpolation;
    font_bit_depth m_scaled_depth;

    const raster_font_decoder* decoder(size_t table, size_t* out_strike) const;
    gfx_result resized(const raster_font_decoder& d, size_t strike, const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const;
    bool choose(fixed24_8 size, size_t* out_table, raster_strike* out_strike, fixed24_8* out_size) const;

   public:
    /// @brief A font over one decoder.
    /// @param decoder the decoder, initialized (it must outlive the font)
    explicit raster_font(raster_font_decoder& decoder)
        : m_one(&decoder), m_decoders(&m_one), m_count(1), m_interpolation(resample_mode::automatic), m_scaled_depth(font_bit_depth::alpha8) {}
    /// @brief A font over several decoders, together holding all its sizes.
    /// @param decoders the decoders, initialized (they and the array must outlive the font)
    template <size_t N>
    explicit raster_font(raster_font_decoder* const (&decoders)[N])
        : raster_font(decoders, N) {}
    /// @brief A font over several decoders, when how many isn't known until it runs.
    /// @param decoders the decoders, initialized (they and the array must outlive the font)
    /// @param count how many
    raster_font(raster_font_decoder* const* decoders, size_t count)
        : m_one(nullptr), m_decoders(decoders), m_count(count), m_interpolation(resample_mode::automatic), m_scaled_depth(font_bit_depth::alpha8) {}

    /// @brief How glyphs are resized.
    /// @return how glyphs are resized
    resample_mode interpolation() const { return m_interpolation; }
    /// @brief Sets how glyphs are resized. none doesn't: it draws the size nearest
    /// the one asked for. nearest keeps hard edges. The others average the
    /// pixels each new one covers when shrinking, and are bilinear enlarging.
    /// @param value how
    void interpolation(resample_mode value) {
        if (value != m_interpolation) renew();
        m_interpolation = value;
    }
    /// @brief The bits per pixel of resized glyphs (the others keep the file's).
    /// @return the bits per pixel of resized glyphs
    font_bit_depth scaled_depth() const { return m_scaled_depth; }
    /// @brief Sets the bits per pixel of resized glyphs: fewer take less cache.
    /// @param value the depth
    void scaled_depth(font_bit_depth value) { m_scaled_depth = value; }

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
    using font::render;
    /// @brief Renders part of a glyph: packed coverage at the glyph's depth, most
    /// significant bit first, each row starting on a byte.
    /// @param glyph the glyph, from glyph()
    /// @param window the part to render; its left edge must fall on a byte
    /// @param out_rows receives the rows
    /// @param stride the bytes from one row to the next in out_rows
    /// @return the result
    gfx_result render(const font_glyph& glyph, const rect16& window, uint8_t* out_rows, size_t stride) const override;
    /// @brief How many sizes the font looks best at.
    /// @return the number of sizes (0: any size is as good as another)
    size_t sizes() const override;
    /// @brief One of those sizes.
    /// @param index which (below sizes())
    /// @return the size in pixels
    fixed24_8 size_at(size_t index) const override;
};

namespace helpers {
// one pixel of packed coverage (each row starting on a byte), 0..255
inline uint8_t coverage_at(const uint8_t* row, int x, unsigned depth) {
    if (depth == 8) return row[x];
    if (depth == 1) return (row[x >> 3] >> (7 - (x & 7))) & 1 ? 255 : 0;
    return uint8_t(((row[x >> 1] >> ((x & 1) ? 0 : 4)) & 15) * 17);
}
inline void coverage_put(uint8_t* row, int x, unsigned depth, uint8_t a) {
    if (depth == 8) {
        row[x] = a;
    } else if (depth == 1) {
        const uint8_t m = uint8_t(0x80 >> (x & 7));
        row[x >> 3] = uint8_t(a >= 128 ? row[x >> 3] | m : row[x >> 3] & ~m);
    } else {
        const unsigned v = (unsigned(a) * 15u + 127u) / 255u, s = (x & 1) ? 0 : 4;
        row[x >> 1] = uint8_t((row[x >> 1] & ~(15u << s)) | (v << s));
    }
}
constexpr size_t coverage_stride(size_t width, unsigned depth) { return (width * depth + 7) / 8; }

// Random access to a glyph too big to hold: a buffer that slides over it,
// reloading through load() as pixels are asked for.
struct coverage_window final {
    using loader_type = gfx_result (*)(const void* context, const rect16& window, uint8_t* out_rows, size_t stride);
    const void* context;
    loader_type load;
    uint8_t* buffer;
    size_t capacity;
    size16 size;
    uint8_t depth;
    rect16 held;
    size_t stride;
    gfx_result status;
    coverage_window(const void* context_, loader_type load_, uint8_t* buffer_, size_t capacity_, size16 size_, uint8_t depth_)
        : context(context_), load(load_), buffer(buffer_), capacity(capacity_), size(size_), depth(depth_), held(1, 1, 0, 0), stride(0), status(gfx_result::success) {}
    // the pixel's coverage; 0 outside the glyph, or once a load has failed
    uint8_t at(int32_t x, int32_t y) {
        if (x < 0 || y < 0 || x >= size.width || y >= size.height) return 0;
        if (stride == 0 || x < held.x1 || x > held.x2 || y < held.y1 || y > held.y2) {
            if (!fetch(x, y)) return 0;
        }
        return coverage_at(buffer + size_t(y - held.y1) * stride, int(x - held.x1), depth);
    }
    bool fetch(int32_t x, int32_t y);
};

// a rendered glyph, or one being read, as a draw source: what text draws
// through when it can't use a packed bitmap
class glyph_source final {
    const uint8_t* m_bits;
    mutable coverage_window* m_window;
    size16 m_upright;
    size_t m_stride;
    uint8_t m_depth;
    rotation m_rotation;

   public:
    using type = glyph_source;
    using pixel_type = alpha_pixel<8>;
    using palette_type = palette_none<pixel_type>;
    // over packed rows, or (bits null) a window, turned by rot
    glyph_source(const uint8_t* bits, coverage_window* window, size16 upright, uint8_t depth, rotation rot)
        : m_bits(bits), m_window(window), m_upright(upright), m_stride(coverage_stride(upright.width, depth)), m_depth(depth), m_rotation(rot) {}
    size16 dimensions() const { return rotate_size(m_upright, m_rotation); }
    rect16 bounds() const { return dimensions().bounds(); }
    gfx_result point(point16 location, pixel_type* out_pixel) const;
};
}  // namespace helpers

/// @brief Keeps rendered glyphs, dropping the least recently drawn when it's
/// full. One serves any number of fonts and sizes; its memory is its own
/// allocator's, apart from the draw cache's. Not thread safe: give each
/// thread its own.
class font_glyph_cache final {
   public:
    /// @brief A glyph in the cache.
    class entry final {
        friend class font_glyph_cache;
        entry* m_next;                 // in its bucket
        entry* m_newer;                // by last use
        entry* m_older;
        uint32_t m_font, m_data;
        int32_t m_size;
        uint16_t m_table;
        size16 m_dimensions;
        uint8_t m_depth, m_turned;
        size_t bytes() const { return sizeof(entry) + helpers::coverage_stride(m_dimensions.width, m_depth) * m_dimensions.height; }

       public:
        /// @brief The picture's size, as it's held.
        /// @return the size
        size16 dimensions() const { return m_dimensions; }
        /// @brief Its bits per pixel: 1, 4 or 8.
        /// @return its bits per pixel
        uint8_t depth() const { return m_depth; }
        /// @brief How it was turned before it was kept.
        /// @return the rotation
        rotation turned() const { return rotation(m_turned); }
        /// @brief Its coverage, packed, each row starting on a byte.
        /// @return the coverage
        const uint8_t* data() const { return reinterpret_cast<const uint8_t*>(this + 1); }
    };

   private:
    allocator* m_alloc;
    entry** m_buckets;
    size_t m_bucket_count;
    entry* m_newest;
    entry* m_oldest;
    size_t m_bytes, m_max_bytes, m_entries, m_max_entries;
    bool m_prerotate;

    entry** bucket(uint32_t font, uint32_t data, int32_t size, uint16_t table, uint8_t depth, uint8_t turned) const;
    void link(entry* e);
    void unlink(entry* e);
    bool drop_oldest();
    gfx_result fill(const font& f, const font_glyph& glyph, uint8_t* bits, size_t stride) const;
    gfx_result fill_turned(const font& f, const font_glyph& glyph, rotation rot, uint8_t* bits, size_t stride) const;

   public:
    /// @brief A cache with nothing in it. It takes memory as glyphs are added.
    /// @param alloc where its memory comes from (it must outlive the cache)
    /// @param max_bytes the most to hold (0: no limit but the allocator's)
    /// @param max_entries the most glyphs to hold (0: no limit)
    /// @param buckets the size of its hash table: about the number of glyphs expected
    explicit font_glyph_cache(allocator& alloc = default_allocator(), size_t max_bytes = 0, size_t max_entries = 0, size_t buckets = 64);
    /// @brief Not copyable.
    font_glyph_cache(const font_glyph_cache&) = delete;
    /// @brief Not copyable.
    /// @return nothing
    font_glyph_cache& operator=(const font_glyph_cache&) = delete;
    /// @brief Gives back its memory.
    ~font_glyph_cache() { clear(true); }

    /// @brief A glyph, rendered and kept if it wasn't there.
    /// @param f the font
    /// @param glyph the glyph, from the font
    /// @param rot how it will be drawn
    /// @return the glyph, good until the next call that changes the cache; null if there's no room for it (or it couldn't be read)
    const entry* get(const font& f, const font_glyph& glyph, rotation rot = rotation::none);
    /// @brief Whether glyphs are turned before they're kept (the default), so
    /// turned text draws as fast as upright, or kept upright and turned as
    /// they're drawn, so text at several rotations shares them.
    /// @return true if glyphs are turned before they're kept
    bool prerotate() const { return m_prerotate; }
    /// @brief Sets whether glyphs are turned before they're kept.
    /// @param value true to turn them first
    void prerotate(bool value) { m_prerotate = value; }
    /// @brief How many glyphs it holds.
    /// @return the number of glyphs
    size_t entries() const { return m_entries; }
    /// @brief The bytes it holds, hash table included.
    /// @return the bytes it holds
    size_t memory_size() const { return m_bytes; }
    /// @brief The most bytes it may hold.
    /// @return the limit (0: none)
    size_t max_memory_size() const { return m_max_bytes; }
    /// @brief Sets the most bytes it may hold, dropping glyphs to fit.
    /// @param value the limit (0: none)
    void max_memory_size(size_t value);
    /// @brief The most glyphs it may hold.
    /// @return the limit (0: none)
    size_t max_entries() const { return m_max_entries; }
    /// @brief Sets the most glyphs it may hold, dropping some to fit.
    /// @param value the limit (0: none)
    void max_entries(size_t value);
    /// @brief Drops one font's glyphs, before the font goes away for good.
    /// (Optional: ids aren't used twice, so they'd only take up room.)
    /// @param f the font
    void remove(const font& f);
    /// @brief Drops every glyph, and gives back their memory.
    /// @param release true to give back the hash table too
    void clear(bool release = false);
};
}  // namespace gfx
#endif  // GFX_FONT_HPP
