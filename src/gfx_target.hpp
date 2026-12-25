#ifndef GFX_TARGET_HPP
#define GFX_TARGET_HPP
/// @file gfx_target.hpp
/// Draw targets: the contract that bitmaps, surfaces, displays and anything
/// else gfx draws to or from must meet, plus compile-time checks for it.
///
/// A draw source (readable target) has:
///
///     using pixel_type = ...;                // a gfx pixel
///     using palette_type = ...;              // palette_none<pixel_type> if not indexed
///     size16 dimensions() const;
///     rect16 bounds() const;
///     const palette_type* palette() const;   // indexed pixel types only
///     gfx_result point(point16 location, pixel_type* out_pixel) const;
///
/// palette() is the palette model of gfx 2.x: the palette instance lives on
/// the target. It is required when pixel_type is indexed, and a target whose
/// palette_type is palette_none should leave it out: nothing calls it then.
/// Generic code reads it through palette_of(target), which gives null for a
/// target without one.
///
/// A draw destination (writable target) has pixel_type, palette_type,
/// dimensions(), bounds() and (indexed only) palette(), plus:
///
///     gfx_result point(point16 location, pixel_type pixel);
///
/// Optional members. Draw routines detect these and use them when present:
///
///     gfx_result fill(const rect16& area, pixel_type pixel);   // destinations
///     gfx_result clear(const rect16& area);                     // destinations
///     gfx_span span(point16 location) const;                    // raw row memory, writable
///     gfx_cspan cspan(point16 location) const;                  // raw row memory, read-only
///     gfx_pspan pspan(point16 location) const;                  // row memory in PROGMEM (GFX_HAS_PROGMEM only)
///     template <typename S> gfx_result copy_from(const rect16& src_rect, const S& source,
///                                                point16 location);  // destinations
///
/// copy_from() is the hook for a destination that can copy faster than pixel
/// writes: a display driver blitting from bitmap memory with DMA, or a 2D
/// engine. draw::copy() calls it whenever the copy needs no blending, with
/// src_rect already cropped to the source and the landing rectangle (location,
/// src_rect's size) already inside the destination and the clip. It writes the
/// source pixels converted to its own type (any alpha written as is), or
/// returns gfx_result::not_supported for draw::copy() to do it instead.
///
/// span()/cspan() return the pixels from location to the end of its row (or the
/// target's edge), or an empty span where there is no directly addressable memory. The
/// length is in pixels, and for pixels that aren't whole bytes bit_offset says where in the
/// first byte they start, so a monochrome or 4-bit target can have them as well.
/// A source whose pixels are in PROGMEM has pspan() instead of cspan(): its
/// rows are read with memcpy_P, never with ordinary loads.
#include "gfx_palette.hpp"
#include "gfx_positioning.hpp"

namespace gfx {
namespace helpers {
template <typename T>
T&& declval_helper() noexcept;

// true when T::palette_type is palette_none
template <typename P>
struct is_palette_none_impl {
    static constexpr bool value = false;
};
template <typename Px>
struct is_palette_none_impl<palette_none<Px>> {
    static constexpr bool value = true;
};
template <typename T, typename = void>
struct has_palette_impl {
    static constexpr bool value = false;
};
template <typename T>
struct has_palette_impl<T, void_t<decltype(declval_helper<const T&>().palette())>> {
    static constexpr bool value = true;
};
// an indexed target must have palette(); others may leave it out
template <typename T>
struct palette_ok {
    static constexpr bool value = !T::pixel_type::is_indexed || has_palette_impl<T>::value;
};
template <typename T>
inline constexpr bool palette_ok_v = palette_ok<T>::value;
template <typename T, typename = void>
struct is_source_impl { static constexpr bool value = false; };
template <typename T>
struct is_source_impl<T, void_t<typename T::pixel_type, typename T::palette_type,
                                decltype(declval_helper<const T&>().dimensions()),
                                decltype(declval_helper<const T&>().bounds()),
                                decltype(declval_helper<const T&>().point(point16(), (typename T::pixel_type*)nullptr))>> {
    static constexpr bool value = is_pixel_v<typename T::pixel_type> && palette_ok_v<T>;
};
template <typename T, typename = void>
struct is_destination_impl { static constexpr bool value = false; };
template <typename T>
struct is_destination_impl<T, void_t<typename T::pixel_type, typename T::palette_type,
                                     decltype(declval_helper<const T&>().dimensions()),
                                     decltype(declval_helper<const T&>().bounds()),
                                     decltype(declval_helper<T&>().point(point16(), typename T::pixel_type()))>> {
    static constexpr bool value = is_pixel_v<typename T::pixel_type> && palette_ok_v<T>;
};
template <typename T, typename = void>
struct has_fill_impl { static constexpr bool value = false; };
template <typename T>
struct has_fill_impl<T, void_t<decltype(declval_helper<T&>().fill(rect16(), typename T::pixel_type()))>> { static constexpr bool value = true; };
template <typename T, typename = void>
struct has_clear_impl { static constexpr bool value = false; };
template <typename T>
struct has_clear_impl<T, void_t<decltype(declval_helper<T&>().clear(rect16()))>> { static constexpr bool value = true; };
template <typename T, typename = void>
struct has_span_impl { static constexpr bool value = false; };
template <typename T>
struct has_span_impl<T, void_t<decltype(declval_helper<const T&>().span(point16()))>> {
    static constexpr bool value = is_same_v<decltype(declval_helper<const T&>().span(point16())), gfx_span>;
};
template <typename T, typename = void>
struct has_cspan_impl { static constexpr bool value = false; };
template <typename T>
struct has_cspan_impl<T, void_t<decltype(declval_helper<const T&>().cspan(point16()))>> {
    static constexpr bool value = is_same_v<decltype(declval_helper<const T&>().cspan(point16())), gfx_cspan>;
};
template <typename T, typename = void>
struct has_pspan_impl { static constexpr bool value = false; };
#ifdef GFX_HAS_PROGMEM
template <typename T>
struct has_pspan_impl<T, void_t<decltype(declval_helper<const T&>().pspan(point16()))>> {
    static constexpr bool value = is_same_v<decltype(declval_helper<const T&>().pspan(point16())), gfx_pspan>;
};
#endif
template <typename D, typename S, typename = void>
struct has_copy_from_impl { static constexpr bool value = false; };
template <typename D, typename S>
struct has_copy_from_impl<D, S, void_t<decltype(declval_helper<D&>().copy_from(rect16(), declval_helper<const S&>(), point16()))>> {
    static constexpr bool value = true;
};
}  // namespace helpers

/// @brief True if T is a draw source: it can be read from (see the file comment).
template <typename T>
inline constexpr bool is_draw_source_v = helpers::is_source_impl<T>::value;
/// @brief True if T is a draw destination: it can be written to (see the file comment).
template <typename T>
inline constexpr bool is_draw_destination_v = helpers::is_destination_impl<T>::value;
/// @brief True when a palette type is palette_none (a target without a palette).
template <typename Palette>
inline constexpr bool is_palette_none_v = helpers::is_palette_none_impl<Palette>::value;
/// @brief True when a target has a palette() accessor.
template <typename T>
inline constexpr bool has_palette_v = helpers::has_palette_impl<T>::value;
/// @brief A target's palette: palette() when it has one, else null.
/// @param target the target
/// @return the palette, or null
template <typename T>
constexpr const typename T::palette_type* palette_of(const T& target) {
    if constexpr (has_palette_v<T>) {
        return target.palette();
    } else {
        (void)target;
        return nullptr;
    }
}
/// @brief True if T has fill(const rect16&, pixel_type).
template <typename T>
inline constexpr bool has_fill_v = helpers::has_fill_impl<T>::value;
/// @brief True if T has clear(const rect16&).
template <typename T>
inline constexpr bool has_clear_v = helpers::has_clear_impl<T>::value;
/// @brief True if T has span(point16) returning writable row memory.
template <typename T>
inline constexpr bool has_span_v = helpers::has_span_impl<T>::value;
/// @brief True if T has cspan(point16) returning read-only row memory.
template <typename T>
inline constexpr bool has_cspan_v = helpers::has_cspan_impl<T>::value;
/// @brief True if T has pspan(point16) returning row memory in PROGMEM (a
/// progmem_bitmap where GFX_HAS_PROGMEM is defined). Always false elsewhere.
template <typename T>
inline constexpr bool has_pspan_v = helpers::has_pspan_impl<T>::value;
/// @brief True if Destination has copy_from(const rect16&, const Source&, point16).
template <typename Destination, typename Source>
inline constexpr bool has_copy_from_v = helpers::has_copy_from_impl<Destination, Source>::value;

namespace helpers {
// Fills a rectangle (already cropped to dst) with fill() if dst has it,
// otherwise pixel by pixel.
template <typename Destination>
gfx_result fill_rect(Destination& dst, const rect16& area, typename Destination::pixel_type pixel) {
    if constexpr (has_fill_v<Destination>) {
        return dst.fill(area, pixel);
    } else {
        for (uint32_t y = area.top(); y <= area.bottom(); ++y) {
            for (uint32_t x = area.left(); x <= area.right(); ++x) {
                const gfx_result r = dst.point(point16(uint16_t(x), uint16_t(y)), pixel);
                if (r != gfx_result::success) return r;
            }
        }
        return gfx_result::success;
    }
}
}  // namespace helpers
}  // namespace gfx
#endif
