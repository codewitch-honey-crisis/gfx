#ifndef GFX_CORE_HPP
#define GFX_CORE_HPP
// gfx3 core: language checks, platform plumbing, shared enums, small type
// traits and the allocator interface.
#include <stddef.h>
#include <stdint.h>
#include <string.h>
// Settings (docs/configuration.md, docs/platforms.md) can be in a gfx_conf.h on the include path.
// Arduino has no way to add to that path, and a sketch's own folder isn't on it
// when libraries are compiled. So there, gfx_conf.h goes beside gfx's folder, in
// the sketchbook's libraries folder, where updating gfx leaves it alone.
#ifdef __has_include
#if __has_include("gfx_conf.h")
#include "gfx_conf.h"
#elif defined(ARDUINO)
#if __has_include("../../gfx_conf.h")
#include "../../gfx_conf.h"
#endif
#endif
#endif

#if !((defined(__cplusplus) && __cplusplus >= 201703L) || (defined(_MSVC_LANG) && _MSVC_LANG >= 201703L))
#error "gfx3 requires C++17 or better"
#endif

#define GFX_VERSION_MAJOR 3
#define GFX_VERSION_MINOR 0
#define GFX_VERSION_PATCH 0

#if defined(_MSC_VER) && !defined(__clang__)
#define GFX_FORCE_INLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define GFX_FORCE_INLINE inline __attribute__((always_inline))
#else
#define GFX_FORCE_INLINE inline
#endif
// for functions with a big frame, so their callers don't carry it
#if defined(_MSC_VER) && !defined(__clang__)
#define GFX_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define GFX_NOINLINE __attribute__((noinline))
#else
#define GFX_NOINLINE
#endif

// gfx's own defines carry no HTCW_ prefix. htcw_bits still reads its own
// HTCW_BIG_ENDIAN / HTCW_LITTLE_ENDIAN, so the gfx overrides are forwarded.
#ifdef GFX_BIG_ENDIAN
#define HTCW_BIG_ENDIAN
#endif
#ifdef GFX_LITTLE_ENDIAN
#define HTCW_LITTLE_ENDIAN
#endif
#include <htcw_bits.hpp>
#include <io_stream.hpp>
#include <io_text_encoding.hpp>
#ifndef GFX_NO_STL
#ifdef __has_include
#if __has_include(<iterator>)
#include <iterator>
#define GFX_STL_ITERATORS 1
#endif
#endif
#endif

// Define GFX_NO_FLOATING_POINT to compile out every public float API
// (float channel accessors, pointr/rectr/pathr, and later matrix,
// path_builder and the v_ routines). The integer core is unaffected.
//
// Define GFX_STRICT to make every ignored gfx_result a compiler warning.
// Without it, only calls that can realistically fail at runtime (those that
// allocate or do I/O) are [[nodiscard]].
//
// Iterators work with the standard library's algorithms (std::sort,
// std::find, ...) when <iterator> is available: they then carry
// iterator_category. It costs compile time only, no code. Define
// GFX_NO_STL to leave <iterator> out.
#ifdef GFX_STRICT
#define GFX_RESULT_NODISCARD [[nodiscard]]
#else
#define GFX_RESULT_NODISCARD
#endif

// Flash that ordinary loads can't read (PROGMEM). On AVR, flash is its own
// address space; on ESP8266, flash must be read 32 bits at a time. There,
// data marked PROGMEM is read through pgmspace, and GFX_HAS_PROGMEM is
// defined. Everywhere else (ESP32, RP2040, SAMD and other ARM, desktop) flash
// reads like RAM, and memory_space::progmem is memory_space::ram, at no cost.
//  * GFX_NO_PROGMEM turns the detection off.
//  * Defining GFX_HAS_PROGMEM yourself enables it on another platform whose
//    pgmspace provides PROGMEM, memcpy_P and pgm_read_byte/word/dword.
//  * GFX_PROGMEM_EMULATE (tests only) takes the PROGMEM code paths on a
//    desktop, with plain memory, and counts the flash reads.
//  * GFX_PROGMEM_FAR is defined on AVRs with more than 64 KB of flash
//    (ATmega1280/2560, 1284...): flash addresses are then 24-bit
//    (progmem_address), read with memcpy_PF and pgm_read_*_far, so data past
//    the first 64 KB is reachable.
// GFX_PROGMEM marks a table for flash: PROGMEM where it matters, else nothing.
// GFX_PROGMEM_ADDRESS(var) is the flash address of a PROGMEM variable (an
// array or object, by name), for the progmem_* types and progmem_stream. A
// plain pointer also works, but on a far AVR it only reaches the first 64 KB.
#if defined(GFX_NO_PROGMEM)
#undef GFX_HAS_PROGMEM
#elif !defined(GFX_HAS_PROGMEM)
#if defined(GFX_PROGMEM_EMULATE) || defined(__AVR__) || defined(ARDUINO_ARCH_ESP8266) || defined(ESP8266)
#define GFX_HAS_PROGMEM 1
#endif
#endif
#if defined(GFX_HAS_PROGMEM) && !defined(GFX_PROGMEM_EMULATE)
#if defined(__AVR__)
#include <avr/pgmspace.h>
#if defined(FLASHEND) && (FLASHEND > 0xFFFF)
#define GFX_PROGMEM_FAR 1
#endif
#else
#include <pgmspace.h>
#endif
#define GFX_PROGMEM PROGMEM
#else
#define GFX_PROGMEM
#endif
#ifdef GFX_PROGMEM_FAR
#define GFX_PROGMEM_ADDRESS(var) (::gfx::progmem_address(pgm_get_far_address(var)))
#else
#define GFX_PROGMEM_ADDRESS(var) (::gfx::progmem_address(reinterpret_cast<uintptr_t>(&(var))))
#endif
// inline constexpr for gfx's own tables and the functions that read them;
// just inline where those tables are in PROGMEM (a flash read can't be a
// constant expression). GFX_TABLE_AT(table, i) reads element i of one.
#ifdef GFX_HAS_PROGMEM
#define GFX_TABLE_CONSTEXPR inline
#define GFX_TABLE_AT(table, i)                                                                                                     \
    (::gfx::helpers::progmem_load_at<::gfx::helpers::remove_const_t<::gfx::helpers::remove_reference_t<decltype((table)[0])>>>( \
        GFX_PROGMEM_ADDRESS(table), ::gfx::index_t(i)))
#else
#define GFX_TABLE_CONSTEXPR inline constexpr
#define GFX_TABLE_AT(table, i) ((table)[i])
#endif

namespace gfx {
static_assert(bits::endianness() != bits::endian_mode::none,
              "Define GFX_LITTLE_ENDIAN or GFX_BIG_ENDIAN to give the platform byte order.");

/// @brief The byte order of a pixel's in-memory form.
enum struct endian {
    /// @brief Least significant byte first.
    little = 0,
    /// @brief Most significant byte first.
    big = 1,
    /// @brief The platform's own order (equal to little or big).
    native = (bits::endianness() == bits::endian_mode::big_endian) ? 1 : 0
};

/// @brief An unsigned type of at least 32 bits, for pixel indexes, bit positions and
/// byte offsets that can pass 65535: size_t, except where size_t is 16 bits
/// (8-bit AVR).
#if SIZE_MAX > 0xFFFFu
using index_t = size_t;
#else
using index_t = uint32_t;
#endif
/// @brief The signed counterpart of index_t: the distance between iterators.
/// ptrdiff_t, except where it is 16 bits (8-bit AVR).
#if PTRDIFF_MAX > 0x7FFF
using index_diff_t = ptrdiff_t;
#else
using index_diff_t = int32_t;
#endif

/// @brief Where read-only data lives. Types that read caller data (const_bitmap,
/// const_palette, basic_path) take one as a template argument, with
/// progmem_* aliases.
enum struct memory_space {
    /// @brief Ordinary memory, read with ordinary loads.
    ram = 0,
    /// @brief Flash marked PROGMEM, read through pgmspace. Equal to ram where flash
    /// reads like RAM (GFX_HAS_PROGMEM undefined), so progmem types are then
    /// the plain types.
#ifdef GFX_HAS_PROGMEM
    progmem = 1
#else
    progmem = 0
#endif
};

/// @brief The address of data in flash (PROGMEM). 24 bits on AVRs with more than
/// 64 KB of flash (GFX_PROGMEM_FAR), a pointer's bits elsewhere. Get one with
/// GFX_PROGMEM_ADDRESS(var). Where flash reads like RAM, it is just the
/// pointer. A zero address is null.
struct progmem_address final {
#ifdef GFX_PROGMEM_FAR
    /// @brief The integer type of a flash address.
    using value_type = uint32_t;
#else
    /// @brief The integer type of a flash address.
    using value_type = uintptr_t;
#endif
    /// @brief The address.
    value_type value;
    /// @brief A null address.
    constexpr progmem_address() : value(0) {}
    /// @brief A null address.
    constexpr progmem_address(decltype(nullptr)) : value(0) {}
    /// @brief An address from its integer value.
    /// @param address the flash address
    constexpr explicit progmem_address(value_type address) : value(address) {}
    /// @brief The address of near flash (on a far AVR, only the first 64 KB).
    /// @param near_pointer the pointer
    explicit progmem_address(const void* near_pointer) : value(value_type(reinterpret_cast<uintptr_t>(near_pointer))) {}
    /// @brief The address bytes further on.
    /// @param bytes the number of bytes
    /// @return the address bytes further on
    constexpr progmem_address operator+(index_t bytes) const { return progmem_address(value_type(value + bytes)); }
    /// @brief The pointer, where flash reads like RAM (not on a far AVR).
    /// @return the pointer, where flash reads like RAM (not on a far AVR)
    const void* pointer() const { return reinterpret_cast<const void*>(uintptr_t(value)); }
    /// @brief True if the addresses are the same.
    /// @param rhs the other operand
    /// @return true if the addresses are the same
    constexpr bool operator==(progmem_address rhs) const { return value == rhs.value; }
    /// @brief True if the addresses differ.
    /// @param rhs the other operand
    /// @return true if the addresses differ
    constexpr bool operator!=(progmem_address rhs) const { return value != rhs.value; }
    /// @brief True if the address is null.
    /// @return true if the address is null
    constexpr bool operator==(decltype(nullptr)) const { return value == 0; }
    /// @brief True if the address isn't null.
    /// @return true if the address isn't null
    constexpr bool operator!=(decltype(nullptr)) const { return value != 0; }
};

namespace helpers {
#ifdef GFX_PROGMEM_EMULATE
// tests only: how many times flash was read
inline size_t progmem_emulated_reads = 0;
#endif
// copies n bytes out of flash (plain memcpy where there's no PROGMEM)
GFX_FORCE_INLINE void progmem_copy(void* dst, progmem_address src, size_t n) {
#if defined(GFX_PROGMEM_EMULATE)
    ++progmem_emulated_reads;
    memcpy(dst, src.pointer(), n);
#elif defined(GFX_PROGMEM_FAR)
    memcpy_PF(dst, src.value, n);
#elif defined(GFX_HAS_PROGMEM)
    memcpy_P(dst, src.pointer(), n);
#else
    memcpy(dst, src.pointer(), n);
#endif
}
// reads one value of a trivially copyable T out of flash. Not constexpr:
// pgmspace's reads are inline asm, which gcc 7 refuses in any constexpr body.
template <typename T>
GFX_FORCE_INLINE T progmem_load(progmem_address p) {
    T result;
#if defined(GFX_HAS_PROGMEM) && !defined(GFX_PROGMEM_EMULATE)
    // 1, 2 and 4 byte values: pgmspace's inline reads, not a memcpy_P call.
    // ESP8266's word reads need the value not to straddle a 32-bit word (true
    // when it's aligned); AVR's need no alignment.
#ifdef __AVR__
    constexpr bool aligned = true;
#else
    constexpr bool aligned = alignof(T) >= sizeof(T);
#endif
#ifdef GFX_PROGMEM_FAR
#define GFX_PGM_READ_(width, p) pgm_read_##width##_far((p).value)
#else
#define GFX_PGM_READ_(width, p) pgm_read_##width((p).pointer())
#endif
    if constexpr (sizeof(T) == 1) {
        const uint8_t v = GFX_PGM_READ_(byte, p);
        memcpy(static_cast<void*>(&result), &v, 1);
    } else if constexpr (sizeof(T) == 2 && aligned) {
        const uint16_t v = GFX_PGM_READ_(word, p);
        memcpy(static_cast<void*>(&result), &v, 2);
    } else if constexpr (sizeof(T) == 4 && aligned) {
        const uint32_t v = GFX_PGM_READ_(dword, p);
        memcpy(static_cast<void*>(&result), &v, 4);
    } else {
        progmem_copy(static_cast<void*>(&result), p, sizeof(T));
    }
#undef GFX_PGM_READ_
#else
    progmem_copy(static_cast<void*>(&result), p, sizeof(T));
#endif
    return result;
}
// reads element i of an array of T in flash
template <typename T>
GFX_FORCE_INLINE T progmem_load_at(progmem_address array, index_t i) {
    return progmem_load<T>(array + i * index_t(sizeof(T)));
}
// how a read-only array of T in a memory space is held: a pointer in RAM, a
// flash address in PROGMEM
template <memory_space Space, typename T>
struct memory_pointer { using type = const T*; };
#ifdef GFX_HAS_PROGMEM
template <typename T>
struct memory_pointer<memory_space::progmem, T> { using type = progmem_address; };
#endif
// element i of such an array
template <typename T>
constexpr GFX_FORCE_INLINE T memory_at(const T* p, index_t i) { return p[i]; }
template <typename T>
GFX_FORCE_INLINE T memory_at(progmem_address p, index_t i) { return progmem_load_at<T>(p, i); }
// a flash address as a memory_pointer (a pointer where flash reads like RAM)
template <memory_space Space, typename T>
inline typename memory_pointer<Space, T>::type memory_pointer_from(progmem_address a) {
#ifdef GFX_HAS_PROGMEM
    if constexpr (Space == memory_space::progmem) {
        return a;
    } else {
        return static_cast<const T*>(a.pointer());
    }
#else
    return static_cast<const T*>(a.pointer());
#endif
}
// one byte of PROGMEM pixel data: the tag for a bitmap in flash, whose
// "pointer" is a progmem_address, so code that would read flash with an
// ordinary load doesn't compile
struct progmem_byte final {
    uint8_t value;
};
// the byte type a const bitmap in the given memory space points to
template <memory_space Space>
struct memory_byte { using type = const uint8_t; };
#ifdef GFX_HAS_PROGMEM
template <>
struct memory_byte<memory_space::progmem> { using type = const progmem_byte; };
#endif
// what a bitmap holds for its memory: Byte* in RAM, a flash address in PROGMEM
template <typename Byte>
struct byte_pointer { using type = Byte*; };
template <>
struct byte_pointer<const progmem_byte> { using type = progmem_address; };
template <typename Byte>
using byte_pointer_t = typename byte_pointer<Byte>::type;
}  // namespace helpers

/// @brief A readable and/or writable byte stream (from htcw_io).
using stream = io::stream;
/// @brief Where a stream's seek() counts from (from htcw_io).
using seek_origin = io::seek_origin;
/// @brief What a stream can do: read, write and seek (from htcw_io).
using stream_caps = io::stream_caps;
/// @brief A stream over memory that can be written (from htcw_io).
using buffer_stream = io::buffer_stream;
/// @brief A stream over memory that's only read, such as a file in an array (from htcw_io).
using const_buffer_stream = io::const_buffer_stream;
#ifndef IO_NO_FS
/// @brief A stream over a file (from htcw_io).
using file_stream = io::file_stream;
#endif
/// @brief The text encodings there are: utf8, utf16, latin1, the PC code pages... (from htcw_io).
using text_encoding = io::text_encoding;
/// @brief Turns text in one encoding into codepoints and back (from htcw_io).
using text_encoder = io::text_encoder;
/// @brief A pointer to text in any encoding (from htcw_io).
using text_handle = io::text_handle;
/// @brief What a text_encoder's calls return (from htcw_io).
using text_result = io::text_result;

/// @brief A read-only, seekable stream over bytes in flash (PROGMEM), at
/// GFX_PROGMEM_ADDRESS(array): the way to feed fonts and images stored in
/// flash. On an AVR with more than 64 KB of flash it reaches all of flash,
/// and its size and position are 32-bit, where const_buffer_stream only
/// reaches the first 64 KB. Where flash reads like RAM, it reads memory.
class progmem_stream final : public stream {
    progmem_address m_begin;
    index_t m_size;
    index_t m_position;

   public:
    /// @brief An empty stream.
    progmem_stream() : m_begin(), m_size(0), m_position(0) {}
    /// @brief A stream over size bytes of flash at begin.
    /// @param begin the first element
    /// @param size the stream's length in bytes
    progmem_stream(progmem_address begin, index_t size) : m_begin(begin), m_size(size), m_position(0) {}
    /// @brief A stream over size bytes of flash at a pointer (on a far AVR, the
    /// first 64 KB only: prefer GFX_PROGMEM_ADDRESS).
    /// @param begin the first element
    /// @param size the stream's length in bytes
    progmem_stream(const void* begin, index_t size) : m_begin(begin), m_size(size), m_position(0) {}
    /// @brief The flash address of the first byte.
    /// @return the flash address of the first byte
    progmem_address handle() const { return m_begin; }
    /// @brief The number of bytes.
    /// @return the number of bytes
    index_t size() const { return m_size; }
    /// @brief Points the stream at size bytes of flash at begin, and rewinds it.
    /// @param begin the first element
    /// @param size the stream's length in bytes
    void set(progmem_address begin, index_t size) {
        m_begin = begin;
        m_size = size;
        m_position = 0;
    }
    /// @brief Reads one byte, or returns -1 at the end.
    /// @return the byte, or -1 at the end
    int getch() override {
        if (m_begin == nullptr || m_position >= m_size) return -1;
        return int(helpers::progmem_load<uint8_t>(m_begin + m_position++));
    }
    /// @brief Reads up to size bytes, and returns how many were read.
    /// @param destination the draw destination
    /// @param size the most bytes to read
    /// @return the number of bytes read
    size_t read(uint8_t* destination, size_t size) override {
        if (m_begin == nullptr || destination == nullptr || m_position >= m_size) return 0;
        const index_t left = m_size - m_position;
        if (index_t(size) > left) size = size_t(left);
        helpers::progmem_copy(destination, m_begin + m_position, size);
        m_position += index_t(size);
        return size;
    }
    /// @brief Not supported: returns -1.
    /// @return -1 (not supported)
    int putch(int) override { return -1; }
    /// @brief Not supported: returns 0.
    /// @return 0 (not supported)
    size_t write(const uint8_t*, size_t) override { return 0; }
    /// @brief Moves the position, clamped to the stream, and returns it.
    /// @param position the position, relative to origin
    /// @param origin where position is measured from
    /// @return the new position
    unsigned long long seek(long long position, seek_origin origin = seek_origin::start) override {
        long long base = 0;
        if (origin == seek_origin::current) base = (long long)m_position;
        if (origin == seek_origin::end) base = (long long)m_size;
        long long p = base + position;
        if (p < 0) p = 0;
        if (p > (long long)m_size) p = (long long)m_size;
        m_position = index_t(p);
        return (unsigned long long)m_position;
    }
    /// @brief Readable and seekable.
    /// @return the stream's capabilities
    stream_caps caps() const override {
        stream_caps c;
        c.read = 1;
        c.write = 0;
        c.seek = 1;
        return c;
    }
};

/// @brief The result of a gfx operation. With GFX_STRICT defined, ignoring one is a
/// warning; otherwise only calls that allocate or do I/O warn.
enum struct GFX_RESULT_NODISCARD gfx_result {
    /// @brief The operation succeeded.
    success = 0,
    /// @brief The operation was canceled by a callback.
    canceled,
    /// @brief An argument was out of range or otherwise invalid.
    invalid_argument,
    /// @brief The operation is not supported by this type or target.
    not_supported,
    /// @brief A stream read or write failed.
    io_error,
    /// @brief A device reported an error.
    device_error,
    /// @brief A memory allocation failed, or a supplied buffer was too small.
    out_of_memory,
    /// @brief Input data was malformed.
    invalid_format,
    /// @brief An indexed pixel was used without a palette.
    no_palette,
    /// @brief The object is not in a state that allows the operation (e.g. uninitialized).
    invalid_state,
    /// @brief Any other failure.
    unknown_error
};

/// @brief Pixels next to each other in memory that can be written, from one pixel to the
/// end of its row (or of what's addressable there). Empty when there's no such memory.
///
/// Its length is in pixels, so it says the same thing whatever their size. Pixels
/// are packed from the most significant bit down, and the first may start partway into
/// a byte: pixel i is at bit bit_offset + i * bit_depth, counting from data. For
/// pixels that are whole bytes bit_offset is always 0.
struct gfx_span final {
    /// @brief The byte the first pixel starts in, or null.
    uint8_t* data;
    /// @brief The number of pixels.
    uint16_t length;
    /// @brief How many bits into data the first pixel starts, 0 to 7 (0 is the most significant bit).
    uint8_t bit_offset = 0;
    /// @brief True if the span holds memory.
    constexpr explicit operator bool() const { return data != nullptr && length != 0; }
};
/// @brief Pixels next to each other in memory that can only be read (see gfx_span).
struct gfx_cspan final {
    /// @brief The byte the first pixel starts in, or null.
    const uint8_t* cdata;
    /// @brief The number of pixels.
    uint16_t length;
    /// @brief How many bits into cdata the first pixel starts, 0 to 7 (0 is the most significant bit).
    uint8_t bit_offset = 0;
    /// @brief True if the span holds memory.
    constexpr explicit operator bool() const { return cdata != nullptr && length != 0; }
};
/// @brief A whole block of memory that can be written, in bytes: all of a bitmap's, with what
/// pads its rows. (A gfx_span is some of its pixels.)
struct gfx_buffer final {
    /// @brief The first byte, or null.
    uint8_t* data;
    /// @brief The number of bytes.
    size_t length;
    /// @brief True if there's memory.
    constexpr explicit operator bool() const { return data != nullptr && length != 0; }
};
/// @brief A whole block of memory that can only be read, in bytes (see gfx_buffer).
struct gfx_cbuffer final {
    /// @brief The first byte, or null.
    const uint8_t* cdata;
    /// @brief The number of bytes.
    size_t length;
    /// @brief True if there's memory.
    constexpr explicit operator bool() const { return cdata != nullptr && length != 0; }
};
/// @brief One of the eight ways to turn and flip a rectangle by quarter turns,
/// numbered like TFT_eSPI's screen rotations 0-7. Bits 0-1 count quarter turns
/// clockwise from upright; bit 2 mirrors the image left to right (as in
/// backward text) before it turns. An odd value (value & 1) swaps width and
/// height. draw::fast_icon takes one; any other angle is a matrix.
enum struct rotation : uint8_t {
    /// @brief Upright.
    none = 0,
    /// @brief A quarter turn clockwise: the top edge becomes the right edge.
    rotate90 = 1,
    /// @brief Upside down.
    rotate180 = 2,
    /// @brief A quarter turn counterclockwise: the top edge becomes the left edge.
    rotate270 = 3,
    /// @brief Mirrored left to right.
    mirror = 4,
    /// @brief Mirrored left to right, then a quarter turn clockwise.
    mirror_rotate90 = 5,
    /// @brief Mirrored left to right, then upside down (the same as mirrored top to bottom).
    mirror_rotate180 = 6,
    /// @brief Mirrored left to right, then a quarter turn counterclockwise.
    mirror_rotate270 = 7
};
/// @brief Whether r swaps width and height (an odd number of quarter turns).
/// @param r the rotation
/// @return true for rotate90, rotate270, mirror_rotate90 and mirror_rotate270
constexpr bool rotation_swaps_axes(rotation r) { return (uint8_t(r) & 1) != 0; }

/// @brief How something is resized, or read between its pixels.
enum struct resample_mode {
    /// @brief Do not resample: a raster_font draws its nearest size as it is.
    /// (Textures and icons treat it as bilinear.)
    none = 0,
    /// @brief Nearest when the placement moves by whole pixels, bilinear when
    /// shrinking, bicubic when enlarging.
    automatic,
    /// @brief The nearest source pixel.
    nearest,
    /// @brief The four nearest source pixels, weighted by distance.
    bilinear,
    /// @brief Sixteen source pixels (Catmull-Rom). Falls back to bilinear when
    /// shrinking, where it rings without being sharper.
    bicubic
};
#ifdef GFX_HAS_PROGMEM
/// @brief Pixels next to each other in flash (PROGMEM), read through pgmspace (see
/// gfx_span). Empty when the memory isn't available.
struct gfx_pspan final {
    /// @brief The byte the first pixel starts in, or null.
    progmem_address pdata;
    /// @brief The number of pixels.
    uint16_t length;
    /// @brief How many bits into pdata the first pixel starts, 0 to 7 (0 is the most significant bit).
    uint8_t bit_offset = 0;
    /// @brief True if the span holds memory.
    constexpr explicit operator bool() const { return pdata != nullptr && length != 0; }
};
#endif

/// @brief A library version number.
struct gfx_version final {
    /// @brief Major version: incompatible API changes.
    uint16_t major;
    /// @brief Minor version: compatible additions.
    uint16_t minor;
    /// @brief Patch version: fixes.
    uint16_t patch;
};
/// @brief The version of the gfx library that was linked.
/// @return the version of the gfx library that was linked
gfx_version version();

/// @brief What an allocator promises, so code that uses one can plan for it: a glyph
/// cache frees entries when deallocate is set, and reuses its own blocks when
/// it isn't. Every flag starts false, which promises nothing, so an allocator
/// that doesn't fill them in is treated with the most care.
struct allocator_caps final {
    /// @brief Any block can be freed and its memory used again.
    bool deallocate : 1;
    /// @brief The most recent block can be freed and its memory used again, even
    /// where older ones can't.
    bool deallocate_recent : 1;
    /// @brief Any block can be resized without stranding its old memory.
    bool reallocate : 1;
    /// @brief The most recent block can be resized without stranding its old memory,
    /// even where older ones can't.
    bool reallocate_recent : 1;
    /// @brief The memory is a fixed amount: once it's gone, only freeing helps.
    bool fixed_size : 1;
    /// @brief Freed memory can end up in pieces too small to use, so prefer a few
    /// blocks that stay to many that come and go.
    bool fragments : 1;

    /// @brief The caps of a general-purpose heap (malloc): anything can be freed or
    /// resized, and it can fragment. For allocators that wrap a heap's functions.
    /// @return the caps of a general-purpose heap
    static constexpr allocator_caps heap() { return allocator_caps{true, true, true, true, false, true}; }
};

/// @brief A type-erased memory allocator. Routines that need memory take one of these
/// instead of calling the heap directly, so callers can supply pools or arenas.
/// Sizes are passed back to reallocate and deallocate, so pool and arena
/// allocators need no per-block header.
struct allocator final {
    /// @brief Allocates size bytes aligned to align. Returns null on failure.
    void* (*allocate)(void* state, size_t size, size_t align);
    /// @brief Resizes a block from old_size to new_size bytes, or returns null on
    /// failure (leaving the block intact). May itself be null, in which case
    /// callers allocate, copy and deallocate instead.
    void* (*reallocate)(void* state, void* ptr, size_t old_size, size_t new_size, size_t align);
    /// @brief Frees a block of size bytes.
    /// @param deallocate the deallocate
    void (*deallocate)(void* state, void* ptr, size_t size);
    /// @brief Passed as the first argument to each function.
    void* state;
    /// @brief What the allocator promises; leave it off to promise nothing.
    allocator_caps caps = allocator_caps{};
};
/// @brief Where gfx's memory comes from when nothing else is given: the default of every `allocator&` argument.
///
/// It's malloc, realloc and free, and alignments above what malloc guarantees (max_align in gfx_memory.hpp) fail. To
/// change that, define one of these in the compiler's flags or in gfx_conf.h, the same way in every file:
/// - GFX_STATIC_HEAP=<bytes>: it's a heap in static memory, of that size
/// - GFX_DEFAULT_ALLOCATOR=<expression>: it's an allocator of yours. GFX_STATIC_HEAP can be defined as well: that
///   heap is there, for static_allocator(), and isn't the default
///
/// Either way malloc isn't used by gfx at all.
/// @return the default allocator
allocator& default_allocator();
#ifdef GFX_STATIC_HEAP
/// @brief The heap in static memory that GFX_STATIC_HEAP makes. It's what default_allocator() is too, unless
/// GFX_DEFAULT_ALLOCATOR says otherwise. static_heap() in gfx_memory.hpp says how much of it is used.
/// @return the allocator
allocator& static_allocator();
#endif
/// @brief An allocator with nothing to give: every request fails. Pass it as a draw's
/// scratch to keep that draw off the heap.
/// @return the allocator
allocator& no_allocator();
/// @brief Where an anti-aliased draw that's given no draw_cache gets its scratch memory: the
/// default of its last argument. It's default_allocator(), and no_allocator() on AVR.
///
/// To keep every draw off the heap, define GFX_NO_DRAW_HEAP; to give them an allocator of
/// your own, define GFX_DRAW_ALLOCATOR as an expression for it. Either one goes before
/// gfx.hpp is included, or in the compiler's flags: the same way in every file.
#ifndef GFX_DRAW_ALLOCATOR
#if defined(GFX_NO_DRAW_HEAP) || defined(__AVR__)
#define GFX_DRAW_ALLOCATOR ::gfx::no_allocator()
#else
#define GFX_DRAW_ALLOCATOR ::gfx::default_allocator()
#endif
#endif

namespace helpers {
// minimal traits, so the core does not depend on the STL
template <typename T, typename U> struct is_same { static constexpr bool value = false; };
template <typename T> struct is_same<T, T> { static constexpr bool value = true; };
template <typename T, typename U> inline constexpr bool is_same_v = is_same<T, U>::value;

template <typename T> struct remove_const { using type = T; };
template <typename T> struct remove_const<const T> { using type = T; };
template <typename T> using remove_const_t = typename remove_const<T>::type;

template <typename T> struct is_const { static constexpr bool value = false; };
template <typename T> struct is_const<const T> { static constexpr bool value = true; };
template <typename T> inline constexpr bool is_const_v = is_const<T>::value;

template <bool B, typename T = void> struct enable_if {};
template <typename T> struct enable_if<true, T> { using type = T; };
template <bool B, typename T = void> using enable_if_t = typename enable_if<B, T>::type;

template <bool B, typename T, typename F> struct conditional { using type = T; };
template <typename T, typename F> struct conditional<false, T, F> { using type = F; };
template <bool B, typename T, typename F> using conditional_t = typename conditional<B, T, F>::type;

template <typename T> inline constexpr bool is_floating_v = is_same_v<T, float> || is_same_v<T, double> || is_same_v<T, long double>;

template <typename T> struct type_identity { using type = T; };
// blocks template argument deduction for a parameter
template <typename T> using type_identity_t = typename type_identity<T>::type;

template <typename T> struct remove_reference { using type = T; };
template <typename T> struct remove_reference<T&> { using type = T; };
template <typename T> struct remove_reference<T&&> { using type = T; };
template <typename T> using remove_reference_t = typename remove_reference<T>::type;
// an expression of type Fn& for decltype, like std::declval (never called)
template <typename Fn>
Fn& declval_fn() noexcept;
template <typename T>
constexpr typename remove_reference<T>::type&& gfx_move(T&& arg) noexcept {
    return static_cast<typename remove_reference<T>::type&&>(arg);
}

template <typename ValueType>
constexpr inline ValueType clamp(ValueType value, ValueType min, ValueType max) {
    return value < min ? min : value > max ? max : value;
}

// reverses the low `Bytes` bytes of value; bytes above them are dropped
template <size_t Bytes, typename IntType>
constexpr inline IntType swap_bytes(IntType value) {
    IntType result = 0;
    for (size_t i = 0; i < Bytes; ++i) {
        result = IntType((result << 8) | ((value >> (8 * i)) & 0xFF));
    }
    return result;
}
}  // namespace helpers

// ---------------------------------------------------------------------------
// iterators and ranges

namespace helpers {
template <typename...>
using void_t = void;
// what an iterator's operator-> returns: the element's address, or, where dereferencing gives
// a value or a proxy, something that holds it for as long as the expression
template <typename Reference>
struct arrow final {
    Reference held;
    constexpr explicit arrow(Reference value) : held(value) {}
    constexpr const Reference* operator->() const { return &held; }
    static constexpr arrow of(Reference value) { return arrow(value); }
    using type = arrow;
};
template <typename T>
struct arrow<T&> final {
    using type = T*;
    static constexpr T* of(T& value) { return &value; }
};
template <typename Reference>
using arrow_t = typename arrow<Reference>::type;
// an iterator's types, for a pointer too (std::iterator_traits would need <iterator>)
template <typename It>
struct iterator_types final {
    using value_type = typename It::value_type;
    using reference = typename It::reference;
    using pointer = typename It::pointer;
};
template <typename T>
struct iterator_types<T*> final {
    using value_type = typename remove_const<T>::type;
    using reference = T&;
    using pointer = T*;
};
// whether an iterator can be subtracted, and so jump
template <typename It, typename = void>
struct is_random_access final { static constexpr bool value = false; };
template <typename It>
struct is_random_access<It, void_t<decltype(declval_fn<const It&>() - declval_fn<const It&>())>> final { static constexpr bool value = true; };
}  // namespace helpers

/// @brief The base of gfx's forward iterators, for elements that can only be reached one after
/// the other (a linked list, say). It supplies every operator (*, ->, ++, ==, !=) from three
/// members the derived class defines, public or with this base as a friend:
///
///     reference deref() const;             // the current element
///     void increment();                    // move to the next one
///     bool equals(const Derived&) const;   // at the same position?
///
/// A forward iterator should also be default constructible.
/// @tparam Derived the iterator class (CRTP)
/// @tparam Value the element type
/// @tparam Reference what dereferencing returns
template <typename Derived, typename Value, typename Reference = Value&>
class forward_iterator_base {
   public:
    /// @brief The element type, without const.
    using value_type = typename helpers::remove_const<Value>::type;
    /// @brief Signed distance between iterators.
    using difference_type = index_diff_t;
    /// @brief What dereferencing returns.
    using reference = Reference;
    /// @brief What operator-> returns: a pointer, or something that acts as one where there's no element in memory.
    using pointer = helpers::arrow_t<Reference>;
#ifdef GFX_STL_ITERATORS
    /// @brief The standard category, when <iterator> is available.
    using iterator_category = std::forward_iterator_tag;
#endif
    /// @brief The current element.
    /// @return the current element
    constexpr reference operator*() const { return self().deref(); }
    /// @brief A member of the current element.
    /// @return a pointer to the element, or something that acts as one
    constexpr pointer operator->() const { return helpers::arrow<Reference>::of(self().deref()); }
    /// @brief Steps forward one element.
    /// @return *this
    constexpr Derived& operator++() {
        self().increment();
        return self();
    }
    /// @brief Steps forward one element, returning the old position.
    /// @return the position before the step
    constexpr Derived operator++(int) {
        Derived t = self();
        self().increment();
        return t;
    }
    /// @brief Compares positions.
    /// @param a the first iterator
    /// @param b the second iterator
    /// @return true if they're at the same position
    friend constexpr bool operator==(const Derived& a, const Derived& b) { return a.equals(b); }
    /// @brief Compares positions.
    /// @param a the first iterator
    /// @param b the second iterator
    /// @return true if they're at different positions
    friend constexpr bool operator!=(const Derived& a, const Derived& b) { return !a.equals(b); }

   private:
    constexpr Derived& self() { return static_cast<Derived&>(*this); }
    constexpr const Derived& self() const { return static_cast<const Derived&>(*this); }
};

/// @brief The base of gfx's random access iterators. It supplies every operator
/// (*, ->, [], ++, --, +=, -=, +, -, comparisons) from three members the derived
/// class defines, public or with this base as a friend:
///
///     reference deref() const;                      // the current element
///     void advance(difference_type n);              // move n elements
///     difference_type distance_to(const Derived&) const;  // other - this
///
/// A derived class may also define increment() and decrement() when a step
/// of one is cheaper than advance(1) (a bitmap iterator steps without
/// dividing, say). Reference may be a proxy or a value: such iterators still
/// work with most standard algorithms, as std::vector<bool>'s do.
/// @tparam Derived the iterator class (CRTP)
/// @tparam Value the element type
/// @tparam Reference what dereferencing returns
template <typename Derived, typename Value, typename Reference = Value&>
class random_access_iterator_base {
   public:
    /// @brief The element type, without const.
    using value_type = typename helpers::remove_const<Value>::type;
    /// @brief Signed distance between iterators (32 bits or more, so a bitmap's
    /// pixel iterators work past 65,535 pixels on 8-bit AVR too).
    using difference_type = index_diff_t;
    /// @brief What dereferencing returns.
    using reference = Reference;
    /// @brief What operator-> returns: a pointer, or something that acts as one where the element
    /// is a proxy or a value.
    using pointer = helpers::arrow_t<Reference>;
#ifdef GFX_STL_ITERATORS
    /// @brief The standard category, when <iterator> is available.
    using iterator_category = std::random_access_iterator_tag;
#endif
    /// @brief The current element.
    /// @return the current element
    constexpr reference operator*() const { return self().deref(); }
    /// @brief A member of the current element.
    /// @return a pointer to the element, or something that acts as one
    constexpr pointer operator->() const { return helpers::arrow<Reference>::of(self().deref()); }
    /// @brief The element n positions away.
    /// @param n the count
    /// @return the element n positions away
    constexpr reference operator[](difference_type n) const {
        Derived t = self();
        t.advance(n);
        return t.deref();
    }
    /// @brief Steps forward one element.
    /// @return *this
    constexpr Derived& operator++() {
        self().increment();
        return self();
    }
    /// @brief Steps forward one element, returning the old position.
    /// @return the position before the step
    constexpr Derived operator++(int) {
        Derived t = self();
        self().increment();
        return t;
    }
    /// @brief Steps back one element.
    /// @return *this
    constexpr Derived& operator--() {
        self().decrement();
        return self();
    }
    /// @brief Steps back one element, returning the old position.
    /// @return the position before the step
    constexpr Derived operator--(int) {
        Derived t = self();
        self().decrement();
        return t;
    }
    /// @brief Moves n elements.
    /// @param n the count
    /// @return *this
    constexpr Derived& operator+=(difference_type n) {
        self().advance(n);
        return self();
    }
    /// @brief Moves -n elements.
    /// @param n the count
    /// @return *this
    constexpr Derived& operator-=(difference_type n) {
        self().advance(-n);
        return self();
    }
    /// @brief An iterator n elements on.
    /// @param it the iterator
    /// @param n the count
    /// @return an iterator n elements on
    friend constexpr Derived operator+(Derived it, difference_type n) { return it += n; }
    /// @brief An iterator n elements on.
    /// @param n the count
    /// @param it the iterator
    /// @return an iterator n elements on
    friend constexpr Derived operator+(difference_type n, Derived it) { return it += n; }
    /// @brief An iterator n elements back.
    /// @param it the iterator
    /// @param n the count
    /// @return an iterator n elements back
    friend constexpr Derived operator-(Derived it, difference_type n) { return it -= n; }
    /// @brief The number of elements from b to a.
    /// @param a the first value
    /// @param b the second value
    /// @return the number of elements from b to a
    friend constexpr difference_type operator-(const Derived& a, const Derived& b) { return b.distance_to(a); }
    /// @brief Compares positions.
    /// @param a the first iterator
    /// @param b the second iterator
    /// @return true if a is at the same position
    friend constexpr bool operator==(const Derived& a, const Derived& b) { return a.distance_to(b) == 0; }
    /// @brief Compares positions.
    /// @param a the first iterator
    /// @param b the second iterator
    /// @return true if a is at different positions
    friend constexpr bool operator!=(const Derived& a, const Derived& b) { return a.distance_to(b) != 0; }
    /// @brief Compares positions.
    /// @param a the first iterator
    /// @param b the second iterator
    /// @return true if a is before b
    friend constexpr bool operator<(const Derived& a, const Derived& b) { return a.distance_to(b) > 0; }
    /// @brief Compares positions.
    /// @param a the first iterator
    /// @param b the second iterator
    /// @return true if a is after b
    friend constexpr bool operator>(const Derived& a, const Derived& b) { return a.distance_to(b) < 0; }
    /// @brief Compares positions.
    /// @param a the first iterator
    /// @param b the second iterator
    /// @return true if a is not after b
    friend constexpr bool operator<=(const Derived& a, const Derived& b) { return a.distance_to(b) >= 0; }
    /// @brief Compares positions.
    /// @param a the first iterator
    /// @param b the second iterator
    /// @return true if a is not before b
    friend constexpr bool operator>=(const Derived& a, const Derived& b) { return a.distance_to(b) <= 0; }

   protected:
    /// @brief Moves on by one. A derived class can hide it with a quicker one.
    constexpr void increment() { self().advance(1); }
    /// @brief Moves back by one. A derived class can hide it with a quicker one.
    constexpr void decrement() { self().advance(-1); }

   private:
    constexpr Derived& self() { return static_cast<Derived&>(*this); }
    constexpr const Derived& self() const { return static_cast<const Derived&>(*this); }
};

/// @brief A random access iterator over an index: element i is fn(i). For elements
/// that are computed rather than stored (a palette's colors, say).
/// @tparam Fn a callable taking size_t; what it returns is the element
template <typename Fn>
class index_iterator final : public random_access_iterator_base<index_iterator<Fn>, decltype(helpers::declval_fn<Fn>()(size_t(0))),
                                                                decltype(helpers::declval_fn<Fn>()(size_t(0)))> {
    using base_type = random_access_iterator_base<index_iterator<Fn>, decltype(helpers::declval_fn<Fn>()(size_t(0))), decltype(helpers::declval_fn<Fn>()(size_t(0)))>;
    friend base_type;
    Fn m_fn;
    size_t m_index;

   public:
    /// @brief An iterator that's nowhere, to be assigned to. (Fn has to be default constructible for it.)
    constexpr index_iterator() : m_fn(), m_index(0) {}
    /// @brief Constructs an iterator at index.
    /// @param fn the function called for each element
    /// @param index the element's index
    constexpr index_iterator(Fn fn, size_t index) : m_fn(fn), m_index(index) {}
    /// @brief The current index.
    /// @return the current index
    constexpr size_t index() const { return m_index; }
    /// @brief The current element.
    /// @return the current element
    constexpr typename base_type::reference deref() const { return m_fn(m_index); }
    /// @brief Moves n elements.
    /// @param n the count
    constexpr void advance(typename base_type::difference_type n) { m_index = size_t(typename base_type::difference_type(m_index) + n); }
    /// @brief The distance from this iterator to rhs.
    /// @param rhs the other operand
    /// @return the distance from this iterator to rhs
    constexpr typename base_type::difference_type distance_to(const index_iterator& rhs) const {
        return typename base_type::difference_type(rhs.m_index) - typename base_type::difference_type(m_index);
    }
};

/// @brief A pair of iterators, usable in a range-based for loop.
/// @tparam It the iterator type
template <typename It>
class range final {
    It m_first;
    It m_last;

   public:
    /// @brief The element type, without const.
    using value_type = typename helpers::iterator_types<It>::value_type;
    /// @brief The type of sizes and indexes.
    using size_type = size_t;
    /// @brief Signed distance between iterators.
    using difference_type = index_diff_t;
    /// @brief What an element is returned as.
    using reference = typename helpers::iterator_types<It>::reference;
    /// @brief The iterator type.
    using iterator = It;
    /// @brief The same: a range changes nothing about what its iterators can do.
    using const_iterator = It;
    /// @brief Constructs a range from first up to (not including) last.
    /// @param first the first element
    /// @param last one past the last element
    constexpr range(It first, It last) : m_first(first), m_last(last) {}
    /// @brief The first element.
    /// @return the first element
    constexpr It begin() const { return m_first; }
    /// @brief One past the last element.
    /// @return one past the last element
    constexpr It end() const { return m_last; }
    /// @brief The first element.
    /// @return the first element
    constexpr It cbegin() const { return m_first; }
    /// @brief One past the last element.
    /// @return one past the last element
    constexpr It cend() const { return m_last; }
    /// @brief The number of elements. Without random access iterators, it has to walk them to count.
    /// @return the number of elements
    constexpr size_t size() const {
        if constexpr (helpers::is_random_access<It>::value) {
            return size_t(m_last - m_first);
        } else {
            size_t n = 0;
            for (It i = m_first; i != m_last; ++i) ++n;
            return n;
        }
    }
    /// @brief True if there are no elements.
    /// @return true if there are no elements
    constexpr bool empty() const { return !(m_first != m_last); }
    /// @brief The element at index i (random access iterators only). Not bounds checked.
    /// @param i the index
    /// @return the element at index i
    constexpr decltype(auto) operator[](size_t i) const { return m_first[ptrdiff_t(i)]; }
    /// @brief The first element. There has to be one.
    /// @return the first element
    constexpr reference front() const { return *m_first; }
    /// @brief The last element (random access iterators only). There has to be one.
    /// @return the last element
    constexpr reference back() const { return *(m_last - 1); }
};

/// @brief A non-owning view of contiguous elements: a pointer and a count. Its
/// iterators are plain pointers. T may be const for a read-only view.
/// @tparam T the element type
template <typename T>
class array_view {
    T* m_data;
    size_t m_size;

   public:
    /// @brief The element type, without const.
    using value_type = typename helpers::remove_const<T>::type;
    /// @brief The type of sizes and indexes.
    using size_type = size_t;
    /// @brief Signed distance between iterators.
    using difference_type = index_diff_t;
    /// @brief What an element is returned as.
    using reference = T&;
    /// @brief A pointer to an element.
    using pointer = T*;
    /// @brief The iterator type (a pointer).
    using iterator = T*;
    /// @brief The read-only iterator type (a pointer).
    using const_iterator = const T*;
    /// @brief Constructs an empty view.
    constexpr array_view() : m_data(nullptr), m_size(0) {}
    /// @brief Constructs a view of size elements starting at data.
    /// @param data the elements
    /// @param size the number of elements
    constexpr array_view(T* data, size_t size) : m_data(data), m_size(size) {}
    /// @brief Constructs a view of a whole array, taking its size from the array type.
    /// @param data the array
    /// @return the result
    template <size_t N>
    constexpr array_view(T (&data)[N]) : m_data(data), m_size(N) {}
    /// @brief Converts a mutable view to a read-only one.
    /// @param rhs the other operand
    template <typename U = T, typename = helpers::enable_if_t<helpers::is_const_v<U>>>
    constexpr array_view(const array_view<value_type>& rhs) : m_data(rhs.data()), m_size(rhs.size()) {}
    /// @brief The first element, or null when empty.
    /// @return the first element, or null when empty
    constexpr T* data() const { return m_data; }
    /// @brief The number of elements.
    /// @return the number of elements
    constexpr size_t size() const { return m_size; }
    /// @brief True if there are no elements.
    /// @return true if there are no elements
    constexpr bool empty() const { return m_size == 0; }
    /// @brief A pointer to the first element.
    /// @return a pointer to the first element
    constexpr T* begin() const { return m_data; }
    /// @brief A pointer one past the last element.
    /// @return a pointer one past the last element
    constexpr T* end() const { return m_data + m_size; }
    /// @brief A read-only pointer to the first element.
    /// @return a pointer to the first element
    constexpr const T* cbegin() const { return m_data; }
    /// @brief A read-only pointer one past the last element.
    /// @return a pointer one past the last element
    constexpr const T* cend() const { return m_data + m_size; }
    /// @brief The element at index. Not bounds checked.
    /// @param index the index
    /// @return the element at index
    constexpr T& operator[](size_t index) const { return m_data[index]; }
    /// @brief The first element. There has to be one.
    /// @return the first element
    constexpr T& front() const { return m_data[0]; }
    /// @brief The last element. There has to be one.
    /// @return the last element
    constexpr T& back() const { return m_data[m_size - 1]; }
    /// @brief count elements starting at offset, cut to what the view holds.
    /// @param offset the first element
    /// @param count the number of elements
    /// @return the subview
    constexpr array_view subview(size_t offset, size_t count = size_t(-1)) const {
        if (offset > m_size) offset = m_size;
        if (count > m_size - offset) count = m_size - offset;
        return array_view(m_data + offset, count);
    }
};

/// @brief A read-only view over a caller-owned array in flash (PROGMEM, where
/// GFX_HAS_PROGMEM is defined). Elements are read through pgmspace and
/// returned by value, by its iterators too, which aren't pointers. Where flash reads
/// like RAM, paths use array_view instead.
template <typename T, memory_space Space>
class progmem_array_view {
    static_assert(helpers::is_const_v<T>, "A PROGMEM view is read-only: use a const element type");
    progmem_address m_data;
    size_t m_size;
    struct reader final {
        progmem_address data;
        typename helpers::remove_const<T>::type operator()(size_t index) const { return helpers::progmem_load_at<typename helpers::remove_const<T>::type>(data, index_t(index)); }
    };

   public:
    /// @brief The element type, without const.
    using value_type = typename helpers::remove_const<T>::type;
    /// @brief The type of sizes and indexes.
    using size_type = size_t;
    /// @brief Signed distance between iterators.
    using difference_type = index_diff_t;
    /// @brief What an element is returned as: a value.
    using reference = value_type;
    /// @brief The iterator type. It reads each element out of flash.
    using iterator = index_iterator<reader>;
    /// @brief The same: it's read-only.
    using const_iterator = iterator;
    /// @brief Constructs an empty view.
    constexpr progmem_array_view() : m_data(), m_size(0) {}
    /// @brief Constructs a view of size elements at a flash address
    /// (GFX_PROGMEM_ADDRESS(array)), which reaches all of flash.
    /// @param data the elements
    /// @param size the number of elements
    constexpr progmem_array_view(progmem_address data, size_t size) : m_data(data), m_size(size) {}
    /// @brief Constructs a view of size elements starting at data, which is in
    /// PROGMEM. On an AVR with more than 64 KB of flash, a pointer only
    /// reaches the first 64 KB: use the progmem_address constructor.
    /// @param data the elements
    /// @param size the number of elements
    progmem_array_view(T* data, size_t size) : m_data(static_cast<const void*>(data)), m_size(size) {}
    /// @brief Constructs a view of a whole PROGMEM array, taking its size from the
    /// array type (first 64 KB only on a far AVR, as above).
    /// @param data the array, in flash
    /// @return the result
    template <size_t N>
    progmem_array_view(T (&data)[N]) : m_data(static_cast<const void*>(data)), m_size(N) {}
    /// @brief The flash address of the first element.
    /// @return the flash address of the first element
    constexpr progmem_address progmem_data() const { return m_data; }
    /// @brief The number of elements.
    /// @return the number of elements
    constexpr size_t size() const { return m_size; }
    /// @brief True if there are no elements.
    /// @return true if there are no elements
    constexpr bool empty() const { return m_size == 0; }
    /// @brief The element at index, read out of flash. Not bounds checked.
    /// @param index the index
    /// @return the element at index, read out of flash
    value_type operator[](size_t index) const { return helpers::progmem_load_at<value_type>(m_data, index_t(index)); }
    /// @brief The first element, read out of flash. There has to be one.
    /// @return the first element
    value_type front() const { return (*this)[0]; }
    /// @brief The last element, read out of flash. There has to be one.
    /// @return the last element
    value_type back() const { return (*this)[m_size - 1]; }
    /// @brief The first element.
    /// @return an iterator at the first element
    iterator begin() const { return iterator(reader{m_data}, 0); }
    /// @brief One past the last element.
    /// @return an iterator one past the last element
    iterator end() const { return iterator(reader{m_data}, m_size); }
    /// @brief The first element.
    /// @return an iterator at the first element
    iterator cbegin() const { return begin(); }
    /// @brief One past the last element.
    /// @return an iterator one past the last element
    iterator cend() const { return end(); }
    /// @brief count elements starting at offset, cut to what the view holds.
    /// @param offset the first element
    /// @param count the number of elements
    /// @return the subview
    constexpr progmem_array_view subview(size_t offset, size_t count = size_t(-1)) const {
        if (offset > m_size) offset = m_size;
        if (count > m_size - offset) count = m_size - offset;
        return progmem_array_view(m_data + index_t(offset) * index_t(sizeof(T)), count);
    }
};
}  // namespace gfx
namespace gfx {
namespace helpers {
// constructs an object in memory from an allocator: new (place{memory}) T(...).
// (<new> isn't there on every AVR toolchain)
struct place final {
    void* at;
};
}  // namespace helpers
}  // namespace gfx
/// @cond
inline void* operator new(size_t, gfx::helpers::place memory) noexcept { return memory.at; }
inline void operator delete(void*, gfx::helpers::place) noexcept {}
/// @endcond
#endif
