#ifndef GFX_BITMAP_HPP
#define GFX_BITMAP_HPP
/// @file gfx_bitmap.hpp
/// In-memory bitmaps.
///
/// A bitmap is a draw target over pixel memory it does not own: dimensions, a
/// pointer and an optional palette. Copying a bitmap copies the reference, not
/// the pixels. static_bitmap is the exception: it holds its buffer by value.
///
/// The type fixes the memory layout, so the footprint never varies at runtime:
///  * Byte-aligned pixels are stored as their memory sample (see
///    gfx_pixel.hpp), so the pixel type's endian argument decides the byte
///    order in memory. Other depths are a bitstream, most significant bit
///    first.
///  * RowAlignment 0 (the default) packs rows end to end; rows of sub-byte
///    pixels may then start mid-byte, as in 2.x. RowAlignment N starts every
///    row on an N-byte boundary, padding the end of each row except the last:
///    use 4 for a GDI DIB, or your DMA alignment.
///
/// To work on part of a bitmap, wrap it in a surface (gfx_surface.hpp).
#include "gfx_target.hpp"

namespace gfx {

template <typename PixelType, typename PaletteType, size_t RowAlignment>
class bitmap;

namespace helpers {
// ---------------------------------------------------------------------------
// raw bit access, MSB first. No 64-bit math for fields up to 32 bits.
GFX_FORCE_INLINE uint32_t bits_load_be(const uint8_t* p, unsigned nb) {
    uint32_t w = p[0];
    for (unsigned i = 1; i < nb; ++i) w = (w << 8) | p[i];
    return w << (8 * (4 - nb));
}
GFX_FORCE_INLINE void bits_store_be(uint8_t* p, unsigned nb, uint32_t w) {
    for (unsigned i = 0; i < nb; ++i) {
        p[i] = (uint8_t)(w >> 24);
        w <<= 8;
    }
}
// reads bd (1..32) bits starting at bit o (0..7) of p
GFX_FORCE_INLINE uint32_t bits_get_msb(const uint8_t* p, unsigned o, unsigned bd) {
    const unsigned nb = (o + bd + 7) >> 3;
    if (nb <= 4) return (bits_load_be(p, nb) << o) >> (32 - bd);
    const uint32_t w = (bits_load_be(p, 4) << o) | ((uint32_t)p[4] >> (8 - o));
    return w >> (32 - bd);
}
// writes the low bd (1..32) bits of v starting at bit o (0..7) of p, keeping other bits
inline void bits_put_msb(uint8_t* p, unsigned o, unsigned bd, uint32_t v) {
    const unsigned nb = (o + bd + 7) >> 3;
    if (nb > 4) {
        const unsigned n1 = 32 - o;
        bits_put_msb(p, o, n1, v >> (bd - n1));
        bits_put_msb(p + 4, 0, bd - n1, v);
        return;
    }
    const uint32_t vmask = (bd >= 32) ? 0xFFFFFFFFu : ((1u << bd) - 1u);
    const uint32_t m = (vmask << (32 - bd)) >> o;
    const uint32_t w = (bits_load_be(p, nb) & ~m) | (((v & vmask) << (32 - bd)) >> o);
    bits_store_be(p, nb, w);
}
// sets or clears nbits bits starting at bit o (0..7) of p, MSB first. The
// partial bytes at either end are one mask each; whole bytes are stored.
inline void bits_set_range(uint8_t* p, unsigned o, index_t nbits, bool set) {
    if (nbits == 0) return;
    if (o) {
        const unsigned h = (unsigned)((8 - o) < nbits ? (8 - o) : nbits);
        const uint8_t m = (uint8_t)((0xFFu >> o) & ~(0xFFu >> (o + h)));
        *p = set ? (uint8_t)(*p | m) : (uint8_t)(*p & ~m);
        if (nbits <= h) return;
        ++p;
        nbits -= h;
    }
    const size_t b = size_t(nbits >> 3);
    if (b) {
        memset(p, set ? 0xFF : 0, b);
        p += b;
    }
    nbits &= 7;
    if (nbits) {
        const uint8_t m = (uint8_t)~(0xFFu >> nbits);
        *p = set ? (uint8_t)(*p | m) : (uint8_t)(*p & ~m);
    }
}
// copies nbits bits from src (bit so) to dst (bit dso), MSB first; other dst bits are kept
inline void copy_bits(uint8_t* dst, unsigned dso, const uint8_t* src, unsigned so, index_t nbits) {
    if (nbits == 0) return;
    if (dso == so) {
        if (so != 0) {
            const unsigned h = (unsigned)((8 - so) < nbits ? (8 - so) : nbits);
            bits_put_msb(dst, dso, h, bits_get_msb(src, so, h));
            ++dst;
            ++src;
            nbits -= h;
        }
        const size_t b = size_t(nbits >> 3);
        if (b) {
            // memcpy when the bytes don't overlap: some libcs' memmove is much slower
            if (uintptr_t(dst) + b <= uintptr_t(src) || uintptr_t(src) + b <= uintptr_t(dst)) {
                memcpy(dst, src, b);
            } else {
                memmove(dst, src, b);
            }
            dst += b;
            src += b;
        }
        nbits &= 7;
        if (nbits) bits_put_msb(dst, 0, (unsigned)nbits, bits_get_msb(src, 0, (unsigned)nbits));
        return;
    }
    while (nbits >= 24) {
        bits_put_msb(dst, dso, 24, bits_get_msb(src, so, 24));
        dst += 3;
        src += 3;
        nbits -= 24;
    }
    if (nbits) bits_put_msb(dst, dso, (unsigned)nbits, bits_get_msb(src, so, (unsigned)nbits));
}

// 16- and 32-bit words that may alias pixel bytes: aligned word access to
// pixel memory without breaking strict aliasing on gcc and clang (MSVC doesn't
// assume strict aliasing)
#if defined(__GNUC__) || defined(__clang__)
typedef uint16_t __attribute__((__may_alias__)) alias_u16;
typedef uint32_t __attribute__((__may_alias__)) alias_u32;
#else
typedef uint16_t alias_u16;
typedef uint32_t alias_u32;
#endif

// reads and writes one pixel at a bit position (bit 0 = MSB of base[0])
template <typename PixelType>
struct pixel_store final {
    using pixel_type = PixelType;
    using int_type = typename PixelType::int_type;
    static constexpr size_t bit_depth = PixelType::bit_depth;
    static constexpr size_t packed_size = PixelType::packed_size;
    // where the low packed_size bytes of an int_type start, in memory
    static constexpr size_t value_byte_offset = (endian::native == endian::little) ? 0 : sizeof(int_type) - packed_size;

    // byte aligned pixels: the memory sample's bytes, as they sit in the value.
    // 2- and 4-byte pixels at an aligned address are one word access: memcpy
    // of unknown alignment becomes byte accesses on MCUs, which costs double
    // (and more in PSRAM, where every store may carry a barrier).
    GFX_FORCE_INLINE static pixel_type load(const uint8_t* p) {
        if constexpr (packed_size == 2 && sizeof(int_type) == 2) {
            if ((((uintptr_t)p) & 1) == 0) return pixel_type::from_value(int_type(*(const alias_u16*)p));
        } else if constexpr (packed_size == 4 && sizeof(int_type) == 4) {
            if ((((uintptr_t)p) & 3) == 0) return pixel_type::from_value(int_type(*(const alias_u32*)p));
        }
        if constexpr (packed_size == 3 && sizeof(int_type) == 4) {
            // 3 bytes put together with shifts: a memcpy into the value goes
            // through memory, and the mismatched store and load widths stall
            if constexpr (endian::native == endian::little) {
                return pixel_type::from_value(int_type(uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16)));
            } else {
                return pixel_type::from_value(int_type(uint32_t(p[2]) | (uint32_t(p[1]) << 8) | (uint32_t(p[0]) << 16)));
            }
        } else {
            // (else, not fall-through: MSVC C4702)
            int_type v = 0;
            memcpy(((uint8_t*)&v) + value_byte_offset, p, packed_size);
            return pixel_type::from_value(v);
        }
    }
    GFX_FORCE_INLINE static void store(uint8_t* p, pixel_type px) {
        if constexpr (packed_size == 2 && sizeof(int_type) == 2) {
            if ((((uintptr_t)p) & 1) == 0) {
                *(alias_u16*)p = uint16_t(px.value);
                return;
            }
        } else if constexpr (packed_size == 4 && sizeof(int_type) == 4) {
            if ((((uintptr_t)p) & 3) == 0) {
                *(alias_u32*)p = uint32_t(px.value);
                return;
            }
        }
        if constexpr (packed_size == 3 && sizeof(int_type) == 4) {
            const uint32_t v = uint32_t(px.value);
            if constexpr (endian::native == endian::little) {
                p[0] = uint8_t(v);
                p[1] = uint8_t(v >> 8);
                p[2] = uint8_t(v >> 16);
            } else {
                p[2] = uint8_t(v);
                p[1] = uint8_t(v >> 8);
                p[0] = uint8_t(v >> 16);
            }
        } else {
            // (else, not fall-through: MSVC C4702)
            memcpy(p, ((const uint8_t*)&px.value) + value_byte_offset, packed_size);
        }
    }
    static pixel_type read(const uint8_t* base, index_t bitpos) {
        if constexpr (PixelType::byte_aligned) {
            return load(base + (bitpos >> 3));
        } else if constexpr (bit_depth == 1 || bit_depth == 2 || bit_depth == 4) {
            // a 1, 2 or 4 bit pixel never crosses a byte: one shift and mask
            // (indexed and mono bitmaps, where point() is the common path)
            const unsigned shift = unsigned(8 - bit_depth - (bitpos & 7));
            return pixel_type::from_value(int_type((base[bitpos >> 3] >> shift) & ((1u << bit_depth) - 1u)));
        } else if constexpr (bit_depth <= 32) {
            return pixel_type::from_value(int_type(bits_get_msb(base + (bitpos >> 3), (unsigned)(bitpos & 7), (unsigned)bit_depth)));
        } else {
            constexpr unsigned hib = (unsigned)(bit_depth - 32);
            const uint8_t* p = base + (bitpos >> 3);
            const unsigned o = (unsigned)(bitpos & 7);
            const uint64_t hi = bits_get_msb(p, o, hib);
            const size_t lpos = o + hib;
            const uint64_t lo = bits_get_msb(p + (lpos >> 3), (unsigned)(lpos & 7), 32);
            return pixel_type::from_value(int_type((hi << 32) | lo));
        }
    }
    // reads a pixel out of PROGMEM: the bytes it touches are copied to the
    // stack in one memcpy_P, then decoded as from RAM
    static pixel_type read(progmem_address base, index_t bitpos) {
        constexpr size_t max_bytes = (bit_depth + 7) / 8 + 1;
        alignas(alignof(uint32_t)) uint8_t tmp[max_bytes < 4 ? 4 : max_bytes] = {};
        const unsigned o = unsigned(bitpos & 7);
        progmem_copy(tmp, base + (bitpos >> 3), size_t((o + bit_depth + 7) >> 3));
        return read(tmp, o);
    }
    static void write(uint8_t* base, index_t bitpos, pixel_type px) {
        if constexpr (PixelType::byte_aligned) {
            store(base + (bitpos >> 3), px);
        } else if constexpr (bit_depth == 1 || bit_depth == 2 || bit_depth == 4) {
            // one read-modify-write of one byte
            const unsigned shift = unsigned(8 - bit_depth - (bitpos & 7));
            const unsigned mask = ((1u << bit_depth) - 1u) << shift;
            uint8_t* b = base + (bitpos >> 3);
            *b = uint8_t((*b & ~mask) | ((unsigned(px.value) << shift) & mask));
        } else if constexpr (bit_depth <= 32) {
            bits_put_msb(base + (bitpos >> 3), (unsigned)(bitpos & 7), (unsigned)bit_depth, (uint32_t)px.value);
        } else {
            constexpr unsigned hib = (unsigned)(bit_depth - 32);
            uint8_t* p = base + (bitpos >> 3);
            const unsigned o = (unsigned)(bitpos & 7);
            bits_put_msb(p, o, hib, (uint32_t)((uint64_t)px.value >> 32));
            const size_t lpos = o + hib;
            bits_put_msb(p + (lpos >> 3), (unsigned)(lpos & 7), 32, (uint32_t)px.value);
        }
    }
};

// n words of v, for runs long enough to be worth a call: a byte that repeats
// (black, white) is memset(), the fastest there is on most chips, and
// anything else goes eight words a turn
constexpr size_t fill_words_min = 8;
GFX_NOINLINE inline void fill_words(alias_u32* p, size_t n, uint32_t v) {
    if (v == (v & 0xFFu) * 0x01010101u) {
        memset((void*)p, int(v & 0xFFu), n * 4u);
        return;
    }
    // (MSVC makes vector stores of a plain loop, and not of this one)
#ifndef _MSC_VER
    for (; n >= 8; n -= 8, p += 8) {
        p[0] = v;
        p[1] = v;
        p[2] = v;
        p[3] = v;
        p[4] = v;
        p[5] = v;
        p[6] = v;
        p[7] = v;
    }
#endif
    for (; n; --n) *p++ = v;
}
// writes count copies of a byte-aligned pixel at p, with word stores from
// registers (no reads of the destination). Shared by bitmap::fill and the
// draw routines' run writer.
template <typename PixelType>
GFX_FORCE_INLINE void fill_packed(uint8_t* p, size_t count, PixelType pixel) {
    using pixel_type = PixelType;
    static_assert(PixelType::byte_aligned, "fill_packed needs a byte-aligned pixel type");
    constexpr size_t ps = pixel_type::packed_size;
    if (count == 0) return;
    if constexpr (ps == 1) {
        memset(p, (uint8_t)pixel.value, count);
    } else if constexpr (ps == 2) {
        // value is already in memory byte order, and the same value goes
        // in both halves of a word, so byte order doesn't matter
        const uint16_t v = (uint16_t)pixel.value;
        if (((uintptr_t)p) & 1) {
            for (; count; --count, p += 2) memcpy(p, &v, 2);  // odd address: no word stores
            return;
        }
        if (((uintptr_t)p) & 2) {
            *(alias_u16*)p = v;
            p += 2;
            --count;
        }
        const uint32_t v2 = uint32_t(v) | (uint32_t(v) << 16);
        alias_u32* pw = (alias_u32*)p;
        size_t i = count >> 1;
        if (i >= fill_words_min) {
            fill_words(pw, i, v2);
            pw += i;
        } else {
            for (; i; --i) *pw++ = v2;
        }
        if (count & 1) *(alias_u16*)pw = v;
    } else if constexpr (ps == 3) {
        // four pixels are three words: write pixels up to a word boundary,
        // then the three-word pattern
        using store = helpers::pixel_store<pixel_type>;
        while (count && (((uintptr_t)p) & 3)) {
            store::store(p, pixel);
            p += 3;
            --count;
        }
        uint8_t pat[12];
        for (size_t i = 0; i < 4; ++i) store::store(pat + i * 3, pixel);
        uint32_t w0, w1, w2;
        memcpy(&w0, pat, 4);
        memcpy(&w1, pat + 4, 4);
        memcpy(&w2, pat + 8, 4);
        alias_u32* pw = (alias_u32*)p;
        for (; count >= 4; count -= 4) {
            pw[0] = w0;
            pw[1] = w1;
            pw[2] = w2;
            pw += 3;
        }
        p = (uint8_t*)pw;
        for (; count; --count, p += 3) store::store(p, pixel);
    } else if constexpr (ps == 4) {
        const uint32_t v = (uint32_t)pixel.value;
        if (((uintptr_t)p) & 3) {
            for (; count; --count, p += 4) memcpy(p, &v, 4);
            return;
        }
        alias_u32* pw = (alias_u32*)p;
        if (count >= fill_words_min) {
            fill_words(pw, count, v);
        } else {
            for (; count; --count) *pw++ = v;
        }
    } else {
        helpers::pixel_store<pixel_type>::store(p, pixel);
        size_t done = 1;
        while (done < count) {
            const size_t n = (done <= count - done) ? done : count - done;
            memcpy(p + done * ps, p, n * ps);
            done += n;
        }
    }
}

// the geometry of a bitmap's pixel memory, shared by iterators
struct bitmap_layout final {
    index_t stride_bits;  // bits from the start of one row to the next
    index_t bit_depth;
    uint16_t width;
    constexpr index_t pos(index_t x, index_t y) const { return y * stride_bits + x * bit_depth; }
    constexpr index_t pos_index(index_t i) const { return width ? pos(i % width, i / width) : 0; }
};

/// @brief A write-through reference to one pixel in a bitmap's memory.
template <typename PixelType>
struct pixel_proxy final {
    /// @brief The pixel type.
    using pixel_type = PixelType;
    uint8_t* base;
    index_t bitpos;
    /// @brief Reads the pixel.
    operator pixel_type() const { return pixel_store<pixel_type>::read(base, bitpos); }
    /// @brief Writes the pixel.
    /// @param v the value
    /// @return *this
    pixel_proxy& operator=(pixel_type v) {
        pixel_store<pixel_type>::write(base, bitpos, v);
        return *this;
    }
    /// @brief Copies the pixel (not the reference), so `a[i] = a[j]` works.
    /// @param rhs the other operand
    /// @return *this
    pixel_proxy& operator=(const pixel_proxy& rhs) { return *this = static_cast<pixel_type>(rhs); }
    /// @brief Swaps the two pixels the proxies refer to (for std::sort and friends).
    /// @param a the first value
    /// @param b the second value
    friend void swap(pixel_proxy a, pixel_proxy b) {
        const pixel_type t = a;
        a = static_cast<pixel_type>(b);
        b = t;
    }
};

/// @brief A random access iterator over a bitmap's pixels, left to right, top to bottom.
/// Byte is uint8_t for a mutable iterator (dereferences to a pixel_proxy) or
/// const uint8_t for a read-only one (dereferences to a pixel by value).
/// Stepping by one tracks the column and row, so a walk over the pixels does
/// no division; only random jumps (+=, []) divide by the width.
template <typename PixelType, typename Byte>
class basic_pixel_iterator final
    : public random_access_iterator_base<basic_pixel_iterator<PixelType, Byte>, PixelType,
                                         conditional_t<is_const_v<Byte>, PixelType, pixel_proxy<PixelType>>> {
    using base_type = random_access_iterator_base<basic_pixel_iterator<PixelType, Byte>, PixelType,
                                             conditional_t<is_const_v<Byte>, PixelType, pixel_proxy<PixelType>>>;
    friend base_type;
    byte_pointer_t<Byte> m_base;
    bitmap_layout m_layout;
    index_t m_index;    // y * width + x
    index_t m_x;        // the column
    index_t m_row_pos;  // the row's first bit

    void seek(index_t index) {
        m_index = index;
        if (m_layout.width) {
            const index_t y = index / m_layout.width;
            m_x = index - y * m_layout.width;
            m_row_pos = y * m_layout.stride_bits;
        } else {
            m_x = m_row_pos = 0;
        }
    }

   public:
    /// @brief An iterator that's nowhere, to be assigned to.
    basic_pixel_iterator() : m_base(), m_layout(), m_index(0), m_x(0), m_row_pos(0) {}
    /// @brief Constructs an iterator at index over memory with the given layout.
    /// @param base the bitmap's memory
    /// @param layout the row layout
    /// @param index the pixel's index, row by row
    basic_pixel_iterator(byte_pointer_t<Byte> base, bitmap_layout layout, index_t index) : m_base(base), m_layout(layout) { seek(index); }
    /// @brief The linear index (y * width + x).
    /// @return the linear index (y * width + x)
    index_t index() const { return m_index; }
    /// @brief The pixel at the current position.
    /// @return the pixel at the current position
    typename base_type::reference deref() const {
        const index_t pos = m_row_pos + m_x * PixelType::bit_depth;
        if constexpr (is_const_v<Byte>) {
            return pixel_store<PixelType>::read(m_base, pos);
        } else {
            return pixel_proxy<PixelType>{m_base, pos};
        }
    }
    /// @brief Moves n pixels.
    /// @param n the count
    void advance(typename base_type::difference_type n) { seek(index_t(typename base_type::difference_type(m_index) + n)); }
    /// @brief The distance from this iterator to rhs.
    /// @param rhs the other operand
    /// @return the distance from this iterator to rhs
    typename base_type::difference_type distance_to(const basic_pixel_iterator& rhs) const {
        return typename base_type::difference_type(rhs.m_index) - typename base_type::difference_type(m_index);
    }
    /// @brief Steps to the next pixel, wrapping to the next row.
    void increment() {
        ++m_index;
        if (++m_x == m_layout.width) {
            m_x = 0;
            m_row_pos += m_layout.stride_bits;
        }
    }
    /// @brief Steps to the previous pixel, wrapping to the previous row.
    void decrement() {
        --m_index;
        if (m_x == 0) {
            m_x = m_layout.width ? index_t(m_layout.width - 1) : 0;
            m_row_pos -= m_layout.stride_bits;
        } else {
            --m_x;
        }
    }
};

/// @brief A run of a bitmap's pixels (the whole bitmap, or one row), usable in a
/// range-based for loop and with standard algorithms.
template <typename PixelType, typename Byte>
class basic_pixel_range final {
    byte_pointer_t<Byte> m_base;
    bitmap_layout m_layout;
    index_t m_first;
    index_t m_size;

   public:
    /// @brief The element type: a pixel.
    using value_type = PixelType;
    /// @brief The type of sizes and indexes. (32 bits or more, even on AVR.)
    using size_type = index_t;
    /// @brief Signed distance between iterators.
    using difference_type = index_diff_t;
    /// @brief The iterator type.
    using iterator = basic_pixel_iterator<PixelType, Byte>;
    /// @brief The read-only iterator type.
    using const_iterator = basic_pixel_iterator<PixelType, const remove_const_t<Byte>>;
    /// @brief What a pixel is returned as: a proxy that writes through, or a value if it's read-only.
    using reference = typename iterator::reference;
    /// @brief Constructs a range of size pixels from linear index first.
    /// @param base the bitmap's memory
    /// @param layout the row layout
    /// @param size the size
    /// @param first the first element
    basic_pixel_range(byte_pointer_t<Byte> base, bitmap_layout layout, index_t size, index_t first = 0)
        : m_base(base), m_layout(layout), m_first(first), m_size(size) {}
    /// @brief The first pixel.
    /// @return the first pixel
    iterator begin() const { return iterator(m_base, m_layout, m_first); }
    /// @brief One past the last pixel.
    /// @return one past the last pixel
    iterator end() const { return iterator(m_base, m_layout, m_first + m_size); }
    /// @brief The number of pixels.
    /// @return the number of pixels
    index_t size() const { return m_size; }
    /// @brief True if there are no pixels.
    /// @return true if there are no pixels
    bool empty() const { return m_size == 0; }
    /// @brief The pixel at index i within the range. Not bounds checked.
    /// @param i the index
    /// @return the pixel at index i within the range
    reference operator[](index_t i) const { return *iterator(m_base, m_layout, m_first + i); }
    /// @brief The first pixel, read-only.
    /// @return the first pixel
    const_iterator cbegin() const { return const_iterator(m_base, m_layout, m_first); }
    /// @brief One past the last pixel, read-only.
    /// @return one past the last pixel
    const_iterator cend() const { return const_iterator(m_base, m_layout, m_first + m_size); }
    /// @brief The first pixel. There has to be one.
    /// @return the first pixel
    reference front() const { return (*this)[0]; }
    /// @brief The last pixel. There has to be one.
    /// @return the last pixel
    reference back() const { return (*this)[m_size - 1]; }
};

/// @brief A random access iterator over a bitmap's rows, top to bottom. Each row is
/// a basic_pixel_range (by value).
template <typename PixelType, typename Byte>
class basic_row_iterator final
    : public random_access_iterator_base<basic_row_iterator<PixelType, Byte>, basic_pixel_range<PixelType, Byte>,
                                         basic_pixel_range<PixelType, Byte>> {
    using base_type = random_access_iterator_base<basic_row_iterator<PixelType, Byte>, basic_pixel_range<PixelType, Byte>,
                                             basic_pixel_range<PixelType, Byte>>;
    friend base_type;
    byte_pointer_t<Byte> m_base;
    bitmap_layout m_layout;
    size_t m_y;

   public:
    /// @brief An iterator that's nowhere, to be assigned to.
    basic_row_iterator() : m_base(), m_layout(), m_y(0) {}
    /// @brief Constructs an iterator at row y over memory with the given layout.
    /// @param base the bitmap's memory
    /// @param layout the row layout
    /// @param y the y coordinate
    basic_row_iterator(byte_pointer_t<Byte> base, bitmap_layout layout, size_t y) : m_base(base), m_layout(layout), m_y(y) {}
    /// @brief The row index.
    /// @return the row index
    size_t y() const { return m_y; }
    /// @brief The current row's pixels.
    /// @return the current row's pixels
    typename base_type::reference deref() const {
        return basic_pixel_range<PixelType, Byte>(m_base, m_layout, m_layout.width, m_y * m_layout.width);
    }
    /// @brief Moves n rows.
    /// @param n the count
    void advance(typename base_type::difference_type n) { m_y = size_t(typename base_type::difference_type(m_y) + n); }
    /// @brief The distance from this iterator to rhs.
    /// @param rhs the other operand
    /// @return the distance from this iterator to rhs
    typename base_type::difference_type distance_to(const basic_row_iterator& rhs) const {
        return typename base_type::difference_type(rhs.m_y) - typename base_type::difference_type(m_y);
    }
};
/// @brief A bitmap's rows, usable in a range-based for loop.
template <typename PixelType, typename Byte>
using basic_row_range = range<basic_row_iterator<PixelType, Byte>>;

template <typename PixelType, typename PaletteType, size_t RowAlignment, typename Byte>
class bitmap_core;
// true (::value) if T is a mutable bitmap (or derives from one) of this pixel and palette type, any row alignment
template <typename T, typename PixelType, typename PaletteType>
struct is_bitmap_of {
   private:
    template <size_t A>
    static constexpr bool test(const bitmap_core<PixelType, PaletteType, A, uint8_t>*) { return true; }
    static constexpr bool test(...) { return false; }

   public:
    static constexpr bool value = test((T*)nullptr);
};
template <typename T, typename PixelType, typename PaletteType>
inline constexpr bool is_bitmap_of_v = is_bitmap_of<T, PixelType, PaletteType>::value;

/// @brief The read-only part of a bitmap, shared by bitmap and const_bitmap.
/// Byte is uint8_t, const uint8_t, or const progmem_byte for pixels in
/// PROGMEM (which have no span(), cspan() or cbuffer(): their memory can't be
/// read with ordinary loads).
template <typename PixelType, typename PaletteType, size_t RowAlignment, typename Byte>
class bitmap_core {
    // true when the memory reads with ordinary loads
    static constexpr bool m_ram = !is_same_v<Byte, const progmem_byte>;

   public:
    /// @brief The pixel type.
    using pixel_type = PixelType;
    /// @brief The palette type (palette_none<pixel_type> for non-indexed bitmaps).
    using palette_type = PaletteType;
    /// @brief Rows start on multiples of this many bytes; 0 packs rows end to end.
    static constexpr size_t row_alignment = RowAlignment;
    static_assert(is_pixel_v<PixelType>, "PixelType must be a gfx pixel type");

   protected:
    template <typename, typename, size_t, typename>
    friend class bitmap_core;
    size16 m_dimensions;
    byte_pointer_t<Byte> m_begin;
    const PaletteType* m_palette;

    constexpr bitmap_core() : m_dimensions(0, 0), m_begin(nullptr), m_palette(nullptr) {}
    constexpr bitmap_core(size16 dimensions, byte_pointer_t<Byte> buffer, const PaletteType* palette)
        : m_dimensions(dimensions), m_begin(buffer), m_palette(palette) {}
    static constexpr index_t row_bytes(uint16_t width) { return (index_t(width) * PixelType::bit_depth + 7) / 8; }
    static constexpr index_t stride_bits_for(uint16_t width) {
        if constexpr (RowAlignment == 0) {
            return index_t(width) * PixelType::bit_depth;
        } else {
            return (row_bytes(width) + RowAlignment - 1) / RowAlignment * RowAlignment * 8;
        }
    }
    constexpr helpers::bitmap_layout layout() const {
        return helpers::bitmap_layout{stride_bits_for(m_dimensions.width), PixelType::bit_depth, m_dimensions.width};
    }
    // where in its byte a pixel starts
    static constexpr uint8_t first_bit(index_t at) {
        if constexpr (PixelType::byte_aligned) {
            (void)at;
            return 0;
        } else {
            return uint8_t(at & 7);
        }
    }
    constexpr index_t bit_pos(index_t x, index_t y) const { return y * stride_bits_for(m_dimensions.width) + x * PixelType::bit_depth; }

   public:
    /// @brief The width and height in pixels.
    /// @return the width and height in pixels
    constexpr size16 dimensions() const { return m_dimensions; }
    /// @brief The rectangle (0,0) to (width-1,height-1).
    /// @return the rectangle (0,0) to (width-1,height-1)
    constexpr rect16 bounds() const { return m_dimensions.bounds(); }
    /// @brief True if the bitmap has memory.
    /// @return true if the bitmap has memory
    constexpr bool initialized() const { return m_begin != nullptr; }
    /// @brief The palette, or null. Only indexed bitmaps have one (a
    /// palette_none bitmap has no palette() at all; see gfx_target.hpp).
    /// @return the palette
    template <typename P = palette_type, typename = helpers::enable_if_t<!is_palette_none_v<P>>>
    constexpr const P* palette() const {
        return m_palette;
    }
    /// @brief Bytes from the start of one row to the next, or 0 when rows of sub-byte
    /// pixels are packed and don't start on byte boundaries.
    /// @return the row stride in bytes, or 0 for packed sub-byte rows
    constexpr size_t stride() const {
        const index_t sb = stride_bits_for(m_dimensions.width);
        return (sb & 7) ? 0 : size_t(sb / 8);
    }
    /// @brief Where a pixel starts, in bits from the start of the bitmap's memory
    /// (bit 0 is the most significant bit of the first byte). Not bounds checked.
    /// @param location the location
    /// @return the bit offset of the pixel at location
    constexpr index_t bit_offset(point16 location) const { return bit_pos(location.x, location.y); }
    /// @brief The number of pixels (width * height).
    /// @return the number of pixels (width * height)
    constexpr index_t size_pixels() const { return index_t(m_dimensions.width) * m_dimensions.height; }
    /// @brief The number of bytes of memory the bitmap uses: sizeof_buffer(dimensions()).
    /// @return the number of bytes of memory the bitmap uses: sizeof_buffer(dimensions())
    constexpr size_t size_bytes() const { return size_t(sizeof_buffer(m_dimensions)); }

    /// @brief Reads a pixel. Locations outside the bitmap give a default pixel.
    /// @param location the pixel to read
    /// @param out_pixel receives the pixel
    /// @return invalid_state if the bitmap has no memory, invalid_argument if out_pixel is null
    gfx_result point(point16 location, pixel_type* out_pixel) const {
        if (m_begin == nullptr) return gfx_result::invalid_state;
        if (out_pixel == nullptr) return gfx_result::invalid_argument;
        if (location.x >= m_dimensions.width || location.y >= m_dimensions.height) {
            *out_pixel = pixel_type();
            return gfx_result::success;
        }
        *out_pixel = helpers::pixel_store<pixel_type>::read(m_begin, bit_pos(location.x, location.y));
        return gfx_result::success;
    }
    /// @brief Reads a pixel. Locations outside the bitmap, or a bitmap with no memory, give a default pixel.
    /// @param location the location
    /// @return the pixel, or a default pixel outside the bitmap
    pixel_type point(point16 location) const {
        pixel_type result;
        (void)point(location, &result);
        return result;
    }
    /// @brief The pixels from location to the end of its row, read-only. Empty outside
    /// the bitmap or without memory.
    /// @param location the first pixel
    /// @return the pixels' memory
    template <bool Ram = m_ram, typename = helpers::enable_if_t<Ram>>
    gfx_cspan cspan(point16 location) const {
        if (m_begin == nullptr || location.x >= m_dimensions.width || location.y >= m_dimensions.height) return gfx_cspan{nullptr, 0};
        const index_t at = bit_pos(location.x, location.y);
        return gfx_cspan{m_begin + (at >> 3), uint16_t(m_dimensions.width - location.x), first_bit(at)};
    }
#ifdef GFX_HAS_PROGMEM
    /// @brief For pixels in PROGMEM: those from location to the end of its row, in
    /// flash, for memcpy_P. Empty outside the bitmap or without memory.
    /// @param location the first pixel
    /// @return the pixels' memory
    template <bool Ram = m_ram, typename = helpers::enable_if_t<!Ram>>
    gfx_pspan pspan(point16 location) const {
        if (m_begin == nullptr || location.x >= m_dimensions.width || location.y >= m_dimensions.height) return gfx_pspan{nullptr, 0};
        const index_t at = bit_pos(location.x, location.y);
        return gfx_pspan{m_begin + (at >> 3), uint16_t(m_dimensions.width - location.x), first_bit(at)};
    }
#endif
    /// @brief The bitmap's whole block of memory, read-only (sizeof_buffer() bytes,
    /// row padding included). Empty without memory.
    /// @return the result
    template <bool Ram = m_ram, typename = helpers::enable_if_t<Ram>>
    constexpr gfx_cbuffer cbuffer() const {
        if (m_begin == nullptr) return gfx_cbuffer{nullptr, 0};
        return gfx_cbuffer{m_begin, size_bytes()};
    }
    /// @brief The pixels, read-only, left to right, top to bottom.
    /// @return the pixels, read-only, left to right, top to bottom
    basic_pixel_range<pixel_type, const remove_const_t<Byte>> cpixels() const {
        return basic_pixel_range<pixel_type, const remove_const_t<Byte>>(m_begin, layout(), size_pixels());
    }
    /// @brief The rows, top to bottom, each a read-only range of its pixels.
    /// @return the rows, top to bottom, each a read-only range of its pixels
    basic_row_range<pixel_type, const remove_const_t<Byte>> crows() const {
        using cb = const remove_const_t<Byte>;
        return basic_row_range<pixel_type, cb>(basic_row_iterator<pixel_type, cb>(m_begin, layout(), 0),
                                               basic_row_iterator<pixel_type, cb>(m_begin, layout(), m_dimensions.height));
    }


    /// @brief The bytes needed for a bitmap of this type and size.
    /// @param size the size
    /// @return the bytes needed for a bitmap of this type and size
    static constexpr index_t sizeof_buffer(size16 size) {
        if (size.width == 0 || size.height == 0) return 0;
        if constexpr (RowAlignment == 0) {
            return (index_t(size.width) * size.height * PixelType::bit_depth + 7) / 8;
        } else {
            return stride_bits_for(size.width) / 8 * (size.height - 1) + row_bytes(size.width);
        }
    }
    /// @brief The bytes needed for a bitmap of this type and size.
    /// @param width the width
    /// @param height the height
    /// @return the bytes needed for a bitmap of this type and size
    static constexpr index_t sizeof_buffer(uint16_t width, uint16_t height) { return sizeof_buffer(size16(width, height)); }
};
}  // namespace helpers

/// @brief A read-only bitmap over memory it does not own, such as a constexpr array
/// or an image in flash. A draw source.
///
/// For pixels in a PROGMEM array, use memory_space::progmem (or the
/// progmem_bitmap alias). Where flash reads like RAM, that is the plain type.
/// Where it doesn't (AVR, ESP8266), each pixel read is a memcpy_P, the bitmap
/// has no cspan() or cbuffer(), and draw::copy reads it a row at a time.
/// @tparam PixelType the pixel type
/// @tparam PaletteType the palette type (needed for indexed pixels)
/// @tparam RowAlignment 0 to pack rows end to end, or the byte boundary each row starts on
/// @tparam Space where the pixels live
template <typename PixelType, typename PaletteType = palette_none<PixelType>, size_t RowAlignment = 0,
          memory_space Space = memory_space::ram>
class const_bitmap final : public helpers::bitmap_core<PixelType, PaletteType, RowAlignment, typename helpers::memory_byte<Space>::type> {
    using byte_type = typename helpers::memory_byte<Space>::type;
    using base_type = helpers::bitmap_core<PixelType, PaletteType, RowAlignment, byte_type>;
    using pointer_type = helpers::byte_pointer_t<byte_type>;
    static pointer_type from_pointer(const void* p) {
        if constexpr (helpers::is_same_v<pointer_type, progmem_address>) {
            return progmem_address(p);
        } else {
            return static_cast<pointer_type>(p);
        }
    }
    static pointer_type from_address(progmem_address a) {
        if constexpr (helpers::is_same_v<pointer_type, progmem_address>) {
            return a;
        } else {
            return static_cast<pointer_type>(a.pointer());
        }
    }

   public:
    /// @brief This type.
    using type = const_bitmap;
    /// @brief Where the pixels live.
    static constexpr memory_space space = Space;
    /// @brief Constructs an empty bitmap with no memory.
    constexpr const_bitmap() : base_type() {}
    /// @brief Constructs a bitmap over buffer.
    /// @param dimensions the width and height in pixels
    /// @param buffer the pixel memory, at least sizeof_buffer(dimensions) bytes
    /// @param palette the palette, for indexed pixels
    const_bitmap(size16 dimensions, const void* buffer, const PaletteType* palette = nullptr)
        : base_type(dimensions, from_pointer(buffer), palette) {}
    /// @brief Constructs a bitmap over pixels in flash, at GFX_PROGMEM_ADDRESS(array).
    /// On an AVR with more than 64 KB of flash, this reaches all of it (a
    /// plain pointer only reaches the first 64 KB).
    /// @param dimensions the width and height in pixels
    /// @param buffer the address of the pixels, at least sizeof_buffer(dimensions) bytes
    /// @param palette the palette, for indexed pixels
    const_bitmap(size16 dimensions, progmem_address buffer, const PaletteType* palette = nullptr)
        : base_type(dimensions, from_address(buffer), palette) {}
    /// @brief The pixels, read-only, left to right, top to bottom.
    /// @return the pixels, read-only, left to right, top to bottom
    helpers::basic_pixel_range<PixelType, byte_type> pixels() const { return this->cpixels(); }
    /// @brief The rows, top to bottom, each a read-only range of its pixels.
    /// @return the rows, top to bottom, each a read-only range of its pixels
    helpers::basic_row_range<PixelType, byte_type> rows() const { return this->crows(); }
    /// @brief The pixel at linear index (y * width + x). Not bounds checked.
    /// @param index the pixel's index, row by row
    /// @return the pixel at linear index (y * width + x)
    PixelType operator[](index_t index) const {
        return helpers::pixel_store<PixelType>::read(this->m_begin, this->layout().pos_index(index));
    }
    /// @brief The pixel at location. Not bounds checked.
    /// @param location the location
    /// @return the pixel at location
    PixelType operator[](point16 location) const {
        return helpers::pixel_store<PixelType>::read(this->m_begin, this->bit_pos(location.x, location.y));
    }
};
/// @brief A read-only bitmap over pixels in a PROGMEM array. Where flash reads like
/// RAM (no GFX_HAS_PROGMEM), this is const_bitmap.
template <typename PixelType, typename PaletteType = palette_none<PixelType>, size_t RowAlignment = 0>
using progmem_bitmap = const_bitmap<PixelType, PaletteType, RowAlignment, memory_space::progmem>;

/// @brief A mutable bitmap over memory it does not own. A draw source and destination.
/// @tparam PixelType the pixel type
/// @tparam PaletteType the palette type (needed for indexed pixels)
/// @tparam RowAlignment 0 to pack rows end to end, or the byte boundary each row starts on
template <typename PixelType, typename PaletteType = palette_none<PixelType>, size_t RowAlignment = 0>
class bitmap : public helpers::bitmap_core<PixelType, PaletteType, RowAlignment, uint8_t> {
    using base_type = helpers::bitmap_core<PixelType, PaletteType, RowAlignment, uint8_t>;

   public:
    /// @brief This type.
    using type = bitmap;
    /// @brief The read-only counterpart.
    using const_type = const_bitmap<PixelType, PaletteType, RowAlignment>;
    using typename base_type::pixel_type;
    using typename base_type::palette_type;

    /// @brief Constructs an empty bitmap with no memory.
    constexpr bitmap() : base_type() {}
    /// @brief Constructs a bitmap over buffer.
    /// @param dimensions the width and height in pixels
    /// @param buffer the pixel memory, at least sizeof_buffer(dimensions) bytes
    /// @param palette the palette, for indexed pixels
    constexpr bitmap(size16 dimensions, void* buffer, const PaletteType* palette = nullptr)
        : base_type(dimensions, (uint8_t*)buffer, palette) {}

    /// @brief A read-only bitmap over the same memory.
    operator const_type() const { return const_type(this->m_dimensions, this->m_begin, this->m_palette); }

    /// @brief The pixels from location to the end of its row. Empty outside the bitmap
    /// or without memory.
    /// @param location the first pixel
    /// @return the pixels' memory
    gfx_span span(point16 location) const {
        const gfx_cspan c = this->cspan(location);
        return gfx_span{const_cast<uint8_t*>(c.cdata), c.length, c.bit_offset};
    }
    /// @brief The bitmap's whole block of memory (sizeof_buffer() bytes, row padding
    /// included). Empty without memory.
    /// @return the bitmap's whole block of memory (sizeof_buffer() bytes, row padding included)
    constexpr gfx_buffer buffer() const { return gfx_buffer{this->m_begin, this->m_begin ? this->size_bytes() : 0}; }

    using base_type::point;
    /// @brief Writes a pixel. Locations outside the bitmap are ignored.
    /// @param location the location
    /// @param pixel the pixel
    /// @return invalid_state if the bitmap has no memory
    gfx_result point(point16 location, pixel_type pixel) {
        if (this->m_begin == nullptr) return gfx_result::invalid_state;
        if (location.x >= this->m_dimensions.width || location.y >= this->m_dimensions.height) return gfx_result::success;
        helpers::pixel_store<pixel_type>::write(this->m_begin, this->bit_pos(location.x, location.y), pixel);
        return gfx_result::success;
    }
    /// @brief The pixel at linear index (y * width + x), as a write-through reference. Not bounds checked.
    /// @param index the pixel's index, row by row
    /// @return the pixel at linear index (y * width + x), as a write-through reference
    helpers::pixel_proxy<pixel_type> operator[](index_t index) {
        return helpers::pixel_proxy<pixel_type>{this->m_begin, this->layout().pos_index(index)};
    }
    /// @brief The pixel at linear index (y * width + x). Not bounds checked.
    /// @param index the pixel's index, row by row
    /// @return the pixel at linear index (y * width + x)
    pixel_type operator[](index_t index) const {
        return helpers::pixel_store<pixel_type>::read(this->m_begin, this->layout().pos_index(index));
    }
    /// @brief The pixel at location, as a write-through reference. Not bounds checked.
    /// @param location the location
    /// @return the pixel at location, as a write-through reference
    helpers::pixel_proxy<pixel_type> operator[](point16 location) {
        return helpers::pixel_proxy<pixel_type>{this->m_begin, this->bit_pos(location.x, location.y)};
    }
    /// @brief The pixel at location. Not bounds checked.
    /// @param location the location
    /// @return the pixel at location
    pixel_type operator[](point16 location) const {
        return helpers::pixel_store<pixel_type>::read(this->m_begin, this->bit_pos(location.x, location.y));
    }
    /// @brief The pixels, writable through proxies, left to right, top to bottom.
    /// @return the pixels, writable through proxies, left to right, top to bottom
    helpers::basic_pixel_range<pixel_type, uint8_t> pixels() {
        return helpers::basic_pixel_range<pixel_type, uint8_t>(this->m_begin, this->layout(), this->size_pixels());
    }
    /// @brief The pixels, read-only.
    /// @return the pixels, read-only
    helpers::basic_pixel_range<pixel_type, const uint8_t> pixels() const { return this->cpixels(); }
    /// @brief The rows, top to bottom, each a range of its pixels, writable through proxies.
    /// @return the rows, top to bottom, each a range of its pixels, writable through proxies
    helpers::basic_row_range<pixel_type, uint8_t> rows() {
        using it = helpers::basic_row_iterator<pixel_type, uint8_t>;
        return helpers::basic_row_range<pixel_type, uint8_t>(it(this->m_begin, this->layout(), 0), it(this->m_begin, this->layout(), this->m_dimensions.height));
    }
    /// @brief The rows, read-only.
    /// @return the rows, read-only
    helpers::basic_row_range<pixel_type, const uint8_t> rows() const { return this->crows(); }

    /// @brief Sets every bit of a rectangle to zero. The rectangle is cropped to the bitmap.
    /// @param area the rectangle
    /// @return gfx_result::success, or an error
    gfx_result clear(const rect16& area) {
        if (this->m_begin == nullptr) return gfx_result::invalid_state;
        if (!area.intersects(this->bounds())) return gfx_result::success;
        const rect16 r = area.crop(this->bounds()).normalize();
        const index_t row_bits = index_t(r.width()) * pixel_type::bit_depth;
        for (size_t y = r.y1; y <= r.y2; ++y) {
            const index_t p = this->bit_pos(r.x1, y);
            if constexpr (pixel_type::byte_aligned) {
                memset(this->m_begin + (p >> 3), 0, row_bits >> 3);
            } else {
                helpers::bits_set_range(this->m_begin + (p >> 3), (unsigned)(p & 7), row_bits, false);
            }
        }
        return gfx_result::success;
    }
    /// @brief Sets every bit of the bitmap to zero.
    /// @return gfx_result::success, or an error
    gfx_result clear() { return clear(this->bounds()); }

    /// @brief Fills a rectangle with a pixel. The rectangle is cropped to the bitmap.
    /// @param area the rectangle
    /// @param pixel the color
    /// @return gfx_result::success, or an error
    gfx_result fill(const rect16& area, pixel_type pixel) {
        if (this->m_begin == nullptr) return gfx_result::invalid_state;
        if (!area.intersects(this->bounds())) return gfx_result::success;
        const rect16 r = area.crop(this->bounds()).normalize();
        constexpr size_t bd = pixel_type::bit_depth;
        const index_t stride_bits = this->stride_bits_for(this->m_dimensions.width);
        index_t run = r.width(), rows = r.height();
        // whole rows with no padding between them are one long run
        if (r.x1 == 0 && run == this->m_dimensions.width && stride_bits == run * bd) {
            run *= rows;
            rows = 1;
        }
        index_t pos = this->bit_pos(r.x1, r.y1);
        if constexpr (pixel_type::byte_aligned) {
            // each row is written from registers: no row copies, which would
            // read memory back (slow in PSRAM) and double the traffic
            uint8_t* p = this->m_begin + (pos >> 3);
            const size_t stride = size_t(stride_bits >> 3);
            for (; rows; --rows, p += stride) helpers::fill_packed(p, size_t(run), pixel);
        } else if constexpr (bd == 1) {
            const bool set = (pixel.value & 1) != 0;
            for (; rows; --rows, pos += stride_bits) {
                helpers::bits_set_range(this->m_begin + (pos >> 3), (unsigned)(pos & 7), run, set);
            }
        } else {
            // eight pixels span exactly bit_depth whole bytes: build that pattern once,
            // write single pixels up to a byte boundary, then copy the pattern
            using store = helpers::pixel_store<pixel_type>;
            uint8_t pat[bd] = {};
            for (size_t i = 0; i < 8; ++i) store::write(pat, i * bd, pixel);
            for (; rows; --rows, pos += stride_bits) {
                index_t at = pos;
                index_t n = run;
                while (n && (at & 7)) {
                    store::write(this->m_begin, at, pixel);
                    at += bd;
                    --n;
                }
                uint8_t* pd = this->m_begin + (at >> 3);
                while (n >= 8) {
                    memcpy(pd, pat, bd);
                    pd += bd;
                    at += 8 * bd;
                    n -= 8;
                }
                while (n) {
                    store::write(this->m_begin, at, pixel);
                    at += bd;
                    --n;
                }
            }
        }
        return gfx_result::success;
    }
    /// @brief Fills the bitmap with a pixel.
    /// @param pixel the color
    /// @return gfx_result::success, or an error
    gfx_result fill(pixel_type pixel) { return fill(this->bounds(), pixel); }

};

/// @brief A bitmap that holds a fixed-size buffer by value: no heap. Works as a global,
/// a member or on the stack (mind the stack size). Copying copies the pixels.
/// @tparam PixelType the pixel type
/// @tparam Width the width in pixels
/// @tparam Height the height in pixels
/// @tparam PaletteType the palette type (needed for indexed pixels)
/// @tparam RowAlignment 0 to pack rows end to end, or the byte boundary each row starts on
template <typename PixelType, uint16_t Width, uint16_t Height, typename PaletteType = palette_none<PixelType>, size_t RowAlignment = 0>
class static_bitmap final : public bitmap<PixelType, PaletteType, RowAlignment> {
    using base_type = bitmap<PixelType, PaletteType, RowAlignment>;

   public:
    /// @brief This type.
    using type = static_bitmap;
    /// @brief The pixel type.
    using pixel_type = PixelType;
    /// @brief The palette type (palette_none<pixel_type> for non-indexed bitmaps).
    using palette_type = PaletteType;
    /// @brief The buffer size in bytes.
    static constexpr size_t buffer_size = base_type::sizeof_buffer(size16(Width, Height));

   private:
    alignas(alignof(uint32_t)) uint8_t m_buffer[buffer_size ? buffer_size : 1];

   public:
    /// @brief Constructs the bitmap. The pixels start zeroed.
    /// @param palette the palette, for indexed pixels
    explicit static_bitmap(const PaletteType* palette = nullptr) : base_type(size16(Width, Height), nullptr, palette), m_buffer() {
        this->m_begin = m_buffer;
    }
    /// @brief Copies the pixels and palette pointer.
    /// @param rhs the other operand
    static_bitmap(const static_bitmap& rhs) : base_type(size16(Width, Height), nullptr, rhs.m_palette) {
        this->m_begin = m_buffer;
        memcpy(m_buffer, rhs.m_buffer, sizeof(m_buffer));
    }
    /// @brief Copies the pixels and palette pointer.
    /// @param rhs the other operand
    /// @return *this
    static_bitmap& operator=(const static_bitmap& rhs) {
        memcpy(m_buffer, rhs.m_buffer, sizeof(m_buffer));
        this->m_palette = rhs.m_palette;
        return *this;
    }
};

/// @brief Allocates memory for a bitmap and returns a bitmap over it. A helper only:
/// the bitmap does not own the memory and nothing frees it for you.
/// Release it with free_bitmap(bmp, alloc), passing the same allocator.
/// To use another heap (ps_malloc, a DMA heap), wrap its functions in an
/// `allocator`.
/// @tparam PixelType the pixel type
/// @tparam PaletteType the palette type (needed for indexed pixels)
/// @tparam RowAlignment 0 to pack rows end to end, or the byte boundary each row starts on
/// @param size the width and height in pixels
/// @param alloc the allocator to use (default: default_allocator(), the heap)
/// @param palette the palette, for indexed pixels
/// @return the bitmap; initialized() is false if the allocation failed
template <typename PixelType, typename PaletteType = palette_none<PixelType>, size_t RowAlignment = 0>
[[nodiscard]] bitmap<PixelType, PaletteType, RowAlignment> create_bitmap(size16 size, allocator& alloc = default_allocator(), const helpers::type_identity_t<PaletteType>* palette = nullptr) {
    using bmp_t = bitmap<PixelType, PaletteType, RowAlignment>;
    const size_t sz = bmp_t::sizeof_buffer(size);
    void* mem = sz ? alloc.allocate(alloc.state, sz, RowAlignment > 4 ? RowAlignment : 4) : nullptr;
    if (mem == nullptr) return bmp_t();
    return bmp_t(size, mem, palette);
}
/// @brief The bitmap type matching a draw source's pixel and palette types.
template <typename Source>
using bitmap_type_from = bitmap<typename Source::pixel_type, typename Source::palette_type>;
/// @brief Creates a bitmap over buffer (at least sizeof_buffer(size) bytes), matching
/// source's pixel type and palette.
/// @param source the draw source
/// @param size the new bitmap's width and height
/// @param buffer the memory
/// @return the bitmap
template <typename Source>
bitmap_type_from<Source> create_bitmap_from(const Source& source, size16 size, void* buffer) {
    return bitmap_type_from<Source>(size, buffer, palette_of(source));
}
/// @brief Allocates an empty, writable bitmap matching source's pixel type and palette.
/// The bitmap does not own the memory: release it with free_bitmap(bmp, alloc).
/// @param source the draw source
/// @param size the new bitmap's width and height
/// @param alloc the allocator
/// @return the bitmap; initialized() is false if the allocation failed
template <typename Source>
[[nodiscard]] bitmap_type_from<Source> create_bitmap_from(const Source& source, size16 size, allocator& alloc = default_allocator()) {
    return create_bitmap<typename Source::pixel_type, typename Source::palette_type>(size, alloc, palette_of(source));
}
/// @brief Frees a bitmap made by create_bitmap or create_bitmap_from and resets it, so
/// initialized() is false afterward. Pass the allocator that created it. An
/// uninitialized bitmap is left alone, so freeing twice is harmless.
/// Only for bitmaps whose buffer came from an allocator: not for bitmaps over
/// caller memory or static_bitmap.
/// @tparam PixelType the pixel type
/// @tparam PaletteType the palette type
/// @tparam RowAlignment the row alignment
/// @param bmp the bitmap to free
/// @param alloc the allocator it was created with (default: default_allocator(), the heap)
template <typename PixelType, typename PaletteType, size_t RowAlignment>
void free_bitmap(bitmap<PixelType, PaletteType, RowAlignment>& bmp, allocator& alloc = default_allocator()) {
    if (!bmp.initialized()) return;
    const gfx_buffer buf = bmp.buffer();
    alloc.deallocate(alloc.state, buf.data, buf.length);
    bmp = bitmap<PixelType, PaletteType, RowAlignment>();
}
}  // namespace gfx
#endif
