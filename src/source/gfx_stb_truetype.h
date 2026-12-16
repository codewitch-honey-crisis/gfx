// Private header: the one configuration of stb_truetype used by GFX.
//
// stb_truetype is compiled exactly once, in gfx_tt_font.cpp (which defines
// GFX_STBTT_IMPLEMENTATION before including this), inside namespace gfx so it
// cannot clash with a copy the application links itself. plutovg-font.cpp
// includes this header for the declarations only. (Previously each of those
// two files compiled its own private copy.)
//
// Font data is read through stbtt_stream_cache: stb_truetype reads the font a
// few bytes at a time, and each of those reads used to be a virtual seek plus
// a virtual read on the gfx::stream. The cache serves them from four 32-byte
// blocks instead, and only goes to the stream on a miss. A cache must stay
// alive, at the same address, for as long as the stbtt_fontinfo that uses it.
#ifndef HTCW_GFX_STB_TRUETYPE_H
#define HTCW_GFX_STB_TRUETYPE_H
#include <gfx_core.hpp>
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace gfx {
struct stbtt_stream_cache final {
    static constexpr const unsigned block_bits = 6;
    static constexpr const unsigned block_size = 1u << block_bits;
    static constexpr const unsigned blocks = 4;
    stream* stm;
    long pos;  // current position set by STBTT_STREAM_SEEK
    long tag[blocks];
    uint8_t len[blocks];
    uint8_t data[blocks][block_size];
    inline void init(stream* s) {
        stm = s;
        pos = 0;
        for (unsigned i = 0; i < blocks; ++i) {
            tag[i] = -1;
            len[i] = 0;
        }
    }
    void fill(unsigned slot, long blk) {
        size_t got = 0;
        if (stm != nullptr) {
            stm->seek((long long)(blk << block_bits));
            got = stm->read(data[slot], block_size);
        }
        len[slot] = (uint8_t)got;
        tag[slot] = blk;
    }
    // one byte at offset off; past the end of the stream reads as 0
    GFX_FORCE_INLINE uint8_t get8(long off) {
        const long blk = off >> block_bits;
        const unsigned slot = (unsigned)blk & (blocks - 1);
        if (tag[slot] != blk) fill(slot, blk);
        const unsigned o = (unsigned)(off & (block_size - 1));
        return o < len[slot] ? data[slot][o] : (uint8_t)0;
    }
    // n bytes at offset off
    GFX_FORCE_INLINE void read(long off, uint8_t* dst, size_t n) {
        for (size_t i = 0; i < n; ++i) dst[i] = get8(off + (long)i);
    }
};
}  // namespace gfx

#define STBTT_STREAM_TYPE ::gfx::stbtt_stream_cache*
#define STBTT_STREAM_SEEK(s, x) do { (s)->pos = (long)(x); } while (0);
#define STBTT_STREAM_READ(s, x, y) do { (s)->read((s)->pos, (uint8_t*)(x), (size_t)(y)); (s)->pos += (long)(y); } while (0);
#define STBTT_HEAP_FACTOR_SIZE_32 50
#define STBTT_HEAP_FACTOR_SIZE_128 20
#define STBTT_HEAP_FACTOR_SIZE_DEFAULT 10
#define STBTT_malloc(x, u) ((void)(u), malloc(x))
#define STBTT_free(x, u) ((void)(u), free(x))
// single precision versions. Every argument stb passes to these is a float
// expression, so the results are identical to the double versions; they just
// avoid double precision library calls on MCUs with a single precision FPU.
#define STBTT_ifloor(x) ((int)floorf(x))
#define STBTT_iceil(x) ((int)ceilf(x))
#define STBTT_sqrt(x) sqrtf(x)
#define STBTT_pow(x, y) pow(x, y)  // (only used by the SDF code, which GFX does not call)
#define STBTT_fabs(x) fabsf(x)

#ifdef GFX_STBTT_IMPLEMENTATION
#define STB_TRUETYPE_IMPLEMENTATION
#endif
namespace gfx {
#include "stb_truetype.h"
}  // namespace gfx
#endif  // HTCW_GFX_STB_TRUETYPE_H
