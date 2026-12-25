#ifndef GFX_PALETTE_HPP
#define GFX_PALETTE_HPP
/// @file gfx_palette.hpp
/// Palettes (color lookup tables) for indexed pixels, and conversions that
/// go through them.
///
/// A palette is any type with this shape:
///
///     using pixel_type = indexed_pixel<N>;      // the index pixel
///     using mapped_pixel_type = ...;            // the color an index maps to
///     static constexpr size_t size;             // number of entries
///     static constexpr bool writable;           // true if map(px, color) exists
///     gfx_result map(pixel_type, mapped_pixel_type*) const;
///     gfx_result nearest(mapped_pixel_type, pixel_type*) const;
///
/// None of the palettes here allocate.
#include "gfx_pixel.hpp"

namespace gfx {
namespace helpers {
// index of the entry with the smallest difference8 to color, scanning count entries
template <typename Mapped, typename Lookup>
constexpr size_t nearest_index(size_t count, Mapped color, Lookup lookup) {
    size_t best = 0;
    uint32_t least = ~uint32_t(0);
    for (size_t i = 0; i < count; ++i) {
        const uint32_t d = lookup(i).difference8(color);
        if (d < least) {
            least = d;
            best = i;
            if (d == 0) break;
        }
    }
    return best;
}
template <typename Index>
constexpr Index index_pixel(size_t i) {
    return Index::from_logical(typename Index::int_type(i));
}
}  // namespace helpers

/// @brief A writable palette that stores its entries inside the object.
/// An indexed_pixel<8> palette of rgb_pixel<24> holds 256 entries.
/// @tparam PixelType the indexed pixel type
/// @tparam MappedPixelType the color type entries are stored as
template <typename PixelType, typename MappedPixelType>
struct palette final {
    static_assert(PixelType::is_indexed, "Pixel must be indexed");
    static_assert(!MappedPixelType::is_indexed, "Mapped pixel must not be indexed");
    /// @brief This type.
    using type = palette;
    /// @brief The index pixel type.
    using pixel_type = PixelType;
    /// @brief The color type entries are stored as.
    using mapped_pixel_type = MappedPixelType;
    /// @brief Entries can be changed with map(pixel, color).
    static constexpr bool writable = true;
    /// @brief The number of entries: one per possible index value.
    static constexpr size_t size = size_t(PixelType::template channel_by_name<channel_name::index>::max) + 1;

   private:
    mapped_pixel_type m_colors[size];

   public:
    /// @brief Constructs a palette with every entry at the mapped type's default.
    constexpr palette() : m_colors() {}
    /// @brief Gets the color for an index.
    /// @param pixel the index
    /// @param out_mapped_pixel receives the color
    /// @return gfx_result::success, or an error
    constexpr gfx_result map(pixel_type pixel, mapped_pixel_type* out_mapped_pixel) const {
        if (out_mapped_pixel == nullptr) return gfx_result::invalid_argument;
        *out_mapped_pixel = m_colors[size_t(pixel.template channel<channel_name::index>())];
        return gfx_result::success;
    }
    /// @brief Sets the color for an index.
    /// @param pixel the index
    /// @param mapped_pixel the new color
    /// @return gfx_result::success, or an error
    constexpr gfx_result map(pixel_type pixel, mapped_pixel_type mapped_pixel) {
        m_colors[size_t(pixel.template channel<channel_name::index>())] = mapped_pixel;
        return gfx_result::success;
    }
    /// @brief Finds the index whose color is closest to a color.
    /// @param mapped_pixel the color to match
    /// @param out_pixel receives the index
    /// @return gfx_result::success, or an error
    constexpr gfx_result nearest(mapped_pixel_type mapped_pixel, pixel_type* out_pixel) const {
        if (out_pixel == nullptr) return gfx_result::invalid_argument;
        *out_pixel = helpers::index_pixel<pixel_type>(helpers::nearest_index(size, mapped_pixel, [this](size_t i) { return m_colors[i]; }));
        return gfx_result::success;
    }
};

/// @brief A read-only palette over a caller-owned table, which may be constexpr or
/// in flash. The table must have at least `size` entries.
/// @tparam PixelType the indexed pixel type
/// @tparam MappedPixelType the color type of the table's entries
/// @tparam Space where the table lives: memory_space::progmem for a table
///   marked PROGMEM (see progmem_palette)
template <typename PixelType, typename MappedPixelType, memory_space Space = memory_space::ram>
struct const_palette final {
    static_assert(PixelType::is_indexed, "Pixel must be indexed");
    static_assert(!MappedPixelType::is_indexed, "Mapped pixel must not be indexed");
    /// @brief This type.
    using type = const_palette;
    /// @brief The index pixel type.
    using pixel_type = PixelType;
    /// @brief The color type of the table's entries.
    using mapped_pixel_type = MappedPixelType;
    /// @brief Where the table lives.
    static constexpr memory_space space = Space;
    /// @brief Entries can't be changed.
    static constexpr bool writable = false;
    /// @brief The number of entries: one per possible index value.
    static constexpr size_t size = size_t(PixelType::template channel_by_name<channel_name::index>::max) + 1;

   private:
    using pointer_type = typename helpers::memory_pointer<Space, mapped_pixel_type>::type;
    pointer_type m_colors;
    template <memory_space S = Space>
    static constexpr helpers::enable_if_t<S == memory_space::ram, pointer_type> from_pointer(const mapped_pixel_type* p) { return p; }
    template <memory_space S = Space>
    static helpers::enable_if_t<S != memory_space::ram, pointer_type> from_pointer(const mapped_pixel_type* p) { return progmem_address(p); }

   public:
    /// @brief Constructs a palette over colors, which must hold at least size
    /// entries. For a table in PROGMEM on an AVR with more than 64 KB of
    /// flash, pass GFX_PROGMEM_ADDRESS(table) instead, to reach all of flash.
    /// @param colors the palette's colors
    constexpr const_palette(const mapped_pixel_type* colors) : m_colors(from_pointer(colors)) {}
    /// @brief Constructs a palette over a table in flash, at GFX_PROGMEM_ADDRESS(table).
    /// @param colors the palette's colors
    const_palette(progmem_address colors) : m_colors(helpers::memory_pointer_from<Space, mapped_pixel_type>(colors)) {}
    /// @brief Gets the color for an index.
    /// @param pixel the index
    /// @param out_mapped_pixel receives the color
    /// @return gfx_result::success, or an error
    GFX_TABLE_CONSTEXPR gfx_result map(pixel_type pixel, mapped_pixel_type* out_mapped_pixel) const {
        if (out_mapped_pixel == nullptr) return gfx_result::invalid_argument;
        *out_mapped_pixel = helpers::memory_at<mapped_pixel_type>(m_colors, index_t(pixel.template channel<channel_name::index>()));
        return gfx_result::success;
    }
    /// @brief Finds the index whose color is closest to a color.
    /// @param mapped_pixel the color to match
    /// @param out_pixel receives the index of the nearest entry
    /// @return gfx_result::success, or an error
    GFX_TABLE_CONSTEXPR gfx_result nearest(mapped_pixel_type mapped_pixel, pixel_type* out_pixel) const {
        if (out_pixel == nullptr) return gfx_result::invalid_argument;
        *out_pixel = helpers::index_pixel<pixel_type>(
            helpers::nearest_index(size, mapped_pixel, [this](size_t i) { return helpers::memory_at<mapped_pixel_type>(m_colors, index_t(i)); }));
        return gfx_result::success;
    }
};
/// @brief A read-only palette over a table marked PROGMEM. Where flash reads like RAM
/// (no GFX_HAS_PROGMEM), this is const_palette.
template <typename PixelType, typename MappedPixelType>
using progmem_palette = const_palette<PixelType, MappedPixelType, memory_space::progmem>;

namespace helpers {
// the CGA and EGA tables: in PROGMEM where that matters, defined once in
// gfx_core.cpp there (see sin_table in gfx_math.hpp for why)
#define GFX_CGA_COLOR_TABLE_VALUES rgb_pixel<24>(0x00, 0x00, 0x00), rgb_pixel<24>(0x00, 0x00, 0xAA), rgb_pixel<24>(0x00, 0xAA, 0x00), rgb_pixel<24>(0x00, 0xAA, 0xAA), \
    rgb_pixel<24>(0xAA, 0x00, 0x00), rgb_pixel<24>(0xAA, 0x00, 0xAA), rgb_pixel<24>(0xAA, 0x55, 0x00), rgb_pixel<24>(0xAA, 0xAA, 0xAA), \
    rgb_pixel<24>(0x55, 0x55, 0x55), rgb_pixel<24>(0x55, 0x55, 0xFF), rgb_pixel<24>(0x55, 0xFF, 0x55), rgb_pixel<24>(0x55, 0xFF, 0xFF), \
    rgb_pixel<24>(0xFF, 0x55, 0x55), rgb_pixel<24>(0xFF, 0x55, 0xFF), rgb_pixel<24>(0xFF, 0xFF, 0x55), rgb_pixel<24>(0xFF, 0xFF, 0xFF)
#define GFX_EGA_COLOR_TABLE_VALUES 0, 1, 2, 3, 4, 5, 20, 7, 56, 57, 58, 59, 60, 61, 62, 63
#ifdef GFX_HAS_PROGMEM
extern const rgb_pixel<24> cga_color_table[16] GFX_PROGMEM;
extern const uint8_t ega_color_table[16] GFX_PROGMEM;
#else
inline constexpr rgb_pixel<24> cga_color_table[16] = {GFX_CGA_COLOR_TABLE_VALUES};
inline constexpr uint8_t ega_color_table[16] = {GFX_EGA_COLOR_TABLE_VALUES};
#endif
}  // namespace helpers

/// @brief The IBM PC CGA 4-color palette.
/// @tparam MappedPixelType the color type to map to
/// @tparam Mode 0 (green/red/brown) or 1 (cyan/magenta/white)
/// @tparam Intense use the bright variants
/// @tparam ColorBurst false gives the alternate cyan/red/white set
/// @tparam BackgroundColorIndex the 16-color index used for entry 0
template <typename MappedPixelType, uint8_t Mode = 0, bool Intense = false, bool ColorBurst = true, uint8_t BackgroundColorIndex = 0>
struct cga_palette final {
    static_assert(!MappedPixelType::is_indexed, "Mapped pixel must not be indexed");
    /// @brief The mode (0 or 1).
    static constexpr uint8_t mode = Mode & 1;
    /// @brief True for the bright variants.
    static constexpr bool intense = Intense;
    /// @brief The color burst setting.
    static constexpr bool color_burst = ColorBurst;
    /// @brief The 16-color index used for entry 0.
    static constexpr uint8_t background_color_index = BackgroundColorIndex & 15;
    /// @brief This type.
    using type = cga_palette;
    /// @brief The index pixel type.
    using pixel_type = indexed_pixel<2>;
    /// @brief The color type entries map to.
    using mapped_pixel_type = MappedPixelType;
    /// @brief Entries can't be changed.
    static constexpr bool writable = false;
    /// @brief The number of entries.
    static constexpr size_t size = 4;

    /// @brief Gets the color for an index.
    /// @param pixel the index
    /// @param out_mapped_pixel receives the color
    /// @return gfx_result::success, or an error
    GFX_TABLE_CONSTEXPR gfx_result map(pixel_type pixel, mapped_pixel_type* out_mapped_pixel) const {
        if (out_mapped_pixel == nullptr) return gfx_result::invalid_argument;
        *out_mapped_pixel = entry(pixel.template channel<channel_name::index>());
        return gfx_result::success;
    }
    /// @brief Finds the index whose color is closest to a color.
    /// @param mapped_pixel the color to match
    /// @param out_pixel receives the index of the nearest entry
    /// @return gfx_result::success, or an error
    GFX_TABLE_CONSTEXPR gfx_result nearest(mapped_pixel_type mapped_pixel, pixel_type* out_pixel) const {
        if (out_pixel == nullptr) return gfx_result::invalid_argument;
        *out_pixel = helpers::index_pixel<pixel_type>(helpers::nearest_index(size, mapped_pixel, [](size_t i) { return entry(int(i)); }));
        return gfx_result::success;
    }

   private:
    static GFX_TABLE_CONSTEXPR mapped_pixel_type entry(int idx) {
        if (idx == 0) return convert<mapped_pixel_type>(GFX_TABLE_AT(helpers::cga_color_table, background_color_index));
        idx &= 3;
        size_t t = 0;
        if (color_burst) {
            t = size_t((mode == 0 ? 0 : 1) + idx * 2 + 8 * intense);
        } else {
            t = size_t((idx == 1 ? 3 : idx == 2 ? 4 : 7) + 8 * intense);
        }
        return convert<mapped_pixel_type>(GFX_TABLE_AT(helpers::cga_color_table, t));
    }
};

/// @brief The IBM PC EGA palette: the 16 default colors, or all 64 when FullEga is true.
/// @tparam MappedPixelType the color type to map to
/// @tparam FullEga use the full 64-color (6-bit) palette
template <typename MappedPixelType, bool FullEga = false>
struct ega_palette final {
    static_assert(!MappedPixelType::is_indexed, "Mapped pixel must not be indexed");
    /// @brief This type.
    using type = ega_palette;
    /// @brief The index pixel type.
    using pixel_type = indexed_pixel<size_t(4) + (FullEga ? size_t(2) : size_t(0))>;
    /// @brief The color type entries map to.
    using mapped_pixel_type = MappedPixelType;
    /// @brief Entries can't be changed.
    static constexpr bool writable = false;
    /// @brief The number of entries.
    static constexpr size_t size = FullEga ? 64 : 16;
    /// @brief True for the 64-color palette.
    static constexpr bool full_ega = FullEga;

    /// @brief Gets the color for an index.
    /// @param pixel the index
    /// @param out_mapped_pixel receives the color
    /// @return gfx_result::success, or an error
    GFX_TABLE_CONSTEXPR gfx_result map(pixel_type pixel, mapped_pixel_type* out_mapped_pixel) const {
        if (out_mapped_pixel == nullptr) return gfx_result::invalid_argument;
        *out_mapped_pixel = entry(pixel.template channel<channel_name::index>());
        return gfx_result::success;
    }
    /// @brief Finds the index whose color is closest to a color.
    /// @param mapped_pixel the color to match
    /// @param out_pixel receives the index of the nearest entry
    /// @return gfx_result::success, or an error
    GFX_TABLE_CONSTEXPR gfx_result nearest(mapped_pixel_type mapped_pixel, pixel_type* out_pixel) const {
        if (out_pixel == nullptr) return gfx_result::invalid_argument;
        *out_pixel = helpers::index_pixel<pixel_type>(helpers::nearest_index(size, mapped_pixel, [](size_t i) { return entry(int(i)); }));
        return gfx_result::success;
    }
    /// @brief Black.
    static constexpr pixel_type black = pixel_type(0);
    /// @brief Blue.
    static constexpr pixel_type blue = pixel_type(1);
    /// @brief Green.
    static constexpr pixel_type green = pixel_type(2);
    /// @brief Cyan.
    static constexpr pixel_type cyan = pixel_type(3);
    /// @brief Red.
    static constexpr pixel_type red = pixel_type(4);
    /// @brief Magenta.
    static constexpr pixel_type magenta = pixel_type(5);
    /// @brief Brown.
    static constexpr pixel_type brown = pixel_type(FullEga ? 20 : 6);
    /// @brief Light gray.
    static constexpr pixel_type light_gray = pixel_type(7 + (48 * FullEga));
    /// @brief Dark gray.
    static constexpr pixel_type dark_gray = pixel_type(8 + (48 * FullEga));
    /// @brief Light blue.
    static constexpr pixel_type light_blue = pixel_type(9 + (48 * FullEga));
    /// @brief Light green.
    static constexpr pixel_type light_green = pixel_type(10 + (48 * FullEga));
    /// @brief Light cyan.
    static constexpr pixel_type light_cyan = pixel_type(11 + (48 * FullEga));
    /// @brief Light red.
    static constexpr pixel_type light_red = pixel_type(12 + (48 * FullEga));
    /// @brief Light magenta.
    static constexpr pixel_type light_magenta = pixel_type(13 + (48 * FullEga));
    /// @brief Yellow.
    static constexpr pixel_type yellow = pixel_type(14 + (48 * FullEga));
    /// @brief White.
    static constexpr pixel_type white = pixel_type(15 + (48 * FullEga));

   private:
    static GFX_TABLE_CONSTEXPR mapped_pixel_type entry(int idx) {
        if (!FullEga) idx = GFX_TABLE_AT(helpers::ega_color_table, idx & 15);
        const uint8_t r = (uint8_t)(85 * (((idx >> 1) & 2) | ((idx >> 5) & 1)));
        const uint8_t g = (uint8_t)(85 * ((idx & 2) | ((idx >> 4) & 1)));
        const uint8_t b = (uint8_t)(85 * (((idx << 1) & 2) | ((idx >> 3) & 1)));
        return convert<mapped_pixel_type>(rgb_pixel<24>(r, g, b));
    }
};

/// @brief Maps indexes straight to gray levels of the same depth. Used to dither
/// grayscale onto low-depth displays.
/// @tparam BitDepth the number of bits per index and gray level
template <size_t BitDepth>
struct gsc_palette final {
    /// @brief This type.
    using type = gsc_palette;
    /// @brief The index pixel type.
    using pixel_type = indexed_pixel<BitDepth>;
    /// @brief The gray type entries map to.
    using mapped_pixel_type = gsc_pixel<BitDepth>;
    /// @brief Entries can't be changed.
    static constexpr bool writable = false;
    /// @brief The number of entries.
    static constexpr size_t size = size_t(1) << BitDepth;
    /// @brief Black.
    static constexpr pixel_type black = pixel_type(0);
    /// @brief Middle gray.
    static constexpr pixel_type gray = pixel_type(typename pixel_type::int_type(size >> 1));
    /// @brief White.
    static constexpr pixel_type white = pixel_type(typename pixel_type::int_type(size - 1));
    /// @brief Gets the gray level for an index (the same value).
    /// @param pixel the index
    /// @param out_mapped_pixel receives the color
    /// @return gfx_result::success, or an error
    constexpr gfx_result map(pixel_type pixel, mapped_pixel_type* out_mapped_pixel) const {
        if (out_mapped_pixel == nullptr) return gfx_result::invalid_argument;
        *out_mapped_pixel = mapped_pixel_type::from_logical(pixel.logical_value());
        return gfx_result::success;
    }
    /// @brief Gets the index for a gray level (the same value).
    /// @param mapped_pixel the color to match
    /// @param out_pixel receives the index of the nearest entry
    /// @return gfx_result::success, or an error
    constexpr gfx_result nearest(mapped_pixel_type mapped_pixel, pixel_type* out_pixel) const {
        if (out_pixel == nullptr) return gfx_result::invalid_argument;
        *out_pixel = pixel_type::from_logical(mapped_pixel.logical_value());
        return gfx_result::success;
    }
};

/// @brief The "no palette" type used by non-indexed bitmaps. It is never consulted.
template <typename PixelType>
struct palette_none final {
    /// @brief This type.
    using type = palette_none;
    /// @brief The pixel type.
    using pixel_type = PixelType;
    /// @brief The same pixel type.
    using mapped_pixel_type = PixelType;
    /// @brief Not writable.
    static constexpr bool writable = false;
    /// @brief No entries.
    static constexpr size_t size = 0;
    /// @brief Returns the pixel unchanged.
    /// @param pixel the index
    /// @param out_mapped_pixel receives the color
    /// @return the pixel unchanged
    constexpr gfx_result map(pixel_type pixel, mapped_pixel_type* out_mapped_pixel) const {
        if (out_mapped_pixel == nullptr) return gfx_result::invalid_argument;
        *out_mapped_pixel = pixel;
        return gfx_result::success;
    }
    /// @brief Returns the pixel unchanged.
    /// @param mapped_pixel the color to match
    /// @param out_pixel receives the index of the nearest entry
    /// @return the pixel unchanged
    constexpr gfx_result nearest(mapped_pixel_type mapped_pixel, pixel_type* out_pixel) const {
        if (out_pixel == nullptr) return gfx_result::invalid_argument;
        *out_pixel = mapped_pixel;
        return gfx_result::success;
    }
};

namespace helpers {
// true for a palette: what has the colors an index maps to
template <typename T, typename = void>
struct is_palette {
    static constexpr bool value = false;
};
template <typename T>
struct is_palette<T, enable_if_t<(sizeof(typename T::mapped_pixel_type) != 0)>> {
    static constexpr bool value = true;
};
template <typename T>
inline constexpr bool is_palette_v = is_palette<T>::value;
// a palette's color at an index, for index_iterator
template <typename Palette>
struct palette_entry_fn final {
    const Palette* palette;
    typename Palette::mapped_pixel_type operator()(size_t i) const {
        typename Palette::mapped_pixel_type c;
        if (palette->map(index_pixel<typename Palette::pixel_type>(i), &c) != gfx_result::success) c = typename Palette::mapped_pixel_type();
        return c;
    }
};
}  // namespace helpers

/// @brief The colors of any palette, index 0 first, usable in a range-based for loop
/// and with standard algorithms. Read-only: each color comes from map().
/// The palette must outlive the range.
/// @param palette the palette
/// @return the colors of any palette, index 0 first, usable in a range-based for loop and with standard algorithms
template <typename Palette>
range<index_iterator<helpers::palette_entry_fn<Palette>>> palette_entries(const Palette& palette) {
    using it = index_iterator<helpers::palette_entry_fn<Palette>>;
    const helpers::palette_entry_fn<Palette> fn{&palette};
    return range<it>(it(fn, 0), it(fn, Palette::size));
}

// ---------------------------------------------------------------------------
// conversions through a target's palette. A "target" is anything with a
// pixel_type, a palette_type and a palette() accessor (bitmaps, displays).

/// @brief Converts a pixel of target's type to PixelType, mapping through the
/// target's palette when the target is indexed.
/// @param target the source of the pixel (for its palette)
/// @param pixel the pixel, in target's pixel type
/// @param out_pixel receives the converted pixel
/// @param background optional: composite over this using the pixel's alpha
/// @return no_palette if the target is indexed but has no palette
template <typename Target, typename PixelType>
constexpr gfx_result convert_palette_to(const Target& target, typename Target::pixel_type pixel, PixelType* out_pixel, const PixelType* background = nullptr) {
    static_assert(!PixelType::is_indexed, "The result type must not be indexed");
    if (out_pixel == nullptr) return gfx_result::invalid_argument;
    if constexpr (Target::pixel_type::is_indexed) {
        const auto* pal = target.palette();
        if (pal == nullptr) return gfx_result::no_palette;
        typename Target::palette_type::mapped_pixel_type mapped;
        const gfx_result r = pal->map(pixel, &mapped);
        if (r != gfx_result::success) return r;
        return convert(mapped, out_pixel, background);
    } else {
        (void)target;
        return convert(pixel, out_pixel, background);
    }
}

/// @brief Converts a PixelType pixel to target's pixel type, choosing the nearest
/// palette entry when the target is indexed.
/// @param target the destination of the pixel (for its palette)
/// @param pixel the pixel to convert
/// @param out_pixel receives the pixel in target's type
/// @param background optional: composite over this (in target's type) using the pixel's alpha
/// @return no_palette if the target is indexed but has no palette
template <typename Target, typename PixelType>
constexpr gfx_result convert_palette_from(const Target& target, PixelType pixel, typename Target::pixel_type* out_pixel, const typename Target::pixel_type* background = nullptr) {
    if (out_pixel == nullptr) return gfx_result::invalid_argument;
    if constexpr (Target::pixel_type::is_indexed) {
        const auto* pal = target.palette();
        if (pal == nullptr) return gfx_result::no_palette;
        using mapped_t = typename Target::palette_type::mapped_pixel_type;
        mapped_t mapped;
        gfx_result r = gfx_result::success;
        if constexpr (PixelType::is_indexed) {
            static_assert(helpers::is_same_v<PixelType, typename Target::pixel_type>, "An indexed source must use the target's index type");
            if (background == nullptr) {
                *out_pixel = pixel;
                return gfx_result::success;
            }
            r = pal->map(pixel, &mapped);
        } else {
            mapped = convert<mapped_t>(pixel);
            r = gfx_result::success;
        }
        if (r != gfx_result::success) return r;
        if (background != nullptr) {
            mapped_t bg;
            r = pal->map(*background, &bg);
            if (r != gfx_result::success) return r;
            if constexpr (!PixelType::is_indexed) mapped = convert<mapped_t>(pixel, bg);
        }
        return pal->nearest(mapped, out_pixel);
    } else {
        static_assert(!PixelType::is_indexed, "Use convert_palette when the source is indexed");
        (void)target;
        return convert(pixel, out_pixel, background);
    }
}

/// @brief Converts a pixel from source's pixel type to destination's pixel type,
/// going through either side's palette as needed.
/// @param destination the target the pixel is going to
/// @param source the target the pixel came from
/// @param pixel the pixel, in source's pixel type
/// @param out_pixel receives the pixel in destination's pixel type
/// @param background optional: composite over this (in destination's type)
/// @return gfx_result::success, or an error
template <typename Destination, typename Source>
constexpr gfx_result convert_palette(const Destination& destination, const Source& source, typename Source::pixel_type pixel, typename Destination::pixel_type* out_pixel,
                           const typename Destination::pixel_type* background = nullptr) {
    using spx = typename Source::pixel_type;
    using dpx = typename Destination::pixel_type;
    if constexpr (!spx::is_indexed && !dpx::is_indexed) {
        (void)destination;
        (void)source;
        if (out_pixel == nullptr) return gfx_result::invalid_argument;
        return convert(pixel, out_pixel, background);
    } else if constexpr (spx::is_indexed && !dpx::is_indexed) {
        (void)destination;
        return convert_palette_to(source, pixel, out_pixel, background);
    } else if constexpr (!spx::is_indexed && dpx::is_indexed) {
        (void)source;
        return convert_palette_from(destination, pixel, out_pixel, background);
    } else {
        // both indexed: go through the source's mapped color
        typename Source::palette_type::mapped_pixel_type mapped;
        const gfx_result r = convert_palette_to(source, pixel, &mapped);
        if (r != gfx_result::success) return r;
        return convert_palette_from(destination, mapped, out_pixel, background);
    }
}

/// @brief A color as a draw target or a palette holds it: converted to its pixel
/// type, or the nearest entry's index where it's indexed. It's constexpr
/// when the palette is.
///
///     draw::fast_line(epd, r, color_for(epd, color<rgb_pixel<24>>::red));
///
/// For a palette whose colors are part of its type (cga_palette, ega_palette,
/// gsc_palette), color<Target>::red is the same thing with no target at hand.
/// @param target the target (a bitmap, a surface, a display) or the palette
/// @param pixel the color, in any pixel type that isn't indexed
/// @return the pixel (a default one if the target is indexed and has no palette)
template <typename Target, typename PixelType>
constexpr typename Target::pixel_type color_for(const Target& target, PixelType pixel) {
    static_assert(!PixelType::is_indexed, "give color_for() the color itself: an index means nothing without its own palette");
    typename Target::pixel_type result;
    if constexpr (helpers::is_palette_v<Target>) {
        (void)target.nearest(convert<typename Target::mapped_pixel_type>(pixel), &result);
    } else {
        (void)convert_palette_from(target, pixel, &result);
    }
    return result;
}
}  // namespace gfx
#endif
