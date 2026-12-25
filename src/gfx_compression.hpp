#ifndef GFX_COMPRESSION_HPP
#define GFX_COMPRESSION_HPP
/// @file gfx_compression.hpp
/// What the compressed formats share, so there's one copy of it in flash: a
/// Huffman table (JPEG and DEFLATE now; Brotli's codes fit it too), a buffered
/// byte reader over a stream, and a streaming DEFLATE/zlib decompressor (PNG
/// now, WOFF later).
///
/// These are building blocks for decoders. Apps want gfx_image.hpp.
#include "gfx_core.hpp"
#include "gfx_memory.hpp"

/// The bits a Huffman code is looked up by in one step: each table's lookup is
/// 2 << GFX_HUFFMAN_BITS bytes. Longer codes take a short search. 4 to 12.
#ifndef GFX_HUFFMAN_BITS
#ifdef __AVR__
#define GFX_HUFFMAN_BITS 6
#else
#define GFX_HUFFMAN_BITS 9
#endif
#endif
/// The buffer the image decoders read a stream through, in bytes.
#ifndef GFX_STREAM_BUFFER_SIZE
#ifdef __AVR__
#define GFX_STREAM_BUFFER_SIZE 64
#else
#define GFX_STREAM_BUFFER_SIZE 512
#endif
#endif

namespace gfx {
namespace helpers {
static_assert(GFX_HUFFMAN_BITS >= 4 && GFX_HUFFMAN_BITS <= 12, "GFX_HUFFMAN_BITS must be 4 to 12");
constexpr size_t huffman_lookup_size = size_t(1) << GFX_HUFFMAN_BITS;

// A canonical Huffman code of up to 16 bits: the codes of each length are
// consecutive, in the order of its symbols. The memory for the symbols and the
// lookup is the owner's.
//
// JPEG reads its bits from the top of each byte and DEFLATE (and Brotli) from
// the bottom, but the codes are built the same way. Only the lookup's index
// differs, so one table and one search serve both.
class huffman_table final {
    const uint16_t* m_symbols;
    uint16_t* m_lookup;      // symbol << 4 | length; 0: a longer code, or none
    uint32_t m_limit[17];    // by length: the first 16-bit window past its codes
    uint16_t m_offset[17];   // by length: a code's symbol is at code + offset

   public:
    // counts[1..16]: how many codes of each length; symbols: theirs, shortest
    // first (below 4096). lookup has huffman_lookup_size entries. lsb_first:
    // the stream's bits come from the bottom of each byte. False if there are
    // more codes than their lengths allow.
    bool build(const uint16_t* counts, const uint16_t* symbols, uint16_t* lookup, bool lsb_first);
    // counts and symbols from a list of lengths, one for each symbol (0: unused)
    static void sort(const uint8_t* lengths, uint16_t count, uint16_t* out_counts, uint16_t* out_symbols);

    // The next symbol, or -1 if no code matches. Bits has
    //   uint32_t peek() const;       // the next GFX_HUFFMAN_BITS bits, as the lookup is indexed
    //   uint32_t window() const;     // the next 16 bits, the first of them on top
    //   void skip(unsigned bits);
    // and holds 16 bits (zeros past the end of its input).
    template <typename Bits>
    GFX_FORCE_INLINE int32_t decode(Bits& bits) const {
        const uint16_t e = m_lookup[bits.peek()];
        if (e != 0) {
            bits.skip(e & 15u);
            return e >> 4;
        }
        const uint32_t w = bits.window();
        for (unsigned n = GFX_HUFFMAN_BITS + 1; n <= 16; ++n) {
            if (w < m_limit[n]) {
                bits.skip(n);
                return m_symbols[uint16_t((w >> (16 - n)) + m_offset[n])];
            }
        }
        return -1;
    }
};

// Bytes from a stream through a buffer. Reading past the end gives zeros, and
// ok() false.
class byte_reader final {
    stream* m_stream;
    uint8_t* m_buffer;
    size_t m_size, m_at, m_filled;
    bool m_ok;
    bool fill() {
        m_at = 0;
        m_filled = m_ok ? m_stream->read(m_buffer, m_size) : 0;
        if (m_filled == 0) m_ok = false;
        return m_ok;
    }

   public:
    byte_reader(stream& source, uint8_t* buffer, size_t size) : m_stream(&source), m_buffer(buffer), m_size(size), m_at(0), m_filled(0), m_ok(true) {}
    bool ok() const { return m_ok; }
    GFX_FORCE_INLINE uint8_t u8() { return m_at < m_filled || fill() ? m_buffer[m_at++] : uint8_t(0); }
    uint16_t u16() {
        const uint16_t hi = u8();
        return uint16_t(hi << 8 | u8());
    }
    uint32_t u32() {
        const uint32_t hi = u16();
        return hi << 16 | u16();
    }
    void skip(uint32_t bytes) {
        const size_t here = m_filled - m_at;
        if (bytes <= here) {
            m_at += size_t(bytes);
            return;
        }
        m_at = m_filled = 0;
        (void)m_stream->seek((long long)(bytes - uint32_t(here)), io::seek_origin::current);
    }
    // where the next byte is in the stream, and going back to it
    uint32_t position() const { return uint32_t(m_stream->seek(0, io::seek_origin::current)) - uint32_t(m_filled - m_at); }
    bool seek(uint32_t position) {
        m_at = m_filled = 0;
        m_ok = m_ok && m_stream->seek((long long)(position)) == position;
        return m_ok;
    }
    // up to limit bytes, straight from the buffer; 0 at the end of the stream
    size_t take(uint32_t limit, const uint8_t** out) {
        if (m_at >= m_filled && !fill()) return 0;
        size_t n = m_filled - m_at;
        if (n > limit) n = size_t(limit);
        *out = m_buffer + m_at;
        m_at += n;
        return n;
    }
};

// Decompresses DEFLATE, in a zlib wrapper or bare, a piece at a time: read()
// stops wherever the caller's buffer does. It holds its tables and a window of
// the last output: what the zlib header asks for (32 KB at most), or less when
// the output is known to be shorter. The Adler-32 at the end isn't checked.
class inflate_reader final {
   public:
    // gives the next piece of input, and its size: 0 when there's no more
    using source_type = size_t (*)(void* state, const uint8_t** out_data);

   private:
    struct tables;
    struct bit_reader final {
        source_type more;
        void* state;
        const uint8_t* data;
        size_t left;
        uint32_t hold;
        uint8_t count;
        uint8_t past;  // zero bytes made up past the end
        uint8_t next();
        GFX_FORCE_INLINE void need() {
            while (count <= 24) {
                hold |= uint32_t(left != 0 ? (--left, *data++) : next()) << count;
                count = uint8_t(count + 8);
            }
        }
        bool overran() const { return past != 0 && unsigned(past) * 8u > count; }
        GFX_FORCE_INLINE uint32_t peek() const { return hold & uint32_t(huffman_lookup_size - 1); }
        uint32_t window() const;
        GFX_FORCE_INLINE void skip(unsigned n) {
            hold >>= n;
            count = uint8_t(count - n);
        }
        GFX_FORCE_INLINE uint32_t bits(unsigned n) {
            const uint32_t v = hold & ((uint32_t(1) << n) - 1u);
            skip(n);
            return v;
        }
    };
    enum struct step : uint8_t { header, stored, codes, done };

    allocator* m_alloc;
    tables* m_tables;
    uint8_t* m_window;
    uint32_t m_window_size;
    uint32_t m_at;       // in the window
    uint32_t m_held;     // how much of the window has been written
    uint32_t m_pending;  // left of a stored block, or of a match
    uint32_t m_distance;
    bit_reader m_bits;
    step m_step;
    bool m_last;

    size_t block_size() const;
    gfx_result next_block();
    gfx_result read_codes();

   public:
    inflate_reader();
    inflate_reader(const inflate_reader&) = delete;
    inflate_reader& operator=(const inflate_reader&) = delete;
    ~inflate_reader() { end(); }
    // starts on a new input. max_output: the most that will be read (0: not known)
    gfx_result begin(source_type more, void* state, allocator& alloc, uint32_t max_output = 0, bool zlib = true);
    // the next size bytes. invalid_format if the data ends first, or is damaged
    gfx_result read(uint8_t* out_coverage, size_t size);
    // true once every byte has been read
    bool finished() const { return m_step == step::done; }
    // gives back its memory
    void end();
};
}  // namespace helpers
}  // namespace gfx
#endif  // GFX_COMPRESSION_HPP
