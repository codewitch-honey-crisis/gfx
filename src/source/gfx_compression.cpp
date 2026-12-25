#include <string.h>

#include <gfx_compression.hpp>
namespace gfx {
namespace helpers {
namespace {
uint32_t reverse16(uint32_t v) {
    v = ((v >> 1) & 0x5555u) | ((v & 0x5555u) << 1);
    v = ((v >> 2) & 0x3333u) | ((v & 0x3333u) << 2);
    v = ((v >> 4) & 0x0F0Fu) | ((v & 0x0F0Fu) << 4);
    return ((v >> 8) & 0x00FFu) | ((v & 0x00FFu) << 8);
}
// DEFLATE's lengths and distances follow rules, so they need no tables: the
// first few are themselves, then each doubling is split in 4 (or in 2)
uint32_t length_of(uint32_t code, unsigned* extra) {  // code 0..28
    if (code < 8 || code == 28) {
        *extra = 0;
        return code == 28 ? 258 : code + 3;
    }
    *extra = unsigned(code >> 2) - 1;
    return ((4 + (code & 3)) << *extra) + 3;
}
uint32_t distance_of(uint32_t code, unsigned* extra) {  // code 0..29
    if (code < 4) {
        *extra = 0;
        return code + 1;
    }
    *extra = unsigned(code >> 1) - 1;
    return ((2 + (code & 1)) << *extra) + 1;
}
}  // namespace

// ---- the Huffman table ----

void huffman_table::sort(const uint8_t* lengths, uint16_t count, uint16_t* out_counts, uint16_t* out_symbols) {
    uint16_t at[17];
    for (int i = 0; i <= 16; ++i) out_counts[i] = 0;
    for (uint16_t i = 0; i < count; ++i) ++out_counts[lengths[i]];
    out_counts[0] = 0;
    at[0] = at[1] = 0;
    for (int i = 2; i <= 16; ++i) at[i] = uint16_t(at[i - 1] + out_counts[i - 1]);
    for (uint16_t i = 0; i < count; ++i) {
        if (lengths[i] != 0) out_symbols[at[lengths[i]]++] = i;
    }
}
bool huffman_table::build(const uint16_t* counts, const uint16_t* symbols, uint16_t* lookup, bool lsb_first) {
    m_symbols = symbols;
    m_lookup = lookup;
    memset(lookup, 0, huffman_lookup_size * sizeof(uint16_t));
    m_limit[0] = 0;
    m_offset[0] = 0;
    uint32_t code = 0;
    uint16_t index = 0;
    for (unsigned n = 1; n <= 16; ++n) {
        code <<= 1;
        m_offset[n] = uint16_t(index - code);
        if (code + counts[n] > (uint32_t(1) << n)) return false;
        for (uint16_t i = 0; i < counts[n]; ++i, ++code, ++index) {
            if (n > GFX_HUFFMAN_BITS) continue;
            const uint16_t e = uint16_t(unsigned(symbols[index]) << 4 | n);
            const uint32_t top = code << (16 - n);
            // every index that starts with the code
            if (lsb_first) {
                for (size_t k = size_t(reverse16(top)); k < huffman_lookup_size; k += size_t(1) << n) lookup[k] = e;
            } else {
                size_t k = size_t(top >> (16 - GFX_HUFFMAN_BITS));
                for (const size_t past = k + (size_t(1) << (GFX_HUFFMAN_BITS - n)); k < past; ++k) lookup[k] = e;
            }
        }
        m_limit[n] = code << (16 - n);
    }
    return true;
}

// ---- inflate ----

struct inflate_reader::tables final {
    huffman_table lengths, distances;
    uint16_t length_lookup[huffman_lookup_size], distance_lookup[huffman_lookup_size];
    uint16_t length_symbols[288], distance_symbols[32];
    uint8_t code_lengths[320];
};
uint8_t inflate_reader::bit_reader::next() {
    if (past == 0) {
        left = more(state, &data);
        if (left != 0) {
            --left;
            return *data++;
        }
    }
    if (past < 255) ++past;
    return 0;
}
uint32_t inflate_reader::bit_reader::window() const { return reverse16(hold & 0xFFFFu); }

inflate_reader::inflate_reader()
    : m_alloc(nullptr), m_tables(nullptr), m_window(nullptr), m_window_size(0), m_at(0), m_held(0), m_pending(0), m_distance(0), m_bits(), m_step(step::done), m_last(true) {}
size_t inflate_reader::block_size() const { return sizeof(tables) + size_t(m_window_size); }
void inflate_reader::end() {
    if (m_tables != nullptr) m_alloc->deallocate(m_alloc->state, m_tables, block_size());
    m_tables = nullptr;
    m_step = step::done;
}
gfx_result inflate_reader::begin(source_type more, void* state, allocator& alloc, uint32_t max_output, bool zlib) {
    end();
    m_alloc = &alloc;
    m_bits = bit_reader{more, state, nullptr, 0, 0, 0, 0};
    m_window_size = 32768;
    if (zlib) {
        m_bits.need();
        const uint32_t cmf = m_bits.bits(8), flags = m_bits.bits(8);
        // (bit 5 of the flags is a preset dictionary, which no format here has)
        if ((cmf & 15u) != 8 || (cmf >> 4) > 7 || (cmf << 8 | flags) % 31u != 0 || (flags & 32u) != 0) return gfx_result::invalid_format;
        m_window_size = uint32_t(256) << (cmf >> 4);
    }
    // nothing reaches back further than the output is long
    if (max_output != 0) {
        while (m_window_size > 256 && m_window_size / 2 >= max_output) m_window_size /= 2;
    }
    m_tables = static_cast<tables*>(alloc.allocate(alloc.state, block_size(), alignof(tables)));
    if (m_tables == nullptr) return gfx_result::out_of_memory;
    m_window = reinterpret_cast<uint8_t*>(m_tables + 1);
    m_at = m_held = m_pending = 0;
    m_step = step::header;
    m_last = false;
    return gfx_result::success;
}
gfx_result inflate_reader::read_codes() {
    tables& t = *m_tables;
    uint16_t counts[17];
    m_bits.need();
    const uint16_t literals = uint16_t(m_bits.bits(5) + 257), distances = uint16_t(m_bits.bits(5) + 1), lengths = uint16_t(m_bits.bits(4) + 4);
    if (literals > 286) return gfx_result::invalid_format;
    // the lengths of the codes for the lengths, in this order: 16 17 18 0 8 7
    // 9 6 10 5 11 4 12 3 13 2 14 1 15
    memset(t.code_lengths, 0, 19);
    for (unsigned i = 0; i < lengths; ++i) {
        m_bits.need();
        const unsigned at = i < 3 ? 16 + i : i == 3 ? 0 : (i & 1) != 0 ? 7 - (i - 5) / 2 : 8 + (i - 4) / 2;
        t.code_lengths[at] = uint8_t(m_bits.bits(3));
    }
    huffman_table::sort(t.code_lengths, 19, counts, t.length_symbols);
    if (!t.lengths.build(counts, t.length_symbols, t.length_lookup, true)) return gfx_result::invalid_format;
    const unsigned total = unsigned(literals) + distances;
    for (unsigned n = 0; n < total;) {
        m_bits.need();
        const int32_t s = t.lengths.decode(m_bits);
        if (s < 0 || m_bits.overran()) return gfx_result::invalid_format;
        if (s < 16) {
            t.code_lengths[n++] = uint8_t(s);
            continue;
        }
        if (s == 16 && n == 0) return gfx_result::invalid_format;
        const uint8_t value = s == 16 ? t.code_lengths[n - 1] : uint8_t(0);
        unsigned run = unsigned(s == 16 ? 3 + m_bits.bits(2) : s == 17 ? 3 + m_bits.bits(3) : 11 + m_bits.bits(7));
        if (n + run > total) return gfx_result::invalid_format;
        while (run-- != 0) t.code_lengths[n++] = value;
    }
    huffman_table::sort(t.code_lengths, literals, counts, t.length_symbols);
    if (!t.lengths.build(counts, t.length_symbols, t.length_lookup, true)) return gfx_result::invalid_format;
    huffman_table::sort(t.code_lengths + literals, distances, counts, t.distance_symbols);
    return t.distances.build(counts, t.distance_symbols, t.distance_lookup, true) ? gfx_result::success : gfx_result::invalid_format;
}
gfx_result inflate_reader::next_block() {
    if (m_last) {
        m_step = step::done;
        return gfx_result::success;
    }
    m_bits.need();
    m_last = m_bits.bits(1) != 0;
    const uint32_t type = m_bits.bits(2);
    if (type == 0) {
        m_bits.skip(m_bits.count & 7u);
        m_bits.need();
        const uint32_t size = m_bits.bits(16);
        m_bits.need();
        if ((m_bits.bits(16) ^ size) != 0xFFFFu) return gfx_result::invalid_format;
        m_pending = size;
        m_step = step::stored;
    } else if (type == 1) {
        tables& t = *m_tables;
        uint16_t counts[17];
        memset(t.code_lengths, 8, 144);
        memset(t.code_lengths + 144, 9, 112);
        memset(t.code_lengths + 256, 7, 24);
        memset(t.code_lengths + 280, 8, 8);
        memset(t.code_lengths + 288, 5, 32);
        huffman_table::sort(t.code_lengths, 288, counts, t.length_symbols);
        (void)t.lengths.build(counts, t.length_symbols, t.length_lookup, true);
        huffman_table::sort(t.code_lengths + 288, 32, counts, t.distance_symbols);
        (void)t.distances.build(counts, t.distance_symbols, t.distance_lookup, true);
        m_step = step::codes;
    } else if (type == 2) {
        const gfx_result r = read_codes();
        if (r != gfx_result::success) return r;
        m_step = step::codes;
    } else {
        return gfx_result::invalid_format;
    }
    return m_bits.overran() ? gfx_result::invalid_format : gfx_result::success;
}
gfx_result inflate_reader::read(uint8_t* out_coverage, size_t size) {
    if (m_tables == nullptr) return gfx_result::invalid_state;
    uint8_t* const end = out_coverage + size;
    uint8_t* const window = m_window;
    const uint32_t mask = m_window_size - 1;
    // (locals, so the loop below keeps them in registers)
    bit_reader b = m_bits;
    uint32_t at = m_at, held = m_held;
    gfx_result result = gfx_result::success;
    while (out_coverage < end) {
        if (m_step == step::codes) {
            if (m_pending != 0) {
                // a match, or what the last read() left of one
                uint32_t n = uint32_t(end - out_coverage) < m_pending ? uint32_t(end - out_coverage) : m_pending;
                m_pending -= n;
                held += n;
                for (uint32_t from = at - m_distance; n != 0; --n, ++from, ++at) *out_coverage++ = window[at & mask] = window[from & mask];
                continue;
            }
            b.need();
            const int32_t s = m_tables->lengths.decode(b);
            if (s < 0 || b.overran()) {
                result = gfx_result::invalid_format;
                break;
            }
            if (s < 256) {
                *out_coverage++ = window[at++ & mask] = uint8_t(s);
                ++held;
                continue;
            }
            if (s == 256) {
                m_step = step::header;
                continue;
            }
            unsigned extra;
            if (s > 285) {
                result = gfx_result::invalid_format;
                break;
            }
            b.need();
            const uint32_t length = length_of(uint32_t(s) - 257u, &extra);
            m_pending = length + b.bits(extra);
            b.need();
            const int32_t d = m_tables->distances.decode(b);
            if (d < 0 || d > 29) {
                result = gfx_result::invalid_format;
                break;
            }
            b.need();
            const uint32_t distance = distance_of(uint32_t(d), &extra);
            m_distance = distance + b.bits(extra);
            // before the start, or past the window?
            if (m_distance > held || m_distance > m_window_size) {
                result = gfx_result::invalid_format;
                break;
            }
        } else if (m_step == step::stored) {
            if (m_pending == 0) {
                m_step = step::header;
                continue;
            }
            b.need();
            *out_coverage++ = window[at++ & mask] = uint8_t(b.bits(8));
            ++held;
            --m_pending;
            if (b.overran()) {
                result = gfx_result::invalid_format;
                break;
            }
        } else if (m_step == step::header) {
            m_bits = b;
            result = next_block();
            b = m_bits;
            if (result != gfx_result::success) break;
        } else {
            result = gfx_result::invalid_format;  // it ended early
            break;
        }
    }
    m_bits = b;
    m_at = at;
    // (past the window's size it only has to stay there)
    m_held = held > uint32_t(0x40000000) ? uint32_t(0x40000000) : held;
    return result;
}
}  // namespace helpers
}  // namespace gfx
