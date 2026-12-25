#ifndef GFX_PIXEL_HPP
#define GFX_PIXEL_HPP
/// @file gfx_pixel.hpp
/// Pixel formats, channel access, conversion and blending.
///
/// A pixel type is a list of channels plus a byte order:
///
///     using rgb565 = pixel<endian::native,
///         channel_traits<channel_name::R, 5>,
///         channel_traits<channel_name::G, 6>,
///         channel_traits<channel_name::B, 5>>;
///
/// Layout. Channels are packed in declaration order, the first channel in the
/// highest used bits. The value fills from the least significant bit: a 24-bit
/// pixel in a uint32_t uses bits 0-23 (0x00RRGGBB for R,G,B).
///
/// Byte order. A pixel's integer `value` is its memory sample: the pixel's
/// bytes exactly as they sit in a bitmap, loaded as a native integer into the
/// low bytes. For a native-endian pixel that is simply the logical value. For
/// a non-native pixel, logical_value() swaps the bytes back. Byte order only
/// applies to pixels that are a whole number of bytes; any other size must be
/// native, and is packed MSB-first within bitmap rows.
///
/// Copy by default. Plain verbs (channel(v), blend8(...)) return a modified
/// copy; `_in_place` verbs mutate and return *this.
#include "gfx_core.hpp"
#include "gfx_math.hpp"
#ifndef GFX_NO_FLOATING_POINT
#include <math.h>
#endif

/// @brief Declares a channel name type inside channel_name.
#define GFX_CHANNEL_NAME(x)                                  \
    struct x {                                               \
        /** @brief The channel's name. @return the name */  \
        static constexpr const char* value() { return #x; } \
    };

namespace gfx {

/// @brief Predefined channel names. A channel's name decides what it means in
/// conversions; nop channels are padding and are ignored.
struct channel_name {
    /// @brief Red.
    GFX_CHANNEL_NAME(R)
    /// @brief Green.
    GFX_CHANNEL_NAME(G)
    /// @brief Blue.
    GFX_CHANNEL_NAME(B)
    /// @brief Alpha (opacity). Not a color channel.
    GFX_CHANNEL_NAME(A)
    /// @brief Hue (HSV, HSL).
    GFX_CHANNEL_NAME(H)
    /// @brief Saturation (HSV, HSL).
    GFX_CHANNEL_NAME(S)
    /// @brief Value (HSV) or red projection (Y'UV).
    GFX_CHANNEL_NAME(V)
    /// @brief Blue projection (Y'UV).
    GFX_CHANNEL_NAME(U)
    /// @brief Luma (Y'UV, YCbCr) or yellow (CMYK).
    GFX_CHANNEL_NAME(Y)
    /// @brief Luminosity (grayscale, HSL).
    GFX_CHANNEL_NAME(L)
    /// @brief Blue difference (YCbCr, as in JPEG).
    GFX_CHANNEL_NAME(Cb)
    /// @brief Red difference (YCbCr, as in JPEG).
    GFX_CHANNEL_NAME(Cr)
    /// @brief Cyan (CMYK).
    GFX_CHANNEL_NAME(C)
    /// @brief Magenta (CMYK).
    GFX_CHANNEL_NAME(M)
    /// @brief Black (CMYK).
    GFX_CHANNEL_NAME(K)
    /// @brief White (RGBW).
    GFX_CHANNEL_NAME(W)
    /// @brief Palette index (indexed color).
    GFX_CHANNEL_NAME(index)
    /// @brief Padding. Holds no data.
    GFX_CHANNEL_NAME(nop)
};

namespace helpers {
// the largest value of a BitDepth-bit unsigned integer
constexpr uint64_t channel_max_for(size_t bit_depth) {
    return bit_depth >= 64 ? ~uint64_t(0) : ((uint64_t(1) << bit_depth) - 1);
}
template <typename Name>
inline constexpr bool is_nop_v = is_same_v<Name, channel_name::nop>;
}  // namespace helpers

/// @brief Describes one channel of a pixel.
/// @tparam Name a channel_name type (channel_name::R, ...)
/// @tparam BitDepth the number of bits (1 to 64)
/// @tparam Min the smallest valid value
/// @tparam Max the largest valid value (default: all bits set; 0 for nop)
/// @tparam Default the value a default-constructed pixel gets (default: Min)
/// @tparam Scale the value that means "full", used when converting (default: Max)
/// @tparam ColorChannel whether the channel carries color (default: not for A or nop)
template <typename Name, size_t BitDepth,
          bits::uintx<bits::get_word_size(BitDepth)> Min = 0,
          bits::uintx<bits::get_word_size(BitDepth)> Max = helpers::is_nop_v<Name> ? 0 : bits::uintx<bits::get_word_size(BitDepth)>(helpers::channel_max_for(BitDepth)),
          bits::uintx<bits::get_word_size(BitDepth)> Default = helpers::is_nop_v<Name> ? 0 : Min,
          bits::uintx<bits::get_word_size(BitDepth)> Scale = helpers::is_nop_v<Name> ? 1 : Max,
          bool ColorChannel = !(helpers::is_nop_v<Name> || helpers::is_same_v<Name, channel_name::A>)>
struct channel_traits {
    /// @brief This type.
    using type = channel_traits;
    /// @brief The channel's name type.
    using name_type = Name;
    /// @brief The smallest unsigned integer type that holds the channel.
    using int_type = bits::uintx<bits::get_word_size(BitDepth)>;
#ifndef GFX_NO_FLOATING_POINT
    /// @brief The floating point type used by the real-valued accessors.
    using real_type = helpers::conditional_t<(BitDepth > 16), double, float>;
#endif
    /// @brief The number of bits.
    static constexpr size_t bit_depth = BitDepth;
    /// @brief The smallest valid value.
    static constexpr int_type min = Min;
    /// @brief The largest valid value.
    static constexpr int_type max = Max;
    /// @brief The default value.
    static constexpr int_type default_ = Default;
    /// @brief The value that means "full".
    static constexpr int_type scale = Scale;
    /// @brief A mask of BitDepth low bits.
    static constexpr int_type mask = int_type(helpers::channel_max_for(BitDepth));
    /// @brief True if the channel carries color.
    static constexpr bool color_channel = ColorChannel;
    /// @brief The channel's name as text.
    /// @return the channel's name as text
    static constexpr const char* name() { return Name::value(); }

    static_assert(BitDepth > 0, "Bit depth must be greater than 0");
    static_assert(BitDepth <= 64, "Bit depth must be 64 or less");
    static_assert(Min <= Max, "Min must be less than or equal to Max");
    static_assert(Default >= Min && Default <= Max, "Default must be between Min and Max");
    static_assert(uint64_t(Max) <= helpers::channel_max_for(BitDepth), "Max does not fit in the bit depth");
    static_assert(Scale > 0, "Scale must not be zero");
};

namespace helpers {
// the type at Index in a pack
template <size_t Index, typename T, typename... Ts>
struct type_at { using type = typename type_at<Index - 1, Ts...>::type; };
template <typename T, typename... Ts>
struct type_at<0, T, Ts...> { using type = T; };

// how far channel Index is shifted left in a pixel's logical value
template <typename... Channels>
constexpr size_t channel_shift(size_t index) {
    constexpr size_t depths[] = {Channels::bit_depth...};
    size_t total = 0;
    for (size_t i = 0; i < sizeof...(Channels); ++i) total += depths[i];
    size_t left = 0;
    for (size_t i = 0; i < index; ++i) left += depths[i];
    return total - left - depths[index];
}
// true if one of the channels is named Name and carries color
template <typename Name, typename Channel>
constexpr bool is_color_name_of() {
    return is_same_v<Name, typename Channel::name_type> && Channel::color_channel;
}
template <typename Name, typename... Channels>
constexpr bool is_color_name_in() {
    // one call per channel: gcc 7 (AVR) warns on && inside a || fold
    return (is_color_name_of<Name, Channels>() || ...);
}
// the index of Name among Names, or -1
template <typename Name, typename... Names>
constexpr int index_of() {
    constexpr bool matches[] = {false, is_same_v<Name, Names>...};
    for (size_t i = 1; i < sizeof(matches) / sizeof(bool); ++i) {
        if (matches[i]) return int(i - 1);
    }
    return -1;
}
}  // namespace helpers

/// @brief Describes one channel at a specific position within a pixel type.
/// Obtain it with PixelType::channel_by_index<I> or channel_by_name<Name>.
template <typename PixelType, typename ChannelTraits, size_t Index, size_t Shift>
struct pixel_channel final {
    /// @brief The pixel type this channel belongs to.
    using pixel_type = PixelType;
    /// @brief The channel's traits.
    using traits_type = ChannelTraits;
    /// @brief The channel's name type.
    using name_type = typename ChannelTraits::name_type;
    /// @brief The channel's integer type.
    using int_type = typename ChannelTraits::int_type;
#ifndef GFX_NO_FLOATING_POINT
    /// @brief The channel's floating point type.
    using real_type = typename ChannelTraits::real_type;
#endif
    /// @brief The pixel's integer type.
    using pixel_int_type = typename PixelType::int_type;
    /// @brief The channel's position among the pixel's channels.
    static constexpr size_t index = Index;
    /// @brief The number of bits.
    static constexpr size_t bit_depth = ChannelTraits::bit_depth;
    /// @brief How far the channel is shifted left within the pixel's logical value.
    static constexpr size_t shift = Shift;
    /// @brief A mask of the channel's bits, unshifted.
    static constexpr int_type value_mask = ChannelTraits::mask;
    /// @brief A mask of the channel's bits within the pixel's logical value.
    static constexpr pixel_int_type channel_mask = pixel_int_type(pixel_int_type(value_mask) << shift);
    /// @brief The smallest valid value.
    static constexpr int_type min = ChannelTraits::min;
    /// @brief The largest valid value.
    static constexpr int_type max = ChannelTraits::max;
    /// @brief The default value.
    static constexpr int_type default_ = ChannelTraits::default_;
    /// @brief The value that means "full".
    static constexpr int_type scale = ChannelTraits::scale;
    /// @brief True if the channel carries color.
    static constexpr bool color_channel = ChannelTraits::color_channel;
    /// @brief The channel's name as text.
    /// @return the channel's name as text
    static constexpr const char* name() { return ChannelTraits::name(); }
};

// ---------------------------------------------------------------------------
// Q16 channel helpers (65536 represents 1.0). The arithmetic is gfx::math's;
// these only add what is specific to channels.
namespace helpers {
constexpr uint32_t fp16_one = math::fx_one<16, uint32_t>;
constexpr uint32_t fp16_half = math::fx_half<16, uint32_t>;
// raw channel value -> Q16 [0..65536], capped at 16 bits of precision
constexpr uint32_t channel_to_fp16(uint64_t v, size_t bit_depth, uint64_t scale) {
    if (scale == 0) return 0;
    const int s = (bit_depth > 16) ? (int)(bit_depth - 16) : 0;
    uint64_t sc = scale >> s;
    if (sc == 0) sc = 1;
    const uint64_t vv = v >> s;
    // 32-bit division when it fits: a 64-bit divide is a library call on most MCUs
    if (vv <= 0xFFFFu && sc <= 0xFFFFu) return math::round_div<uint32_t>((uint32_t)vv * fp16_one, (uint32_t)sc);
    return (uint32_t)math::mul_div<uint64_t>(vv, fp16_one, sc);
}
// channel value -> Q16, with the path picked per channel at compile time:
// channels up to 16 bits (all the common ones) are 32-bit math only
template <typename Channel>
constexpr uint32_t channel_to_fp16_t(uint64_t v) {
    constexpr uint64_t scale = uint64_t(Channel::scale);
    if constexpr (Channel::bit_depth <= 16 && scale == 255) {
        // round(v * 65536 / 255) exactly, without the divide
        const uint32_t u = uint32_t(v);
        return u * 257u + (u >> 7);
    } else if constexpr (Channel::bit_depth <= 16 && scale > 0 && scale <= 0xFFFFu) {
        // v * 65536 + scale / 2 < 2^32; the divisor is a constant
        return math::round_div<uint32_t>(uint32_t(v) * fp16_one, uint32_t(scale));
    } else {
        return channel_to_fp16(v, Channel::bit_depth, scale);
    }
}
// Q16 [0..65536] -> channel value, rounded and clamped
template <typename Channel>
constexpr typename Channel::int_type fp16_to_channel(uint32_t n) {
    if constexpr (uint64_t(Channel::scale) <= 0xFFFFu) {
        // n <= 65536 and scale < 65536, so n * scale + half fits in 32 bits
        if (n > fp16_one) n = fp16_one;
        const uint32_t dv = math::fx_mul_narrow<16, uint32_t>(n, uint32_t(Channel::scale));
        return (typename Channel::int_type)math::clamp<uint32_t>(dv, uint32_t(Channel::min), uint32_t(Channel::max));
    } else {
        const uint64_t dv = math::fx_mul<16, uint64_t>(n, (uint64_t)Channel::scale);
        return (typename Channel::int_type)math::clamp<uint64_t>(dv, (uint64_t)Channel::min, (uint64_t)Channel::max);
    }
}
// a Q16 value clamped to [0, 1]
constexpr uint32_t fp16_clampu(int64_t v) {
    return (uint32_t)math::clamp<int64_t>(v, 0, fp16_one);
}
// a Q16 value clamped to [0, 1], for sums that fit in 32 bits
constexpr uint32_t fp16_clampu(int32_t v) {
    return v < 0 ? 0u : uint32_t(v) > fp16_one ? fp16_one : uint32_t(v);
}
constexpr uint32_t fp16_hue2rgb(int64_t p, int64_t q, int64_t t) {
    if (t < 0) t += (int64_t)fp16_one;
    if (t > (int64_t)fp16_one) t -= (int64_t)fp16_one;
    const int64_t s6 = (int64_t)fp16_one / 6;
    const int64_t h2 = (int64_t)fp16_one / 2;
    const int64_t t3 = (2 * (int64_t)fp16_one) / 3;
    if (t < s6) return fp16_clampu(p + math::fx_mul<16, int64_t>(q - p, 6 * t));
    if (t < h2) return fp16_clampu(q);
    if (t < t3) return fp16_clampu(p + math::fx_mul<16, int64_t>(q - p, (t3 - t) * 6));
    return fp16_clampu(p);
}
// the number of bits in v (v > 0)
constexpr int bits_for(uint32_t v) {
    int n = 0;
    while (v) {
        ++n;
        v >>= 1;
    }
    return n;
}
// every non-padding channel of P runs from 0 to its mask, with that as its scale
template <typename P>
constexpr bool plain_channels() {
    bool ok = true;
    P::for_each_channel([&](auto ch) {
        using c = decltype(ch);
        if constexpr (!is_nop_v<typename c::name_type>) {
            ok = ok && c::min == 0 && c::max == c::value_mask && c::scale == c::max;
        }
    });
    return ok;
}
// rescales a value between two channels' ranges
template <typename ChannelLhs, typename ChannelRhs>
constexpr typename ChannelRhs::int_type convert_channel_depth(uint64_t v) {
    if constexpr (ChannelLhs::bit_depth == ChannelRhs::bit_depth && ChannelLhs::scale == ChannelRhs::scale) {
        return (typename ChannelRhs::int_type)v;
    } else if constexpr (ChannelLhs::bit_depth <= 16 && ChannelRhs::bit_depth <= 16 && uint64_t(ChannelLhs::scale) > 0 &&
                         uint64_t(ChannelLhs::scale) <= 0xFFFFu && uint64_t(ChannelRhs::scale) <= 0xFFFFu) {
        // one rounded rescale in 32 bits; the divisor is a constant, so it
        // compiles to a multiply (no Q16 round trip, no 64-bit math)
        constexpr uint32_t from = uint32_t(ChannelLhs::scale), to = uint32_t(ChannelRhs::scale);
        constexpr bool full_from = (from & (from + 1)) == 0, full_to = (to & (to + 1)) == 0;
        if constexpr (full_from && full_to && to < from) {
            // narrowing a full-range channel (8 bits to 5 or 6, say): keep the
            // top bits, one shift, as 2.x and most embedded libraries do. Never
            // more than a step off, exact at 0 and full scale, monotonic.
            constexpr int a = helpers::bits_for(from), b = helpers::bits_for(to);  // 2^a - 1, 2^b - 1
            return (typename ChannelRhs::int_type)(uint32_t(v) >> (a - b));
        } else if constexpr (full_from && full_to && to > from) {
            // widening a full-range channel (5 or 6 bits to 8, say): repeat
            // the bits, no divide. At most one step of the wider channel off
            // the exact rescale, exact at 0 and full scale, monotonic, and
            // narrowing back (above) returns the original value.
            constexpr int a = helpers::bits_for(from), b = helpers::bits_for(to);
            const uint32_t u = uint32_t(v);
            uint32_t r = u << (b - a);
            for (int sh = b - a; sh > 0; sh -= a) r |= sh >= a ? u << (sh - a) : u >> (a - sh);
            return (typename ChannelRhs::int_type)r;
        } else {
            // (an else, not a fall-through: MSVC warns C4702 on code after a
            // returning if constexpr)
            uint32_t r = (uint32_t(v) * to + from / 2) / from;
            if (r < uint32_t(ChannelRhs::min)) r = uint32_t(ChannelRhs::min);
            if (r > uint32_t(ChannelRhs::max)) r = uint32_t(ChannelRhs::max);
            return (typename ChannelRhs::int_type)r;
        }
    } else {
        return fp16_to_channel<ChannelRhs>(channel_to_fp16_t<ChannelLhs>(v));
    }
}
}  // namespace helpers

/// @brief A pixel: a set of channels packed into one integer, in a given byte order.
/// @tparam Endian the byte order of the pixel in memory (endian::native for most uses)
/// @tparam ChannelTraits the channels, first channel in the highest bits
template <endian Endian, typename... ChannelTraits>
struct pixel {
    static_assert(sizeof...(ChannelTraits) > 0, "A pixel must have at least one channel");

    /// @brief This type.
    using type = pixel;
    /// @brief The number of channels, including padding.
    static constexpr size_t channels = sizeof...(ChannelTraits);
    /// @brief The total number of bits.
    static constexpr size_t bit_depth = (ChannelTraits::bit_depth + ...);
    /// @brief The smallest unsigned integer type that holds the pixel.
    using int_type = bits::uintx<bits::get_word_size(bit_depth)>;
    /// @brief The number of bytes the pixel occupies in a packed buffer.
    static constexpr size_t packed_size = (bit_depth + 7) / 8;
    /// @brief The number of bits in packed_size bytes.
    static constexpr size_t packed_size_bits = packed_size * 8;
    /// @brief True if the pixel is a whole number of bytes.
    static constexpr bool byte_aligned = 0 == (bit_depth % 8);
    /// @brief The size in bytes if byte aligned, otherwise 0.
    static constexpr size_t byte_alignment = byte_aligned ? bit_depth / 8 : 0;
    /// @brief The byte order this type was declared with.
    static constexpr endian byte_order = Endian;
    /// @brief True if `value` holds bytes in the opposite order to the logical value.
    static constexpr bool swapped = byte_aligned && packed_size > 1 && Endian != endian::native;
    /// @brief The number of color channels.
    static constexpr size_t color_channels = ((ChannelTraits::color_channel ? 1 : 0) + ...);
    /// @brief The number of bits in color channels.
    static constexpr size_t color_bit_depth = ((ChannelTraits::color_channel ? ChannelTraits::bit_depth : 0) + ...);
    /// @brief The number of non-padding channels.
    static constexpr size_t value_channels = ((helpers::is_nop_v<typename ChannelTraits::name_type> ? 0 : 1) + ...);
    /// @brief True if there is an alpha channel.
    static constexpr bool has_alpha = helpers::index_of<channel_name::A, typename ChannelTraits::name_type...>() >= 0;
    /// @brief True if this is an indexed (palette) pixel.
    static constexpr bool is_indexed = helpers::index_of<channel_name::index, typename ChannelTraits::name_type...>() >= 0;
    /// @brief A mask of the bits the logical value uses.
    static constexpr int_type mask = int_type(helpers::channel_max_for(bit_depth));
    /// @brief The index of the alpha channel, or 0 when there is none (check has_alpha).
    static constexpr size_t alpha_index = has_alpha ? size_t(helpers::index_of<channel_name::A, typename ChannelTraits::name_type...>()) : 0;

    static_assert(bit_depth <= HTCW_MAX_WORD, "Bit depth exceeds the largest machine word");
    static_assert(byte_aligned || packed_size == 1 || Endian == endian::native,
                  "Only pixels that are a whole number of bytes can have a non-native byte order");

   private:
    template <size_t... Is>
    struct index_list {};
    template <size_t N, size_t... Is>
    struct make_list : make_list<N - 1, N - 1, Is...> {};
    template <size_t... Is>
    struct make_list<0, Is...> { using type = index_list<Is...>; };
    using all_indices_type = typename make_list<channels>::type;

   public:
    /// @brief The channel at Index (0 is the first declared).
    template <size_t Index>
    using channel_by_index = pixel_channel<pixel, typename helpers::type_at<Index, ChannelTraits...>::type, Index, helpers::channel_shift<ChannelTraits...>(Index)>;
    /// @brief The index of the channel named Name, as `::value` (-1 if absent).
    template <typename Name>
    struct channel_index_by_name {
        /// @brief The index, or -1.
        static constexpr int value = helpers::index_of<Name, typename ChannelTraits::name_type...>();
    };
    /// @brief The index of the channel named Name (-1 if absent).
    template <typename Name>
    static constexpr int channel_index_by_name_v = channel_index_by_name<Name>::value;
    /// @brief The channel named Name. A compile error if absent.
    template <typename Name>
    using channel_by_name = channel_by_index<size_t(channel_index_by_name_v<Name>)>;
    /// @brief True (`::value`) if every name in Names is a channel of this pixel.
    template <typename... Names>
    struct has_channel_names {
        /// @brief The result.
        static constexpr bool value = ((channel_index_by_name<Names>::value >= 0) && ...);
    };
    /// @brief True if every name in Names is a channel of this pixel.
    template <typename... Names>
    static constexpr bool has_channel_names_v = has_channel_names<Names...>::value;
    /// @brief True (`::value`) if the color channels are exactly Names, in any order.
    template <typename... Names>
    struct is_color_model {
        /// @brief The result.
        static constexpr bool value = sizeof...(Names) == color_channels && (helpers::is_color_name_in<Names, ChannelTraits...>() && ...);
    };
    /// @brief True if the color channels are exactly Names, in any order.
    template <typename... Names>
    static constexpr bool is_color_model_v = is_color_model<Names...>::value;
    /// @brief True (`::value`) if PixelRhs has the same channels as this pixel, in the same order.
    template <typename PixelRhs>
    struct equals {
        /// @brief The result.
        static constexpr bool value = helpers::is_same_v<typename PixelRhs::template rebind_endian<Endian>, pixel>;
    };
    /// @brief True if PixelRhs has the same channels as this pixel, in the same order.
    template <typename PixelRhs>
    static constexpr bool equals_v = equals<PixelRhs>::value;
    /// @brief True (`::value`) if PixelRhs is exactly this type.
    template <typename PixelRhs>
    struct equals_exact {
        /// @brief The result.
        static constexpr bool value = helpers::is_same_v<PixelRhs, pixel>;
    };
    /// @brief True if PixelRhs is exactly this type.
    template <typename PixelRhs>
    static constexpr bool equals_exact_v = equals_exact<PixelRhs>::value;
    /// @brief This pixel's channels with another byte order.
    template <endian E>
    using rebind_endian = pixel<E, ChannelTraits...>;

    /// @brief The memory sample: the pixel's bytes as they sit in a buffer, loaded
    /// as a native integer into the low packed_size bytes.
    int_type value;

    /// @brief Constructs a pixel with every channel at its default (alpha opaque).
    constexpr pixel() : value(0) {
        int_type l = 0;
        size_t s = bit_depth;  // each channel's shift, counted down
        ((l = put_raw(l, (s -= ChannelTraits::bit_depth), ChannelTraits::mask, ChannelTraits::default_)), ...);
        value = to_memory(l);
    }
    /// @brief Constructs a pixel from a value for every channel, padding included,
    /// in declaration order. Values are clamped to each channel's range.
    /// @param values each channel's value, in channel order
    constexpr pixel(typename ChannelTraits::int_type... values) : value(0) {
        int_type l = 0;
        size_t s = bit_depth;  // each channel's shift, counted down
        ((l = put_clamped<ChannelTraits>(l, (s -= ChannelTraits::bit_depth), values)), ...);
        value = to_memory(l);
    }
    /// @brief Constructs a pixel from a value for every channel except padding
    /// (nop) channels, which are zero. Only available when the pixel has padding.
    /// @param values the values
    /// @return the result
    template <typename... Values, typename = helpers::enable_if_t<(sizeof...(Values) == value_channels) && (value_channels != channels) && (value_channels > 0)>>
    constexpr pixel(Values... values) : value(0) {
        const uint64_t vals[] = {uint64_t(values)...};
        int_type l = 0;
        size_t vi = 0, s = bit_depth;  // s: each channel's shift, counted down
        ((l = helpers::is_nop_v<typename ChannelTraits::name_type> ? (s -= ChannelTraits::bit_depth, l) : put_clamped<ChannelTraits>(l, (s -= ChannelTraits::bit_depth), vals[vi++])), ...);
        value = to_memory(l);
    }

    /// @brief Constructs a pixel from its memory sample.
    /// @param value the memory sample
    /// @return the pixel
    static constexpr pixel from_value(int_type value) {
        pixel result;
        result.value = value;
        return result;
    }
    /// @brief Constructs a pixel from its logical value (channels packed, native order).
    /// @param logical the logical value (channels packed, first channel highest)
    /// @return the pixel
    static constexpr pixel from_logical(int_type logical) {
        return from_value(to_memory(logical & mask));
    }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief Constructs a pixel from a real value (0 to 1) for every channel, padding included.
    /// @param values each channel's value from 0 to 1, in channel order
    /// @return the pixel
    static constexpr pixel from_real(typename ChannelTraits::real_type... values) {
        int_type l = 0;
        size_t s = bit_depth;  // each channel's shift, counted down
        ((l = put_clamped<ChannelTraits>(l, (s -= ChannelTraits::bit_depth), real_to_int<ChannelTraits>(values))), ...);
        return from_logical(l);
    }
#endif

    /// @brief The logical value: channels packed in native byte order.
    /// @return the logical value: channels packed in native byte order
    constexpr int_type logical_value() const { return to_logical(value); }

    /// @brief True if the memory samples are equal.
    /// @param rhs the other operand
    /// @return true if the memory samples are equal
    constexpr bool operator==(const pixel& rhs) const { return value == rhs.value; }
    /// @brief True if the memory samples differ.
    /// @param rhs the other operand
    /// @return true if the memory samples differ
    constexpr bool operator!=(const pixel& rhs) const { return value != rhs.value; }

    // ---- channel access by index ----
    /// @brief Gets channel Index.
    /// @return the channel's value
    template <size_t Index>
    constexpr typename channel_by_index<Index>::int_type channel() const {
        using ch = channel_by_index<Index>;
        return typename ch::int_type((logical_value() >> ch::shift) & ch::value_mask);
    }
    /// @brief Sets channel Index, clamped to its range.
    /// @param v the value
    /// @return *this
    template <size_t Index>
    constexpr pixel& channel_in_place(typename channel_by_index<Index>::int_type v) {
        using ch = channel_by_index<Index>;
        value = to_memory(put_clamped<typename ch::traits_type>(logical_value(), ch::shift, v));
        return *this;
    }
    /// @brief Returns a copy with channel Index set, clamped to its range.
    /// @param v the value
    /// @return a copy with channel Index set, clamped to its range
    template <size_t Index>
    [[nodiscard]] constexpr pixel channel(typename channel_by_index<Index>::int_type v) const {
        return pixel(*this).template channel_in_place<Index>(v);
    }
    /// @brief Gets channel Index scaled to 0-255.
    /// @return the channel's value, 0-255
    template <size_t Index>
    constexpr uint8_t channel8() const {
        using ch = channel_by_index<Index>;
        if constexpr (ch::bit_depth == 8 && ch::min == 0 && ch::scale == 255) {
            return uint8_t(channel<Index>());  // already 0-255
        } else {
            using U = math::uint_for_bits<ch::bit_depth + 9>;
            return uint8_t((U(channel<Index>()) * 255u + U(ch::scale) / 2) / U(ch::scale));
        }
    }
    /// @brief Sets channel Index from a 0-255 value.
    /// @param v the value
    /// @return *this
    template <size_t Index>
    constexpr pixel& channel8_in_place(uint8_t v) {
        using ch = channel_by_index<Index>;
        using U = math::uint_for_bits<ch::bit_depth + 9>;
        return channel_in_place<Index>(typename ch::int_type((U(v) * U(ch::scale) + 127u) / 255u));
    }
    /// @brief Returns a copy with channel Index set from a 0-255 value.
    /// @param v the value
    /// @return a copy with channel Index set from a 0-255 value
    template <size_t Index>
    [[nodiscard]] constexpr pixel channel8(uint8_t v) const {
        return pixel(*this).template channel8_in_place<Index>(v);
    }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief Gets channel Index as a real value (0 to 1 of its scale).
    /// @return the channel's value, 0 to 1
    template <size_t Index>
    constexpr typename channel_by_index<Index>::real_type channelr() const {
        using ch = channel_by_index<Index>;
        return typename ch::real_type(channel<Index>()) / typename ch::real_type(ch::scale);
    }
    /// @brief Sets channel Index from a real value (0 to 1 of its scale).
    /// @param v the value
    /// @return *this
    template <size_t Index>
    constexpr pixel& channelr_in_place(typename channel_by_index<Index>::real_type v) {
        using ch = channel_by_index<Index>;
        return channel_in_place<Index>(typename ch::int_type(real_to_int<typename ch::traits_type>(v)));
    }
    /// @brief Returns a copy with channel Index set from a real value.
    /// @param v the value
    /// @return a copy with channel Index set from a real value
    template <size_t Index>
    [[nodiscard]] constexpr pixel channelr(typename channel_by_index<Index>::real_type v) const {
        return pixel(*this).template channelr_in_place<Index>(v);
    }
#endif

    // ---- channel access by name ----
    /// @brief Gets the channel named Name.
    /// @return the channel's value
    template <typename Name>
    constexpr auto channel() const {
        return channel<size_t(channel_index_by_name_v<Name>)>();
    }
    /// @brief Sets the channels named Names to values, in order.
    /// @param values the values
    /// @return *this
    template <typename... Names>
    constexpr pixel& channel_in_place(typename channel_by_name<Names>::int_type... values) {
        (channel_in_place<size_t(channel_index_by_name_v<Names>)>(values), ...);
        return *this;
    }
    /// @brief Returns a copy with the channels named Names set to values, in order.
    /// @param values the values
    /// @return the result
    template <typename... Names, typename = helpers::enable_if_t<(sizeof...(Names) > 0)>>
    [[nodiscard]] constexpr pixel channel(typename channel_by_name<Names>::int_type... values) const {
        return pixel(*this).template channel_in_place<Names...>(values...);
    }
    /// @brief Gets the channel named Name scaled to 0-255.
    /// @return the channel's value, 0-255
    template <typename Name>
    constexpr uint8_t channel8() const {
        return channel8<size_t(channel_index_by_name_v<Name>)>();
    }
    /// @brief Sets the channel named Name from a 0-255 value.
    /// @param v the value
    /// @return *this
    template <typename Name>
    constexpr pixel& channel8_in_place(uint8_t v) {
        return channel8_in_place<size_t(channel_index_by_name_v<Name>)>(v);
    }
    /// @brief Returns a copy with the channel named Name set from a 0-255 value.
    /// @param v the value
    /// @return a copy with the channel named Name set from a 0-255 value
    template <typename Name>
    [[nodiscard]] constexpr pixel channel8(uint8_t v) const {
        return pixel(*this).template channel8_in_place<Name>(v);
    }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief Gets the channel named Name as a real value (0 to 1).
    /// @return the channel's value, 0 to 1
    template <typename Name>
    constexpr auto channelr() const {
        return channelr<size_t(channel_index_by_name_v<Name>)>();
    }
    /// @brief Sets the channel named Name from a real value (0 to 1).
    /// @param v the value
    /// @return *this
    template <typename Name>
    constexpr pixel& channelr_in_place(typename channel_by_name<Name>::real_type v) {
        return channelr_in_place<size_t(channel_index_by_name_v<Name>)>(v);
    }
    /// @brief Returns a copy with the channel named Name set from a real value.
    /// @param v the value
    /// @return a copy with the channel named Name set from a real value
    template <typename Name>
    [[nodiscard]] constexpr pixel channelr(typename channel_by_name<Name>::real_type v) const {
        return pixel(*this).template channelr_in_place<Name>(v);
    }
#endif

    // ---- opacity ----
    /// @brief The alpha channel scaled to 0-255; 255 when there is no alpha channel.
    /// @return the alpha channel scaled to 0-255; 255 when there is no alpha channel
    constexpr uint8_t opacity8() const {
        if constexpr (has_alpha) {
            return channel8<alpha_index>();
        } else {
            return 255;
        }
    }
    /// @brief Sets the alpha channel from 0-255. Does nothing without an alpha channel.
    /// @param v the value
    /// @return *this
    constexpr pixel& opacity8_in_place(uint8_t v) {
        if constexpr (has_alpha) channel8_in_place<alpha_index>(v);
        (void)v;
        return *this;
    }
    /// @brief Returns a copy with the alpha channel set from 0-255.
    /// @param v the value
    /// @return a copy with the alpha channel set from 0-255
    [[nodiscard]] constexpr pixel opacity8(uint8_t v) const { return pixel(*this).opacity8_in_place(v); }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief The alpha channel as 0 to 1; 1 when there is no alpha channel.
    /// @return the alpha channel as 0 to 1; 1 when there is no alpha channel
    constexpr float opacity() const {
        if constexpr (has_alpha) {
            return float(channelr<alpha_index>());
        } else {
            return 1.0f;
        }
    }
    /// @brief Sets the alpha channel from 0 to 1. Does nothing without an alpha channel.
    /// @param v the value
    /// @return *this
    constexpr pixel& opacity_in_place(float v) {
        if constexpr (has_alpha) channelr_in_place<alpha_index>(v);
        (void)v;
        return *this;
    }
    /// @brief Returns a copy with the alpha channel set from 0 to 1.
    /// @param v the value
    /// @return a copy with the alpha channel set from 0 to 1
    [[nodiscard]] constexpr pixel opacity(float v) const { return pixel(*this).opacity_in_place(v); }
#endif

    // ---- blending ----
    /// @brief Mixes rhs into this pixel. ratio 255 keeps this pixel, 0 gives rhs.
    /// When the pixel has alpha, the ratio is weighted by the two alphas.
    /// Not available for indexed pixels (blend through the palette instead).
    /// @param rhs the other operand
    /// @param ratio how much of rhs, 0 to 255
    /// @return *this
    constexpr pixel& blend8_in_place(const pixel& rhs, uint8_t ratio) {
        static_assert(!is_indexed, "Indexed pixels can't be blended directly");
        if (ratio == 255) return *this;
        if (ratio == 0) {
            value = rhs.value;
            return *this;
        }
        if constexpr (has_alpha) {
            using U = math::uint_for_bits<channel_by_index<alpha_index>::bit_depth + 8>;
            const U a1 = channel<alpha_index>();
            const U a2 = rhs.template channel<alpha_index>();
            U rr = 0;
            if (a2 == 0) {
                rr = (a1 != 0) ? 255u : ratio;
            } else {
                rr = U(ratio) * a1 / a2;
                if (rr > 255) rr = 255;
            }
            ratio = uint8_t(rr);
        }
        const int_type l = logical_value();
        const int_type r = rhs.logical_value();
        int_type out = 0;
        size_t s = bit_depth;  // each channel's shift, counted down
        ((out = blend_channel<ChannelTraits>(out, l, r, (s -= ChannelTraits::bit_depth), ratio)), ...);
        value = to_memory(out);
        return *this;
    }
    /// @brief Returns this pixel mixed with rhs. ratio 255 gives this pixel, 0 gives rhs.
    /// @param rhs the other operand
    /// @param ratio how much of rhs, 0 to 255
    /// @return this pixel mixed with rhs
    [[nodiscard]] constexpr pixel blend8(const pixel& rhs, uint8_t ratio) const { return pixel(*this).blend8_in_place(rhs, ratio); }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief Mixes rhs into this pixel. ratio 1 keeps this pixel, 0 gives rhs.
    /// @param rhs the other operand
    /// @param ratio how much of rhs, 0 to 1
    /// @return *this
    constexpr pixel& blend_in_place(const pixel& rhs, float ratio) {
        const float r = ratio < 0 ? 0.f : ratio > 1 ? 1.f : ratio;
        return blend8_in_place(rhs, uint8_t(r * 255.f + .5f));
    }
    /// @brief Returns this pixel mixed with rhs. ratio 1 gives this pixel, 0 gives rhs.
    /// @param rhs the other operand
    /// @param ratio how much of rhs, 0 to 1
    /// @return this pixel mixed with rhs
    [[nodiscard]] constexpr pixel blend(const pixel& rhs, float ratio) const { return pixel(*this).blend_in_place(rhs, ratio); }
#endif

    /// @brief Multiplies each color channel by amount / scale (amount 0 to the channel's scale; more counts as the scale for channels up to 16 bits).
    /// @param amount the alpha to multiply by, in the alpha channel's scale
    /// @return *this
    constexpr pixel& premultiply_in_place(uint64_t amount) {
        static_assert(!is_indexed, "Indexed pixels can't be premultiplied");
        const int_type l = logical_value();
        int_type out = 0;
        size_t s = bit_depth;  // each channel's shift, counted down
        ((out = premul_channel<ChannelTraits>(out, l, (s -= ChannelTraits::bit_depth), amount, true)), ...);
        value = to_memory(out);
        return *this;
    }
    /// @brief Returns a copy with each color channel multiplied by amount / scale.
    /// @param amount the alpha to multiply by, in the alpha channel's scale
    /// @return a copy with each color channel multiplied by amount / scale
    [[nodiscard]] constexpr pixel premultiply(uint64_t amount) const { return pixel(*this).premultiply_in_place(amount); }
    /// @brief Divides each color channel by amount / scale, undoing premultiply.
    /// @param amount the alpha to multiply by, in the alpha channel's scale
    /// @return *this
    constexpr pixel& unpremultiply_in_place(uint64_t amount) {
        static_assert(!is_indexed, "Indexed pixels can't be unpremultiplied");
        const int_type l = logical_value();
        int_type out = 0;
        size_t s = bit_depth;  // each channel's shift, counted down
        ((out = premul_channel<ChannelTraits>(out, l, (s -= ChannelTraits::bit_depth), amount, false)), ...);
        value = to_memory(out);
        return *this;
    }
    /// @brief Returns a copy with each color channel divided by amount / scale.
    /// @param amount the alpha to multiply by, in the alpha channel's scale
    /// @return a copy with each color channel divided by amount / scale
    [[nodiscard]] constexpr pixel unpremultiply(uint64_t amount) const { return pixel(*this).unpremultiply_in_place(amount); }

    // ---- difference and error diffusion ----
    /// @brief The sum of squared per-channel differences, each channel scaled to 0-255.
    /// Cheap color distance for palette matching.
    /// @param rhs the other operand
    /// @return the sum of squared per-channel differences, each channel scaled to 0-255
    constexpr uint32_t difference8(const pixel& rhs) const {
        uint32_t sum = 0;
        size_t s = bit_depth;  // each channel's shift, counted down
        ((sum += diff8_channel<ChannelTraits>(logical_value(), rhs.logical_value(), (s -= ChannelTraits::bit_depth))), ...);
        return sum;
    }
#ifndef GFX_NO_FLOATING_POINT
    /// @brief The Euclidean distance between the pixels, each channel normalized to 0-1.
    /// @param rhs the other operand
    /// @return the Euclidean distance between the pixels, each channel normalized to 0-1
    double difference(const pixel& rhs) const {
        double sum = 0;
        size_t s = bit_depth;  // each channel's shift, counted down
        ((sum += diffr_channel<ChannelTraits>(logical_value(), rhs.logical_value(), (s -= ChannelTraits::bit_depth))), ...);
        return sqrt(sum);
    }
#endif
    /// @brief Adds a signed error to each channel (in channel units, channel order),
    /// clamping to each channel's range. For Floyd-Steinberg dithering.
    /// @param err one value per channel, in declaration order
    /// @return *this
    constexpr pixel& diffuse_in_place(const int32_t* err) {
        static_assert(!is_indexed, "Indexed pixels can't be diffused");
        const int_type l = logical_value();
        int_type out = 0;
        size_t i = 0, s = bit_depth;  // s: each channel's shift, counted down
        ((out = diffuse_channel<ChannelTraits>(out, l, (s -= ChannelTraits::bit_depth), err[i]), ++i), ...);
        value = to_memory(out);
        return *this;
    }
    /// @brief Returns a copy with a signed error added to each channel.
    /// @param err the error to add, per channel
    /// @return a copy with a signed error added to each channel
    [[nodiscard]] constexpr pixel diffuse(const int32_t* err) const { return pixel(*this).diffuse_in_place(err); }
    /// @brief Computes the per-channel error (*this - chosen) after quantizing to chosen.
    /// @param out_err receives one value per channel, in declaration order
    /// @param chosen the choice
    constexpr void diffuse_error(const pixel& chosen, int32_t* out_err) const {
        const int_type l = logical_value();
        const int_type c = chosen.logical_value();
        size_t i = 0, s = bit_depth;  // s: each channel's shift, counted down
        ((s -= ChannelTraits::bit_depth, out_err[i] = int32_t((l >> s) & ChannelTraits::mask) - int32_t((c >> s) & ChannelTraits::mask), ++i), ...);
    }

    /// @brief For internal use: applies Fn to every channel type with its index.
    /// @param fn the function called for each element
    template <typename Fn>
    static constexpr void for_each_channel(Fn&& fn) {
        for_each_impl(fn, all_indices_type{});
    }

   private:
    template <typename Fn, size_t... Is>
    static constexpr void for_each_impl(Fn& fn, index_list<Is...>) {
        (fn(channel_by_index<Is>{}), ...);
    }
    static constexpr int_type to_logical(int_type v) {
        if constexpr (swapped) {
            return helpers::swap_bytes<packed_size>(v);
        } else {
            return v;
        }
    }
    static constexpr int_type to_memory(int_type l) {
        if constexpr (swapped) {
            return helpers::swap_bytes<packed_size>(l);
        } else {
            return l;
        }
    }
    static constexpr int_type put_raw(int_type l, size_t shift, uint64_t m, uint64_t v) {
        return int_type((l & int_type(~int_type(int_type(m) << shift))) | int_type(int_type(v & m) << shift));
    }
    // clamps v (any unsigned or non-negative integer) to the channel's range.
    // Compared in 32 bits unless the input or the channel is wider.
    template <typename Ch, typename V>
    static constexpr int_type put_clamped(int_type l, size_t shift, V v) {
        using U = helpers::conditional_t<(sizeof(V) > 4 || Ch::bit_depth > 32), uint64_t, uint32_t>;
        const U u = U(v);
        const U c = u < U(Ch::min) ? U(Ch::min) : u > U(Ch::max) ? U(Ch::max) : u;
        return put_raw(l, shift, Ch::mask, c);
    }
#ifndef GFX_NO_FLOATING_POINT
    template <typename Ch>
    static constexpr uint64_t real_to_int(typename Ch::real_type v) {
        if (!(v > 0)) return 0;
        const typename Ch::real_type s = v * typename Ch::real_type(Ch::scale) + typename Ch::real_type(.5);
        return s >= typename Ch::real_type(Ch::max) ? uint64_t(Ch::max) : uint64_t(s);
    }
    template <typename Ch>
    static double diffr_channel(int_type l, int_type r, size_t shift) {
        if constexpr (helpers::is_nop_v<typename Ch::name_type>) {
            return 0;
        } else {
            const double d = (double(uint64_t((l >> shift) & Ch::mask)) - double(uint64_t((r >> shift) & Ch::mask))) / double(Ch::scale);
            return d * d;
        }
    }
#endif
    template <typename Ch>
    static constexpr int_type blend_channel(int_type out, int_type l, int_type r, size_t shift, uint8_t ratio) {
        if constexpr (helpers::is_nop_v<typename Ch::name_type>) {
            return out;
        } else {
            using U = math::uint_for_bits<Ch::bit_depth + 8>;
            const U a = U((l >> shift) & Ch::mask);
            const U b = U((r >> shift) & Ch::mask);
            if constexpr (Ch::bit_depth <= 8) {
                // (x + 127) / 255 exactly for x <= 255 * 255, with no divide
                // (a library call on MCUs without one, at -Os everywhere)
                const uint32_t y = uint32_t(a) * ratio + uint32_t(b) * (255u - ratio) + 127u;
                return put_raw(out, shift, Ch::mask, (y + 1u + (y >> 8)) >> 8);
            } else {
                return put_raw(out, shift, Ch::mask, (a * ratio + b * (255u - ratio) + 127u) / 255u);
            }
        }
    }
    template <typename Ch>
    static constexpr int_type premul_channel(int_type out, int_type l, size_t shift, uint64_t amount, bool multiply) {
        const uint64_t v = (l >> shift) & Ch::mask;
        if constexpr (!Ch::color_channel) {
            return put_raw(out, shift, Ch::mask, v);
        } else {
            if (amount == 0 && !multiply) return put_raw(out, shift, Ch::mask, 0);
            if constexpr (Ch::bit_depth <= 16 && uint64_t(Ch::scale) <= 0xFFFFu) {
                // 32-bit only: amount runs 0 to the scale, and anything past
                // it is treated as the scale (no change)
                const uint32_t v32 = uint32_t(v), a32 = amount > uint64_t(Ch::scale) ? uint32_t(Ch::scale) : uint32_t(amount);
                if (multiply) return put_raw(out, shift, Ch::mask, v32 * a32 / uint32_t(Ch::scale));
                const uint32_t u = v32 * uint32_t(Ch::scale) / a32;
                return put_raw(out, shift, Ch::mask, u > uint32_t(Ch::max) ? uint32_t(Ch::max) : u);
            } else {
                if (multiply) return put_raw(out, shift, Ch::mask, math::trunc_div<uint64_t>(v * amount, (uint64_t)Ch::scale));
                const uint64_t u = math::trunc_div<uint64_t>(v * (uint64_t)Ch::scale, amount);
                return put_raw(out, shift, Ch::mask, u > (uint64_t)Ch::max ? (uint64_t)Ch::max : u);
            }
        }
    }
    template <typename Ch>
    static constexpr uint32_t diff8_channel(int_type l, int_type r, size_t shift) {
        if constexpr (helpers::is_nop_v<typename Ch::name_type>) {
            return 0;
        } else {
            using U = math::uint_for_bits<Ch::bit_depth + 8>;
            int32_t a = 0, b = 0;
            if constexpr (Ch::scale == 255) {
                a = int32_t((l >> shift) & Ch::mask);  // already 0-255
                b = int32_t((r >> shift) & Ch::mask);
            } else {
                a = int32_t(U((l >> shift) & Ch::mask) * 255u / U(Ch::scale));
                b = int32_t(U((r >> shift) & Ch::mask) * 255u / U(Ch::scale));
            }
            return uint32_t((a - b) * (a - b));
        }
    }
    template <typename Ch>
    static constexpr int_type diffuse_channel(int_type out, int_type l, size_t shift, int32_t err) {
        if constexpr (helpers::is_nop_v<typename Ch::name_type>) {
            return out;
        } else {
            using S = helpers::conditional_t<(Ch::bit_depth < 31), int32_t, int64_t>;
            S v = S((l >> shift) & Ch::mask) + err;
            if (v < S(Ch::min)) v = S(Ch::min);
            if (v > S(Ch::max)) v = S(Ch::max);
            return put_raw(out, shift, Ch::mask, uint64_t(v));
        }
    }
};

/// @brief True (`::value`) if T is a pixel type.
template <typename T>
struct is_pixel {
    /// @brief The result.
    static constexpr bool value = false;
};
/// @brief A pixel is one.
template <endian E, typename... Cs>
struct is_pixel<pixel<E, Cs...>> {
    /// @brief True.
    static constexpr bool value = true;
};
/// @brief True if T is a pixel type.
template <typename T>
inline constexpr bool is_pixel_v = is_pixel<T>::value;

// ---------------------------------------------------------------------------
// predefined pixel types. BitDepth is the total bit count; channel sizes are
// split evenly with the remainder going to the named channel.

namespace helpers {
template <size_t BitDepth, typename Name = channel_name::A>
using alpha_traits = channel_traits<Name, BitDepth, 0,
                                    bits::uintx<bits::get_word_size(BitDepth)>(channel_max_for(BitDepth)),
                                    bits::uintx<bits::get_word_size(BitDepth)>(channel_max_for(BitDepth)),
                                    bits::uintx<bits::get_word_size(BitDepth)>(channel_max_for(BitDepth))>;
}  // namespace helpers

/// @brief RGB, each channel a third of BitDepth; the remainder goes to green
/// (rgb_pixel<16> is 5:6:5, rgb_pixel<18> is packed 6:6:6).
template <size_t BitDepth, endian E = endian::native>
using rgb_pixel = pixel<E,
                        channel_traits<channel_name::R, (BitDepth / 3)>,
                        channel_traits<channel_name::G, ((BitDepth / 3) + (BitDepth % 3))>,
                        channel_traits<channel_name::B, (BitDepth / 3)>>;
/// @brief RGB with alpha, each channel a quarter of BitDepth; the remainder goes to green.
template <size_t BitDepth, endian E = endian::native>
using rgba_pixel = pixel<E,
                         channel_traits<channel_name::R, (BitDepth / 4)>,
                         channel_traits<channel_name::G, ((BitDepth / 4) + (BitDepth % 4))>,
                         channel_traits<channel_name::B, (BitDepth / 4)>,
                         helpers::alpha_traits<(BitDepth / 4)>>;
/// @brief Alpha then RGB, each channel a quarter of BitDepth; the remainder goes to green.
template <size_t BitDepth, endian E = endian::native>
using argb_pixel = pixel<E,
                         helpers::alpha_traits<(BitDepth / 4)>,
                         channel_traits<channel_name::R, (BitDepth / 4)>,
                         channel_traits<channel_name::G, ((BitDepth / 4) + (BitDepth % 4))>,
                         channel_traits<channel_name::B, (BitDepth / 4)>>;
/// @brief 18-bit display format as SPI panels (ILI9341, ILI9488, ST7796) take it:
/// three bytes, each color in the top 6 bits of its byte (R6 nop2 G6 nop2 B6 nop2).
template <endian E = endian::native>
using rgb666_pixel = pixel<E,
                           channel_traits<channel_name::R, 6>, channel_traits<channel_name::nop, 2>,
                           channel_traits<channel_name::G, 6>, channel_traits<channel_name::nop, 2>,
                           channel_traits<channel_name::B, 6>, channel_traits<channel_name::nop, 2>>;
/// @brief Grayscale or monochrome (one L channel).
template <size_t BitDepth, endian E = endian::native>
using gsc_pixel = pixel<E, channel_traits<channel_name::L, BitDepth>>;
/// @brief Y'UV, each channel a third of BitDepth; the remainder goes to Y'.
template <size_t BitDepth, endian E = endian::native>
using yuv_pixel = pixel<E,
                        channel_traits<channel_name::Y, ((BitDepth / 3) + (BitDepth % 3))>,
                        channel_traits<channel_name::U, (BitDepth / 3)>,
                        channel_traits<channel_name::V, (BitDepth / 3)>>;
/// @brief Y'UV with alpha, each channel a quarter of BitDepth; the remainder goes to Y'.
template <size_t BitDepth, endian E = endian::native>
using yuva_pixel = pixel<E,
                         channel_traits<channel_name::Y, ((BitDepth / 4) + (BitDepth % 4))>,
                         channel_traits<channel_name::U, (BitDepth / 4)>,
                         channel_traits<channel_name::V, (BitDepth / 4)>,
                         helpers::alpha_traits<(BitDepth / 4)>>;
/// @brief YCbCr (as in JPEG), each channel a third of BitDepth; the remainder goes to Y.
template <size_t BitDepth, endian E = endian::native>
using ycbcr_pixel = pixel<E,
                          channel_traits<channel_name::Y, ((BitDepth / 3) + (BitDepth % 3))>,
                          channel_traits<channel_name::Cb, (BitDepth / 3)>,
                          channel_traits<channel_name::Cr, (BitDepth / 3)>>;
/// @brief YCbCr with alpha, each channel a quarter of BitDepth; the remainder goes to Y.
template <size_t BitDepth, endian E = endian::native>
using ycbcra_pixel = pixel<E,
                           channel_traits<channel_name::Y, ((BitDepth / 4) + (BitDepth % 4))>,
                           channel_traits<channel_name::Cb, (BitDepth / 4)>,
                           channel_traits<channel_name::Cr, (BitDepth / 4)>,
                           helpers::alpha_traits<(BitDepth / 4)>>;
/// @brief A palette index. Needs a palette to mean a color.
template <size_t BitDepth, endian E = endian::native>
using indexed_pixel = pixel<E, channel_traits<channel_name::index, BitDepth>>;
/// @brief HSV, each channel a third of BitDepth; the remainder goes to V.
template <size_t BitDepth, endian E = endian::native>
using hsv_pixel = pixel<E,
                        channel_traits<channel_name::H, (BitDepth / 3)>,
                        channel_traits<channel_name::S, (BitDepth / 3)>,
                        channel_traits<channel_name::V, ((BitDepth / 3) + (BitDepth % 3))>>;
/// @brief HSV with alpha, each channel a quarter of BitDepth; the remainder goes to V.
template <size_t BitDepth, endian E = endian::native>
using hsva_pixel = pixel<E,
                         channel_traits<channel_name::H, (BitDepth / 4)>,
                         channel_traits<channel_name::S, (BitDepth / 4)>,
                         channel_traits<channel_name::V, ((BitDepth / 4) + (BitDepth % 4))>,
                         helpers::alpha_traits<(BitDepth / 4)>>;
/// @brief HSL, each channel a third of BitDepth; the remainder goes to L.
template <size_t BitDepth, endian E = endian::native>
using hsl_pixel = pixel<E,
                        channel_traits<channel_name::H, (BitDepth / 3)>,
                        channel_traits<channel_name::S, (BitDepth / 3)>,
                        channel_traits<channel_name::L, ((BitDepth / 3) + (BitDepth % 3))>>;
/// @brief HSL with alpha, each channel a quarter of BitDepth; the remainder goes to L.
template <size_t BitDepth, endian E = endian::native>
using hsla_pixel = pixel<E,
                         channel_traits<channel_name::H, (BitDepth / 4)>,
                         channel_traits<channel_name::S, (BitDepth / 4)>,
                         channel_traits<channel_name::L, ((BitDepth / 4) + (BitDepth % 4))>,
                         helpers::alpha_traits<(BitDepth / 4)>>;
/// @brief CMYK, each channel a quarter of BitDepth; the remainder goes to K.
template <size_t BitDepth, endian E = endian::native>
using cmyk_pixel = pixel<E,
                         channel_traits<channel_name::C, (BitDepth / 4)>,
                         channel_traits<channel_name::M, (BitDepth / 4)>,
                         channel_traits<channel_name::Y, (BitDepth / 4)>,
                         channel_traits<channel_name::K, ((BitDepth / 4) + (BitDepth % 4))>>;
/// @brief CMYK with alpha, each channel a fifth of BitDepth; the remainder goes to K.
template <size_t BitDepth, endian E = endian::native>
using cmyka_pixel = pixel<E,
                          channel_traits<channel_name::C, (BitDepth / 5)>,
                          channel_traits<channel_name::M, (BitDepth / 5)>,
                          channel_traits<channel_name::Y, (BitDepth / 5)>,
                          channel_traits<channel_name::K, ((BitDepth / 5) + (BitDepth % 5))>,
                          helpers::alpha_traits<(BitDepth / 5)>>;
/// @brief RGBW, each channel a quarter of BitDepth; the remainder goes to green.
template <size_t BitDepth, endian E = endian::native>
using rgbw_pixel = pixel<E,
                         channel_traits<channel_name::R, (BitDepth / 4)>,
                         channel_traits<channel_name::G, ((BitDepth / 4) + (BitDepth % 4))>,
                         channel_traits<channel_name::B, (BitDepth / 4)>,
                         channel_traits<channel_name::W, (BitDepth / 4)>>;
/// @brief RGBW with alpha, each channel a fifth of BitDepth; the remainder goes to green.
template <size_t BitDepth, endian E = endian::native>
using rgbwa_pixel = pixel<E,
                          channel_traits<channel_name::R, (BitDepth / 5)>,
                          channel_traits<channel_name::G, ((BitDepth / 5) + (BitDepth % 5))>,
                          channel_traits<channel_name::B, (BitDepth / 5)>,
                          channel_traits<channel_name::W, (BitDepth / 5)>,
                          helpers::alpha_traits<(BitDepth / 5)>>;
/// @brief Alpha only (for masks). Converts to black with that alpha.
template <size_t BitDepth, endian E = endian::native>
using alpha_pixel = pixel<E, helpers::alpha_traits<BitDepth>>;

// the same with the byte order spelled out: rgb_pixel_be<16> is what most displays take.
// (Pixels under a byte have no byte order, and exist only as native.)

/// @brief rgb_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using rgb_pixel_be = rgb_pixel<BitDepth, endian::big>;
/// @brief rgb_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using rgb_pixel_le = rgb_pixel<BitDepth, endian::little>;
/// @brief rgba_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using rgba_pixel_be = rgba_pixel<BitDepth, endian::big>;
/// @brief rgba_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using rgba_pixel_le = rgba_pixel<BitDepth, endian::little>;
/// @brief argb_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using argb_pixel_be = argb_pixel<BitDepth, endian::big>;
/// @brief argb_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using argb_pixel_le = argb_pixel<BitDepth, endian::little>;
/// @brief rgb666_pixel, stored big endian whatever the machine is.
using rgb666_pixel_be = rgb666_pixel<endian::big>;
/// @brief rgb666_pixel, stored little endian whatever the machine is.
using rgb666_pixel_le = rgb666_pixel<endian::little>;
/// @brief gsc_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using gsc_pixel_be = gsc_pixel<BitDepth, endian::big>;
/// @brief gsc_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using gsc_pixel_le = gsc_pixel<BitDepth, endian::little>;
/// @brief yuv_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using yuv_pixel_be = yuv_pixel<BitDepth, endian::big>;
/// @brief yuv_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using yuv_pixel_le = yuv_pixel<BitDepth, endian::little>;
/// @brief yuva_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using yuva_pixel_be = yuva_pixel<BitDepth, endian::big>;
/// @brief yuva_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using yuva_pixel_le = yuva_pixel<BitDepth, endian::little>;
/// @brief ycbcr_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using ycbcr_pixel_be = ycbcr_pixel<BitDepth, endian::big>;
/// @brief ycbcr_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using ycbcr_pixel_le = ycbcr_pixel<BitDepth, endian::little>;
/// @brief ycbcra_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using ycbcra_pixel_be = ycbcra_pixel<BitDepth, endian::big>;
/// @brief ycbcra_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using ycbcra_pixel_le = ycbcra_pixel<BitDepth, endian::little>;
/// @brief indexed_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using indexed_pixel_be = indexed_pixel<BitDepth, endian::big>;
/// @brief indexed_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using indexed_pixel_le = indexed_pixel<BitDepth, endian::little>;
/// @brief hsv_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using hsv_pixel_be = hsv_pixel<BitDepth, endian::big>;
/// @brief hsv_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using hsv_pixel_le = hsv_pixel<BitDepth, endian::little>;
/// @brief hsva_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using hsva_pixel_be = hsva_pixel<BitDepth, endian::big>;
/// @brief hsva_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using hsva_pixel_le = hsva_pixel<BitDepth, endian::little>;
/// @brief hsl_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using hsl_pixel_be = hsl_pixel<BitDepth, endian::big>;
/// @brief hsl_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using hsl_pixel_le = hsl_pixel<BitDepth, endian::little>;
/// @brief hsla_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using hsla_pixel_be = hsla_pixel<BitDepth, endian::big>;
/// @brief hsla_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using hsla_pixel_le = hsla_pixel<BitDepth, endian::little>;
/// @brief cmyk_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using cmyk_pixel_be = cmyk_pixel<BitDepth, endian::big>;
/// @brief cmyk_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using cmyk_pixel_le = cmyk_pixel<BitDepth, endian::little>;
/// @brief cmyka_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using cmyka_pixel_be = cmyka_pixel<BitDepth, endian::big>;
/// @brief cmyka_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using cmyka_pixel_le = cmyka_pixel<BitDepth, endian::little>;
/// @brief rgbw_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using rgbw_pixel_be = rgbw_pixel<BitDepth, endian::big>;
/// @brief rgbw_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using rgbw_pixel_le = rgbw_pixel<BitDepth, endian::little>;
/// @brief rgbwa_pixel, stored big endian whatever the machine is.
template <size_t BitDepth>
using rgbwa_pixel_be = rgbwa_pixel<BitDepth, endian::big>;
/// @brief rgbwa_pixel, stored little endian whatever the machine is.
template <size_t BitDepth>
using rgbwa_pixel_le = rgbwa_pixel<BitDepth, endian::little>;

// ---------------------------------------------------------------------------
// conversion

namespace helpers {
// a color in Q16 RGBA, the common intermediate for conversions between color models
struct rgba_q16 {
    uint32_t r, g, b, a;
};
template <typename P, typename Name>
constexpr uint32_t ch_q16(const P& px) {
    using ch = typename P::template channel_by_name<Name>;
    return channel_to_fp16_t<ch>(px.template channel<Name>());
}
template <typename P, typename Name>
constexpr void set_q16(P& px, uint32_t q) {
    using ch = typename P::template channel_by_name<Name>;
    px.template channel_in_place<Name>(fp16_to_channel<ch>(q));
}
template <typename P>
constexpr rgba_q16 to_rgba_q16(const P& px) {
    using n = channel_name;
    rgba_q16 o{0, 0, 0, fp16_one};
    if constexpr (P::has_alpha) o.a = ch_q16<P, n::A>(px);
    if constexpr (P::template is_color_model_v<n::R, n::G, n::B>) {
        o.r = ch_q16<P, n::R>(px);
        o.g = ch_q16<P, n::G>(px);
        o.b = ch_q16<P, n::B>(px);
    } else if constexpr (P::template is_color_model_v<n::R, n::G, n::B, n::W>) {
        // white contributes a third to each of R, G and B (21845 = 1/3 in Q16)
        const uint32_t w = math::fx_mul_narrow<16, uint32_t>(ch_q16<P, n::W>(px), 21845);
        o.r = fp16_clampu(int32_t(ch_q16<P, n::R>(px) + w));
        o.g = fp16_clampu(int32_t(ch_q16<P, n::G>(px) + w));
        o.b = fp16_clampu(int32_t(ch_q16<P, n::B>(px) + w));
    } else if constexpr (P::template is_color_model_v<n::L>) {
        o.r = o.g = o.b = ch_q16<P, n::L>(px);
    } else if constexpr (P::template is_color_model_v<n::Y, n::U, n::V>) {
        // BT.601 studio swing: coefficients x65536
        // 1.164=76284 1.596=104595 0.392=25690 0.813=53281 2.017=132187
        const int64_t y = (int64_t)ch_q16<P, n::Y>(px) * 255 - 16 * (int64_t)fp16_one;
        const int64_t u = (int64_t)ch_q16<P, n::U>(px) * 255 - 128 * (int64_t)fp16_one;
        const int64_t v = (int64_t)ch_q16<P, n::V>(px) * 255 - 128 * (int64_t)fp16_one;
        o.r = fp16_clampu(math::trunc_div<int64_t>(math::fx_mul<16, int64_t>(y, 76284) + math::fx_mul<16, int64_t>(v, 104595), 255));
        o.g = fp16_clampu(math::trunc_div<int64_t>(math::fx_mul<16, int64_t>(y, 76284) - math::fx_mul<16, int64_t>(u, 25690) - math::fx_mul<16, int64_t>(v, 53281), 255));
        o.b = fp16_clampu(math::trunc_div<int64_t>(math::fx_mul<16, int64_t>(y, 76284) + math::fx_mul<16, int64_t>(u, 132187), 255));
    } else if constexpr (P::template is_color_model_v<n::Y, n::Cb, n::Cr>) {
        // BT.601 full range (JFIF): 1.402=91881 0.344136=22554 0.714136=46802 1.772=116130
        const int64_t y = ch_q16<P, n::Y>(px);
        const int64_t cb = (int64_t)ch_q16<P, n::Cb>(px) - fp16_half;
        const int64_t cr = (int64_t)ch_q16<P, n::Cr>(px) - fp16_half;
        o.r = fp16_clampu(y + math::fx_mul<16, int64_t>(cr, 91881));
        o.g = fp16_clampu(y - math::fx_mul<16, int64_t>(cb, 22554) - math::fx_mul<16, int64_t>(cr, 46802));
        o.b = fp16_clampu(y + math::fx_mul<16, int64_t>(cb, 116130));
    } else if constexpr (P::template is_color_model_v<n::H, n::S, n::V>) {
        const uint32_t h = ch_q16<P, n::H>(px), s = ch_q16<P, n::S>(px), v = ch_q16<P, n::V>(px);
        const uint64_t h6 = (uint64_t)h * 6;
        const int i = (int)(h6 >> 16);
        const uint32_t f = (uint32_t)(h6 & 0xFFFFu);
        const uint32_t p = math::fx_mul<16, uint32_t>(v, fp16_one - s);
        const uint32_t q = math::fx_mul<16, uint32_t>(v, fp16_one - math::fx_mul<16, uint32_t>(f, s));
        const uint32_t t = math::fx_mul<16, uint32_t>(v, fp16_one - math::fx_mul<16, uint32_t>(fp16_one - f, s));
        switch (i % 6) {
            case 0: o.r = v; o.g = t; o.b = p; break;
            case 1: o.r = q; o.g = v; o.b = p; break;
            case 2: o.r = p; o.g = v; o.b = t; break;
            case 3: o.r = p; o.g = q; o.b = v; break;
            case 4: o.r = t; o.g = p; o.b = v; break;
            default: o.r = v; o.g = p; o.b = q; break;
        }
    } else if constexpr (P::template is_color_model_v<n::H, n::S, n::L>) {
        const uint32_t h = ch_q16<P, n::H>(px), s = ch_q16<P, n::S>(px), l = ch_q16<P, n::L>(px);
        if (s == 0) {
            o.r = o.g = o.b = l;
        } else {
            const int64_t q = (l < fp16_half) ? (int64_t)math::fx_mul<16, uint32_t>(l, fp16_one + s) : ((int64_t)l + s - math::fx_mul<16, int64_t>(l, s));
            const int64_t p = 2 * (int64_t)l - q;
            const int64_t third = (int64_t)fp16_one / 3;
            o.r = fp16_hue2rgb(p, q, (int64_t)h + third);
            o.g = fp16_hue2rgb(p, q, (int64_t)h);
            o.b = fp16_hue2rgb(p, q, (int64_t)h - third);
        }
    } else if constexpr (P::template is_color_model_v<n::C, n::M, n::Y, n::K>) {
        const uint32_t ik = fp16_one - ch_q16<P, n::K>(px);
        o.r = math::fx_mul<16, uint32_t>(fp16_one - ch_q16<P, n::C>(px), ik);
        o.g = math::fx_mul<16, uint32_t>(fp16_one - ch_q16<P, n::M>(px), ik);
        o.b = math::fx_mul<16, uint32_t>(fp16_one - ch_q16<P, n::Y>(px), ik);
    } else if constexpr (P::color_channels == 0) {
        // alpha only: black
    } else {
        static_assert(P::color_channels == 0 && !P::color_channels, "Unsupported source color model");
    }
    return o;
}
// hue in Q16 [0..65536) from Q16 rgb; also returns max, min
constexpr uint32_t q16_hue(uint32_t r, uint32_t g, uint32_t b, uint32_t mx, uint32_t mn) {
    if (mx == mn) return 0;
    const uint32_t c = mx - mn;
    int64_t seg = 0, off = 0;
    if (mx == r) {
        seg = (int64_t)g - (int64_t)b;
        off = (seg < 0) ? 6 : 0;
    } else if (mx == g) {
        seg = (int64_t)b - (int64_t)r;
        off = 2;
    } else {
        seg = (int64_t)r - (int64_t)g;
        off = 4;
    }
    const int64_t h6 = math::trunc_div<int64_t>(seg * (int64_t)fp16_one, (int64_t)c) + off * (int64_t)fp16_one;
    return (uint32_t)math::trunc_div<int64_t>(h6 + 3, 6);
}
template <typename P>
constexpr P from_rgba_q16(const rgba_q16& c) {
    using n = channel_name;
    P px = P::from_logical(0);
    if constexpr (P::has_alpha) set_q16<P, n::A>(px, c.a);
    const uint32_t mx = c.r > c.g ? (c.r > c.b ? c.r : c.b) : (c.g > c.b ? c.g : c.b);
    const uint32_t mn = c.r < c.g ? (c.r < c.b ? c.r : c.b) : (c.g < c.b ? c.g : c.b);
    if constexpr (P::template is_color_model_v<n::R, n::G, n::B>) {
        set_q16<P, n::R>(px, c.r);
        set_q16<P, n::G>(px, c.g);
        set_q16<P, n::B>(px, c.b);
    } else if constexpr (P::template is_color_model_v<n::R, n::G, n::B, n::W>) {
        // inverse of the RGBW source rule: W carries 3x the common component
        const uint32_t w = mn * 3 > fp16_one ? fp16_one : mn * 3;
        const uint32_t w3 = math::fx_mul_narrow<16, uint32_t>(w, 21845);
        set_q16<P, n::R>(px, fp16_clampu(int32_t(c.r) - int32_t(w3)));
        set_q16<P, n::G>(px, fp16_clampu(int32_t(c.g) - int32_t(w3)));
        set_q16<P, n::B>(px, fp16_clampu(int32_t(c.b) - int32_t(w3)));
        set_q16<P, n::W>(px, w);
    } else if constexpr (P::template is_color_model_v<n::L>) {
        // luma: .299/.587/.114 at Q15 (9798 + 19235 + 3735 = 32768), so the
        // sum is at most 2^31 and the math stays 32-bit
        set_q16<P, n::L>(px, (c.r * 9798u + c.g * 19235u + c.b * 3735u + 16384u) >> 15);
    } else if constexpr (P::template is_color_model_v<n::Y, n::U, n::V>) {
        const int64_t r = c.r, g = c.g, b = c.b;
        set_q16<P, n::Y>(px, fp16_clampu(math::fx_mul<16, int64_t>(r, 16843) + math::fx_mul<16, int64_t>(g, 33030) + math::fx_mul<16, int64_t>(b, 6423) + 4112));
        set_q16<P, n::U>(px, fp16_clampu(math::fx_mul<16, int64_t>(r, -9699) + math::fx_mul<16, int64_t>(g, -19070) + math::fx_mul<16, int64_t>(b, 28770) + 32896));
        set_q16<P, n::V>(px, fp16_clampu(math::fx_mul<16, int64_t>(r, 28770) + math::fx_mul<16, int64_t>(g, -24117) + math::fx_mul<16, int64_t>(b, -4653) + 32896));
    } else if constexpr (P::template is_color_model_v<n::Y, n::Cb, n::Cr>) {
        const int64_t y = math::fx_mul<16, int64_t>(c.r, 19595) + math::fx_mul<16, int64_t>(c.g, 38470) + math::fx_mul<16, int64_t>(c.b, 7471);
        set_q16<P, n::Y>(px, fp16_clampu(y));
        set_q16<P, n::Cb>(px, fp16_clampu(math::fx_mul<16, int64_t>((int64_t)c.b - y, 36981) + (int64_t)fp16_half));
        set_q16<P, n::Cr>(px, fp16_clampu(math::fx_mul<16, int64_t>((int64_t)c.r - y, 46741) + (int64_t)fp16_half));
    } else if constexpr (P::template is_color_model_v<n::H, n::S, n::V>) {
        set_q16<P, n::H>(px, q16_hue(c.r, c.g, c.b, mx, mn));
        set_q16<P, n::S>(px, mx == 0 ? 0 : (uint32_t)math::mul_div<uint64_t>(mx - mn, fp16_one, mx));
        set_q16<P, n::V>(px, mx);
    } else if constexpr (P::template is_color_model_v<n::H, n::S, n::L>) {
        const uint32_t l = (mx + mn) >> 1;
        uint32_t s = 0;
        if (mx != mn) {
            const uint64_t denom = (l > fp16_half) ? (2ull * fp16_one - mx - mn) : ((uint64_t)mx + mn);
            if (denom) s = (uint32_t)math::mul_div<uint64_t>(mx - mn, fp16_one, denom);
        }
        set_q16<P, n::H>(px, q16_hue(c.r, c.g, c.b, mx, mn));
        set_q16<P, n::S>(px, s);
        set_q16<P, n::L>(px, l);
    } else if constexpr (P::template is_color_model_v<n::C, n::M, n::Y, n::K>) {
        set_q16<P, n::K>(px, fp16_one - mx);
        if (mx) {
            set_q16<P, n::C>(px, (uint32_t)math::mul_div<uint64_t>(mx - c.r, fp16_one, mx));
            set_q16<P, n::M>(px, (uint32_t)math::mul_div<uint64_t>(mx - c.g, fp16_one, mx));
            set_q16<P, n::Y>(px, (uint32_t)math::mul_div<uint64_t>(mx - c.b, fp16_one, mx));
        }
    } else if constexpr (P::color_channels == 0) {
        // alpha only: nothing else to set
    } else {
        static_assert(P::color_channels == 0 && !P::color_channels, "Unsupported destination color model");
    }
    return px;
}
// true if both pixels have the same color channel names (alpha and padding aside)
template <typename Src, typename Dst>
struct same_color_model {
    template <typename Ch>
    static constexpr bool dst_has() {
        if constexpr (!Ch::color_channel) {
            return true;
        } else {
            constexpr int idx = Dst::template channel_index_by_name_v<typename Ch::name_type>;
            if constexpr (idx < 0) {
                return false;
            } else {
                return Dst::template channel_by_index<size_t(idx)>::color_channel;
            }
        }
    }
    static constexpr bool compute() {
        if constexpr (Src::color_channels != Dst::color_channels || Src::color_channels == 0) {
            return false;
        } else {
            bool ok = true;
            Src::for_each_channel([&](auto ch) { ok = ok && dst_has<decltype(ch)>(); });
            return ok;
        }
    }
    static constexpr bool value = compute();
};
template <typename Src, typename Dst>
inline constexpr bool same_color_model_v = same_color_model<Src, Dst>::value;
}  // namespace helpers

/// @brief Converts a pixel to another pixel type.
///
/// Pixels of the same color model (same color channel names, any depth,
/// order or byte order) convert channel by channel. Others go through a 16.16
/// fixed point RGBA intermediate. A destination alpha channel takes the
/// source's alpha, or opaque if the source has none. Neither pixel may be
/// indexed: use a palette for that (see gfx_palette.hpp).
/// @tparam Dst the destination pixel type
/// @param source the draw source
/// @return the converted pixel
template <typename Dst, typename Src, typename = helpers::enable_if_t<is_pixel_v<Dst> && is_pixel_v<Src>>>
constexpr Dst convert(Src source) {
    if constexpr (helpers::is_same_v<Src, Dst>) {
        return source;
    } else {
        static_assert(!Src::is_indexed && !Dst::is_indexed, "Indexed pixels convert through a palette");
        if constexpr (helpers::same_color_model_v<Src, Dst> && helpers::plain_channels<Src>() && helpers::plain_channels<Dst>()) {
            // every channel runs 0..max with scale == max: a rescaled value
            // can't be out of range, so build the logical value with shifts
            // and ORs, no per-channel clamping
            typename Dst::int_type l = 0;
            Dst::for_each_channel([&](auto dch) {
                using dc = decltype(dch);
                using name = typename dc::name_type;
                if constexpr (dc::color_channel) {
                    using sc = typename Src::template channel_by_name<name>;
                    l = typename Dst::int_type(l | (typename Dst::int_type(helpers::convert_channel_depth<sc, dc>(source.template channel<sc::index>())) << dc::shift));
                } else if constexpr (helpers::is_same_v<name, channel_name::A>) {
                    if constexpr (Src::has_alpha) {
                        using sa = typename Src::template channel_by_name<channel_name::A>;
                        l = typename Dst::int_type(l | (typename Dst::int_type(helpers::convert_channel_depth<sa, dc>(source.template channel<sa::index>())) << dc::shift));
                    } else {
                        l = typename Dst::int_type(l | (typename Dst::int_type(dc::max) << dc::shift));
                    }
                }
            });
            return Dst::from_logical(l);
        } else if constexpr (helpers::same_color_model_v<Src, Dst>) {
            Dst result = Dst::from_logical(0);
            Dst::for_each_channel([&](auto dch) {
                using dc = decltype(dch);
                using name = typename dc::name_type;
                if constexpr (dc::color_channel) {
                    using sc = typename Src::template channel_by_name<name>;
                    result.template channel_in_place<dc::index>(
                        helpers::convert_channel_depth<sc, dc>(source.template channel<sc::index>()));
                } else if constexpr (helpers::is_same_v<name, channel_name::A>) {
                    if constexpr (Src::has_alpha) {
                        using sa = typename Src::template channel_by_name<channel_name::A>;
                        result.template channel_in_place<dc::index>(
                            helpers::convert_channel_depth<sa, dc>(source.template channel<sa::index>()));
                    } else {
                        result.template channel_in_place<dc::index>(dc::max);
                    }
                }
            });
            return result;
        } else {
            return helpers::from_rgba_q16<Dst>(helpers::to_rgba_q16(source));
        }
    }
}

namespace helpers {
// the channel Name exists with this bit depth and shift (in the logical value)
template <typename P, typename Name>
constexpr bool pixel_channel_at(size_t depth, size_t shift) {
    if constexpr (P::template channel_index_by_name_v<Name> < 0) {
        (void)depth;
        (void)shift;
        return false;
    } else {
        using c = typename P::template channel_by_name<Name>;
        return c::bit_depth == depth && c::shift == shift;
    }
}
// R5 G6 B5 with R on top, in either byte order (the logical value is the same)
template <typename P>
constexpr bool is_rgb565_layout() {
    if constexpr (P::bit_depth == 16 && P::channels == 3 && !P::is_indexed) {
        return pixel_channel_at<P, channel_name::R>(5, 11) && pixel_channel_at<P, channel_name::G>(6, 5) && pixel_channel_at<P, channel_name::B>(5, 0);
    } else {
        return false;
    }
}
}  // namespace helpers

/// @brief Converts a pixel to another pixel type and composites it over background
/// (Porter-Duff "over", using the source's alpha). Without a source alpha
/// channel this is the same as convert<Dst>(source).
/// @tparam Dst the destination pixel type
/// @param source the draw source
/// @param background the pixel to composite over
/// @return the converted and composited pixel
template <typename Dst, typename Src, typename = helpers::enable_if_t<is_pixel_v<Dst> && is_pixel_v<Src>>>
constexpr Dst convert(Src source, Dst background) {
    using n = channel_name;
    if constexpr (!Src::has_alpha) {
        (void)background;  // gcc 7 (AVR) warns it's set but unused here
        return convert<Dst>(source);
    } else if constexpr (!Dst::has_alpha && !Dst::is_indexed &&
                         (Dst::template is_color_model_v<n::R, n::G, n::B> || Dst::template is_color_model_v<n::L>)) {
        // an opaque RGB or gray destination: convert the color once and blend
        // in the destination's own channels (8-bit weights, 32-bit math)
        // instead of compositing at Q16. Within a step of the exact result.
        const uint8_t a = source.opacity8();
        if (a == 255) return convert<Dst>(source);
        if (a == 0) return background;
        if constexpr (helpers::is_rgb565_layout<Dst>()) {
            // blend8 with R and B side by side in 16-bit lanes of one word:
            // 4 multiplies instead of 6, the same rounding, the same results
            const uint32_t f = uint32_t(convert<Dst>(source).logical_value()), b = uint32_t(background.logical_value());
            const uint32_t t = a, u = 255u - a;
            const uint32_t frb = (f & 0x1Fu) | ((f & 0xF800u) << 5), brb = (b & 0x1Fu) | ((b & 0xF800u) << 5);
            uint32_t y = frb * t + brb * u + 0x007F007Fu;  // each lane <= 31 * 255 + 127 < 2^13
            y = y + 0x00010001u + ((y >> 8) & 0x00FF00FFu);
            const uint32_t yg = ((f >> 5) & 0x3Fu) * t + ((b >> 5) & 0x3Fu) * u + 127u;
            const uint32_t g = (yg + 1u + (yg >> 8)) >> 8;
            return Dst::from_logical(typename Dst::int_type((((y >> 24) & 0x1Fu) << 11) | (g << 5) | ((y >> 8) & 0x1Fu)));
        } else {
            return convert<Dst>(source).blend8(background, a);
        }
    } else {
        const helpers::rgba_q16 s = helpers::to_rgba_q16(source);
        if (s.a >= helpers::fp16_one) return convert<Dst>(source);
        if (s.a == 0) return background;
        const helpers::rgba_q16 b = helpers::to_rgba_q16(background);
        // weights in Q16: source sa, background ba * (1 - sa)
        const uint32_t fw = s.a;
        // b.a <= 1.0 and 1 - s.a < 1.0 here, so the product fits 32 bits
        const uint32_t bw = math::fx_mul_narrow<16, uint32_t>(b.a, helpers::fp16_one - s.a);
        const uint32_t tw = fw + bw;
        helpers::rgba_q16 o{0, 0, 0, tw > helpers::fp16_one ? helpers::fp16_one : tw};
        if (tw == helpers::fp16_one) {
            // opaque background (the usual case): the weights sum to 1, so a
            // shift normalizes. No division. Weights cut to Q15 (summing to
            // exactly 2^15) keep it 32-bit: a convex mix of Q16 channels
            // (<= 2^16) times Q15 weights is at most 2^31, plus the half.
            const uint32_t f15 = (fw + 1) >> 1, b15 = (uint32_t(1) << 15) - f15;
            o.r = (s.r * f15 + b.r * b15 + (uint32_t(1) << 14)) >> 15;
            o.g = (s.g * f15 + b.g * b15 + (uint32_t(1) << 14)) >> 15;
            o.b = (s.b * f15 + b.b * b15 + (uint32_t(1) << 14)) >> 15;
        } else if (tw) {
            // translucent background: weights cut to Q12 so the sums fit in
            // 32 bits and the divide is a 32-bit one
            const uint32_t f12 = fw >> 4, b12 = bw >> 4, t12 = f12 + b12;
            if (t12) {
                o.r = (s.r * f12 + b.r * b12 + t12 / 2) / t12;
                o.g = (s.g * f12 + b.g * b12 + t12 / 2) / t12;
                o.b = (s.b * f12 + b.b * b12 + t12 / 2) / t12;
            }
        }
        return helpers::from_rgba_q16<Dst>(o);
    }
}

/// @brief Converts a pixel, writing the result through a pointer (2.x style).
/// @param source the pixel to convert
/// @param out_pixel receives the converted pixel
/// @param background optional: composite over this pixel using the source's alpha
/// @return invalid_argument if out_pixel is null, otherwise success
template <typename Src, typename Dst, typename = helpers::enable_if_t<is_pixel_v<Dst> && is_pixel_v<Src>>>
constexpr gfx_result convert(Src source, Dst* out_pixel, const Dst* background = nullptr) {
    if (out_pixel == nullptr) return gfx_result::invalid_argument;
    *out_pixel = (background == nullptr) ? convert<Dst>(source) : convert<Dst>(source, *background);
    return gfx_result::success;
}

}  // namespace gfx
#endif
