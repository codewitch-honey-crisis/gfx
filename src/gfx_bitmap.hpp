#ifndef HTCW_GFX_BITMAP
#define HTCW_GFX_BITMAP
#include <string.h>
#include <stddef.h>
#include "gfx_core.hpp"
#include "gfx_draw_common.hpp"
#include "gfx_palette.hpp"
#include "gfx_pixel.hpp"
#include "gfx_positioning.hpp"

namespace gfx {

enum struct bitmap_resize {
    crop = 0,
    resize_fast = 1,
    resize_bilinear = 2,
    resize_bicubic = 3
};
namespace helpers {
// ---------------------------------------------------------------------------
// Pixel storage
//
// Every place that reads or writes a pixel in a packed buffer goes through
// pixel_store<PixelType>, so the storage format is defined in one spot:
//
//  * byte aligned pixels (8, 16, 24, 32 ... bits)
//      default:          big endian bytes
//      HTCW_GFX_NO_SWAP: the platform's native byte order (no swap)
//  * everything else (1, 2, 4, 12, 18 ... bits)
//      a big endian (MSB first) bitstream: pixel N starts at bit N*bit_depth,
//      counting from the most significant bit of the first byte. This is the
//      same in both modes, since there is no byte order to keep for a pixel
//      that does not fill whole bytes. (Before, HTCW_GFX_NO_SWAP rejected
//      pixels wider than a byte that weren't byte aligned.)
//
// Unaligned access reads and writes only the bytes that hold the pixel, using
// a 32-bit window. No 64-bit math is used for pixels up to 32 bits.
// ---------------------------------------------------------------------------

// loads nb (1..4) bytes big endian, left aligned in the result
GFX_FORCE_INLINE uint32_t bits_load_be(const uint8_t* p, unsigned nb) {
    uint32_t w = p[0];
    for (unsigned i = 1; i < nb; ++i) w = (w << 8) | p[i];
    return w << (8 * (4 - nb));
}
// stores the top nb (1..4) bytes of w big endian
GFX_FORCE_INLINE void bits_store_be(uint8_t* p, unsigned nb, uint32_t w) {
    for (unsigned i = 0; i < nb; ++i) {
        p[i] = (uint8_t)(w >> 24);
        w <<= 8;
    }
}
// reads bd (1..32) bits, MSB first, starting at bit o (0..7) of p
GFX_FORCE_INLINE uint32_t bits_get_msb(const uint8_t* p, unsigned o, unsigned bd) {
    const unsigned nb = (o + bd + 7) >> 3;
    if (nb <= 4) {
        return (bits_load_be(p, nb) << o) >> (32 - bd);
    }
    // 5 bytes: only when o > 0 and bd > 25
    const uint32_t w = (bits_load_be(p, 4) << o) | ((uint32_t)p[4] >> (8 - o));
    return w >> (32 - bd);
}
// writes the low bd (1..32) bits of v, MSB first, starting at bit o (0..7) of p.
// bits outside the field are preserved
inline void bits_put_msb(uint8_t* p, unsigned o, unsigned bd, uint32_t v) {
    const unsigned nb = (o + bd + 7) >> 3;
    if (nb > 4) {
        // split at the 4 byte boundary: (32-o) bits, then the rest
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
// Bit field access for pixel_store: bd bits, MSB first, at bit o of p.
// Specialized on width so the two-word form for pixels wider than 32 bits is
// only compiled for those (it would otherwise be instantiated, unused, for
// every pixel type, and MSVC warns about its shifts on narrow types: C4333).
template <typename IntType, size_t BitDepth, bool Wide>
struct pixel_store_bits {
    GFX_FORCE_INLINE static IntType get(const uint8_t* p, unsigned o) {
        return (IntType)bits_get_msb(p, o, (unsigned)BitDepth);
    }
    GFX_FORCE_INLINE static void put(uint8_t* p, unsigned o, IntType v) {
        bits_put_msb(p, o, (unsigned)BitDepth, (uint32_t)v);
    }
};
template <typename IntType, size_t BitDepth>
struct pixel_store_bits<IntType, BitDepth, true> {
    // > 32 bits and not byte aligned (very rare): two 32-bit halves
    static constexpr const unsigned hib = (unsigned)(BitDepth - 32);
    static IntType get(const uint8_t* p, unsigned o) {
        const uint32_t hi = bits_get_msb(p, o, hib);
        const size_t lpos = o + hib;
        const uint32_t lo = bits_get_msb(p + (lpos >> 3), (unsigned)(lpos & 7), 32);
        return (IntType)(((IntType)hi << 32) | lo);
    }
    static void put(uint8_t* p, unsigned o, IntType v) {
        bits_put_msb(p, o, hib, (uint32_t)(v >> 32));
        const size_t lpos = o + hib;
        bits_put_msb(p + (lpos >> 3), (unsigned)(lpos & 7), 32, (uint32_t)v);
    }
};
template <typename PixelType>
struct pixel_store {
    using pixel_type = PixelType;
    using int_type = typename PixelType::int_type;
    static constexpr const size_t bit_depth = PixelType::bit_depth;
    static constexpr const size_t packed_size = PixelType::packed_size;
    static constexpr const bool byte_aligned = PixelType::byte_aligned;
#ifndef HTCW_GFX_NO_SWAP
    // native_value holds the value left aligned in int_type
    static constexpr const size_t value_shift = PixelType::pad_right_bits;
#else
    // native_value holds the value left aligned in packed_size bytes
    static constexpr const size_t value_shift = PixelType::packed_size * 8 - PixelType::bit_depth;
#endif
    // the pixel's bit_depth bits, right aligned
    GFX_FORCE_INLINE static int_type value(pixel_type px) {
        return int_type(px.native_value >> value_shift);
    }
    GFX_FORCE_INLINE static pixel_type from_value(int_type v) {
        return pixel_type(int_type(v << value_shift), true);
    }
    // reads/writes a pixel that starts on a byte boundary (byte aligned pixels only)
    GFX_FORCE_INLINE static pixel_type read_aligned(const uint8_t* p) {
#ifdef HTCW_GFX_NO_SWAP
        int_type r = 0;
        memcpy(&r, p, packed_size);
        return pixel_type(r, true);
#else
        int_type r = 0;
        for (size_t i = 0; i < packed_size; ++i) r = int_type((r << 8) | p[i]);
        return from_value(r);
#endif
    }
    GFX_FORCE_INLINE static void write_aligned(uint8_t* p, pixel_type px) {
#ifdef HTCW_GFX_NO_SWAP
        memcpy(p, &px.native_value, packed_size);
#else
        int_type v = value(px);
        for (size_t i = packed_size; i > 0; --i) {
            p[i - 1] = (uint8_t)v;
            v = int_type(v >> 4 >> 4);  // two shifts: legal even when int_type is 8 bits
        }
#endif
    }
    // reads/writes a pixel at an arbitrary bit position (bit 0 = MSB of base[0])
    static pixel_type read(const uint8_t* base, size_t bitpos) {
        const uint8_t* p = base + (bitpos >> 3);
        GFX_IF_CONSTEXPR(byte_aligned) {
            return read_aligned(p);
        }
        return from_value(pixel_store_bits<int_type, bit_depth, (bit_depth > 32)>::get(p, (unsigned)(bitpos & 7)));
    }
    static void write(uint8_t* base, size_t bitpos, pixel_type px) {
        uint8_t* p = base + (bitpos >> 3);
        GFX_IF_CONSTEXPR(byte_aligned) {
            write_aligned(p, px);
            return;
        }
        pixel_store_bits<int_type, bit_depth, (bit_depth > 32)>::put(p, (unsigned)(bitpos & 7), value(px));
    }
};
// copies nbits bits from src (starting at bit so, 0..7) to dst (starting at
// bit dso, 0..7), MSB first bit order. Bits outside the destination field are
// preserved. Reads only bytes that hold source bits.
inline void copy_bits(uint8_t* dst, unsigned dso, const uint8_t* src, unsigned so, size_t nbits) {
    if (nbits == 0) return;
    if (dso == so) {
        // same phase: partial head byte, straight byte copy, partial tail byte
        if (so != 0) {
            const unsigned h = (unsigned)((8 - so) < nbits ? (8 - so) : nbits);
            bits_put_msb(dst, dso, h, bits_get_msb(src, so, h));
            ++dst;
            ++src;
            nbits -= h;
        }
        const size_t b = nbits >> 3;
        if (b) {
            memcpy(dst, src, b);
            dst += b;
            src += b;
        }
        nbits &= 7;
        if (nbits) bits_put_msb(dst, 0, (unsigned)nbits, bits_get_msb(src, 0, (unsigned)nbits));
        return;
    }
    // different phase: 24 bit chunks always fit a 32 bit window at any offset
    while (nbits >= 24) {
        bits_put_msb(dst, dso, 24, bits_get_msb(src, so, 24));
        dst += 3;
        src += 3;
        nbits -= 24;
    }
    if (nbits) bits_put_msb(dst, dso, (unsigned)nbits, bits_get_msb(src, so, (unsigned)nbits));
}
    // A write-through handle to a single pixel addressed by linear index.
// Pixels are stored packed and byte-swapped, so there is no pixel_type
// object in the buffer to return a reference to; this fakes the lvalue.
template<typename Bitmap>
struct operator_pixel_proxy {
    using pixel_type = typename Bitmap::pixel_type;

    inline operator_pixel_proxy(Bitmap* owner, point16 location)
        : m_owner(owner), m_location(location) {}

    // read: decode the stored pixel
    inline operator pixel_type() const {
        pixel_type px;
        m_owner->point(m_location, &px);
        return px;
    }
    // write a pixel: encode into storage (clips out of range, like point())
    inline operator_pixel_proxy& operator=(pixel_type value) {
        m_owner->point(m_location, value);
        return *this;
    }
    // write from another cell: copy the *pixel*, not the handle, so that
    // bmp[i] = bmp[j] does what it reads like instead of silently no-op'ing.
    inline operator_pixel_proxy& operator=(const operator_pixel_proxy& rhs) {
        return *this = static_cast<pixel_type>(rhs);
    }
private:
    Bitmap* m_owner;
    point16 m_location;
};
// Write-through handle to one pixel at a raw storage address.
// Pixels are stored packed + byte-swapped, so there's no pixel_type in
// the buffer to reference; this mirrors point()/point_impl() decode/encode.
template <typename PixelType>
struct pixel_proxy {
    using pixel_type = PixelType;
    static constexpr size_t bit_depth = PixelType::bit_depth;

    uint8_t* m_ptr;  // first byte of the pixel
    unsigned m_bit;  // bit offset within *m_ptr (always 0 when byte-aligned)

    inline operator pixel_type() const { return decode(m_ptr, m_bit); }
    inline pixel_proxy& operator=(pixel_type v) {
        encode(m_ptr, m_bit, v);
        return *this;
    }
    // copy the *pixel*, not the handle, so bmp.pixels()[i] = bmp.pixels()[j] works
    inline pixel_proxy& operator=(const pixel_proxy& rhs) { return *this = static_cast<pixel_type>(rhs); }

    static pixel_type decode(const uint8_t* p, unsigned bit) {
        return pixel_store<pixel_type>::read(p, bit);
    }
    static void encode(uint8_t* p, unsigned bit, pixel_type value) {
        pixel_store<pixel_type>::write(p, bit, value);
    }
};
template<typename PixelType>
class pixel_iterator {
    uint8_t* m_base;
    size_t   m_index;
    static constexpr size_t bit_depth = PixelType::bit_depth;
    inline pixel_proxy<PixelType> ref_at(size_t i) const {
        const size_t bitpos = i * bit_depth;
        return pixel_proxy<PixelType>{ m_base + bitpos / 8, unsigned(bitpos % 8) };
    }
public:
    using value_type        = PixelType;
    using difference_type   = ptrdiff_t;
    using reference         = pixel_proxy<PixelType>;
    using pointer           = void;
    
    inline pixel_iterator(uint8_t* base, size_t index) : m_base(base), m_index(index) {}
    inline size_t index() const { return m_index; }

    inline reference operator*() const { return ref_at(m_index); }
    inline reference operator[](difference_type n) const { return ref_at(m_index + n); }

    inline pixel_iterator& operator++()    { ++m_index; return *this; }
    inline pixel_iterator  operator++(int) { auto t = *this; ++m_index; return t; }
    inline pixel_iterator& operator--()    { --m_index; return *this; }
    inline pixel_iterator  operator--(int) { auto t = *this; --m_index; return t; }
    inline pixel_iterator& operator+=(difference_type n) { m_index += n; return *this; }
    inline pixel_iterator& operator-=(difference_type n) { m_index -= n; return *this; }

    friend pixel_iterator operator+(pixel_iterator it, difference_type n) { return it += n; }
    friend pixel_iterator operator+(difference_type n, pixel_iterator it) { return it += n; }
    friend pixel_iterator operator-(pixel_iterator it, difference_type n) { return it -= n; }
    friend difference_type operator-(const pixel_iterator& a, const pixel_iterator& b) {
        return difference_type(a.m_index) - difference_type(b.m_index);
    }
    friend bool operator==(const pixel_iterator& a, const pixel_iterator& b) { return a.m_index == b.m_index; }
    friend bool operator!=(const pixel_iterator& a, const pixel_iterator& b) { return a.m_index != b.m_index; }
    friend bool operator< (const pixel_iterator& a, const pixel_iterator& b) { return a.m_index <  b.m_index; }
    friend bool operator> (const pixel_iterator& a, const pixel_iterator& b) { return a.m_index >  b.m_index; }
    friend bool operator<=(const pixel_iterator& a, const pixel_iterator& b) { return a.m_index <= b.m_index; }
    friend bool operator>=(const pixel_iterator& a, const pixel_iterator& b) { return a.m_index >= b.m_index; }
};

template<typename PixelType>
class const_pixel_iterator {
    const uint8_t* m_base;
    size_t         m_index;
    static constexpr size_t bit_depth = PixelType::bit_depth;
    inline PixelType val_at(size_t i) const {
        const size_t bitpos = i * bit_depth;
        return pixel_proxy<PixelType>::decode(m_base + bitpos / 8, unsigned(bitpos % 8));
    }
public:
    using value_type        = PixelType;
    using difference_type   = ptrdiff_t;
    using reference         = PixelType;   // by value: read-only
    using pointer           = void;

    inline const_pixel_iterator(const uint8_t* base, size_t index) : m_base(base), m_index(index) {}
    inline size_t index() const { return m_index; }

    inline reference operator*() const { return val_at(m_index); }
    inline reference operator[](difference_type n) const { return val_at(m_index + n); }

    inline const_pixel_iterator& operator++()    { ++m_index; return *this; }
    inline const_pixel_iterator  operator++(int) { auto t = *this; ++m_index; return t; }
    inline const_pixel_iterator& operator--()    { --m_index; return *this; }
    inline const_pixel_iterator  operator--(int) { auto t = *this; --m_index; return t; }
    inline const_pixel_iterator& operator+=(difference_type n) { m_index += n; return *this; }
    inline const_pixel_iterator& operator-=(difference_type n) { m_index -= n; return *this; }

    friend const_pixel_iterator operator+(const_pixel_iterator it, difference_type n) { return it += n; }
    friend const_pixel_iterator operator+(difference_type n, const_pixel_iterator it) { return it += n; }
    friend const_pixel_iterator operator-(const_pixel_iterator it, difference_type n) { return it -= n; }
    friend difference_type operator-(const const_pixel_iterator& a, const const_pixel_iterator& b) {
        return difference_type(a.m_index) - difference_type(b.m_index);
    }
    friend bool operator==(const const_pixel_iterator& a, const const_pixel_iterator& b) { return a.m_index == b.m_index; }
    friend bool operator!=(const const_pixel_iterator& a, const const_pixel_iterator& b) { return a.m_index != b.m_index; }
    friend bool operator< (const const_pixel_iterator& a, const const_pixel_iterator& b) { return a.m_index <  b.m_index; }
    friend bool operator> (const const_pixel_iterator& a, const const_pixel_iterator& b) { return a.m_index >  b.m_index; }
    friend bool operator<=(const const_pixel_iterator& a, const const_pixel_iterator& b) { return a.m_index <= b.m_index; }
    friend bool operator>=(const const_pixel_iterator& a, const const_pixel_iterator& b) { return a.m_index >= b.m_index; }
};
template<typename PixelType>
class pixel_range {
    uint8_t* m_base;
    size_t   m_size;
public:
    using iterator = pixel_iterator<PixelType>;
    inline pixel_range(uint8_t* base, size_t size) : m_base(base), m_size(size) {}
    inline iterator begin() const { return iterator(m_base, 0); }
    inline iterator end()   const { return iterator(m_base, m_size); }
    inline size_t   size()  const { return m_size; }
    inline pixel_proxy<PixelType> operator[](size_t i) const { return *iterator(m_base, i); }
};

template<typename PixelType>
class const_pixel_range {
    const uint8_t* m_base;
    size_t         m_size;
public:
    using iterator = const_pixel_iterator<PixelType>;
    inline const_pixel_range(const uint8_t* base, size_t size) : m_base(base), m_size(size) {}
    inline iterator begin() const { return iterator(m_base, 0); }
    inline iterator end()   const { return iterator(m_base, m_size); }
    inline size_t   size()  const { return m_size; }
    inline PixelType operator[](size_t i) const { return *iterator(m_base, i); }
};
}  // namespace helpers

class bitmap_base {
   protected:
    size16 m_dimensions;
    uint8_t* m_begin;

   public:
    inline bitmap_base(size16 dimensions, void* data) : m_dimensions(dimensions), m_begin((uint8_t*)data) {
    }
    inline bitmap_base() : m_dimensions(size16::zero()), m_begin(nullptr) {
    }
    inline size16 dimensions() const { return m_dimensions; }
    inline rect16 bounds() const { return m_dimensions.bounds(); }
    inline uint8_t* begin() const { return m_begin; }
    inline const uint8_t* cbegin() const { return m_begin; }
};
class const_bitmap_base {
   protected:
    size16 m_dimensions;
    const uint8_t* m_cbegin;

   public:
    inline const_bitmap_base(size16 dimensions, const void* data) : m_dimensions(dimensions), m_cbegin((const uint8_t*)data) {
    }
    inline size16 dimensions() const { return m_dimensions; }
    inline rect16 bounds() const { return m_dimensions.bounds(); }
    inline const uint8_t* cbegin() const { return m_cbegin; }
};
struct const_blt_span {
    virtual size16 span_dimensions() const = 0;
    virtual size_t pixel_width() const = 0;
    virtual const gfx_cspan cspan(point16 location) const = 0;
};
struct blt_span : public const_blt_span {
    virtual gfx_span span(point16 location) const = 0;
};
namespace helpers {
template <typename Source, typename Destination, bool AllowBlt = true>
struct bmp_copy_to_helper {
    static inline gfx_result copy_to(const Source& src, const rect16& srcr, Destination& dst, const rect16& dstr) {
        size_t dy = 0, dye = dstr.height();
        size_t dx, dxe = dstr.width();
        gfx_result r;
        // if(gfx_result::success!=r) {
        //     return r;
        // }
        int sox = srcr.left(), soy = srcr.top();
        int dox = dstr.left(), doy = dstr.top();
        while (dy < dye) {
            dx = 0;

            while (dx < dxe) {
                typename Source::pixel_type spx;
                r = src.point(point16(uint16_t(sox + dx), uint16_t(soy + dy)), &spx);
                if (gfx_result::success != r)
                    return r;
                typename Destination::pixel_type dpx;
                if (Source::pixel_type::template has_channel_names<channel_name::A>::value) {
                    r = blend_helper<Source, Destination>::do_blend(src, spx, dst, point16(uint16_t(dox + dx), uint16_t(doy + dy)), &dpx);
                    if (gfx_result::success != r) {
                        return r;
                    }
                } else {
                    r = convert_palette(dst, src, spx, &dpx, nullptr);
                    if (gfx_result::success != r) {
                        return r;
                    }
                }
                r = dst.point(point16(uint16_t(dox + dx), uint16_t(doy + dy)), dpx);
                if (gfx_result::success != r)
                    return r;
                ++dx;
            }
            ++dy;
        }
        return gfx_result::success;
    }
};
// blts a portion of this bitmap to the destination at the specified location.
// out of bounds regions are cropped
template <typename Source>
struct bmp_copy_to_helper<Source, Source, true> {
    static gfx_result copy_to(const Source& src, const rect16& srcr, Source& dst, const rect16& dstr) {
        size_t dy = 0, dye = dstr.height();
        if (Source::pixel_type::byte_aligned) {
            const size_t line_len = dstr.width() * Source::pixel_type::packed_size;
            while (dy < dye) {
                uint8_t* psrc = src.cbegin() + (((srcr.top() + dy) * src.dimensions().width + srcr.left()) * Source::pixel_type::packed_size);
                uint8_t* pdst = dst.begin() + (((dstr.top() + dy) * dst.dimensions().width + dstr.left()) * Source::pixel_type::packed_size);
                memcpy(pdst, psrc, line_len);
                ++dy;
            }
        } else {
            // unaligned version: one bit-exact row copy per line. (The old
            // version staged rows through a 64 byte stack buffer that rows
            // between 512 and 1024 bits long overflowed.)
            const size_t line_len_bits = dstr.width() * Source::pixel_type::bit_depth;
            while (dy < dye) {
                const size_t src_offs = ((srcr.top() + dy) * src.dimensions().width + srcr.left()) * Source::pixel_type::bit_depth;
                const size_t dst_offs = ((dstr.top() + dy) * dst.dimensions().width + dstr.left()) * Source::pixel_type::bit_depth;
                copy_bits(dst.begin() + (dst_offs >> 3), (unsigned)(dst_offs & 7), src.cbegin() + (src_offs >> 3), (unsigned)(src_offs & 7), line_len_bits);
                ++dy;
            }
        }
        // TODO:
        // clear any bits we couldn't copy
        // on account of being out of bounds?
        return gfx_result::success;
    }
};

// represents an in-memory bitmap
template <typename PixelType, typename PaletteType>
class bitmap_impl_base : public bitmap_base {
   protected:
    const PaletteType* m_palette;

   public:
    // the type of the bitmap, itself
    using type = bitmap_impl_base;
    // the type of the pixel used for the bitmap
    using pixel_type = PixelType;
    using palette_type = PaletteType;
    using caps = gfx::gfx_caps<true, PixelType::byte_alignment != 0, false, true>;

   private:
    gfx_result point_impl(point16 location, pixel_type rhs) {
        if (nullptr == begin()) {
            return gfx_result::out_of_memory;
        }
        constexpr static const size_t bit_depth = pixel_type::bit_depth;
        size_t offs = (location.y * dimensions().width + location.x);
        switch (bit_depth) {
            case 8: {
                uint8_t* p = ((uint8_t*)begin()) + offs;
                *p = (uint8_t)rhs.native_value;
                break;
            }
            case 16: {
                uint16_t* p = ((uint16_t*)begin()) + offs;
#ifndef HTCW_GFX_NO_SWAP
                *p = (uint16_t)rhs.swapped();
#else
                *p = rhs.native_value;
#endif
                break;
            }
            case 32: {
                uint32_t* p = ((uint32_t*)begin()) + offs;
#ifndef HTCW_GFX_NO_SWAP
                *p = rhs.swapped();
#else
                *p = rhs.native_value;
#endif
                break;
            }
            default: {
                helpers::pixel_store<pixel_type>::write(begin(), offs * bit_depth, rhs);
                break;
            }
        }

        return gfx_result::success;
    }

   public:
    // constructs a new bitmap with the specified size and buffer
    bitmap_impl_base(size16 dimensions, void* buffer, const palette_type* palette = nullptr) : bitmap_base(dimensions, (uint8_t*)buffer), m_palette(palette) {}
    bitmap_impl_base() : bitmap_base(), m_palette(nullptr) {
    }
    bitmap_impl_base(const type& rhs) = default;
    type& operator=(const type& rhs) = default;
    bitmap_impl_base(type&& rhs) = default;
    type& operator=(type&& rhs) {
        m_dimensions = rhs.m_dimensions;
        m_palette = rhs.m_palette;
        m_begin = rhs.m_begin;
        return *this;
    }
    inline bool initialized() const {
        return nullptr != m_begin;
    }
    gfx_result point(point16 location, pixel_type* out_pixel) const {
        if (nullptr == begin()) {
            return gfx_result::out_of_memory;
        }
        if (nullptr == out_pixel)
            return gfx_result::invalid_argument;
        if (location.x >= dimensions().width || location.y >= dimensions().height) {
            *out_pixel = pixel_type();
            return gfx_result::success;
        }
        constexpr static const size_t bit_depth = pixel_type::bit_depth;
        size_t offs = (location.y * dimensions().width + location.x);

        switch (bit_depth) {
            case 8: {
                const typename pixel_type::int_type* p = ((typename pixel_type::int_type*)begin()) + offs;
                out_pixel->native_value = *p;
                break;
            }
            case 16: {
                const typename pixel_type::int_type* p = ((typename pixel_type::int_type*)begin()) + offs;
#ifndef HTCW_GFX_NO_SWAP
                out_pixel->swapped(*p);
#else
                out_pixel->native_value = *p;
#endif

                break;
            }
            case 32: {
                const typename pixel_type::int_type* p = ((typename pixel_type::int_type*)begin()) + offs;
#ifndef HTCW_GFX_NO_SWAP
                out_pixel->swapped(*p);
#else
                out_pixel->native_value = *p;
#endif
                break;
            }
            default: {
                *out_pixel = helpers::pixel_store<pixel_type>::read(begin(), offs * bit_depth);
                break;
            }
        }

        return gfx_result::success;
    }
    gfx_result point(point16 location, pixel_type rhs) {
        if (nullptr == begin()) {
            return gfx_result::out_of_memory;
        }
        // clip
        if (location.x >= dimensions().width || location.y >= dimensions().height)
            return gfx_result::success;
        /*if(pixel_type::template has_channel_names<channel_name::A>::value) {
            pixel_type bgpx;
            gfx_result r=point(location,&bgpx);
            if(gfx_result::success!=r) {
                return r;
            }
            r=convert_palette(*this,*this,rhs,&rhs,&bgpx);
            if(gfx_result::success!=r) {
                return r;
            }
        }*/
        return point_impl(location, rhs);
    }
    pixel_type point(point16 location) const {
        pixel_type result;
        point(location, &result);
        return result;
    }
    // write-through handle to the pixel at a linear index [0, size_pixels())
    inline helpers::operator_pixel_proxy<type> operator[](size_t index) {
        const size_t w = this->dimensions().width;
        const point16 loc = w ? point16(uint16_t(index % w), uint16_t(index / w))
                            : point16(uint16_t(0), uint16_t(0));
        return helpers::operator_pixel_proxy<type>(this, loc);
    }
    // const access is read-only: hand back the decoded pixel by value
    inline pixel_type operator[](size_t index) const {
        const size_t w = this->dimensions().width;
        pixel_type px;
        if (w) this->point(point16(uint16_t(index % w), uint16_t(index / w)), &px);
        return px;
    }
    inline helpers::pixel_range<pixel_type> pixels() {
        return helpers::pixel_range<pixel_type>(this->begin(), this->size_pixels());
    }
    inline helpers::const_pixel_range<pixel_type> pixels() const {
        return helpers::const_pixel_range<pixel_type>(this->cbegin(), this->size_pixels());
    }
    inline helpers::const_pixel_range<pixel_type> cpixels() const {
        return helpers::const_pixel_range<pixel_type>(this->cbegin(), this->size_pixels());
    }
    // indicates the size of the bitmap, in pixels
    inline size_t size_pixels() const {
        return m_dimensions.height * m_dimensions.width;
    }
    // indicates the size of the bitmap in bytes
    inline size_t size_bytes() const {
        return (size_pixels() * PixelType::bit_depth + 7) / 8;
    }

    // indicates just past the end of the bitmap buffer
    inline uint8_t* end() const {
        return begin() + size_bytes();
    }
    // indicates just past the end of the bitmap buffer
    inline const uint8_t* cend() const {
        return cbegin() + size_bytes();
    }
    // clears a region of the bitmap
    gfx_result clear(const rect16& dst) {
        if (nullptr == begin()) {
            return gfx_result::out_of_memory;
        }
        if (!dst.intersects(bounds())) return gfx_result::success;
        rect16 dstr = dst.crop(bounds());
        size_t dy = 0, dye = dstr.height();
        if (pixel_type::byte_aligned) {
            const size_t line_len = dstr.width() * pixel_type::packed_size;
            while (dy < dye) {
                uint8_t* pdst = begin() + (((dstr.top() + dy) * dimensions().width + dstr.left()) * pixel_type::packed_size);
                memset(pdst, 0, line_len);
                ++dy;
            }
        } else {
            // unaligned version
            const size_t line_len_bits = dstr.width() * pixel_type::bit_depth;
            while (dy < dye) {
                const size_t offs = (((dstr.top() + dy) * dimensions().width + dstr.left()) * pixel_type::bit_depth);
                const size_t offs_bytes = offs / 8;
                const size_t offs_bits = offs % 8;
                uint8_t* pdst = begin() + offs_bytes;
                bits::set_bits(pdst, offs_bits, line_len_bits, false);
                ++dy;
            }
        }
        return gfx_result::success;
    }
    gfx_result clear() {
        return clear(bounds());
    }
    // fills a region of the bitmap with the specified pixel
    gfx_result fill(const rect16& dst, pixel_type pixel) {
        if (!dst.intersects(bounds())) return gfx_result::success;
        if (nullptr == begin()) {
            return gfx_result::out_of_memory;
        }
#ifndef HTCW_GFX_NO_SWAP
        typename pixel_type::int_type be_val = pixel.swapped();
#else
        typename pixel_type::int_type be_val = pixel.native_value;
#endif
        rect16 dstr = dst.crop(bounds());
        size_t dy = 0, dye = dstr.height();
        GFX_IF_CONSTEXPR(pixel_type::byte_alignment != 0) {
            GFX_IF_CONSTEXPR(pixel_type::byte_alignment == 2) {
                const size_t line_len = dstr.width();
                while (dy < dye) {
                    uint16_t* pdst = (uint16_t*)(begin() + (((dstr.top() + dy) * dimensions().width + dstr.left()) * pixel_type::byte_alignment));
                    // two pixels per 32-bit store (the same value goes in both
                    // halves, so byte order doesn't matter)
                    size_t n = line_len;
                    if (n && (((uintptr_t)pdst) & 2)) {
                        *(pdst++) = (uint16_t)be_val;
                        --n;
                    }
                    const uint32_t v2 = (uint32_t)(uint16_t)be_val | ((uint32_t)(uint16_t)be_val << 16);
                    uint32_t* p32 = (uint32_t*)pdst;
                    for (; n >= 2; n -= 2) {
                        *(p32++) = v2;
                    }
                    if (n) {
                        *(uint16_t*)p32 = (uint16_t)be_val;
                    }
                    ++dy;
                }
            } else GFX_IF_CONSTEXPR(pixel_type::byte_alignment == 4) {
                const size_t line_len = dstr.width();
                while (dy < dye) {
                    uint32_t* pdst = (uint32_t*)(begin() + (((dstr.top() + dy) * dimensions().width + dstr.left()) * pixel_type::byte_alignment));
                    for (size_t x = 0; x < line_len; x += 1) {
                        *(pdst++) = be_val;
                    }
                    ++dy;
                }
            } else GFX_IF_CONSTEXPR(pixel_type::byte_alignment == 1) {
                const size_t line_len = dstr.width();
                while (dy < dye) {
                    uint8_t* pdst = (begin() + (((dstr.top() + dy) * dimensions().width + dstr.left()) * pixel_type::byte_alignment));
                    memset(pdst, be_val, line_len);
                    ++dy;
                }
            } else {
                const size_t line_len = dstr.width() * pixel_type::byte_alignment;
                while (dy < dye) {
                    uint8_t* pdst = begin() + (((dstr.top() + dy) * dimensions().width + dstr.left()) * pixel_type::byte_alignment);
                    for (size_t x = 0; x < line_len; x += pixel_type::byte_alignment) {
                        memcpy(pdst, &be_val, pixel_type::byte_alignment);
                        pdst += pixel_type::byte_alignment;
                    }
                    ++dy;
                }
            }

        } else GFX_IF_CONSTEXPR(pixel_type::bit_depth != 1) {
            // unaligned version. Eight pixels always span exactly bit_depth
            // whole bytes, so build that pattern once, write pixels one by one
            // up to the first byte boundary, then copy the pattern.
            using store = helpers::pixel_store<pixel_type>;
            constexpr static const size_t bd = pixel_type::bit_depth;
            const size_t w = dstr.width();
            // the pattern only pays off on rows long enough to use it; tiny
            // fills (the canvas callback path fills single pixels) skip it
            uint8_t pat[bd];
            const bool use_pat = w >= 16;
            if (use_pat) {
                for (size_t i = 0; i < 8; ++i) store::write(pat, i * bd, pixel);
            }
            while (dy < dye) {
                size_t pos = ((dstr.top() + dy) * dimensions().width + dstr.left()) * bd;
                size_t n = w;
                while (n && (pos & 7)) {
                    store::write(begin(), pos, pixel);
                    pos += bd;
                    --n;
                }
                uint8_t* pd = begin() + (pos >> 3);
                while (use_pat && n >= 8) {
                    memcpy(pd, pat, bd);
                    pd += bd;
                    pos += 8 * bd;
                    n -= 8;
                }
                while (n) {
                    store::write(begin(), pos, pixel);
                    pos += bd;
                    --n;
                }
                ++dy;
            }
        } else {  // monochrome specialization
            const size_t line_len_bits = dstr.width() * pixel_type::bit_depth;
            bool set = 0 != pixel.native_value;
            while (dy < dye) {
                const size_t offs = (dstr.top() + dy) * dimensions().width + dstr.left() * pixel_type::bit_depth;
                uint8_t* pdst = begin() + (offs / 8);
                bits::set_bits(pdst, offs % 8, line_len_bits, set);
                ++dy;
            }
        }
        return gfx_result::success;
    }
    template <typename Destination>
    inline gfx_result copy_to(const rect16& src_rect, Destination& dst, point16 location) const {
        if (nullptr == begin())
            return gfx_result::out_of_memory;
        if (!src_rect.intersects(bounds())) return gfx_result::success;
        rect16 srcr = src_rect.crop(bounds());
        rect16 dstr = rect16(location, srcr.dimensions()).crop(dst.bounds());
        srcr = rect16(srcr.location(), dstr.dimensions());
        return helpers::bmp_copy_to_helper<type, Destination, !(pixel_type::template has_channel_names<channel_name::A>::value)>::copy_to(*this, srcr, dst, dstr);
    }
    const palette_type* palette() const {
        return m_palette;
    }
    // computes the minimum required size for a bitmap buffer, in bytes
    constexpr inline static size_t sizeof_buffer(size16 size) {
        return (size.width * size.height * pixel_type::bit_depth + 7) / 8;
    }
    // computes the minimum required size for a bitmap buffer, in bytes
    constexpr inline static size_t sizeof_buffer(uint16_t width, uint16_t height) {
        return sizeof_buffer(size16(width, height));
    }

    // this check is already guaranteed by asserts in the pixel itself
    // this is more so it won't compile unless PixelType is actually a pixel
    static_assert(PixelType::channels > 0, "The type is not a pixel or the pixel is invalid");

    static gfx_result point(size16 dimensions, const void* buffer, point16 location, pixel_type* out_pixel) {
        if (nullptr == buffer) {
            return gfx_result::out_of_memory;
        }
        if (nullptr == out_pixel)
            return gfx_result::invalid_argument;
        if (location.x >= dimensions.width || location.y >= dimensions.height) {
            *out_pixel = pixel_type();
            return gfx_result::success;
        }
        const size_t offs = ((size_t)location.y * dimensions.width + location.x) * pixel_type::bit_depth;
        *out_pixel = helpers::pixel_store<pixel_type>::read((const uint8_t*)buffer, offs);
        return gfx_result::success;
    }
};
// represents an immutable in-memory bitmap
template <typename PixelType, typename PaletteType>
class const_bitmap_impl_base : public const_bitmap_base {
   protected:
    const PaletteType* m_palette;

   public:
    // the type of the bitmap, itself
    using type = const_bitmap_impl_base;
    // the type of the pixel used for the bitmap
    using pixel_type = PixelType;
    using palette_type = PaletteType;
    using caps = gfx::gfx_caps<true, PixelType::byte_alignment != 0, false, true>;

   public:
    // constructs a new bitmap with the specified size and buffer
    const_bitmap_impl_base(size16 dimensions, const void* buffer, const palette_type* palette = nullptr) : const_bitmap_base(dimensions, (const uint8_t*)buffer), m_palette(palette) {}
    // constructs a new bitmap with the specified width, height and buffer

    const_bitmap_impl_base(const type& rhs) = default;
    type& operator=(const type& rhs) = default;
    inline bool initialized() const {
        return nullptr != m_cbegin;
    }
    gfx_result point(point16 location, pixel_type* out_pixel) const {
        if (nullptr == cbegin()) {
            return gfx_result::invalid_state;
        }
        if (nullptr == out_pixel) {
            return gfx_result::invalid_argument;
        }
        return bitmap_impl_base<pixel_type, palette_type>::point(dimensions(), m_cbegin, location, out_pixel);
    }
    inline helpers::const_pixel_range<pixel_type> pixels() const {
        return helpers::const_pixel_range<pixel_type>(this->cbegin(), this->size_pixels());
    }
    inline helpers::const_pixel_range<pixel_type> cpixels() const {
        return helpers::const_pixel_range<pixel_type>(this->cbegin(), this->size_pixels());
    }
    // indicates the size of the bitmap, in pixels
    inline size_t size_pixels() const {
        return m_dimensions.height * m_dimensions.width;
    }
    // indicates the size of the bitmap in bytes
    inline size_t size_bytes() const {
        return (size_pixels() * pixel_type::bit_depth + 7) / 8;
    }
    // indicates just past the end of the bitmap buffer
    inline const uint8_t* cend() const {
        return cbegin() + size_bytes();
    }
    template <typename Destination>
    inline gfx_result copy_to(const rect16& src_rect, Destination& dst, point16 location) const {
        if (nullptr == cbegin())
            return gfx_result::invalid_state;
        if (!src_rect.intersects(bounds())) return gfx_result::success;
        rect16 srcr = src_rect.crop(bounds());
        rect16 dstr = rect16(location, srcr.dimensions()).crop(dst.bounds());
        srcr = rect16(srcr.location(), dstr.dimensions());
        return helpers::bmp_copy_to_helper<type, Destination, !(pixel_type::template has_channel_names<channel_name::A>::value)>::copy_to(*this, srcr, dst, dstr);
    }
    const palette_type* palette() const {
        return m_palette;
    }
    // computes the minimum required size for a bitmap buffer, in bytes
    constexpr inline static size_t sizeof_buffer(size16 size) {
        return (size.width * size.height * pixel_type::bit_depth + 7) / 8;
    }
    // computes the minimum required size for a bitmap buffer, in bytes
    constexpr inline static size_t sizeof_buffer(uint16_t width, uint16_t height) {
        return sizeof_buffer(size16(width, height));
    }

    // this check is already guaranteed by asserts in the pixel itself
    // this is more so it won't compile unless PixelType is actually a pixel
    static_assert(PixelType::channels > 0, "The type is not a pixel or the pixel is invalid");
};
}  // namespace helpers
template <typename PixelType, typename PaletteType, bool BltSpans>
class bitmap_impl : public helpers::bitmap_impl_base<PixelType, PaletteType> {
    using base_type = helpers::bitmap_impl_base<PixelType, PaletteType>;

   public:
    // the type of the pixel used for the bitmap
    using pixel_type = PixelType;
    using palette_type = PaletteType;
    using caps = gfx::gfx_caps<true, PixelType::byte_alignment != 0, false, true>;

    // constructs a new bitmap with the specified size and buffer
    bitmap_impl(size16 dimensions, void* buffer, const palette_type* palette = nullptr) : base_type(dimensions, buffer, palette) {}
    bitmap_impl() : base_type() {
    }
    bitmap_impl(const bitmap_impl& rhs) : base_type(rhs) {}
    bitmap_impl& operator=(const bitmap_impl& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_palette = rhs.m_palette;
        this->m_begin = rhs.m_begin;
        return *this;
    }
    bitmap_impl(bitmap_impl&& rhs) : base_type(rhs) {}
    bitmap_impl& operator=(bitmap_impl&& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_palette = rhs.m_palette;
        this->m_begin = rhs.m_begin;
        return *this;
    }
};

template <typename PixelType, typename PaletteType>
class bitmap_impl<PixelType, PaletteType, true> : public helpers::bitmap_impl_base<PixelType, PaletteType>, public blt_span {
    using base_type = helpers::bitmap_impl_base<PixelType, PaletteType>;

   public:
    // the type of the pixel used for the bitmap
    using pixel_type = PixelType;
    using palette_type = PaletteType;
    using caps = gfx::gfx_caps<true, PixelType::byte_alignment != 0, false, true>;

    // constructs a new bitmap with the specified size and buffer
    bitmap_impl(size16 dimensions, void* buffer, const palette_type* palette = nullptr) : base_type(dimensions, buffer, palette) {}
    bitmap_impl() : base_type() {
    }
    bitmap_impl(const bitmap_impl& rhs) : base_type(rhs) {}
    bitmap_impl& operator=(const bitmap_impl& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_palette = rhs.m_palette;
        this->m_begin = rhs.m_begin;
        return *this;
    }
    bitmap_impl(bitmap_impl&& rhs) : base_type(rhs) {}
    bitmap_impl& operator=(bitmap_impl&& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_palette = rhs.m_palette;
        this->m_begin = rhs.m_begin;
        return *this;
    }
    virtual size16 span_dimensions() const override {
        return this->m_dimensions;
    }
    virtual size_t pixel_width() const override {
        return pixel_type::byte_alignment;
    }
    virtual gfx_span span(point16 location) const override {
        constexpr static const size_t px_width = PixelType::byte_alignment;
        const size_t stride = this->m_dimensions.width * px_width;
        gfx_span span;
        span.data = this->m_begin + (location.y * stride) + (location.x * px_width);
        // printf("width: %d, loc_x:%d\n",this->m_dimensions.width,location.x);
        span.length = (this->m_dimensions.width - location.x) * px_width;
        return span;
    }
    virtual const gfx_cspan cspan(point16 location) const override {
        constexpr static const size_t px_width = PixelType::byte_alignment;
        const size_t stride = this->m_dimensions.width * px_width;
        gfx_cspan span;
        span.cdata = this->m_begin + (location.y * stride) + (location.x * px_width);
        span.length = (this->m_dimensions.width - location.x) * px_width;
        return span;
    }
};

template <typename PixelType, typename PaletteType, bool ByteAligned>
class const_bitmap_impl : public helpers::const_bitmap_impl_base<PixelType, PaletteType>, public const_blt_span {
    using base_type = helpers::const_bitmap_impl_base<PixelType, PaletteType>;

   public:
    // the type of the pixel used for the bitmap
    using pixel_type = PixelType;
    using palette_type = PaletteType;
    using caps = gfx::gfx_caps<true, PixelType::byte_alignment != 0, false, true>;

    // constructs a new const_bitmap with the specified size and buffer
    const_bitmap_impl(size16 dimensions, const void* buffer, const palette_type* palette = nullptr) : base_type(dimensions, buffer, palette) {}

    const_bitmap_impl(const const_bitmap_impl& rhs) : base_type(rhs) {}
    const_bitmap_impl& operator=(const const_bitmap_impl& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_palette = rhs.m_palette;
        this->m_begin = rhs.m_begin;
        return *this;
    }
    const_bitmap_impl(const_bitmap_impl&& rhs) : base_type(rhs) {}
    const_bitmap_impl& operator=(const_bitmap_impl&& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_palette = rhs.m_palette;
        this->m_begin = rhs.m_begin;
        return *this;
    }
    virtual size16 span_dimensions() const override {
        return this->m_dimensions;
    }
    virtual size_t pixel_width() const override {
        return pixel_type::byte_alignment;
    }
    virtual const gfx_cspan cspan(point16 location) const override {
        constexpr static const size_t px_width = PixelType::byte_alignment;
        const size_t stride = this->m_dimensions.width * px_width;
        gfx_cspan span;
        span.cdata = this->m_cbegin + (location.y * stride) + (location.x * px_width);
        span.length = (this->m_dimensions.width - location.x) * px_width;
        return span;
    }
};

template <typename PixelType, typename PaletteType = palette<PixelType, PixelType>>
class const_bitmap final : public const_bitmap_impl<PixelType, PaletteType, PixelType::byte_alignment != 0> {
    using base_type = const_bitmap_impl<PixelType, PaletteType, PixelType::byte_alignment != 0>;

   public:
    // the type of the pixel used for the bitmap
    using pixel_type = PixelType;
    using palette_type = PaletteType;
    using caps = gfx::gfx_caps<true, PixelType::byte_alignment != 0, false, true>;
    // constructs a new bitmap with the specified size and buffer
    const_bitmap(size16 dimensions, const void* buffer, const palette_type* palette = nullptr) : base_type(dimensions, buffer, palette) {}
    const_bitmap(const const_bitmap& rhs) : base_type(rhs) {}
    const_bitmap& operator=(const const_bitmap& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_cbegin = rhs.m_cbegin;
        this->m_palette = rhs.m_palette;
        return *this;
    }
};

template <typename PixelType, typename PaletteType = palette<PixelType, PixelType>>
class bitmap final : public bitmap_impl<PixelType, PaletteType, PixelType::byte_alignment != 0> {
    using base_type = bitmap_impl<PixelType, PaletteType, PixelType::byte_alignment != 0>;

   public:
    using const_type = const_bitmap<PixelType, PaletteType>;
    // the type of the pixel used for the bitmap
    using pixel_type = PixelType;
    using palette_type = PaletteType;
    using caps = gfx::gfx_caps<true, PixelType::byte_alignment != 0, false, true>;

    // constructs a new bitmap with the specified size and buffer
    bitmap(size16 dimensions, void* buffer, const palette_type* palette = nullptr) : base_type(dimensions, buffer, palette) {}
    bitmap() : base_type() {
    }
    bitmap(const bitmap& rhs) : base_type(rhs) {}
    bitmap& operator=(const bitmap& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_palette = rhs.m_palette;
        this->m_begin = rhs.m_begin;
        return *this;
    }
    bitmap(bitmap&& rhs) : base_type(rhs) {}
    bitmap& operator=(bitmap&& rhs) {
        this->m_dimensions = rhs.m_dimensions;
        this->m_palette = rhs.m_palette;
        this->m_begin = rhs.m_begin;
        return *this;
    }
    inline operator const_type() const {
        return const_type(this->m_dimensions, this->m_begin, this->m_palette);
    }
};

namespace helpers {
template <typename Source, bool HasPalette>
struct bitmap_from_helper {
    using type = bitmap<typename Source::pixel_type>;
    static type create_from(const Source& source, size16 size, void* buffer) {
        (void)source;
        return type(size, buffer);
    }
};
template <typename Source>
struct bitmap_from_helper<Source, true> {
    using type = bitmap<typename Source::pixel_type, typename Source::palette_type>;
    static type create_from(const Source& source, size16 size, void* buffer) {
        return type(size, buffer, source.palette());
    }
};
}  // namespace helpers
template <typename PixelType, typename PaletteType = palette<PixelType, PixelType>>
inline static bitmap<PixelType, PaletteType> create_bitmap(size16 size, void*(allocator)(size_t) = ::malloc, const PaletteType* palette = nullptr) {
    using bmp_type = bitmap<PixelType, PaletteType>;
    size_t sz = bmp_type::sizeof_buffer(size);
    return bmp_type(size, allocator(sz), palette);
}

// retrieves a type of bitmap based on the draw target
template <typename Source>
using bitmap_type_from = typename helpers::bitmap_from_helper<Source, Source::pixel_type::template has_channel_names<channel_name::index>::value>::type;
// creates a bitmap based on the draw target
template <typename Source>
inline static bitmap_type_from<Source> create_bitmap_from(const Source& source, size16 size, void* buf) {
    return helpers::bitmap_from_helper<Source, Source::pixel_type::template has_channel_names<channel_name::index>::value>::create_from(source, size, buf);
}
template <typename Source>
inline static bitmap_type_from<Source> create_bitmap_from(const Source& source, size16 size, void*(allocator)(size_t) = ::malloc) {
    size_t sz = helpers::bitmap_from_helper<Source, Source::pixel_type::template has_channel_names<channel_name::index>::value>::type::sizeof_buffer(size);
    return helpers::bitmap_from_helper<Source, Source::pixel_type::template has_channel_names<channel_name::index>::value>::create_from(source, size, allocator(sz));
}
typedef void (*on_direct_read_callback_type)(uint32_t* buffer, const uint8_t* data, int length);
typedef void (*on_direct_write_callback_type)(uint8_t* data, const uint32_t* buffer, int length);

namespace helpers {

// DIRECT MODE PIXEL FORMAT CONVERSION SPECIALIZATIONS

extern uint32_t xrgba32_to_argb32p(uint32_t pixel);
extern uint32_t xrgba32_to_argb32(uint32_t pixel);
extern uint32_t xargb32p_to_rgba32(uint32_t pixel);

extern uint32_t xrgb16_to_argb32p(uint16_t pixel);

extern uint16_t xargb32p_to_rgb16(uint32_t pxl);

// DIRECT MODE CALLBACK SPECIALIZATIONS
extern void xread_callback_rgba32p(uint32_t* buffer, const uint8_t* data,
                                   int length);
extern void xread_callback_rgba32(uint32_t* buffer, const uint8_t* data,
                                  int length);
extern void xread_callback_rgb16(uint32_t* buffer, const uint8_t* data,
                                 int length);
extern void xread_callback_gsc8(uint32_t* buffer, const uint8_t* data,
                                int length);

// loads a byte aligned 2/4/8 byte pixel's native value from storage
template <typename IntType>
GFX_FORCE_INLINE IntType xload_stored(const IntType* p) {
#ifndef HTCW_GFX_NO_SWAP
    return bits::swap(*p);
#else
    return *p;
#endif
}
template <typename Source>
static void xread_callback_any(uint32_t* buffer, const uint8_t* data,
                               int length) {
    using vector_pixel = pixel<
        channel_traits<channel_name::A, 8, 0, 255, 255>,
        channel_traits<channel_name::R, 8>,
        channel_traits<channel_name::G, 8>,
        channel_traits<channel_name::B, 8>>;
    using spx_t = typename Source::pixel_type;
    static constexpr const size_t ba = spx_t::byte_alignment;
    static_assert(ba != 0, "invalid call");
    // 2/4/8 byte pixels in a span are naturally aligned, as before
    GFX_IF_CONSTEXPR(ba == 2 || ba == 4 || ba == 8) {
        using it = typename spx_t::int_type;
        const it* target = (const it*)data;
        for (int i = 0; i < length; ++i) {
            spx_t lhs(xload_stored(target + i), true);
            vector_pixel rhs;
            convert(lhs, &rhs);
            buffer[i] = rhs.native_value;
        }
        return;
    }
    for (int i = 0; i < length; ++i) {
        const spx_t lhs = pixel_store<spx_t>::read_aligned(data + (size_t)i * ba);
        vector_pixel rhs;
        convert(lhs, &rhs);
        buffer[i] = rhs.native_value;
    }
}
extern void xwrite_callback_rgba32(uint8_t* data, const uint32_t* buffer,
                                   int length);
extern void xwrite_callback_rgb16(uint8_t* data, const uint32_t* buffer,
                                  int length);
extern void xwrite_callback_gsc8(uint8_t* data, const uint32_t* buffer,
                                 int length);
template <typename IntType>
GFX_FORCE_INLINE void xstore_stored(IntType* p, IntType v) {
#ifndef HTCW_GFX_NO_SWAP
    *p = bits::swap(v);
#else
    *p = v;
#endif
}
template <typename Destination>
static void xwrite_callback_any(uint8_t* data, const uint32_t* buffer,
                                int length) {
    using vector_pixel = pixel<
        channel_traits<channel_name::A, 8, 0, 255, 255>,
        channel_traits<channel_name::R, 8>,
        channel_traits<channel_name::G, 8>,
        channel_traits<channel_name::B, 8>>;
    using dpx_t = typename Destination::pixel_type;
    static constexpr const size_t ba = dpx_t::byte_alignment;
    static_assert(ba != 0, "invalid call");
    GFX_IF_CONSTEXPR(ba == 2 || ba == 4 || ba == 8) {
        using it = typename dpx_t::int_type;
        it* target = (it*)data;
        for (int i = 0; i < length; ++i) {
            vector_pixel lhs(buffer[i], true);
            dpx_t rhs;
            convert(lhs, &rhs);
            xstore_stored(target + i, rhs.native_value);
        }
        return;
    }
    for (int i = 0; i < length; ++i) {
        vector_pixel lhs(buffer[i], true);
        dpx_t rhs;
        convert(lhs, &rhs);
        pixel_store<dpx_t>::write_aligned(data + (size_t)i * ba, rhs);
    }
}
}  // namespace helpers
namespace helpers {
template <typename Source, bool HasSpans>
struct get_span {
    constexpr inline static gfx_span span(Source& source, point16 location) {
        (void)source;
        (void)location;
        gfx_span s;
        s.data = nullptr;
        s.length = 0;
        return s;
    }
    constexpr inline static gfx_cspan cspan(const Source& source, point16 location) {
        (void)source;
        (void)location;
        gfx_cspan s = {nullptr, 0};
        return s;
    }
};
template <typename Source>
struct get_span<Source, true> {
    constexpr inline static gfx_span span(Source& source, point16 location) {
        return source.span(location);
    }
    constexpr inline static gfx_cspan cspan(const Source& source, point16 location) {
        return source.cspan(location);
    }
};

}  // namespace helpers
}  // namespace gfx
#endif