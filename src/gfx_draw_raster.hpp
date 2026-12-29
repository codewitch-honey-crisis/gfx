#ifndef GFX_DRAW_RASTER_HPP
#define GFX_DRAW_RASTER_HPP
/// @file gfx_draw_raster.hpp
/// The anti-aliased scanline rasterizer that every anti-aliased draw sits on.
///
/// Edges come from an *edge source* in 24.8 fixed point (256 units per
/// pixel; integer coordinates are pixel corners). The rasterizer turns them
/// into per-pixel coverage with area/cover cells, applies the fill rule, and
/// hands the result to a span renderer as runs: fully covered runs as one
/// alpha, edge pixels as a coverage array.
///
/// An edge source is any type with:
///   bool bounds(srect16* out_bounds) const;      // pixels any edge may touch (inclusive); false if empty
///   template <typename Sink>
///   void edges(Sink& sink) const;         // sink.line(x0, y0, x1, y1) for every edge, 24.8;
///                                         // stop early when line() returns false
///   uint32_t cells_estimate() const;      // optional: an upper bound on the cells the edges
///                                         // touch (sum of |dx| and |dy| in pixels, plus 2 per
///                                         // edge); without it the edges are walked once to count
/// Contours must be closed (the last point joined back to the first), and
/// edges(sink) must produce the same edges every time it is called: the
/// rasterizer walks them once per band.
///
/// A sink may also have void band(int32_t* top, int32_t* bottom) const (24.8;
/// helpers::has_band_v tells): the rows it is collecting. Edges wholly above
/// top or below bottom add nothing, so a source may skip work for them (a
/// curve there needn't be cut into lines), as long as what it does emit for
/// the rows inside is the same every time.
///
/// Memory: cells live in a draw_cache, or in a GFX_DRAW_CACHE_STACK_SIZE stack
/// buffer when there is none. When they don't fit, the shape is drawn in
/// horizontal bands, and a single row that still doesn't fit is split into
/// tiles. Each edge's crossing with each row and column boundary is an exact
/// function of the edge alone, so banded, tiled and one-pass renders write
/// identical pixels.
///
/// All math is 32-bit integer per cell and per row. Coordinates must lie in
/// [-32768, 32768) pixels.
#include "gfx_draw_cache.hpp"
#include "gfx_draw_common.hpp"
#include "gfx_math.hpp"
#include "gfx_matrix.hpp"

namespace gfx {
namespace helpers {
// subpixel units per pixel (24.8)
constexpr int raster_shift = 8;
constexpr int32_t raster_one = 256;
constexpr uint16_t raster_none = 0xFFFFu;

// one pixel's accumulated edge contributions
struct raster_cell {
    // sum of dy (signed, in subpixels) of the edge pieces in this pixel
    int32_t cover;
    // sum of (fx_in + fx_out) * dy: twice the area to the left of the pieces
    int32_t area;
    // the pixel column
    int16_t x;
    // the next cell in the row (sorted by x), or raster_none
    uint16_t next;
};

// Splits one row's piece of an edge (xa, fya) to (xb, fyb) (fy within the
// row, 0..256) into cells, calling acc.add(x, ey, cover, area) for each, within
// the columns m_x1..m_x2 (m_left, m_right their outer edges, 24.8): pieces left
// of them add cover to m_x1, pieces right of them are dropped. Shared by the
// banded cells and the dense rows, so both produce the same values.
// Not inlined by default: its 32-bit math is several KB on an 8-bit part and
// it has three callers per sink type. Define GFX_RASTER_INLINE_SPLIT where flash
// is plentiful for about 5-10% on thin shapes.
#ifdef GFX_RASTER_INLINE_SPLIT
#define GFX_RASTER_SPLIT_INLINE GFX_FORCE_INLINE
#else
#define GFX_RASTER_SPLIT_INLINE
#endif
template <typename Acc>
GFX_RASTER_SPLIT_INLINE void raster_split_row(Acc& acc, int32_t m_left, int32_t m_right, int32_t m_x1, int32_t m_x2, int32_t ey, int32_t xa, int32_t fya, int32_t xb,
                                   int32_t fyb, int32_t dir) {
    if (xa >= m_right && xb >= m_right) return;
    const int32_t dy = fyb - fya;
    if (xa <= m_left && xb <= m_left) {
        acc.add(m_x1, ey, dy * dir, 0);
        return;
    }
    if (xa == xb) {
        // vertical, inside the tile
        const int32_t ex = xa >> raster_shift;
        const int32_t fx = xa - ex * raster_one;
        acc.add(ex, ey, dy * dir, 2 * fx * dy * dir);
        return;
    }
    if (xa < xb) {
        const uint32_t adx = uint32_t(xb - xa);
        int32_t c = xa >> raster_shift;
        int32_t last = (xb - 1) >> raster_shift;
        if (c == last) {
            // one cell (can't cross the tile's edges: those are cell boundaries)
            const int32_t base = c * raster_one;
            acc.add(c, ey, dy * dir, (xa - base + xb - base) * dy * dir);
            return;
        }
        // y where the edge crosses boundary b: fya + floor((b - xa) * dy / adx)
        int32_t fx = xa - c * raster_one;  // where the piece enters its cell
        int32_t fy = fya;
        int32_t b = (c + 1) * raster_one;  // the next boundary
        uint32_t num = uint32_t(b - xa) * uint32_t(dy);
        if (xa < m_left) {
            // jump to the tile's left edge: the part before it is cover only
            b = m_left;
            num = uint32_t(b - xa) * uint32_t(dy);
            const int32_t y = fya + int32_t(num / adx);
            acc.add(m_x1, ey, (y - fya) * dir, 0);
            c = m_x1;
            fx = 0;
            fy = y;
            b += raster_one;
            num = uint32_t(b - xa) * uint32_t(dy);
        }
        uint32_t q = num / adx, rem = num % adx;
        const uint32_t step = uint32_t(raster_one) * uint32_t(dy);
        const uint32_t sq = step / adx, sr = step % adx;
        const bool clipped = last > m_x2;
        if (clipped) last = m_x2;
        // every cell but the last ends at boundary b
        while (c < last) {
            const int32_t y = fya + int32_t(q);
            acc.add(c, ey, (y - fy) * dir, (fx + raster_one) * (y - fy) * dir);
            fy = y;
            fx = 0;
            ++c;
            q += sq;
            rem += sr;
            if (rem >= adx) {
                rem -= adx;
                ++q;
            }
        }
        if (clipped) {
            // the last kept cell ends at the tile's right edge
            const int32_t y = fya + int32_t(q);
            acc.add(c, ey, (y - fy) * dir, (fx + raster_one) * (y - fy) * dir);
        } else {
            acc.add(c, ey, (fyb - fy) * dir, (fx + xb - c * raster_one) * (fyb - fy) * dir);
        }
        return;
    }
    // moving left: cells from floor((xa - 1) / 256) down to floor(xb / 256)
    const uint32_t adx = uint32_t(xa - xb);
    int32_t c = (xa - 1) >> raster_shift;
    int32_t last = xb >> raster_shift;
    if (c == last) {
        const int32_t base = c * raster_one;
        acc.add(c, ey, dy * dir, (xa - base + xb - base) * dy * dir);
        return;
    }
    int32_t fx = xa - c * raster_one;  // where the piece enters its cell (from the right)
    int32_t fy = fya;
    int32_t b = c * raster_one;  // the next boundary, on the cell's left
    if (xa > m_right) {
        // jump to the tile's right edge; the part beyond it is dropped
        b = m_right;
        const uint32_t n = uint32_t(xa - b) * uint32_t(dy);
        fy = fya + int32_t(n / adx);
        c = m_x2;
        fx = raster_one;
        b = c * raster_one;
    }
    const uint32_t num = uint32_t(xa - b) * uint32_t(dy);
    uint32_t q = num / adx, rem = num % adx;
    const uint32_t step = uint32_t(raster_one) * uint32_t(dy);
    const uint32_t sq = step / adx, sr = step % adx;
    const bool clipped = last < m_x1;
    if (clipped) last = m_x1;
    while (c > last) {
        const int32_t y = fya + int32_t(q);
        acc.add(c, ey, (y - fy) * dir, fx * (y - fy) * dir);
        fy = y;
        fx = raster_one;
        --c;
        q += sq;
        rem += sr;
        if (rem >= adx) {
            rem -= adx;
            ++q;
        }
    }
    if (clipped) {
        // cell m_x1 down to the tile's left edge, then the rest is cover only
        const int32_t y = fya + int32_t(q);
        acc.add(c, ey, (y - fy) * dir, fx * (y - fy) * dir);
        acc.add(m_x1, ey, (fyb - y) * dir, 0);
    } else {
        acc.add(c, ey, (fyb - fy) * dir, (fx + xb - c * raster_one) * (fyb - fy) * dir);
    }
}

// GFX_RASTER_SMALL: smaller and slower rasterizer code, for flash: no inline
// fast paths for pieces in one or two columns, and the edge list sorted by
// a shell sort rather than a counting sort. On by default on AVR, where those
// are about 26 KB; GFX_RASTER_NO_SMALL turns it off.
#if !defined(GFX_RASTER_SMALL) && defined(__AVR__) && !defined(GFX_RASTER_NO_SMALL)
#define GFX_RASTER_SMALL
#endif
// true for an accumulator of several rows, with row_of(row): a row's own
template <typename T, typename = void>
struct raster_has_rows {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool raster_has_rows_v = raster_has_rows<T>::value;
template <typename T>
struct raster_has_rows<T, enable_if_t<T::has_rows>> {
    static constexpr bool value = true;
};
// raster_split_row() with the common cases inline: a piece within one or
// two columns of the tile (most of a thin or steep shape's pieces) is one or
// two adds, with the values raster_split_row() gives them; anything else
// goes there.
template <typename Acc>
GFX_FORCE_INLINE void raster_split_piece(Acc& acc, int32_t m_left, int32_t m_right, int32_t m_x1, int32_t m_x2, int32_t ey, int32_t xa, int32_t fya, int32_t xb,
                                         int32_t fyb, int32_t dir) {
    if constexpr (raster_has_rows_v<Acc>) {
        // a band of rows: its row's, so that one copy of the splitting does for both
        auto one = acc.row_of(ey);
        raster_split_piece(one, m_left, m_right, m_x1, m_x2, ey, xa, fya, xb, fyb, dir);
    } else {  // (an else, not a return: MSVC's C4702)
#ifndef GFX_RASTER_SMALL
    const int32_t lo = xa < xb ? xa : xb, hi = xa < xb ? xb : xa;
    // the column, and its left edge (floor, for negative coordinates too)
    const int32_t c = lo >> raster_shift;
    const int32_t base = c * raster_one;
    // hi within the column; the column within the tile (m_left and m_right
    // are column edges, so base < m_right puts hi at or left of it)
    if (lo >= m_left) {
        const int32_t span = hi - base;
        if (span <= raster_one && base < m_right) {
            const int32_t dy = (fyb - fya) * dir;
            acc.add(c, ey, dy, (xa + xb - 2 * base) * dy);
            return;
        }
        if (span <= 2 * raster_one && base + raster_one < m_right) {
            // two columns, split at the boundary between them: the y there is
            // raster_split_row()'s first quotient, (b - x_start) * dy / adx
            const int32_t b = base + raster_one;
            const uint32_t adx = uint32_t(hi - lo);
            const int32_t y = fya + int32_t((uint32_t(xa < xb ? b - xa : xa - b) * uint32_t(fyb - fya)) / adx);
            const int32_t d0 = (y - fya) * dir, d1 = (fyb - y) * dir;
            if (xa < xb) {
                acc.add(c, ey, d0, (xa - base + raster_one) * d0);
                acc.add(c + 1, ey, d1, (xb - b) * d1);
            } else {
                acc.add(c + 1, ey, d0, (xa - b) * d0);
                acc.add(c, ey, d1, (raster_one + xb - base) * d1);
            }
            return;
        }
    }
#endif
    raster_split_row(acc, m_left, m_right, m_x1, m_x2, ey, xa, fya, xb, fyb, dir);
    }
}


// q, rem: adx * d = q * dy + rem, exactly, for an edge's crossing d
// subpixels below its start (d <= dy). 32-bit unless the coordinates are far
// outside the int16 range (a wild transform).
inline void raster_jump(uint32_t adx, uint32_t d, uint32_t dy, uint32_t* q, uint32_t* rem) {
    if (d <= 0xFFFFu && adx <= 0xFFFFu) {
        const uint32_t n = adx * d;
        *q = n / dy;
        *rem = n % dy;
    } else if (adx < (uint32_t(1) << 27) && dy <= (uint32_t(1) << 27)) {
        // long division of adx * d by dy, 4 bits of d at a time, all 32-bit:
        // rem < dy <= 2^27 and adx < 2^27, so rem * 16 + adx * 15 < 2^32;
        // q <= adx since d <= dy (no 64-bit math on the Xtensa or Cortex-M0
        // path; int16 coordinates are < 2^24)
        uint32_t qq = 0, r = 0;
        for (int sh = 28; sh >= 0; sh -= 4) {
            r = r * 16u + adx * ((d >> sh) & 15u);
            const uint32_t t = r / dy;
            qq = qq * 16u + t;
            r -= t * dy;
        }
        *q = qq;
        *rem = r;
    } else {
        const uint64_t n = uint64_t(adx) * d;
        *q = uint32_t(n / dy);
        *rem = uint32_t(n % dy);
    }
}

// Splits an edge (24.8) into the cells of the band of rows m_y0 ..
// m_y0 + m_h - 1 and columns m_x1..m_x2 (m_left, m_right their outer edges),
// calling acc.add(x, row, cover, area): the band entry and row stepping the
// banded cells and the dense bands share. false once acc.ok() is false.
template <typename Acc>
bool raster_split_line(Acc& acc, int32_t m_y0, int32_t m_h, int32_t m_left, int32_t m_right, int32_t m_x1, int32_t m_x2, int32_t x0, int32_t y0, int32_t x1,
                   int32_t y1) {
if (!acc.ok()) return false;
if (y0 == y1) return true;
    int32_t dir = 1;
    if (y0 > y1) {
        int32_t t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        dir = -1;
    }
    const int32_t top = int32_t(m_y0) * raster_one, bottom = (int32_t(m_y0) + m_h) * raster_one;
    if (y1 <= top || y0 >= bottom) return true;
    if (x0 >= m_right && x1 >= m_right) return true;
    int32_t first = y0 >> raster_shift, final_row = (y1 - 1) >> raster_shift;
    const int32_t band_last = int32_t(m_y0) + m_h - 1;
    if (final_row > band_last) final_row = band_last;
    if (x0 <= m_left && x1 <= m_left) {
        // wholly left of the tile: cover for its first column, row by row
        if (first < m_y0) first = m_y0;
        for (int32_t r = first; r <= final_row; ++r) {
            const int32_t rt = r * raster_one;
            const int32_t a = y0 > rt ? y0 : rt;
            const int32_t b = y1 < rt + raster_one ? y1 : rt + raster_one;
            acc.add(m_x1, r, (b - a) * dir, 0);
        }
        return acc.ok();
    }
    const int32_t dy = y1 - y0;
    const int32_t last_row = (y1 - 1) >> raster_shift;
    // x where the edge crosses row boundary Y: x0 + sx * floor(adx * (Y - y0) / dy)
    const int32_t dx = x1 - x0;
    const uint32_t adx = uint32_t(dx < 0 ? -dx : dx);
    const int32_t sx = dx < 0 ? -1 : 1;
    int32_t ya = y0, xa = x0;
    // q, rem: adx * (Y - y0) = q * dy + rem, for Y the boundary below row r
    // (not needed for an edge within one row)
    uint32_t q = 0, rem = 0, sq = 0, sr = 0;
    if (first != last_row) {
        // one row step (256 subpixels) of x: adx * 256 < 2^32
        const uint32_t step = adx * uint32_t(raster_one);
        sq = step / uint32_t(dy);
        sr = step % uint32_t(dy);
        if (first < m_y0) {
            // starts above the band: jump to the band's top (64-bit only for a
            // jump of more than 256 rows on a long edge)
            first = m_y0;
            raster_jump(adx, uint32_t(top - y0), uint32_t(dy), &q, &rem);
            ya = top;
            xa = x0 + sx * int32_t(q);
            q += sq;
            rem += sr;
            if (rem >= uint32_t(dy)) {
                rem -= uint32_t(dy);
                ++q;
            }
        } else {
            // the first boundary is 1..256 subpixels below y0
            const uint32_t n = adx * uint32_t((first + 1) * raster_one - y0);
            q = n / uint32_t(dy);
            rem = n % uint32_t(dy);
        }
    }
    int32_t r = first;
    for (;;) {
        // one call site: this is inlined where flash allows
        const int32_t rt = r * raster_one;
        const bool end = r == last_row;
        const int32_t xb = end ? x1 : x0 + sx * int32_t(q);
        raster_split_piece(acc, m_left, m_right, m_x1, m_x2, r, xa, ya - rt, xb, end ? y1 - rt : raster_one, dir);
        if (end || r == final_row || !acc.ok()) break;
        xa = xb;
        ya = rt + raster_one;
        ++r;
        q += sq;
        rem += sr;
        if (rem >= uint32_t(dy)) {
            rem -= uint32_t(dy);
            ++q;
        }
    }
    return acc.ok();
}

// The cells of one band (rows y0..y0+h-1) and tile (columns x1..x2): a sorted
// singly linked list per row, in a caller-supplied block of memory. Edges
// outside the tile on the right are dropped; edges on the left only add their
// cover to the tile's first column, which is all those pixels need from them.
class raster_cells final {
    raster_cell* m_cells;
    uint16_t* m_heads;
    uint16_t* m_hints;  // per row: the cell last added to or inserted (raster_none: none)
    uint16_t m_cap;
    uint16_t m_count;
    int16_t m_x1, m_x2;  // tile columns, inclusive
    int16_t m_y0;        // first band row
    int16_t m_h;         // band rows
    int32_t m_left;      // m_x1 in subpixels
    int32_t m_right;     // (m_x2 + 1) in subpixels
    // the cell being accumulated, written to the list when another is started
    int32_t m_cur_cover, m_cur_area;
    int16_t m_cur_x, m_cur_y;
    bool m_cur;
    bool m_overflow;

    void flush() {
        m_cur = false;
        if (m_cur_cover == 0 && m_cur_area == 0) return;
        const int row = m_cur_y - m_y0;
        // walk from the row's last touched cell when it lies left of this one:
        // edges that move steadily across a row (a stroke's segments, one
        // after another) then insert in constant time, not a walk of the row
        uint16_t* link = &m_heads[row];
        const uint16_t hint = m_hints[row];
        if (hint != raster_none && m_cells[hint].x <= m_cur_x) {
            if (m_cells[hint].x == m_cur_x) {
                m_cells[hint].cover += m_cur_cover;
                m_cells[hint].area += m_cur_area;
                return;
            }
            link = &m_cells[hint].next;
        }
        while (*link != raster_none && m_cells[*link].x < m_cur_x) link = &m_cells[*link].next;
        if (*link != raster_none && m_cells[*link].x == m_cur_x) {
            raster_cell& c = m_cells[*link];
            c.cover += m_cur_cover;
            c.area += m_cur_area;
            m_hints[row] = *link;
            return;
        }
        if (m_count == m_cap) {
            m_overflow = true;
            return;
        }
        raster_cell& c = m_cells[m_count];
        c.cover = m_cur_cover;
        c.area = m_cur_area;
        c.x = m_cur_x;
        c.next = *link;
        m_hints[row] = m_count;
        *link = m_count++;
    }
   public:
    // a cell's contribution (raster_split_row() calls it)
    GFX_FORCE_INLINE void add(int32_t x, int32_t y, int32_t cover, int32_t area) {
        if (m_cur && x == m_cur_x && y == m_cur_y) {
            m_cur_cover += cover;
            m_cur_area += area;
            return;
        }
        if (m_cur) flush();
        m_cur = true;
        m_cur_x = int16_t(x);
        m_cur_y = int16_t(y);
        m_cur_cover = cover;
        m_cur_area = area;
    }

   private:

    // one row's piece of an edge: from (xa, fya) to (xb, fyb), fy in
    // subpixels from the row's top, 0 <= fya < fyb <= 256. dir is +1 for an
    // edge going down, -1 going up.
    void row(int32_t ey, int32_t xa, int32_t fya, int32_t xb, int32_t fyb, int32_t dir);
   public:
    // bytes the heads and hints of h rows take (kept a multiple of 4 so the cells align)
    static size_t heads_size(int h) { return (size_t(h) * 2u * sizeof(uint16_t) + 3u) & ~size_t(3); }
    // bytes needed for h rows and n cells
    static uint32_t bytes_for(int32_t h, uint32_t n) { return uint32_t(heads_size(int(h))) + n * uint32_t(sizeof(raster_cell)); }

    // Starts a band in mem. false if mem can't hold the heads and one cell.
    bool begin(void* mem, size_t bytes, int x1, int y0, int x2, int h) {
        const size_t hs = heads_size(h);
        if (bytes < hs + sizeof(raster_cell)) return false;
        m_heads = (uint16_t*)mem;
        m_hints = m_heads + h;
        m_cells = (raster_cell*)((uint8_t*)mem + hs);
        size_t cap = (bytes - hs) / sizeof(raster_cell);
        if (cap > 0xFFFEu) cap = 0xFFFEu;
        m_cap = uint16_t(cap);
        m_count = 0;
        m_x1 = int16_t(x1);
        m_x2 = int16_t(x2);
        m_y0 = int16_t(y0);
        m_h = int16_t(h);
        m_left = int32_t(x1) * raster_one;
        m_right = (int32_t(x2) + 1) * raster_one;
        m_cur = false;
        m_overflow = false;
        for (int i = 0; i < 2 * h; ++i) m_heads[i] = raster_none;  // and the hints
        return true;
    }
    // Ends the band. false if the cells overflowed.
    bool end() {
        if (m_cur && !m_overflow) flush();
        return !m_overflow;
    }
    uint16_t count() const { return m_count; }
    uint16_t capacity() const { return m_cap; }
    // The band's rows, 24.8: edges wholly above top or below bottom add
    // nothing to it (see has_band in the file comment)
    void band(int32_t* top, int32_t* bottom) const {
        *top = int32_t(m_y0) * raster_one;
        *bottom = (int32_t(m_y0) + m_h) * raster_one;
    }
    uint16_t head(int row) const { return m_heads[row]; }
    // Adds one row's piece of an edge (see row()), for a driver that steps
    // edges itself. false once the cells have overflowed.
    bool piece(int32_t ey, int32_t xa, int32_t fya, int32_t xb, int32_t fyb, int32_t dir) {
        if (m_overflow) return false;
        row(ey, xa, fya, xb, fyb, dir);
        return !m_overflow;
    }
    const raster_cell& cell(uint16_t i) const { return m_cells[i]; }

    // Adds an edge, in 24.8, in either direction. Returns false once the
    // cells have overflowed (the band will be redone smaller).
    // (defined after raster_dense_band: both share one copy of the splitting)
    bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1);
    bool ok() const { return !m_overflow; }
};

// coverage (256 = one full pixel) to alpha under a fill rule
GFX_FORCE_INLINE uint8_t raster_alpha(int32_t v, bool even_odd) {
    uint32_t a = uint32_t(v < 0 ? -v : v);
    if (even_odd) {
        a &= 511u;
        if (a > 256u) a = 512u - a;
    }
    return a >= 255u ? uint8_t(255) : uint8_t(a);
}

// sums an upper bound on the cells a shape touches: each edge enters at most
// one cell per row and column boundary it crosses, plus its first
struct raster_estimate_sink final {
    uint32_t cells = 0;
    bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        const int32_t dx = x1 - x0, dy = y1 - y0;
        if (dy == 0) return true;
        const uint32_t n = (uint32_t(dx < 0 ? -dx : dx) >> raster_shift) + (uint32_t(dy < 0 ? -dy : dy) >> raster_shift) + 2u;
        cells = (cells > 0xFFFFFFFFu - n) ? 0xFFFFFFFFu : cells + n;
        return true;
    }
};

// true for an edge source with uint32_t cells_estimate() const: an upper
// bound on the cells its edges touch, in place of the estimate walk
template <typename T, typename = void>
struct has_cells_estimate {
    static constexpr bool value = false;
};
template <typename T>
struct has_cells_estimate<T, void_t<decltype(uint32_t(declval_helper<const T&>().cells_estimate()))>> {
    static constexpr bool value = true;
};
template <typename T>
inline constexpr bool has_cells_estimate_v = has_cells_estimate<T>::value;
// true for a sink with void band(int32_t* top, int32_t* bottom) const
template <typename T, typename = void>
struct has_band {
    static constexpr bool value = false;
};
template <typename T>
struct has_band<T, void_t<decltype(declval_helper<const T&>().band((int32_t*)nullptr, (int32_t*)nullptr))>> {
    static constexpr bool value = true;
};
template <typename T>
inline constexpr bool has_band_v = has_band<T>::value;

// ---- type erasure ----
// The rasterizer's core (the cells, the dense rows, the sweeps) is compiled
// once, not once per shape type and destination: shapes walk their edges into
// a raster_sink_ref, and the core writes through a raster_renderer_ref. That's
// an indirect call per edge and per run, which costs little next to the work
// each does, and keeps flash in check on small parts.

// any edge sink (with its band, if it has one: sources skip what's outside)
struct raster_sink_ref final {
    void* ctx;
    bool (*fn)(void* ctx, int32_t x0, int32_t y0, int32_t x1, int32_t y1);
    int32_t top, bottom;
    // the quarters of a round shape that are wanted (bit q: quadrant q, as in
    // raster_quad_chords()). A source may leave the others' chords out
    uint8_t quarters = 15;
    bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) const { return fn(ctx, x0, y0, x1, y1); }
    void band(int32_t* t, int32_t* b) const {
        *t = top;
        *b = bottom;
    }
};
template <typename Sink>
raster_sink_ref make_raster_sink(Sink& sink) {
    raster_sink_ref r{&sink, [](void* c, int32_t x0, int32_t y0, int32_t x1, int32_t y1) -> bool { return ((Sink*)c)->line(x0, y0, x1, y1); }, -0x7FFFFFFF,
                      0x7FFFFFFF, 15};
    if constexpr (has_band_v<Sink>) sink.band(&r.top, &r.bottom);
    return r;
}
// a sink that is already a raster_sink_ref passes through
inline raster_sink_ref make_raster_sink(raster_sink_ref& sink) { return sink; }
// any edge source: its walk, and an upper bound on its cells
struct raster_source_ref final {
    const void* src;
    void (*walk)(const void* src, raster_sink_ref& sink);
    uint32_t (*estimate)(const void* src);
    void edges(raster_sink_ref& sink) const { walk(src, sink); }
};
template <typename Source>
raster_source_ref make_raster_source(const Source& source) {
    return raster_source_ref{&source, [](const void* c, raster_sink_ref& s) { ((const Source*)c)->edges(s); },
                             [](const void* c) -> uint32_t {
                                 if constexpr (has_cells_estimate_v<Source>) {
                                     return ((const Source*)c)->cells_estimate();  // a generator that knows its size: no walk
                                 } else {
                                     raster_estimate_sink est;
                                     raster_sink_ref r = make_raster_sink(est);
                                     ((const Source*)c)->edges(r);
                                     return est.cells;
                                 }
                             }};
}
// One row's coverage, dense: acc[i] holds, for column x1 + i, its cells'
// cover * 512 - area, and area spilled from the column to its left, so the
// running sum of acc is exactly the banded sweep's (c + cover) * 512 - area at
// a cell and c * 512 between cells. acc has w + 1 entries: the last takes
// what spills past the area's right edge, unread, so a cell needs no bounds
// test. Bit i of the mask marks columns i and i + 1 as touched (a cell and
// its spill), so a cell sets one bit.
struct raster_dense_row final {
    int32_t* acc;
    uint32_t* mask;
    int32_t x1;
    int32_t w;
    int32_t minw, maxw;  // the mask words to scan
};
// true for a renderer with bool row(raster_dense_row&, int y), which draws a
// whole dense row (filled non-zero) itself and clears it, or returns false
// having touched nothing
template <typename T, typename = void>
struct has_dense_row {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_dense_row_v = has_dense_row<T>::value;
template <typename T>
struct has_dense_row<T, enable_if_t<T::draws_rows>> {
    static constexpr bool value = true;
};
// a row that reads the same from both ends: coverages in from each, and one coverage
// between them. It's drawn at one y, or at two. As much of each as is wanted: the pixels from an end, up to, not into
struct raster_mirrored_row final {
    int x, w;             // the row, wanted or not
    const uint8_t* cov;   // in from either end
    int left1, left2;     // the ones from the left end
    int right1, right2;   // the ones from the right end, counted from it
    int mid1, mid2;       // the ones between, from the left end
    uint8_t a;            // and their coverage
    uint8_t count;        // how many ys
    int ys[2];
};
// any span renderer
struct raster_renderer_ref final {
    void* ctx;
    gfx_result (*f_cover)(void* ctx, int x, int y, int len, const uint8_t* cov);
    gfx_result (*f_solid)(void* ctx, int x, int y, int len, uint8_t a);
    bool (*f_row)(void* ctx, raster_dense_row& d, int y);  // or null
    gfx_result cover(int x, int y, int len, const uint8_t* cov) const { return f_cover(ctx, x, y, len, cov); }
    gfx_result (*f_rect)(void* ctx, int x, int y, int w, int h, uint8_t a);  // or null
    gfx_result solid(int x, int y, int len, uint8_t a) const { return f_solid(ctx, x, y, len, a); }
    bool (*f_mirrored)(void* ctx, int x, int y, int w, const uint8_t* cov, int n, uint8_t a);  // or null
    bool (*f_cropped)(void* ctx, const raster_mirrored_row& row);                              // or null
    // w by h pixels from (x, y), all at one coverage
    gfx_result rect(int x, int y, int w, int h, uint8_t a) const {
        if (f_rect != nullptr) return f_rect(ctx, x, y, w, h, a);
        gfx_result r = gfx_result::success;
        for (; h > 0 && r == gfx_result::success; --h, ++y) r = solid(x, y, w, a);
        return r;
    }
};
// true for a renderer with gfx_result rect(x, y, w, h, a): solid() over h rows
template <typename T, typename = void>
struct has_rect_run {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_rect_run_v = has_rect_run<T>::value;
template <typename T>
struct has_rect_run<T, enable_if_t<T::draws_rects>> {
    static constexpr bool value = true;
};
template <typename Renderer>
constexpr auto raster_rect_function() -> gfx_result (*)(void*, int, int, int, int, uint8_t) {
    if constexpr (has_rect_run_v<Renderer>) {
        return [](void* c, int x, int y, int w, int h, uint8_t a) { return ((Renderer*)c)->rect(x, y, w, h, a); };
    } else {
        return nullptr;
    }
}
// true for a renderer with bool mirrored(x, y, w, cov, n, a): a row w wide whose first n
// pixels have coverages cov, whose last n have them backward, and whose middle is all at a.
// And with bool cropped(row), for as much of one as is wanted. (They can say no, having
// drawn nothing)
template <typename T, typename = void>
struct has_mirrored_run {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_mirrored_run_v = has_mirrored_run<T>::value;
template <typename T>
struct has_mirrored_run<T, enable_if_t<T::draws_mirrored>> {
    static constexpr bool value = true;
};
template <typename Renderer>
constexpr auto raster_mirrored_function() -> bool (*)(void*, int, int, int, const uint8_t*, int, uint8_t) {
    if constexpr (has_mirrored_run_v<Renderer>) {
        return [](void* c, int x, int y, int w, const uint8_t* cov, int n, uint8_t a) { return ((Renderer*)c)->mirrored(x, y, w, cov, n, a); };
    } else {
        return nullptr;
    }
}
template <typename Renderer>
constexpr auto raster_cropped_function() -> bool (*)(void*, const raster_mirrored_row&) {
    if constexpr (has_mirrored_run_v<Renderer>) {
        return [](void* c, const raster_mirrored_row& row) { return ((Renderer*)c)->cropped(row); };
    } else {
        return nullptr;
    }
}
template <typename Renderer>
constexpr auto raster_row_function() -> bool (*)(void*, raster_dense_row&, int) {
    if constexpr (has_dense_row_v<Renderer>) {
        return [](void* c, raster_dense_row& d, int y) { return ((Renderer*)c)->row(d, y); };
    } else {
        return nullptr;
    }
}
template <typename Renderer>
raster_renderer_ref make_raster_renderer(Renderer& r) {
    return raster_renderer_ref{&r, [](void* c, int x, int y, int len, const uint8_t* cov) { return ((Renderer*)c)->cover(x, y, len, cov); },
                               [](void* c, int x, int y, int len, uint8_t a) { return ((Renderer*)c)->solid(x, y, len, a); }, raster_row_function<Renderer>(),
                               raster_rect_function<Renderer>(), raster_mirrored_function<Renderer>(), raster_cropped_function<Renderer>()};
}
inline raster_renderer_ref make_raster_renderer(raster_renderer_ref& r) { return r; }

// Emits one band's rows to a renderer: runs of whole pixels at one alpha
// (renderer.solid) and edge pixels with their own alpha (renderer.cover).
inline gfx_result raster_sweep_core(const raster_cells& cells, int x1, int x2, int y0, int h, bool even_odd, const raster_renderer_ref& renderer) {
    constexpr int k_run = 64;
    uint8_t buf[k_run];
    for (int row = 0; row < h; ++row) {
        uint16_t i = cells.head(row);
        if (i == raster_none) continue;
        const int y = y0 + row;
        int run_x = 0, run_n = 0;
        gfx_result r = gfx_result::success;
        auto flush = [&]() -> gfx_result {
            if (run_n == 0) return gfx_result::success;
            const int n = run_n;
            run_n = 0;
            return renderer.cover(run_x, y, n, buf);
        };
        auto push = [&](int x, uint8_t a) -> gfx_result {
            if (run_n != 0 && (x != run_x + run_n || run_n == k_run)) {
                const gfx_result rr = flush();
                if (rr != gfx_result::success) return rr;
            }
            if (run_n == 0) {
                if (a == 0) return gfx_result::success;
                run_x = x;
            }
            buf[run_n++] = a;
            return gfx_result::success;
        };
        // the whole pixels from gx to gx2 at alpha a
        auto gap = [&](int gx, int gx2, uint8_t a) -> gfx_result {
            if (gx > gx2 || a == 0) return gfx_result::success;
            const int len = gx2 - gx + 1;
            if (len <= 4) {
                for (int k = gx; k <= gx2; ++k) {
                    const gfx_result rr = push(k, a);
                    if (rr != gfx_result::success) return rr;
                }
                return gfx_result::success;
            }
            const gfx_result rr = flush();
            if (rr != gfx_result::success) return rr;
            return renderer.solid(gx, y, len, a);
        };
        int32_t c = 0;  // running cover
        int prev = x1 - 1;
        while (i != raster_none) {
            const raster_cell& cl = cells.cell(i);
            if (c != 0) {
                r = gap(prev + 1, cl.x - 1, raster_alpha(c, even_odd));
                if (r != gfx_result::success) return r;
            }
            const int32_t v = (c + cl.cover) * (2 * raster_one) - cl.area;
            r = push(cl.x, raster_alpha(v / (2 * raster_one), even_odd));
            if (r != gfx_result::success) return r;
            c += cl.cover;
            prev = cl.x;
            i = cl.next;
        }
        if (c != 0) {
            // the shape continues past the tile's right edge
            r = gap(prev + 1, x2, raster_alpha(c, even_odd));
            if (r != gfx_result::success) return r;
        }
        r = flush();
        if (r != gfx_result::success) return r;
    }
    return gfx_result::success;
}

// Rasterizes an edge source within area (pixels, inclusive) into a renderer,
// in mem (bytes), banding and tiling as needed.
inline gfx_result raster_run_core(const raster_source_ref& source, const srect16& area, fill_rule rule, void* mem, size_t bytes, uint32_t est_cells,
                                  const raster_renderer_ref& renderer) {
    const bool even_odd = rule == fill_rule::even_odd;
    const int total_h = area.y2 - area.y1 + 1;
    const int full_w = area.x2 - area.x1 + 1;
    raster_cells cells;
    // the first band's height: what the estimate says fits, at least one row
    int h = total_h;
    {
        const uint32_t need = raster_cells::bytes_for(total_h, est_cells);
        if (need > bytes) {
            // the estimate is an upper bound (real shapes share cells along
            // their edges), so plan on about half of it; an overflow halves the band
            const uint32_t per_row = (est_cells / 2u) / uint32_t(total_h) + 1u;
            const uint32_t row_bytes = 2u * uint32_t(sizeof(uint16_t)) + per_row * uint32_t(sizeof(raster_cell));
            uint32_t fit = uint32_t(bytes) / row_bytes;
            if (fit < 1) fit = 1;
            if (fit < uint32_t(h)) h = int(fit);
        }
    }
    int y = area.y1;
    while (y <= area.y2) {
        if (h > area.y2 - y + 1) h = area.y2 - y + 1;
        // the whole width at once (a band grown too tall for even its row
        // heads, after empty bands, is halved like one that overflowed)
        if (!cells.begin(mem, bytes, area.x1, y, area.x2, h)) {
            if (h > 1) {
                h /= 2;
                continue;
            }
            return gfx_result::out_of_memory;
        }
        {
            raster_sink_ref cs = make_raster_sink(cells);
            source.edges(cs);
        }
        if (cells.end()) {
            const gfx_result r = raster_sweep_core(cells, area.x1, area.x2, y, h, even_odd, renderer);
            if (r != gfx_result::success) return r;
            y += h;
            // grow the band when it used little of the cells
            if (cells.count() < cells.capacity() / 4u && h < 0x4000) h *= 2;
            continue;
        }
        if (h > 1) {
            h /= 2;
            continue;
        }
        // one row that doesn't fit: tiles, halving the width until each fits
        int x = area.x1, w = full_w / 2;
        if (w < 1) w = 1;
        while (x <= area.x2) {
            int tx2 = x + w - 1;
            if (tx2 > area.x2) tx2 = area.x2;
            if (!cells.begin(mem, bytes, x, y, tx2, 1)) return gfx_result::out_of_memory;
            {
            raster_sink_ref cs = make_raster_sink(cells);
            source.edges(cs);
        }
            if (!cells.end()) {
                if (w == 1) return gfx_result::out_of_memory;  // can't happen: one pixel is one cell
                w /= 2;
                continue;
            }
            const gfx_result r = raster_sweep_core(cells, x, tx2, y, 1, even_odd, renderer);
            if (r != gfx_result::success) return r;
            x = tx2 + 1;
        }
        ++y;
        h = 1;
    }
    return gfx_result::success;
}


// ---- the edge-list path ----
// When the shape's edges fit in the memory, they are gathered once (16
// bytes each), sorted by first row, and the rows are swept with an active
// edge list (16 bytes an edge) into one dense row: each edge steps its row
// crossings exactly as raster_cells::line() does (the same quotient and
// remainder from its start, or the same jump into the area), and its pieces
// split through the same raster_split_row(). So the pixels are identical to
// the banded path's, with no counting walk, no re-walk per band, and memory
// for only one row of coverage. It's tried first: its cost is per edge and
// per covered pixel, never per pixel of the area.

// an edge as given (direction kept), 24.8
struct raster_edge final {
    int32_t x0, y0, x1, y1;
};
// an edge once it is being swept: its slot in the edge list holds this in
// place of its raster_edge (which isn't read again): where it ends, its
// height and its whole-subpixel step in x per row
struct raster_edge_step final {
    int32_t xe, ye;   // the end, 24.8
    uint32_t ady, sq;  // y1 - y0; floor(|dx| * 256 / ady)
};
union raster_edge_slot {
    raster_edge e;
    raster_edge_step s;
};
// gathers the edges that reach the area: rows [top, bottom), and not wholly
// right of it (edges left of it still add cover)
class raster_edge_sink final {
    raster_edge_slot* m_e;
    uint32_t m_n, m_cap;
    int32_t m_top, m_bottom, m_right;
    bool m_count;

   public:
    // count: past the capacity, go on and count them, to know what they'd take
    raster_edge_sink(raster_edge_slot* e, uint32_t cap, int32_t top, int32_t bottom, int32_t right, bool count)
        : m_e(e), m_n(0), m_cap(cap), m_top(top), m_bottom(bottom), m_right(right), m_count(count) {}
    bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
        if (y0 == y1) return true;
        const int32_t lo = y0 < y1 ? y0 : y1, hi = y0 < y1 ? y1 : y0;
        if (hi <= m_top || lo >= m_bottom) return true;
        if (x0 >= m_right && x1 >= m_right) return true;
        if (m_n >= m_cap) {
            ++m_n;
            return m_count;
        }
        m_e[m_n++].e = raster_edge{x0, y0, x1, y1};
        return true;
    }
    void band(int32_t* top, int32_t* bottom) const {
        *top = m_top;
        *bottom = m_bottom;
    }
    uint32_t count() const { return m_n; }
    bool overflow() const { return m_n > m_cap; }
};
// an edge being swept (16 bytes): where its piece in the current row starts
// (its x at the row's top), and the remainder of its exact crossing there;
// the rest is in its slot
struct raster_active final {
    int32_t xa;
    uint32_t rem, sr;  // remainder at the row's top; |dx| * 256 mod ady
    uint16_t idx;
    int8_t dir;  // +1 for an edge going down, -1 up
    int8_t sx;   // the sign of dx
};
GFX_FORCE_INLINE int32_t raster_edge_first_row(const raster_edge& e) { return (e.y0 < e.y1 ? e.y0 : e.y1) >> raster_shift; }

// bytes of one dense row of w columns: w + 1 accumulators and the mask
GFX_FORCE_INLINE size_t raster_dense_row_bytes(int32_t w) { return (size_t(w) + 1u) * sizeof(int32_t) + ((size_t(w) + 31u) / 32u) * sizeof(uint32_t); }
GFX_FORCE_INLINE int raster_ctz(uint32_t v) {
#if defined(__GNUC__) || defined(__clang__)
    // unsigned int is 16 bits on AVR: the long form there
    if constexpr (sizeof(unsigned int) >= sizeof(uint32_t)) {
        return __builtin_ctz(v);
    } else {
        return __builtin_ctzl(v);
    }
#else
    int n = 0;
    while ((v & 1u) == 0) {
        v >>= 1;
        ++n;
    }
    return n;
#endif
}
// raster_alpha() of a dense row's running sum: |sum / 512| is |sum| >> 9.
// Rule: 0 non-zero, 1 even-odd, 2 either (even_odd at run time).
template <int Rule>
GFX_FORCE_INLINE uint8_t raster_alpha_sum(int32_t sum, bool even_odd) {
    uint32_t a = (sum < 0 ? 0u - uint32_t(sum) : uint32_t(sum)) >> (raster_shift + 1);
    if (Rule == 1 || (Rule == 2 && even_odd)) {
        a &= 511u;
        if (a > 256u) a = 512u - a;
    }
    return a >= 255u ? uint8_t(255) : uint8_t(a);
}
// The pending coverage span of a dense sweep: buf[0, n) for columns x on.
// A span never starts with a zero.
struct raster_dense_span final {
    static constexpr int k_size = 64;
    const raster_renderer_ref* renderer;
    int y;
    int x, n;
    uint8_t buf[k_size];
    gfx_result flush() {
        if (n == 0) return gfx_result::success;
        const int c = n;
        n = 0;
        return renderer->cover(x, y, c, buf);
    }
    // one pixel at column px, alpha a
    gfx_result push(int px, uint8_t a) {
        if (n != 0 && (px != x + n || n == k_size)) {
            const gfx_result r = flush();
            if (r != gfx_result::success) return r;
        }
        if (n == 0) {
            if (a == 0) return gfx_result::success;
            x = px;
        }
        buf[n++] = a;
        return gfx_result::success;
    }
    // untouched columns gx..gx2 at the running alpha: a few go in the span,
    // more are a solid run
    gfx_result gap(int gx, int gx2, uint8_t a) {
        if (gx > gx2 || a == 0) return gfx_result::success;
        const int len = gx2 - gx + 1;
        if (len <= 4) {
            for (int k = gx; k <= gx2; ++k) {
                const gfx_result r = push(k, a);
                if (r != gfx_result::success) return r;
            }
            return gfx_result::success;
        }
        const gfx_result r = flush();
        if (r != gfx_result::success) return r;
        return renderer->solid(gx, y, len, a);
    }
};
// Sweeps a dense row into the renderer (the banded sweep's runs and alphas)
// and clears it. Touched columns come in runs (an edge's cells and the
// area they spill right); each run is summed into the span in a tight loop.
template <int Rule>
gfx_result raster_sweep_dense_rule(raster_dense_row& d, int x2, int y, bool even_odd, const raster_renderer_ref& renderer) {
    raster_dense_span sp;
    sp.renderer = &renderer;
    sp.y = y;
    sp.x = 0;
    sp.n = 0;
    int32_t* const acc = d.acc;
    const int x1 = d.x1;
    int32_t sum = 0;
    int prev = -1;  // the last column swept
    gfx_result r;
    // a bit for a cell in the previous word's last column, for its spill
    uint32_t carry = 0;
    for (int32_t wd = d.minw; wd <= d.maxw; ++wd) {
        const uint32_t raw = d.mask[wd];
        // the touched columns: each cell's and its spill's
        uint32_t bits = raw | (raw << 1) | carry;
        carry = raw >> 31;
        if (bits == 0) continue;
        d.mask[wd] = 0;
        if (wd == d.maxw) {
            // not the spill past the area's right edge
            const int valid = int(d.w) - int(wd) * 32;
            if (valid < 32) bits &= (uint32_t(1) << valid) - 1u;
        }
        while (bits != 0) {
            // the next run of touched columns in this word: [i, end); adding
            // its lowest bit clears it (x & (x + low))
            const int b = raster_ctz(bits);
            uint32_t nb = bits + (bits & (0u - bits));
            int e = nb == 0 ? 32 : raster_ctz(nb);
            bits &= nb;
#ifndef GFX_RASTER_SMALL
            // and the runs after it in this word up to 4 columns away: the
            // columns between hold 0, so summing them gives what gap() would
            // (a zero just makes a no-op pixel in an open span)
            while (bits != 0) {
                const int b2 = raster_ctz(bits);
                if (b2 - e > 4) break;
                nb = bits + (bits & (0u - bits));
                e = nb == 0 ? 32 : raster_ctz(nb);
                bits &= nb;
            }
#endif
            int i = int(wd) * 32 + b;
            const int end = int(wd) * 32 + e;
            if (i > prev + 1) {
                if (sum != 0) {
                    r = sp.gap(x1 + prev + 1, x1 + i - 1, raster_alpha_sum<Rule>(sum, even_odd));
                    if (r != gfx_result::success) return r;
                }
                if (sp.n != 0 && x1 + i != sp.x + sp.n) {
                    r = sp.flush();
                    if (r != gfx_result::success) return r;
                }
            }
            prev = end - 1;
            // the span is empty or ends just left of column i: skip leading
            // zeros into an empty span, then fill it in chunks
            while (i < end) {
                if (sp.n == 0) {
                    sum += acc[i];
                    acc[i] = 0;
                    const uint8_t a = raster_alpha_sum<Rule>(sum, even_odd);
                    if (a != 0) {
                        sp.x = x1 + i;
                        sp.buf[0] = a;
                        sp.n = 1;
                    }
                    ++i;
                    continue;
                }
                if (sp.n == raster_dense_span::k_size) {
                    r = sp.flush();
                    if (r != gfx_result::success) return r;
                    continue;
                }
                int c = end - i;
                if (c > raster_dense_span::k_size - sp.n) c = raster_dense_span::k_size - sp.n;
                uint8_t* o = sp.buf + sp.n;
                sp.n += c;
                for (const int stop = i + c; i < stop; ++i) {
                    sum += acc[i];
                    acc[i] = 0;
                    *o++ = raster_alpha_sum<Rule>(sum, even_odd);
                }
            }
        }
    }
    d.minw = 0x7FFFFFFF;
    d.maxw = -1;
    acc[d.w] = 0;
    if (sum != 0) {
        // the shape continues past the area's right edge
        r = sp.gap(x1 + prev + 1, x2, raster_alpha_sum<Rule>(sum, even_odd));
        if (r != gfx_result::success) return r;
    }
    return sp.flush();
}
// GFX_RASTER_ONE_SWEEP: one copy of the dense sweep for both fill rules (on
// by default on AVR, for flash); otherwise each rule gets its own.
#if !defined(GFX_RASTER_ONE_SWEEP) && defined(__AVR__) && !defined(GFX_RASTER_NO_ONE_SWEEP)
#define GFX_RASTER_ONE_SWEEP
#endif
inline gfx_result raster_sweep_dense(raster_dense_row& d, int x2, int y, bool even_odd, const raster_renderer_ref& renderer) {
    if (renderer.f_row != nullptr && !even_odd && renderer.f_row(renderer.ctx, d, y)) return gfx_result::success;
#ifdef GFX_RASTER_ONE_SWEEP
    return raster_sweep_dense_rule<2>(d, x2, y, even_odd, renderer);
#else
    return even_odd ? raster_sweep_dense_rule<1>(d, x2, y, true, renderer) : raster_sweep_dense_rule<0>(d, x2, y, false, renderer);
#endif
}

// GFX_RASTER_MERGED_ACC: the cell bands split lines through raster_any_acc,
// the same copy of raster_split_line as the dense bands, instead of a copy
// of their own. Saves about 5 KB of flash; costs up to about 25% on big
// fills drawn in cell bands (no cache, or a small one). On by default on AVR.
#if !defined(GFX_RASTER_MERGED_ACC) && defined(__AVR__) && !defined(GFX_RASTER_NO_MERGED_ACC)
#define GFX_RASTER_MERGED_ACC
#endif
// a band of one row, for the edge list: a cell needs no row worked out
struct raster_row_acc final {
    int32_t* acc;  // column 0's (it may be outside the row's memory)
    uint32_t* mask;
    int32_t x1;
    GFX_FORCE_INLINE void add(int32_t x, int32_t, int32_t cover, int32_t area) {
        int32_t* const a = acc + x;
        a[0] += cover * (2 * raster_one) - area;
        a[1] += area;
        const uint32_t i = uint32_t(x - x1);
        mask[i >> 5] |= uint32_t(1) << (i & 31u);
    }
};

// A band of dense rows (see raster_dense_row): h rows of w columns, each its
// own acc row (w + 1 entries) and mask row. An edge sink for source.edges(),
// through the same band entry and row stepping as the cells.
struct raster_dense_band final {
    int32_t* acc;
    uint32_t* mask;
    int32_t x1, x2, w, words, y0, h;
    int32_t left, right;
    bool ok() const { return true; }
    GFX_FORCE_INLINE void add(int32_t x, int32_t ey, int32_t cover, int32_t area) {
        const int32_t row = ey - y0;
        int32_t* const a = acc + row * (w + 1);
        const int32_t i = x - x1;
        a[i] += cover * (2 * raster_one) - area;
        a[i + 1] += area;
        mask[row * words + (i >> 5)] |= uint32_t(1) << (i & 31);
    }
#ifndef GFX_RASTER_MERGED_ACC
    static constexpr bool has_rows = true;
    GFX_FORCE_INLINE raster_row_acc row_of(int32_t ey) const { return raster_row_acc{acc + (ey - y0) * (w + 1) - x1, mask + (ey - y0) * words, x1}; }
#endif
    bool line(int32_t ax0, int32_t ay0, int32_t ax1, int32_t ay1);
    void band(int32_t* top, int32_t* bottom) const {
        *top = y0 * raster_one;
        *bottom = (y0 + h) * raster_one;
    }
};

// The splitting's one accumulator type: cells or dense rows, chosen per call
// by one predictable branch, so raster_split_line() and raster_split_row()
// are compiled once, not once per kind (they're the largest code here on an
// 8-bit part).
struct raster_any_acc final {
    raster_cells* cells;
    raster_dense_band* dense;
    bool ok() const { return dense != nullptr || cells->ok(); }
    GFX_FORCE_INLINE void add(int32_t x, int32_t ey, int32_t cover, int32_t area) {
        if (dense != nullptr) {
            dense->add(x, ey, cover, area);
        } else {
            cells->add(x, ey, cover, area);
        }
    }
};
inline bool raster_cells::line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
#ifdef GFX_RASTER_MERGED_ACC
    raster_any_acc a{this, nullptr};
    return raster_split_line(a, m_y0, m_h, m_left, m_right, m_x1, m_x2, x0, y0, x1, y1);
#else
    return raster_split_line(*this, m_y0, m_h, m_left, m_right, m_x1, m_x2, x0, y0, x1, y1);
#endif
}
inline bool raster_dense_band::line(int32_t ax0, int32_t ay0, int32_t ax1, int32_t ay1) {
#ifdef GFX_RASTER_MERGED_ACC
    raster_any_acc a{nullptr, this};
    return raster_split_line(a, y0, h, left, right, x1, x2, ax0, ay0, ax1, ay1);
#else
    return raster_split_line(*this, y0, h, left, right, x1, x2, ax0, ay0, ax1, ay1);
#endif
}
inline void raster_cells::row(int32_t ey, int32_t xa, int32_t fya, int32_t xb, int32_t fyb, int32_t dir) {
    raster_any_acc a{this, nullptr};
    raster_split_row(a, m_left, m_right, m_x1, m_x2, ey, xa, fya, xb, fyb, dir);
}
// the rows of dense band that fit in bytes for an area w columns wide (0: none)
inline int32_t raster_dense_rows(int32_t w, size_t bytes) { return int32_t(bytes / raster_dense_row_bytes(w)); }
// Rasterizes the area in bands of dense rows, re-walking the source for each
// band (as the cells do) but with no cell lists: memory raster_dense_rows().
inline gfx_result raster_run_dense_bands_core(const raster_source_ref& source, const srect16& area, fill_rule rule, void* mem, size_t bytes,
                                              const raster_renderer_ref& renderer) {
    const bool even_odd = rule == fill_rule::even_odd;
    raster_dense_band d;
    d.w = int32_t(area.x2) - int32_t(area.x1) + 1;
    d.words = (d.w + 31) / 32;
    d.x1 = area.x1;
    d.x2 = area.x2;
    d.left = int32_t(area.x1) * raster_one;
    d.right = (int32_t(area.x2) + 1) * raster_one;
    int32_t hmax = raster_dense_rows(d.w, bytes);
    if (hmax < 1) return gfx_result::out_of_memory;
    const int32_t total_h = int32_t(area.y2) - int32_t(area.y1) + 1;
    if (hmax > total_h) hmax = total_h;
    d.acc = (int32_t*)mem;
    d.mask = (uint32_t*)((uint8_t*)mem + size_t(hmax) * (size_t(d.w) + 1u) * sizeof(int32_t));
    memset(mem, 0, size_t(hmax) * raster_dense_row_bytes(d.w));
    for (int32_t y = area.y1; y <= area.y2; y += hmax) {
        d.y0 = y;
        d.h = hmax;
        if (d.h > area.y2 - y + 1) d.h = area.y2 - y + 1;
        {
            raster_sink_ref ds = make_raster_sink(d);
            source.edges(ds);
        }
        for (int32_t row = 0; row < d.h; ++row) {
            raster_dense_row dr;
            dr.acc = d.acc + row * (d.w + 1);
            dr.mask = d.mask + row * d.words;
            dr.x1 = d.x1;
            dr.w = d.w;
            dr.minw = 0;
            dr.maxw = d.words - 1;
            const gfx_result r = raster_sweep_dense(dr, area.x2, y + row, even_odd, renderer);
            if (r != gfx_result::success) return r;
        }
    }
    return gfx_result::success;
}

enum struct raster_edges_result { done, no_fit };

// The edge list's three steps. Each is a function of its own, never inlined, so
// that what it keeps on the stack isn't there for the next: the gathering calls
// the shape (an outline, a stroke), and the sweep calls the paint, and those are
// the deepest a draw goes.
GFX_NOINLINE inline bool raster_gather_edges(const raster_source_ref& source, const srect16& area, raster_edge_slot* slots, uint32_t capacity, bool count, uint32_t* out_count) {
    raster_edge_sink sink(slots, capacity, int32_t(area.y1) * raster_one, (int32_t(area.y2) + 1) * raster_one, (int32_t(area.x2) + 1) * raster_one, count);
    raster_sink_ref es = make_raster_sink(sink);
    source.edges(es);
    *out_count = sink.count();
    return !sink.overflow();
}
// by first row. base: the memory, where the slots start fixed bytes in
GFX_NOINLINE inline void raster_sort_edges(const srect16& area, uint8_t* base, size_t bytes, size_t fixed, uint32_t n) {
    raster_edge_slot* const slots = (raster_edge_slot*)(base + fixed);
    // rows of the area, so an edge from above it sorts into the first
    const uint32_t h = uint32_t(int32_t(area.y2) - int32_t(area.y1) + 1);
    const size_t spare = bytes - fixed - size_t(n) * sizeof(raster_edge_slot);
#ifndef GFX_RASTER_SMALL
    if (spare >= size_t(h) * 2u * sizeof(uint16_t)) {
        // a counting sort in place (American flag sort), O(n + h): next[k]
        // is where row k's next edge goes, end[k] where its edges end. The
        // memory is the active list's, which isn't in use yet.
        uint16_t* const nxt = (uint16_t*)(base + fixed + size_t(n) * sizeof(raster_edge_slot));
        uint16_t* const end = nxt + h;
        auto key = [&](const raster_edge& e) -> uint32_t {
            const int32_t k = raster_edge_first_row(e) - int32_t(area.y1);
            return k < 0 ? 0u : uint32_t(k);
        };
        for (uint32_t k = 0; k < h; ++k) end[k] = 0;
        for (uint32_t i = 0; i < n; ++i) ++end[key(slots[i].e)];
        uint32_t pos = 0;
        for (uint32_t k = 0; k < h; ++k) {
            nxt[k] = uint16_t(pos);
            pos += end[k];
            end[k] = uint16_t(pos);
        }
        for (uint32_t k = 0; k < h; ++k) {
            while (nxt[k] < end[k]) {
                raster_edge e = slots[nxt[k]].e;
                uint32_t kk = key(e);
                while (kk != k) {
                    // e goes to row kk's next place; carry what was there
                    const raster_edge t = slots[nxt[kk]].e;
                    slots[nxt[kk]++].e = e;
                    e = t;
                    kk = key(e);
                }
                slots[nxt[k]++].e = e;
            }
        }
    } else
#else
    (void)h;
    (void)spare;
#endif
    {
        // shell sort: in place, no recursion, no memory
        uint32_t gap = 1;
        while (gap < n / 3u) gap = gap * 3u + 1u;
        for (; gap > 0; gap /= 3u) {
            for (uint32_t i = gap; i < n; ++i) {
                const raster_edge t = slots[i].e;
                const int32_t k = raster_edge_first_row(t);
                uint32_t j = i;
                while (j >= gap && raster_edge_first_row(slots[j - gap].e) > k) {
                    slots[j].e = slots[j - gap].e;
                    j -= gap;
                }
                slots[j].e = t;
            }
        }
    }
}
// where a sweep of an edge list has got to
struct raster_edge_sweep final {
    raster_dense_band d;  // one row of dense band (sharing its splitting with the dense bands)
    raster_edge_slot* slots;
    raster_active* act;  // the active edges: na of them, acap at most
    size_t na, acap;
    uint32_t next, n;  // the next edge to start, of n
};
// Adds up one row: the active edges' pieces, and those of the edges that start
// in it. False when more edges are active than there's room for. (Not inlined:
// the row is painted after this returns, with this frame gone.)
GFX_NOINLINE inline bool raster_edges_row(raster_edge_sweep& s, const srect16& area, int32_t r) {
    // the splitting's accumulator: the band itself, sharing the dense bands'
    // copy of the splitting (or, merged, the one copy there is)
    // (a copy: the sums it writes could be its own members, for all the compiler knows)
#ifdef GFX_RASTER_MERGED_ACC
    raster_dense_band d = s.d;
    d.y0 = r;
    raster_any_acc da{nullptr, &d};
#else
    raster_row_acc da{s.d.acc - area.x1, s.d.mask, area.x1};
#endif
    const int32_t top = int32_t(area.y1) * raster_one, left = s.d.left, right = s.d.right;
    raster_edge_slot* const slots = s.slots;
    raster_active* const act = s.act;
    const size_t acap = s.acap;
    const uint32_t n = s.n;
    size_t na = s.na;
    uint32_t next = s.next;
    const int32_t rt = r * raster_one;
    // the active edges' pieces in this row; drop the edges that end here
    for (size_t k = 0; k < na;) {
        raster_active& a = act[k];
        const raster_edge_step& st = slots[a.idx].s;
        const bool end = r == ((st.ye - 1) >> raster_shift);
        int32_t xb = st.xe;
        if (!end) {
            a.rem += a.sr;
            uint32_t q = st.sq;
            if (a.rem >= st.ady) {
                a.rem -= st.ady;
                ++q;
            }
            xb = a.xa + (a.sx < 0 ? -int32_t(q) : int32_t(q));
        }
        raster_split_piece(da, left, right, area.x1, area.x2, r, a.xa, 0, xb, end ? st.ye - rt : raster_one, a.dir);
        if (end) {
            act[k] = act[--na];  // order doesn't matter to a dense row
            continue;
        }
        a.xa = xb;
        ++k;
    }
    // start the edges that reach this row, drawing their first piece
    while (next < n && raster_edge_first_row(slots[next].e) <= r) {
        const raster_edge e = slots[next].e;
        const uint32_t idx = next++;
        const bool down = e.y0 < e.y1;
        const int32_t x0 = down ? e.x0 : e.x1, y0 = down ? e.y0 : e.y1, x1 = down ? e.x1 : e.x0, y1 = down ? e.y1 : e.y0;
        const int32_t dir = down ? 1 : -1;
        const int32_t first = y0 >> raster_shift, last = (y1 - 1) >> raster_shift;
        const int32_t dx = x1 - x0;
        const uint32_t adx = uint32_t(dx < 0 ? -dx : dx);
        const uint32_t ady = uint32_t(y1 - y0);
        // where the piece in row r starts; q, rem: the crossing of the
        // boundary below it (an edge within one row needs neither; r is
        // its first row, as an edge from above the area spans rows)
        int32_t xa = x0, fya = y0 - rt;
        uint32_t q = 0, rem = 0, sq = 0, sr = 0;
        if (first != last) {
            const uint32_t step = adx * uint32_t(raster_one);
            sq = step / ady;
            sr = step % ady;
            if (first < area.y1) {
                raster_jump(adx, uint32_t(top - y0), ady, &q, &rem);
                xa = x0 + (dx < 0 ? -int32_t(q) : int32_t(q));
                fya = 0;
                q += sq;
                rem += sr;
                if (rem >= ady) {
                    rem -= ady;
                    ++q;
                }
            } else {
                const uint32_t nn = adx * uint32_t((first + 1) * raster_one - y0);
                q = nn / ady;
                rem = nn % ady;
            }
        }
        const bool end = r == last;
        const int32_t xb = end ? x1 : x0 + (dx < 0 ? -int32_t(q) : int32_t(q));
        if (!end && na == acap) return false;
        raster_split_piece(da, left, right, area.x1, area.x2, r, xa, fya, xb, end ? y1 - rt : raster_one, dir);
        if (end) continue;
        raster_active& a = act[na++];
        a.xa = xb;
        a.rem = rem;
        a.sr = sr;
        a.idx = uint16_t(idx);
        a.dir = int8_t(dir);
        a.sx = int8_t(dx < 0 ? -1 : 1);
        raster_edge_step& st = slots[idx].s;
        st.xe = x1;
        st.ye = y1;
        st.ady = ady;
        st.sq = sq;
    }
    s.na = na;
    s.next = next;
    return true;
}
// *out_rest: the row it stopped at, undrawn, because more edges are active there than
// there's room for (or past the area: it's done)
GFX_NOINLINE inline gfx_result raster_sweep_edges(const srect16& area, fill_rule rule, void* mem, size_t bytes, uint32_t n, const raster_renderer_ref& renderer,
                                                  int32_t* out_rest) {
    *out_rest = int32_t(area.y2) + 1;
    const int32_t w = int32_t(area.x2) - int32_t(area.x1) + 1;
    const size_t fixed = raster_dense_row_bytes(w);
    raster_edge_sweep s;
    s.slots = (raster_edge_slot*)((uint8_t*)mem + fixed);
    s.act = (raster_active*)(s.slots + n);
    s.acap = (bytes - fixed - size_t(n) * sizeof(raster_edge_slot)) / sizeof(raster_active);
    if (s.acap > n) s.acap = n;
    s.na = 0;
    s.next = 0;
    s.n = n;
    raster_dense_band& d = s.d;
    d.acc = (int32_t*)mem;
    d.mask = (uint32_t*)(d.acc + size_t(w) + 1u);
    d.x1 = area.x1;
    d.x2 = area.x2;
    d.w = w;
    d.words = (w + 31) / 32;
    d.h = 1;
    d.left = int32_t(area.x1) * raster_one;
    d.right = (int32_t(area.x2) + 1) * raster_one;
    memset(mem, 0, fixed);
    for (int32_t r = area.y1; r <= area.y2; ++r) {
        if (s.na == 0) {
            if (s.next == n) break;
            // skip empty rows
            const int32_t f = raster_edge_first_row(s.slots[s.next].e);
            if (f > r) r = f;
            if (r > area.y2) break;
        }
        if (!raster_edges_row(s, area, r)) {
            *out_rest = r;
            return gfx_result::success;
        }
        {
            raster_dense_row dr;
            dr.acc = d.acc;
            dr.mask = d.mask;
            dr.x1 = d.x1;
            dr.w = d.w;
            dr.minw = 0;
            dr.maxw = d.words - 1;
            const gfx_result rr = raster_sweep_dense(dr, area.x2, r, rule == fill_rule::even_odd, renderer);
            if (rr != gfx_result::success) return rr;
        }
    }
    return gfx_result::success;
}

// Sweeps the area through an edge list and dense rows in mem; no_fit (nothing
// drawn) when they don't fit, so the caller can band instead. Each edge steps
// its row crossings exactly as raster_cells::line() does (the same quotient
// and remainder from its start, or the same jump into the area), and its
// pieces split into cells through the same raster_split_row(), so the pixels
// are the banded path's. No counting walk, no re-walk per band, no cell
// lists: memory is 4 bytes a column, 16 an edge and 16 an edge active in a
// row. An edge's first row is drawn when it starts, so an edge within one
// row never takes an active slot.
inline gfx_result raster_run_edges_core(const raster_source_ref& source, const srect16& area, fill_rule rule, void* mem, size_t bytes,
                                        const raster_renderer_ref& renderer, raster_edges_result* res, size_t* out_want = nullptr) {
    static_assert(sizeof(raster_edge_slot) == sizeof(raster_edge), "the slot must not grow the edge");
    *res = raster_edges_result::no_fit;
    const size_t fixed = raster_dense_row_bytes(int32_t(area.x2) - int32_t(area.x1) + 1);
    // (with out_want, even memory too small for the row is worth a walk: it says how much would do)
    const bool room = bytes >= fixed + 4u * (sizeof(raster_edge_slot) + sizeof(raster_active));
    if (!room && out_want == nullptr) return gfx_result::success;
    // gather: the edges take what's left after the row and a few active edges
    // (how many are active at once is counted after the sort)
    const uint32_t ecap = room ? uint32_t((bytes - fixed - 4u * sizeof(raster_active)) / sizeof(raster_edge_slot)) : 0u;
    // indexes are 16-bit
    uint32_t n;
    if (!raster_gather_edges(source, area, (raster_edge_slot*)((uint8_t*)mem + fixed), ecap > 0xFFFFu ? 0xFFFFu : ecap, out_want != nullptr, &n)) {
        // the row, the edges, and as many active: at most half of them can be, but for
        // overlapping pieces, and a short list only means the rest is drawn in bands
        if (out_want != nullptr) *out_want = n > 0xFFFFu ? 0 : fixed + size_t(n) * sizeof(raster_edge_slot) + (size_t(n) / 2u + 8u) * sizeof(raster_active);
        return gfx_result::success;
    }
    *res = raster_edges_result::done;
    if (n == 0) return gfx_result::success;
    raster_sort_edges(area, (uint8_t*)mem, bytes, fixed, n);
    int32_t r;
    const gfx_result result = raster_sweep_edges(area, rule, mem, bytes, n, renderer, &r);
    if (result != gfx_result::success || r > int32_t(area.y2)) return result;
    // more edges at once than fit: band the rest, in dense rows if one fits (exact, so the
    // rows already drawn match; this row is drawn again from the start)
    const srect16 rest(area.x1, int16_t(r), area.x2, area.y2);
    if (raster_dense_rows(int32_t(area.x2) - int32_t(area.x1) + 1, bytes) >= 1) return raster_run_dense_bands_core(source, rest, rule, mem, bytes, renderer);
    return raster_run_core(source, rest, rule, mem, bytes, source.estimate(source.src), renderer);
}

// memory for a dense row and enough edges to be worth sweeping
GFX_FORCE_INLINE bool raster_edge_room(int32_t w, size_t bytes) { return bytes >= raster_dense_row_bytes(w) + 8u * (sizeof(raster_edge_slot) + sizeof(raster_active)); }
// the edge list over bands of about h rows, for a shape whose edges don't all fit
GFX_NOINLINE inline gfx_result raster_run_edge_bands(const raster_source_ref& source, const srect16& area, fill_rule rule, void* mem, size_t bytes, int32_t h,
                                                     const raster_renderer_ref& renderer) {
    for (int32_t y = area.y1; y <= area.y2;) {
        if (h > int32_t(area.y2) - y + 1) h = int32_t(area.y2) - y + 1;
        const srect16 band(area.x1, int16_t(y), area.x2, int16_t(y + h - 1));
        raster_edges_result er;
        gfx_result r = raster_run_edges_core(source, band, rule, mem, bytes, renderer, &er);
        if (r != gfx_result::success) return r;
        if (er == raster_edges_result::no_fit) {
            // long edges are in every band, however few its rows are: don't look for a
            // height that fits past the point where it would pay
            h /= 2;
            if (h > 2 * raster_dense_rows(int32_t(area.x2) - int32_t(area.x1) + 1, bytes)) continue;
            return raster_run_dense_bands_core(source, srect16(area.x1, int16_t(y), area.x2, area.y2), rule, mem, bytes, renderer);
        }
        y += h;
    }
    return gfx_result::success;
}

// The typed entry points: they erase the source and renderer and call the core.
template <typename Renderer>
gfx_result raster_sweep(const raster_cells& cells, int x1, int x2, int y0, int h, bool even_odd, Renderer& renderer) {
    return raster_sweep_core(cells, x1, x2, y0, h, even_odd, make_raster_renderer(renderer));
}
template <typename Source, typename Renderer>
gfx_result raster_run(const Source& source, const srect16& area, fill_rule rule, void* mem, size_t bytes, uint32_t est_cells, Renderer& renderer) {
    return raster_run_core(make_raster_source(source), area, rule, mem, bytes, est_cells, make_raster_renderer(renderer));
}
template <typename Source, typename Renderer>
gfx_result raster_run_dense_bands(const Source& source, const srect16& area, fill_rule rule, void* mem, size_t bytes, Renderer& renderer) {
    return raster_run_dense_bands_core(make_raster_source(source), area, rule, mem, bytes, make_raster_renderer(renderer));
}
template <typename Source, typename Renderer>
gfx_result raster_run_edges(const Source& source, const srect16& area, fill_rule rule, void* mem, size_t bytes, Renderer& renderer, raster_edges_result* res) {
    return raster_run_edges_core(make_raster_source(source), area, rule, mem, bytes, make_raster_renderer(renderer), res);
}

// the area (already clipped) through the paths that fit the memory: the
// cache's, or stack when that's bigger (null: there's none, and the cache has
// at least GFX_DRAW_CACHE_STACK_SIZE bytes)
struct raster_memory final {
    GFX_NOINLINE static gfx_result in(const raster_source_ref& source, const srect16& area, fill_rule rule, draw_cache* cache, void* stack, size_t stack_bytes,
                                      const raster_renderer_ref& renderer) {
        void* mem = stack;
        size_t bytes = stack_bytes;
        if (cache != nullptr) {
            // a cache that can grow starts at least as big as the stack buffer
            (void)cache->reserve(GFX_DRAW_CACHE_STACK_SIZE);
            if (cache->size() > bytes) {
                mem = cache->data();
                bytes = cache->size();
            }
        }
        // the edge list and one dense row first, in what's there: no counting
        // walk, and nothing cleared but one row
        raster_edges_result er;
        size_t want_edges = 0;
        const int32_t width = int32_t(area.x2) - int32_t(area.x1) + 1;
        // (counting past what fits is worth it if there's more memory to be had, or to
        // know how many bands of rows would fit)
        const bool grows = cache != nullptr && cache->can_grow();
        gfx_result r = raster_run_edges_core(source, area, rule, mem, bytes, renderer, &er, grows || raster_edge_room(width, bytes) ? &want_edges : nullptr);
        if (er == raster_edges_result::done) return r;
        if (grows && want_edges != 0) {
            // the edge list in a cache that holds it: a few hundred bytes to a few KB for
            // most shapes, where a band of cells can take 100 KB. At least twice what
            // it had, so that a drawing of many shapes doesn't grow it for each.
            const size_t twice = bytes * 2u;
            (void)cache->reserve(want_edges > twice ? want_edges : twice);
            // (its memory may have moved, or be gone, even when it couldn't grow)
            const size_t had = bytes;
            mem = stack;
            bytes = stack_bytes;
            if (cache->size() > bytes) {
                mem = cache->data();
                bytes = cache->size();
            }
            if (stack == nullptr && bytes < GFX_DRAW_CACHE_STACK_SIZE) return on_stack(source, area, rule, nullptr, renderer);
            if (bytes >= want_edges || bytes > had * 2u) {
                r = raster_run_edges_core(source, area, rule, mem, bytes, renderer, &er);
                if (er == raster_edges_result::done) return r;
            }
        }
        // too many edges for that, but a shape small enough for one band of
        // dense rows: one walk (the band is cleared, so the edge list goes first)
        {
            const int32_t total = int32_t(area.y2) - int32_t(area.y1) + 1;
            if (raster_dense_rows(int32_t(area.x2) - int32_t(area.x1) + 1, bytes) >= total) return raster_run_dense_bands_core(source, area, rule, mem, bytes, renderer);
        }
        raster_estimate_sink est;
        est.cells = source.estimate(source.src);
        if (est.cells == 0) return gfx_result::success;
        const int total_h = area.y2 - area.y1 + 1;
        if (cache != nullptr && want_edges == 0) {
            // (more edges than the list can index, or no walk that counted them)
            // one band can't hold more than 65534 cells, so ask for no more than that
            const uint32_t want = raster_cells::bytes_for(total_h, est.cells > 0xFFFEu ? 0xFFFEu : est.cells);
            size_t w = size_t(want);
            if constexpr (sizeof(size_t) < sizeof(uint32_t)) {
                if (want > 0xFFFFu) w = size_t(0xFFFFu);  // 16-bit size_t (AVR)
            }
            const size_t had = bytes;
            (void)cache->reserve(w);
            // its memory may have moved, or be gone, even when it couldn't grow
            mem = stack;
            bytes = stack_bytes;
            if (cache->size() > bytes) {
                mem = cache->data();
                bytes = cache->size();
            }
            if (stack == nullptr && bytes < GFX_DRAW_CACHE_STACK_SIZE) return on_stack(source, area, rule, nullptr, renderer);
            if (bytes > had) {
                // more memory now: the edge list may fit
                r = raster_run_edges_core(source, area, rule, mem, bytes, renderer, &er);
                if (er == raster_edges_result::done) return r;
            }
        }
        // the edge list again, a band of rows at a time, when that's fewer walks than
        // bands of dense rows are: each takes only the edges that reach it
        if (want_edges != 0 && raster_edge_room(width, bytes)) {
            const size_t row = raster_dense_row_bytes(width);
            const uint32_t rows = uint32_t(uint32_t(total_h) * uint32_t(bytes - row) / uint32_t(want_edges - row));
            if (rows > 2u * uint32_t(raster_dense_rows(width, bytes))) return raster_run_edge_bands(source, area, rule, mem, bytes, int32_t(rows), renderer);
        }
        // bands of dense rows when they're as tall as the cells' (the cells'
        // plan: about half the estimate's cells per row): the same walks, cheaper
        // rows
        const int32_t dense_h = raster_dense_rows(int32_t(area.x2) - int32_t(area.x1) + 1, bytes);
        if (dense_h >= 1) {
            const uint32_t per_row = (est.cells / 2u) / uint32_t(total_h) + 1u;
            const uint32_t cells_h = uint32_t(bytes) / (2u * uint32_t(sizeof(uint16_t)) + per_row * uint32_t(sizeof(raster_cell)));
            if (uint32_t(dense_h) >= cells_h || dense_h >= total_h) return raster_run_dense_bands_core(source, area, rule, mem, bytes, renderer);
        }
        return raster_run_core(source, area, rule, mem, bytes, est.cells, renderer);
    }
    GFX_NOINLINE static gfx_result on_stack(const raster_source_ref& source, const srect16& area, fill_rule rule, draw_cache* cache, const raster_renderer_ref& renderer) {
        alignas(max_align) uint8_t stack[GFX_DRAW_CACHE_STACK_SIZE];
        return in(source, area, rule, cache, stack, sizeof(stack), renderer);
    }
};
// Rasterizes an edge source clipped to area (pixels, inclusive), with the
// cells in cache, or on the stack when cache is null or too small. Only a draw
// that needs the stack buffer has it in a frame.
inline gfx_result raster_rasterize_core(const raster_source_ref& source, const srect16& area, fill_rule rule, draw_cache* cache, const raster_renderer_ref& renderer) {
    if (cache != nullptr) {
        (void)cache->reserve(GFX_DRAW_CACHE_STACK_SIZE);
        if (cache->size() >= GFX_DRAW_CACHE_STACK_SIZE) return raster_memory::in(source, area, rule, cache, nullptr, 0, renderer);
    }
    return raster_memory::on_stack(source, area, rule, cache, renderer);
}
// true for an edge source (see the top of this file)
template <typename T, typename = void>
struct is_edge_source {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool is_edge_source_v = is_edge_source<T>::value;
template <typename T>
struct is_edge_source<T, void_t<decltype(declval_helper<const T&>().bounds((srect16*)nullptr)), decltype(declval_helper<const T&>().edges(declval_helper<raster_sink_ref&>()))>> {
    static constexpr bool value = true;
};
// a copyable form of an edge source: its view() when it has one (a geometry
// or an edge_list, which own memory), else the source itself
template <typename T, typename = void>
struct source_view {
    using type = T;
    static const T& get(const T& s) { return s; }
};
template <typename T>
struct source_view<T, void_t<decltype(declval_helper<const T&>().view())>> {
    using type = remove_const_t<decltype(declval_helper<const T&>().view())>;
    static type get(const T& s) { return s.view(); }
};
template <typename T>
using source_view_t = typename source_view<T>::type;
// true for a source with bool draw_thin(area, cache, renderer, gfx_result*): a stroke
// that may have a cheaper way to be drawn than by its edges, or false having done nothing
template <typename T, typename = void>
struct has_thin_draw {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_thin_draw_v = has_thin_draw<T>::value;
template <typename T>
struct has_thin_draw<T, enable_if_t<T::draws_thin>> {
    static constexpr bool value = true;
};
// ---- shapes with straight sides ----
// Between its corners, a rounded box or its outline is one row over and over. So it's
// rasterized with all but one of them cut out, and that one is drawn as rectangles.
// The rest moves by whole pixels, so the coverage is exactly the whole shape's.
#if !defined(GFX_NO_SQUEEZE) && !defined(GFX_RASTER_SMALL)
#define GFX_SQUEEZE
#endif
// such a shape's outer edges, and how far in from them its corners reach, 24.8
struct raster_sides final {
    int32_t x1, y1, x2, y2, cx, cy;
    uint8_t middle;  // the coverage past the corners both ways
    int32_t side;    // how thick an outline's sides are, 24.8 (a filled shape's: 0)
    bool square;     // whether its corners are square, and wholly filled
};
// true for a source with bool sides(raster_sides*) const. (Every edge of it that
// crosses the rows between the corners is upright)
template <typename T, typename = void>
struct has_sides {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_sides_v = has_sides<T>::value;
template <typename T>
struct has_sides<T, void_t<decltype(declval_helper<const T&>().sides((raster_sides*)nullptr))>> {
    static constexpr bool value = true;
};
// true for a source with bool covers(const srect16& area) const: whether the shape
// wholly covers every pixel of an area. (It can say no when it isn't sure)
template <typename T, typename = void>
struct has_covers {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_covers_v = has_covers<T>::value;
template <typename T>
struct has_covers<T, void_t<decltype(declval_helper<const T&>().covers(declval_helper<const srect16&>()))>> {
    static constexpr bool value = true;
};
// true for a renderer that can be given a shape's pixels in any order
template <typename T, typename = void>
struct takes_any_order {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool takes_any_order_v = takes_any_order<T>::value;
template <typename T>
struct takes_any_order<T, enable_if_t<T::any_order>> {
    static constexpr bool value = true;
};
#ifndef GFX_RASTER_SMALL
// A rectangle or its outline, on whole pixels: there are no edges to work out, so it's one
// rectangle, or four around the hole. The commonest shape there is, clipped or not and in
// any paint. False, with nothing drawn, when it isn't on whole pixels
GFX_NOINLINE inline bool raster_square(const raster_sides& s, const srect16& area, const raster_renderer_ref& renderer, gfx_result* out_result) {
    if (((s.x1 | s.y1 | s.x2 | s.y2 | s.side) & (raster_one - 1)) != 0) return false;
    gfx_result r = gfx_result::success;
    // the pixels from (x1, y1) up to, not into, (x2, y2)
    const auto fill = [&](int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
        if (x1 < area.x1) x1 = area.x1;
        if (y1 < area.y1) y1 = area.y1;
        if (x2 > int32_t(area.x2) + 1) x2 = int32_t(area.x2) + 1;
        if (y2 > int32_t(area.y2) + 1) y2 = int32_t(area.y2) + 1;
        if (r != gfx_result::success || x1 >= x2 || y1 >= y2) return;
        r = renderer.rect(int(x1), int(y1), int(x2 - x1), int(y2 - y1), 255);
    };
    const int32_t x1 = s.x1 >> raster_shift, y1 = s.y1 >> raster_shift, x2 = s.x2 >> raster_shift, y2 = s.y2 >> raster_shift;
    const int32_t t = s.side >> raster_shift;
    if (s.middle != 0 || x2 - x1 <= 2 * t || y2 - y1 <= 2 * t) {
        fill(x1, y1, x2, y2);
    } else {
        fill(x1, y1, x2, y1 + t);
        fill(x1, y1 + t, x1 + t, y2 - t);
        fill(x2 - t, y1 + t, x2, y2 - t);
        fill(x1, y2 - t, x2, y2);
    }
    *out_result = r;
    return true;
}
#endif
#ifdef GFX_SQUEEZE
// Rows from keep on, for cut + 1, are alike, and keep stands for them
class raster_squeeze final {
    const raster_source_ref& m_source;
    const raster_renderer_ref& m_renderer;
    int m_keep, m_cut;
    int m_top, m_bottom;  // those of them that are drawn

    int in(int y) const { return y <= m_keep ? y : y <= m_keep + m_cut ? m_keep : y - m_cut; }
    int out(int y) const { return y < m_keep ? y : y + m_cut; }
    struct sink final {
        raster_sink_ref& to;
        int32_t keep, cut;  // 24.8
        int32_t in(int32_t y) const { return y > keep ? y - cut : y; }
        bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) { return to.line(x0, in(y0), x1, in(y1)); }
    };
    static void walk(const void* c, raster_sink_ref& to) {
        const raster_squeeze& s = *static_cast<const raster_squeeze*>(c);
        sink q{to, s.m_keep * raster_one, s.m_cut * raster_one};
        raster_sink_ref r = make_raster_sink(q);
        // (the band is in squeezed rows: what's past the cut comes from further down)
        r.top = to.top > q.keep + raster_one ? to.top + q.cut : to.top;
        r.bottom = to.bottom > q.keep && to.bottom < 0x7FFFFFFF - q.cut ? to.bottom + q.cut : to.bottom;
        s.m_source.edges(r);
    }
    static uint32_t estimate(const void* c) {
        const raster_source_ref& s = static_cast<const raster_squeeze*>(c)->m_source;
        return s.estimate(s.src);
    }
    static gfx_result cover(void* c, int x, int y, int len, const uint8_t* cov) {
        const raster_squeeze& s = *static_cast<const raster_squeeze*>(c);
        if (y != s.m_keep) return s.m_renderer.cover(x, s.out(y), len, cov);
        for (int i = 0; i < len;) {
            const uint8_t a = cov[i];
            int n = 1;
            while (i + n < len && cov[i + n] == a) ++n;
            if (a != 0) {
                const gfx_result r = s.m_renderer.rect(x + i, s.m_top, n, s.m_bottom - s.m_top + 1, a);
                if (r != gfx_result::success) return r;
            }
            i += n;
        }
        return gfx_result::success;
    }
    static gfx_result solid(void* c, int x, int y, int len, uint8_t a) {
        const raster_squeeze& s = *static_cast<const raster_squeeze*>(c);
        return y != s.m_keep ? s.m_renderer.solid(x, s.out(y), len, a) : s.m_renderer.rect(x, s.m_top, len, s.m_bottom - s.m_top + 1, a);
    }
    static bool row(void* c, raster_dense_row& d, int y) {
        const raster_squeeze& s = *static_cast<const raster_squeeze*>(c);
        return y != s.m_keep && s.m_renderer.f_row(s.m_renderer.ctx, d, s.out(y));
    }
    raster_squeeze(const raster_source_ref& source, const raster_renderer_ref& renderer) : m_source(source), m_renderer(renderer), m_keep(0), m_cut(0), m_top(0), m_bottom(0) {}

   public:
    // draws an area (already clipped). False, with nothing drawn, when there's little of
    // the sides in it
    GFX_NOINLINE static bool run(const raster_source_ref& source, const raster_sides& sides, const srect16& area, fill_rule rule, draw_cache* cache,
                                 const raster_renderer_ref& renderer, gfx_result* out_result) {
        raster_squeeze s(source, renderer);
        s.m_keep = (sides.y1 + sides.cy + raster_one - 1) >> raster_shift;
        s.m_cut = ((sides.y2 - sides.cy) >> raster_shift) - s.m_keep - 1;
        s.m_top = area.y1 > s.m_keep ? area.y1 : s.m_keep;
        s.m_bottom = area.y2 < s.m_keep + s.m_cut ? area.y2 : s.m_keep + s.m_cut;
        if (s.m_bottom - s.m_top < 2) return false;
        if (s.m_top == area.y1 && s.m_bottom == area.y2 && int32_t(area.x1) * raster_one >= sides.x1 + sides.cx && (int32_t(area.x2) + 1) * raster_one <= sides.x2 - sides.cx) {
            // nowhere near a corner or a side
            *out_result = sides.middle == 0 ? gfx_result::success : renderer.rect(area.x1, area.y1, int(area.x2) - area.x1 + 1, int(area.y2) - area.y1 + 1, sides.middle);
            return true;
        }
        const raster_renderer_ref to{&s, &raster_squeeze::cover, &raster_squeeze::solid, renderer.f_row != nullptr ? &raster_squeeze::row : nullptr, nullptr, nullptr, nullptr};
        *out_result = raster_rasterize_core(raster_source_ref{&s, &raster_squeeze::walk, &raster_squeeze::estimate},
                                            srect16(area.x1, int16_t(s.in(area.y1)), area.x2, int16_t(s.in(area.y2))), rule, cache, to);
        return true;
    }
};
#endif
// ---- small shapes with a left and a right alike ----
// The left half of a small round box, or of its outline, is rasterized in dense rows, and
// each is drawn along with its mirror image. That's half the edges, half the coverage to
// work out, and no edge list to gather and sort. An edge's mirror image gives the
// coverage's exactly. The bottom's drawn from the top as well where it can be. Edges are
// cut into rows from their upper end, so a chord and its image below can differ by a
// rounding: a coverage in 255 or so.
#if !defined(GFX_NO_MIRROR) && !defined(GFX_RASTER_SMALL)
#define GFX_MIRROR
#endif
#ifdef GFX_MIRROR
class raster_mirror final {
    // the most columns and rows of a corner that go this way. For bigger ones the edge list
    // is as quick, and takes less memory
    static constexpr int32_t k_most = 40;

    // rows y0..y1 of the shape's left half
    gfx_result rows(const raster_source_ref& source, int32_t y0, int32_t y1, void* mem, size_t bytes, const raster_renderer_ref& renderer) const {
        const int32_t w = m_w;
        // the quarters that reach these rows, of the two on the left
        const uint8_t quarters = uint8_t((y0 * raster_one < m_from ? 4u : 0u) | ((y1 + 1) * raster_one > m_to ? 2u : 0u));
        raster_dense_band d;
        d.w = w;
        d.words = (w + 31) / 32;
        d.x1 = m_x + m_skip;
        d.x2 = d.x1 + w - 1;
        d.left = d.x1 * raster_one;
        d.right = (d.x2 + 1) * raster_one;
        int32_t hmax = raster_dense_rows(w, bytes);
        if (hmax > y1 - y0 + 1) hmax = y1 - y0 + 1;
        d.acc = (int32_t*)mem;
        d.mask = (uint32_t*)((uint8_t*)mem + size_t(hmax) * (size_t(w) + 1u) * sizeof(int32_t));
        for (int32_t y = y0; y <= y1; y += hmax) {
            d.y0 = y;
            d.h = y1 - y + 1 < hmax ? y1 - y + 1 : hmax;
            memset(mem, 0, size_t(hmax) * raster_dense_row_bytes(w));
            {
                raster_sink_ref ds = make_raster_sink(d);
                ds.quarters = quarters;
                source.edges(ds);
            }
            for (int32_t row = 0; row < d.h; ++row) {
                const gfx_result r = sweep(d.acc + row * (w + 1), d.mask + row * d.words, y + row, renderer);
                if (r != gfx_result::success) return r;
            }
        }
        return gfx_result::success;
    }
    // one row and its mirror image, full pixels wide in all. The sums become coverages in
    // the same memory: a byte is never ahead of the sum it comes from
    gfx_result sweep(int32_t* acc, const uint32_t* mask, int32_t y, const raster_renderer_ref& renderer) const {
        // (the columns out of sight on the left are out of sight on the right as well)
        const int32_t x = m_x + m_skip, w = m_w, full = m_full - 2 * m_skip;
        int32_t i = 0, end = 0;
        for (int32_t k = 0, words = (w + 31) / 32; k < words; ++k) {
            if (mask[k] == 0) continue;
            if (end == 0) i = k * 32 + raster_ctz(mask[k]);
            end = k * 32 + 32;
            for (uint32_t m = mask[k]; (m & 0x80000000u) == 0; m <<= 1) --end;
        }
        if (end == 0) return gfx_result::success;  // nothing on this row
        // a cell spills into the column after it, and past that the sum stands
        if (end < w) ++end;
        uint8_t* const cov = (uint8_t*)acc + i;
        const int32_t first = i;
        int32_t sum = 0;
        int32_t n = 0;     // coverages, up to the last that isn't the middle's
        uint32_t last = 0;
        for (; i < end; ++i) {
            sum += acc[i];
            const uint32_t a = raster_alpha_sum<0>(sum, false);
            if (a != last) n = i - first;
            last = a;
            cov[i - first] = uint8_t(a);
        }
        if (end == w && m_halves) {
            const int32_t whole = sum + acc[w];
            if (w * 2 > full) {
                // the middle column has both halves' edges in it: what the left's leave
                // out of it, the right's do too
                const uint32_t a = raster_alpha_sum<0>(2 * sum - whole, false);
                if (a != last) {
                    cov[w - 1 - first] = uint8_t(a);
                    // (nothing's left between the two sides then)
                    return draw(x + first, y, full - 2 * first, cov, w - first, uint8_t(a), renderer);
                }
            } else {
                // what the last column spilled is the middle's
                const uint32_t a = raster_alpha_sum<0>(whole, false);
                if (a != last) n = w - first;
                last = a;
            }
        }
        if (n == 0 && last == 0) return gfx_result::success;
        return draw(x + first, y, full - 2 * first, cov, n, uint8_t(last), renderer);
    }
    // row y, w wide, and its image below, those of them that are wanted: cov, a in the
    // middle, and cov backward. The sides can share a column
    gfx_result draw(int32_t x, int32_t y, int32_t w, uint8_t* cov, int32_t n, uint8_t a, const raster_renderer_ref& renderer) const {
        if (x < m_from_x || x + w - 1 > m_to_x) return crop(x, y, w, cov, n, a, renderer);
        int32_t ys[2];
        int count = 0;
        if (y >= m_y1 && y <= m_y2) ys[count++] = y;
        const int32_t image = m_flip - y;
        if (m_flips && image > y && image >= m_y1 && image <= m_y2) ys[count++] = image;
        if (renderer.f_mirrored != nullptr) {
            int k = 0;
            while (k < count && renderer.f_mirrored(renderer.ctx, x, ys[k], w, cov, n, a)) ++k;
            if (k == count) return gfx_result::success;
            // (one row's memory is like another's, so none of them was drawn)
        }
        for (int k = 0; k < count; ++k) {
            gfx_result r = gfx_result::success;
            if (n != 0) r = renderer.cover(x, ys[k], n, cov);
            if (r == gfx_result::success && a != 0 && w > 2 * n) r = renderer.solid(x + n, ys[k], w - 2 * n, a);
            if (r != gfx_result::success) return r;
        }
        const int32_t m = 2 * n > w ? w - n : n;  // the right side, less a shared column
        if (m == 0) return gfx_result::success;
        for (int32_t i = 0, j = m - 1; i < j; ++i, --j) {
            const uint8_t t = cov[i];
            cov[i] = cov[j];
            cov[j] = t;
        }
        for (int k = 0; k < count; ++k) {
            const gfx_result r = renderer.cover(x + w - m, ys[k], m, cov);
            if (r != gfx_result::success) return r;
        }
        return gfx_result::success;
    }
    // draw(), where some of the row's columns are out of sight
    GFX_NOINLINE gfx_result crop(int32_t x, int32_t y, int32_t w, uint8_t* cov, int32_t n, uint8_t a, const raster_renderer_ref& renderer) const {
        raster_mirrored_row d;
        int count = 0;
        if (y >= m_y1 && y <= m_y2) d.ys[count++] = int(y);
        const int32_t image = m_flip - y;
        if (m_flips && image > y && image >= m_y1 && image <= m_y2) d.ys[count++] = int(image);
        d.count = uint8_t(count);
        const int32_t m = 2 * n > w ? w - n : n;  // the right side, less a shared column
        d.x = x;
        d.w = w;
        d.cov = cov;
        d.a = a;
        d.left1 = d.right1 = 0;
        d.left2 = d.mid1 = n;
        d.right2 = m;
        d.mid2 = a != 0 ? w - n : 0;
        if (x < m_from_x) {
            // columns out of sight at the left
            const int32_t from = m_from_x - x;
            d.left1 = from;
            if (d.mid1 < from) d.mid1 = from;
            if (d.right2 > w - from) d.right2 = w - from;
        }
        if (x + w - 1 > m_to_x) {
            const int32_t to = m_to_x - x + 1;
            d.right1 = w - to;
            if (d.mid2 > to) d.mid2 = to;
            if (d.left2 > to) d.left2 = to;
        }
        if (renderer.f_cropped != nullptr && renderer.f_cropped(renderer.ctx, d)) return gfx_result::success;
        gfx_result r = gfx_result::success;
        for (int k = 0; k < count && r == gfx_result::success; ++k) {
            if (d.left1 < d.left2) r = renderer.cover(x + d.left1, d.ys[k], d.left2 - d.left1, cov + d.left1);
            if (r == gfx_result::success && d.mid1 < d.mid2) r = renderer.solid(x + d.mid1, d.ys[k], d.mid2 - d.mid1, a);
        }
        if (d.right1 >= d.right2) return r;
        for (int32_t i = d.right1, j = d.right2 - 1; i < j; ++i, --j) {
            const uint8_t t = cov[i];
            cov[i] = cov[j];
            cov[j] = t;
        }
        for (int k = 0; k < count && r == gfx_result::success; ++k) r = renderer.cover(x + w - d.right2, d.ys[k], d.right2 - d.right1, cov + d.right1);
        return r;
    }
    GFX_NOINLINE static gfx_result on_stack(const raster_source_ref& source, const raster_mirror& s, const raster_renderer_ref& renderer) {
        alignas(max_align) uint8_t stack[GFX_DRAW_CACHE_STACK_SIZE];
        return s.in(source, stack, sizeof(stack), renderer);
    }
    int32_t m_x, m_y1, m_y2;     // the shape's first column, and the rows to draw
    int32_t m_from_x, m_to_x;    // the columns to draw
    int32_t m_w, m_full;         // the columns of a half to work out, and the whole's
    int32_t m_skip;              // the columns before them in the half
    bool m_halves;               // whether they go all the way to the half's end
    int32_t m_top, m_bottom;   // the first and last of the rows that are alike
    int32_t m_from, m_to;      // where the sides start and end, 24.8
    int32_t m_flip;            // a row and its image below add up to this
    bool m_flips;              // whether they're the same
    gfx_result in(const raster_source_ref& source, void* mem, size_t bytes, const raster_renderer_ref& renderer) const {
        gfx_result r = gfx_result::success;
        int32_t y1 = m_y1, y2 = m_y2;
        if (m_flips) {
            // the top does for the bottom: the rows of it that either of them wants
            int32_t from = y1, to = y2 < m_top ? y2 : m_top - 1;
            const int32_t f = m_flip - y2, l = m_flip - y1 < m_top ? m_flip - y1 : m_top - 1;
            if (f <= l) {
                if (from > to) {
                    from = f;
                    to = l;
                } else {
                    if (f < from) from = f;
                    if (l > to) to = l;
                }
            }
            if (from <= to) r = rows(source, from, to, mem, bytes, renderer);
            y2 = y2 < m_bottom ? y2 : m_bottom;
            if (r == gfx_result::success && m_top <= m_bottom && (y1 > m_top ? y1 : m_top) <= y2) {
                r = sides(source, y1 > m_top ? y1 : m_top, y2, mem, bytes, renderer);
            }
            return r;
        }
        if (y1 < m_top) r = rows(source, y1, y2 < m_top ? y2 : m_top - 1, mem, bytes, renderer);
        if (r != gfx_result::success) return r;
        const int32_t t = y1 > m_top ? y1 : m_top, b = y2 < m_bottom ? y2 : m_bottom;
        if (t <= b) {
            r = sides(source, t, b, mem, bytes, renderer);
            if (r != gfx_result::success) return r;
        }
        if (y2 > m_bottom) r = rows(source, y1 > m_bottom ? y1 : m_bottom + 1, y2, mem, bytes, renderer);
        return r;
    }
    // rows t..b, all alike: one is swept into rectangles
    gfx_result sides(const raster_source_ref& source, int32_t t, int32_t b, void* mem, size_t bytes, const raster_renderer_ref& renderer) const {
        struct rects final {
            const raster_renderer_ref& to;
            int32_t y, h;
            static gfx_result cover(void* c, int x, int, int len, const uint8_t* cov) {
                const rects& s = *static_cast<const rects*>(c);
                gfx_result r = gfx_result::success;
                for (int i = 0; i < len && r == gfx_result::success;) {
                    int n = 1;
                    while (i + n < len && cov[i + n] == cov[i]) ++n;
                    if (cov[i] != 0) r = s.to.rect(x + i, s.y, n, s.h, cov[i]);
                    i += n;
                }
                return r;
            }
            static gfx_result solid(void* c, int x, int, int len, uint8_t a) {
                const rects& s = *static_cast<const rects*>(c);
                return s.to.rect(x, s.y, len, s.h, a);
            }
        } s{renderer, t, b - t + 1};
        const raster_renderer_ref to{&s, &rects::cover, &rects::solid, nullptr, nullptr, nullptr, nullptr};
        raster_mirror one = *this;  // (one row, wherever its image is)
        one.m_flips = false;
        return one.rows(source, t, t, mem, bytes, to);
    }

   public:
    // draws an area (already clipped). False, with nothing drawn, for a shape this isn't for
    GFX_NOINLINE static bool run(const raster_source_ref& source, const raster_sides& sides, const srect16& area, draw_cache* cache,
                                 const raster_renderer_ref& renderer, gfx_result* out_result) {
        // its middle has to be a column's, or between two, for the images to land on pixels
        const int32_t left = sides.x1 >> raster_shift, right = (sides.x2 - 1) >> raster_shift;
        if (sides.cx == 0 || ((sides.x1 + sides.x2) & (raster_one - 1)) != 0) return false;
        raster_mirror s;
        // (an outline whose hole is all corner, or that hasn't one)
        if (sides.middle == 0 && (2 * sides.cx > sides.x2 - sides.x1 || 2 * sides.cy > sides.y2 - sides.y1)) return false;
        s.m_x = left;
        s.m_from_x = area.x1 > left ? area.x1 : left;
        s.m_to_x = area.x2 < right ? area.x2 : right;
        s.m_y1 = area.y1 > (sides.y1 >> raster_shift) ? area.y1 : sides.y1 >> raster_shift;
        s.m_y2 = area.y2 < (sides.y2 - 1) >> raster_shift ? area.y2 : (sides.y2 - 1) >> raster_shift;
        if (s.m_y1 > s.m_y2 || s.m_from_x > s.m_to_x) {
            *out_result = gfx_result::success;
            return true;
        }
        s.m_full = right - left + 1;
        // (an upright edge where the corner ends is in the column after it)
        s.m_w = ((sides.x1 + sides.cx) >> raster_shift) + 1 - left;
        if (s.m_w * 2 > s.m_full) {
            // (a hole's two sides in the middle column: sweep() only makes up for corners)
            if ((s.m_full & 1) != 0 && sides.middle == 0 && ((sides.x1 + sides.side) >> raster_shift) - left >= s.m_full / 2) return false;
            s.m_w = (s.m_full + 1) / 2;
        }
        s.m_from = sides.y1 + sides.cy;
        s.m_to = sides.y2 - sides.cy;
        s.m_top = (s.m_from + raster_one - 1) >> raster_shift;
        s.m_bottom = (s.m_to >> raster_shift) - 1;
        if (s.m_w < 1) return false;
        if (s.m_from_x >= left + s.m_w && s.m_to_x <= right - s.m_w && s.m_y1 >= s.m_top && s.m_y2 <= s.m_bottom) {
            // nowhere near a corner or a side
            *out_result = sides.middle == 0 ? gfx_result::success
                                            : renderer.rect(s.m_from_x, s.m_y1, s.m_to_x - s.m_from_x + 1, s.m_y2 - s.m_y1 + 1, sides.middle);
            return true;
        }
        {
            // The half's columns that show, as themselves or in the image. If both do, the
            // window has the middle in it. If neither does, the last one says what the
            // middle is
            const int32_t end = s.m_w - 1;
            int32_t c1 = s.m_from_x - left, c2 = s.m_to_x - left;
            const int32_t i1 = right - s.m_to_x, i2 = right - s.m_from_x;
            if (c1 > end) {
                c1 = i1;
                c2 = i2;
            } else if (i1 < c1) {
                c1 = i1;
            }
            if (c1 > end) c1 = end;
            if (c2 > end || i1 <= end) c2 = end > i2 && s.m_from_x - left > end ? i2 : end;
            s.m_skip = c1;
            s.m_halves = c2 == end;
            s.m_w = c2 - c1 + 1;
        }
        if (s.m_w > k_most || s.m_top - (sides.y1 >> raster_shift) > k_most) return false;
        // (no row is without a corner: the halves meet at one)
        if (s.m_bottom < s.m_top) {
            s.m_top = (sides.y1 + sides.y2) >> (raster_shift + 1);
            s.m_bottom = s.m_top - 1;
        }
        s.m_flip = (sides.y1 >> raster_shift) + ((sides.y2 - 1) >> raster_shift);
        s.m_flips = ((sides.y1 + sides.y2) & (raster_one - 1)) == 0;
        // (a row in the middle of an odd number is a side: it has corners above and below)
        if (s.m_flips && s.m_bottom < s.m_top && (s.m_flip & 1) == 0) s.m_bottom = s.m_top;
        // on the stack if a half fits there, unless a cache has the memory already.
        // Otherwise a cache saves walks
        const size_t want = size_t(s.m_top - (sides.y1 >> raster_shift) + 1) * raster_dense_row_bytes(s.m_w);
        if (cache != nullptr) {
            if (want > GFX_DRAW_CACHE_STACK_SIZE) (void)cache->reserve(want);
            if (cache->size() >= want || cache->size() > GFX_DRAW_CACHE_STACK_SIZE) {
                *out_result = s.in(source, cache->data(), cache->size(), renderer);
                return true;
            }
        }
        *out_result = on_stack(source, s, renderer);
        return true;
    }
};
#endif
template <typename Source, typename Renderer>
gfx_result rasterize(const Source& source, fill_rule rule, const srect16& clip, draw_cache* cache, Renderer& renderer) {
    srect16 area;
    if (!source.bounds(&area)) return gfx_result::success;
    area = area.normalize();
    if (!area.intersects(clip)) return gfx_result::success;
    area = area.crop(clip);
    if constexpr (has_thin_draw_v<Source>) {
        gfx_result r;
        if (source.draw_thin(area, cache, make_raster_renderer(renderer), &r)) return r;
    }
#ifdef GFX_SQUEEZE
    if constexpr (has_covers_v<Source>) {
        // a window wholly inside the shape: a rectangle, with no edges to walk
        if (source.covers(area)) return make_raster_renderer(renderer).rect(area.x1, area.y1, int(area.x2) - area.x1 + 1, int(area.y2) - area.y1 + 1, 255);
    }
#endif
#ifndef GFX_RASTER_SMALL
    if constexpr (has_sides_v<Source> && takes_any_order_v<Renderer>) {
        raster_sides s;
        if (source.sides(&s)) {
            gfx_result r = gfx_result::success;
            if (rule == fill_rule::non_zero && s.square && raster_square(s, area, make_raster_renderer(renderer), &r)) return r;
#ifdef GFX_MIRROR
            if (rule == fill_rule::non_zero && raster_mirror::run(make_raster_source(source), s, area, cache, make_raster_renderer(renderer), &r)) return r;
#endif
#ifdef GFX_SQUEEZE
            if (raster_squeeze::run(make_raster_source(source), s, area, rule, cache, make_raster_renderer(renderer), &r)) return r;
#endif
        }
    }
#endif
    return raster_rasterize_core(make_raster_source(source), area, rule, cache, make_raster_renderer(renderer));
}

// ---- shape clips ----

// which side of a clip shape is drawn: inside it, outside it (the complement
// of its coverage), or everything it doesn't wholly cover (draw::shadow()'s
// two ways to stop at the shape)
enum struct raster_clip_side : uint8_t { inside, outside, not_covered };

// Walks one band's clip cells along a row, left to right: the clip's
// coverage as uniform runs between cells and single partial pixels at them.
// Queries must not go back within a row (the sweep emits left to right).
class raster_clip_cursor final {
    const raster_cells* m_cells = nullptr;
    int m_x2 = 0, m_y0 = 0;
    bool m_eo = false;
    raster_clip_side m_side = raster_clip_side::inside;
    int m_row = -1;
    uint16_t m_i = raster_none;
    int32_t m_c = 0;   // running cover left of the next cell
    int m_next = 0;    // the next cell's x (x2 + 1 when there are none)

    void set_next() { m_next = m_i == raster_none ? m_x2 + 1 : m_cells->cell(m_i).x; }
    uint8_t side(uint8_t a) const {
        if (m_side == raster_clip_side::inside) return a;
        return m_side == raster_clip_side::outside ? uint8_t(255 - a) : (a == 255 ? uint8_t(0) : uint8_t(255));
    }

   public:
    void set_side(raster_clip_side s) { m_side = s; }
    void band(const raster_cells& cells, int x2, int y0, bool even_odd) {
        m_cells = &cells;
        m_x2 = x2;
        m_y0 = y0;
        m_eo = even_odd;
        m_row = -1;
    }
    // The clip's alpha at pixel x of row y, and the last pixel (*end) it holds
    // for: a run between cells, or x alone at a cell.
    uint8_t at(int x, int y, int* end) {
        const int row = y - m_y0;
        if (row != m_row) {
            m_row = row;
            m_i = m_cells->head(row);
            m_c = 0;
            set_next();
        }
        for (;;) {
            if (x < m_next) {
                *end = m_next - 1;
                return side(m_c == 0 ? uint8_t(0) : raster_alpha(m_c, m_eo));
            }
            const raster_cell& cl = m_cells->cell(m_i);
            if (x == cl.x) {
                *end = x;
                const int32_t v = (m_c + cl.cover) * (2 * raster_one) - cl.area;
                return side(raster_alpha(v / (2 * raster_one), m_eo));
            }
            m_c += cl.cover;
            m_i = cl.next;
            set_next();
        }
    }
};

// Passes a renderer the drawn shape's coverage times the clip shape's.
template <typename Renderer>
class raster_clip_renderer final {
    static constexpr int k_run = 64;
    Renderer& m_inner;
    raster_clip_cursor m_cur;
    uint8_t m_buf[k_run];
    int m_bx = 0, m_by = 0, m_bn = 0;  // pending partial pixels

    gfx_result flush() {
        if (m_bn == 0) return gfx_result::success;
        const int n = m_bn;
        m_bn = 0;
        return m_inner.cover(m_bx, m_by, n, m_buf);
    }
    gfx_result push(int x, int y, uint8_t a) {
        if (m_bn != 0 && (x != m_bx + m_bn || y != m_by || m_bn == k_run)) {
            const gfx_result r = flush();
            if (r != gfx_result::success) return r;
        }
        if (m_bn == 0) {
            if (a == 0) return gfx_result::success;
            m_bx = x;
            m_by = y;
        }
        m_buf[m_bn++] = a;
        return gfx_result::success;
    }
    static uint8_t mul(uint8_t a, uint8_t b) { return b == 255 ? a : (a == 255 ? b : uint8_t(div255(uint32_t(a) * b))); }

   public:
    explicit raster_clip_renderer(Renderer& inner) : m_inner(inner) {}
    raster_clip_cursor& cursor() { return m_cur; }
    // call at the end of each band: the band's cells are about to be reused
    gfx_result finish() { return flush(); }
    gfx_result cover(int x, int y, int len, const uint8_t* cov) {
        int i = 0;
        while (i < len) {
            int end;
            const uint8_t ca = m_cur.at(x + i, y, &end);
            int last = end - x;
            if (last >= len) last = len - 1;
            if (ca == 0) {
                i = last + 1;
                continue;
            }
            for (; i <= last; ++i) {
                const gfx_result r = push(x + i, y, mul(cov[i], ca));
                if (r != gfx_result::success) return r;
            }
        }
        return gfx_result::success;
    }
    gfx_result solid(int x, int y, int len, uint8_t a) {
        int s = x;
        const int e = x + len - 1;
        while (s <= e) {
            int end;
            const uint8_t ca = m_cur.at(s, y, &end);
            if (end > e) end = e;
            const uint8_t v = mul(a, ca);
            if (v != 0) {
                if (end == s) {
                    // one pixel at a clip edge: batched with its neighbors
                    const gfx_result r = push(s, y, v);
                    if (r != gfx_result::success) return r;
                } else {
                    gfx_result r = flush();
                    if (r != gfx_result::success) return r;
                    r = m_inner.solid(s, y, end - s + 1, v);
                    if (r != gfx_result::success) return r;
                }
            }
            s = end + 1;
        }
        return gfx_result::success;
    }
};

// Splits bytes between the drawn shape's cells and the clip's in proportion
// to their estimates, each part at least one row and cell, 4-aligned.
// Returns the drawn shape's part. 32-bit math.
inline size_t raster_clip_split(size_t bytes, uint32_t est_d, uint32_t est_c) {
    while (est_d > 0xFFFFu || est_c > 0xFFFFu || est_d + est_c > 0xFFFFu) {
        est_d = (est_d >> 1) + 1;
        est_c = (est_c >> 1) + 1;
    }
    const uint32_t tot = est_d + est_c;
    const uint32_t b32 = uint32_t(bytes);  // compared as 32-bit: with a 16-bit size_t (AVR) the test is always true
    size_t d = b32 < 0x10000u ? size_t(b32 * est_d / tot) : (bytes / tot) * est_d;
    d &= ~size_t(3);
    const size_t lo = (raster_cells::bytes_for(1, 1) + 3u) & ~size_t(3);
    if (d < lo) d = lo;
    if (d > bytes - lo) d = (bytes - lo) & ~size_t(3);
    return d;
}

// raster_run with a clip shape: both shapes' cells per band and tile, in two
// parts of mem; the sweep's runs pass through raster_clip_renderer.
inline gfx_result raster_run_clipped_core(const raster_source_ref& source, fill_rule rule, uint32_t est_d, const raster_source_ref& clip_shape,
                                          fill_rule clip_rule, uint32_t est_c, const srect16& area, void* mem, size_t bytes,
                                          const raster_renderer_ref& renderer_in, raster_clip_side side = raster_clip_side::inside) {
    raster_renderer_ref renderer = renderer_in;
    const bool even_odd = rule == fill_rule::even_odd, clip_eo = clip_rule == fill_rule::even_odd;
    const size_t dbytes = raster_clip_split(bytes, est_d, est_c);
    void* const cmem = (uint8_t*)mem + dbytes;
    const size_t cbytes = bytes - dbytes;
    const int total_h = area.y2 - area.y1 + 1;
    const int full_w = area.x2 - area.x1 + 1;
    raster_cells cells, clip;
    raster_clip_renderer<raster_renderer_ref> rn(renderer);
    rn.cursor().set_side(side);
    // the first band's height, planned as in raster_run, on the tighter part
    int h = total_h;
    {
        const uint32_t pd = (est_d / 2u) / uint32_t(total_h) + 1u, pc = (est_c / 2u) / uint32_t(total_h) + 1u;
        const uint32_t fd = uint32_t(dbytes) / (2u * uint32_t(sizeof(uint16_t)) + pd * uint32_t(sizeof(raster_cell)));
        const uint32_t fc = uint32_t(cbytes) / (2u * uint32_t(sizeof(uint16_t)) + pc * uint32_t(sizeof(raster_cell)));
        uint32_t fit = fd < fc ? fd : fc;
        if (raster_cells::bytes_for(total_h, est_d) <= dbytes && raster_cells::bytes_for(total_h, est_c) <= cbytes) fit = uint32_t(total_h);
        if (fit < 1) fit = 1;
        if (fit < uint32_t(h)) h = int(fit);
    }
    // one band (or tile): both shapes' cells, then the sweep through the clip
    auto pass = [&](int x1, int x2, int y, int hh, bool* fits) -> gfx_result {
        *fits = false;
        if (!cells.begin(mem, dbytes, x1, y, x2, hh) || !clip.begin(cmem, cbytes, x1, y, x2, hh)) return gfx_result::out_of_memory;
        {
            raster_sink_ref cs = make_raster_sink(cells);
            source.edges(cs);
        }
        if (!cells.end()) return gfx_result::success;
        {
            raster_sink_ref ks = make_raster_sink(clip);
            clip_shape.edges(ks);
        }
        if (!clip.end()) return gfx_result::success;
        *fits = true;
        rn.cursor().band(clip, x2, y, clip_eo);
        const gfx_result r = raster_sweep(cells, x1, x2, y, hh, even_odd, rn);
        if (r != gfx_result::success) return r;
        return rn.finish();
    };
    int y = area.y1;
    while (y <= area.y2) {
        if (h > area.y2 - y + 1) h = area.y2 - y + 1;
        bool fits;
        gfx_result r = pass(area.x1, area.x2, y, h, &fits);
        if (r != gfx_result::success && !(r == gfx_result::out_of_memory && h > 1)) return r;  // too tall for its heads: halved below
        if (fits) {
            y += h;
            if (cells.count() < cells.capacity() / 4u && clip.count() < clip.capacity() / 4u && h < 0x4000) h *= 2;
            continue;
        }
        if (h > 1) {
            h /= 2;
            continue;
        }
        int x = area.x1, w = full_w / 2;
        if (w < 1) w = 1;
        while (x <= area.x2) {
            int tx2 = x + w - 1;
            if (tx2 > area.x2) tx2 = area.x2;
            r = pass(x, tx2, y, 1, &fits);
            if (r != gfx_result::success) return r;
            if (!fits) {
                if (w == 1) return gfx_result::out_of_memory;  // can't happen: one pixel is one cell each
                w /= 2;
                continue;
            }
            x = tx2 + 1;
        }
        ++y;
        h = 1;
    }
    return gfx_result::success;
}

template <typename Source, typename Clip, typename Renderer>
gfx_result raster_run_clipped(const Source& source, fill_rule rule, uint32_t est_d, const Clip& clip_shape, fill_rule clip_rule, uint32_t est_c,
                              const srect16& area, void* mem, size_t bytes, Renderer& renderer) {
    return raster_run_clipped_core(make_raster_source(source), rule, est_d, make_raster_source(clip_shape), clip_rule, est_c, area, mem, bytes,
                                   make_raster_renderer(renderer));
}
template <typename Source>
uint32_t raster_estimate(const Source& source) {
    if constexpr (has_cells_estimate_v<Source>) {
        return source.cells_estimate();
    } else {
        raster_estimate_sink est;
        source.edges(est);
        return est.cells;
    }
}

GFX_NOINLINE inline gfx_result raster_clipped_on_stack(const raster_source_ref& sr, fill_rule rule, uint32_t est_d, const raster_source_ref& cr, fill_rule clip_rule, uint32_t est_c,
                                                       const srect16& area, const raster_renderer_ref& rr, raster_clip_side side) {
    alignas(max_align) uint8_t stack[GFX_DRAW_CACHE_STACK_SIZE];
    return raster_run_clipped_core(sr, rule, est_d, cr, clip_rule, est_c, area, stack, sizeof(stack), rr, side);
}
// a shape through one side of a clip shape, over an area cropped already
inline gfx_result raster_rasterize_clipped_core(const raster_source_ref& sr, fill_rule rule, const raster_source_ref& cr, fill_rule clip_rule, const srect16& area,
                                                draw_cache* cache, const raster_renderer_ref& rr, raster_clip_side side) {
    const uint32_t est_d = sr.estimate(sr.src), est_c = cr.estimate(cr.src);
    if (est_d == 0 || (est_c == 0 && side == raster_clip_side::inside)) return gfx_result::success;
    const int total_h = area.y2 - area.y1 + 1;
    const uint32_t want_d = raster_cells::bytes_for(total_h, est_d > 0xFFFEu ? 0xFFFEu : est_d);
    const uint32_t want_c = raster_cells::bytes_for(total_h, est_c > 0xFFFEu ? 0xFFFEu : est_c);
    const uint32_t want = want_d > 0xFFFFFFFFu - want_c - 8u ? 0xFFFFFFFFu : want_d + want_c + 8u;
    const size_t min_bytes = 2u * ((raster_cells::bytes_for(1, 1) + 3u) & ~size_t(3));
    if (cache != nullptr) {
        size_t w = size_t(want);
        if constexpr (sizeof(size_t) < sizeof(uint32_t)) {
            if (want > 0xFFFFu) w = size_t(0xFFFFu);  // 16-bit size_t (AVR)
        }
        (void)cache->reserve(w);
        if (cache->size() >= min_bytes) {
            return raster_run_clipped_core(sr, rule, est_d, cr, clip_rule, est_c, area, cache->data(), cache->size(), rr, side);
        }
    }
    return raster_clipped_on_stack(sr, rule, est_d, cr, clip_rule, est_c, area, rr, side);
}
// rasterize() with a clip shape: the area is also cropped to the clip
// shape's bounds, and the cache is asked for both shapes' cells
template <typename Source, typename Clip, typename Renderer>
gfx_result rasterize_clipped(const Source& source, fill_rule rule, const Clip& clip_shape, fill_rule clip_rule, const srect16& clip, draw_cache* cache,
                             Renderer& renderer) {
    srect16 area, cb;
    if (!source.bounds(&area) || !clip_shape.bounds(&cb)) return gfx_result::success;
    area = area.normalize();
    cb = cb.normalize();
    if (!area.intersects(clip) || !area.intersects(cb)) return gfx_result::success;
    area = area.crop(clip);
    if (!area.intersects(cb)) return gfx_result::success;
    area = area.crop(cb);
    return raster_rasterize_clipped_core(make_raster_source(source), rule, make_raster_source(clip_shape), clip_rule, area, cache, make_raster_renderer(renderer),
                                         raster_clip_side::inside);
}

// The edges of a polygon through a path's points, which are pixel corners:
// the edge source behind draw::filled_polygon. The points are the caller's.
class polygon_edges final {
    coord_path m_path;

   public:
    explicit polygon_edges(const coord_path& path) : m_path(path) {}
    bool bounds(srect16* out_bounds) const {
        coord_rect b;
        if (m_path.size() < 3 || !m_path.bounds(&b)) return false;
        // corners: the shape reaches up to, not into, the pixel at x2
        *out_bounds = srect16(coord_pixel(b.x1.raw), coord_pixel(b.y1.raw), coord_pixel(b.x2.raw - 1), coord_pixel(b.y2.raw - 1));
        return b.x2.raw > b.x1.raw && b.y2.raw > b.y1.raw;
    }
    template <typename Sink>
    void edges(Sink& sink) const {
        const size_t n = m_path.size();
        if (n < 3) return;
        coord_point a = m_path[n - 1];
        for (size_t i = 0; i < n; ++i) {
            const coord_point b = m_path[i];
            if (!sink.line(a.x.raw, a.y.raw, b.x.raw, b.y.raw)) return;
            a = b;
        }
    }
};

// a row w wide in one color, straight into memory: n pixels at coverages cov, a in the
// middle, and cov backward. (The sides can share a column.) False, with nothing drawn,
// where the memory can't be had
template <typename Destination, typename W>
GFX_FORCE_INLINE bool blend_mirrored(Destination& dst, int x, int y, int w, const uint8_t* cov, int n, uint8_t a, W color, uint32_t alpha) {
    using blender = mem_blender_t<Destination>;
    constexpr size_t ps = Destination::pixel_type::packed_size;
    const gfx_span s = dst.span(point16(uint16_t(x), uint16_t(y)));
    if (s.data == nullptr || s.length < uint32_t(w) || !blender::ok(s.data)) return false;
    blender b(color);
    uint8_t *p = s.data, *q = p + size_t(w) * ps;
    if (w > 2 * n && a != 0) {
        const uint32_t al = alpha == 255 ? a : div255(a * alpha);
        uint8_t* const m = p + size_t(n) * ps;
        if (al == 255) fill_packed(m, size_t(w - 2 * n), color);
        else if (al != 0) b.put_run(m, w - 2 * n, al);
    }
    for (int i = 0; i < n; ++i, p += ps) {
        q -= ps;
        uint32_t v = cov[i];
        if (alpha != 255) v = div255(v * alpha);
        if (v == 0) continue;
        if (v == 255) {
            blender::store(p, b.solid);
            blender::store(q, b.solid);
        } else {
            b.put(p, v);
            if (q != p) b.put(q, v);
        }
    }
    return true;
}
// n pixels at coverages cov, step bytes from each to the next. (Not in blend_cropped(),
// which is the quicker for having its blender to itself)
template <typename Destination>
GFX_NOINLINE void blend_end(const uint8_t* cov, int n, uint8_t* p, ptrdiff_t step, const mem_blender_t<Destination>& from, uint32_t alpha) {
    mem_blender_t<Destination> b(from);
    for (; n > 0; --n, ++cov, p += step) {
        uint32_t v = *cov;
        if (alpha != 255) v = div255(v * alpha);
        if (v == 255) b.store(p, b.solid);
        else if (v != 0) b.put(p, v);
    }
}
// as much of a mirrored row as is in sight, at one of its ys. False, with nothing drawn,
// where the memory can't be had
template <typename Destination, typename W>
inline bool blend_cropped(Destination& dst, const raster_mirrored_row& d, int y, mem_blender_t<Destination>& to, W color, uint32_t alpha) {
    using blender = mem_blender_t<Destination>;
    constexpr size_t ps = Destination::pixel_type::packed_size;
    // from the first pixel that's wanted, to the last
    const int first = d.left1, len = d.w - d.right1 - first;
    if (len <= 0) return true;
    const gfx_span s = dst.span(point16(uint16_t(d.x + first), uint16_t(y)));
    if (s.data == nullptr || s.length < uint32_t(len) || !blender::ok(s.data)) return false;
    if (d.mid1 < d.mid2) {
        const uint32_t al = alpha == 255 ? d.a : div255(d.a * alpha);
        uint8_t* const m = s.data + size_t(d.mid1 - first) * ps;
        if (al == 255) fill_packed(m, size_t(d.mid2 - d.mid1), color);
        else if (al != 0) to.put_run(m, d.mid2 - d.mid1, al);
    }
    uint8_t *p = s.data, *q = p + size_t(len) * ps;
    // (in locals: the pixels could be the row's members, for all the compiler knows)
    const uint8_t* const cov = d.cov;
    int i = d.left1, j = d.right1;
    const int left = d.left2, right = d.right2;
    if (i == j) {
        // both ends at once, as far as they both go
        blender b(to);
        for (const int n = left < right ? left : right; i < n; ++i, p += ps) {
            q -= ps;
            uint32_t v = cov[i];
            if (alpha != 255) v = div255(v * alpha);
            if (v == 0) continue;
            if (v == 255) {
                blender::store(p, b.solid);
                blender::store(q, b.solid);
            } else {
                b.put(p, v);
                b.put(q, v);
            }
        }
        j = i;
    }
    if (i < left) blend_end<Destination>(cov + i, left - i, p, ptrdiff_t(ps), to, alpha);
    if (j < right) blend_end<Destination>(cov + j, right - j, q - ps, -ptrdiff_t(ps), to, alpha);
    return true;
}

// Draws coverage runs in one solid color. Destinations that can be read are
// blended by coverage; write-only destinations get the pixels at least half
// covered, opaque.
template <typename Destination, typename PixelType>
class solid_span_renderer final {
    static constexpr bool readable = is_draw_source_v<Destination>;
    Destination& m_dst;
    solid_writer<Destination, PixelType> m_w;

   public:
    solid_span_renderer(Destination& dst, PixelType color, const srect16* clip) : m_dst(dst), m_w(dst, color, clip) {}
    // the draw's transform and cache don't matter to one color
    template <typename Transform>
    solid_span_renderer(Destination& dst, PixelType color, const srect16* clip, const Transform&, draw_cache*) : m_dst(dst), m_w(dst, color, clip) {}
    static constexpr bool any_order = true;
    bool visible() const { return m_w.visible(); }
    const srect16& clip() const { return m_w.clip(); }
    // a dense row straight into the destination's memory: the sums become
    // coverage and the coverage pixels in one pass, with no span in between.
    // The pixels are the ones raster_sweep_dense_rule() and blend_row() give.
    static constexpr bool draws_rows = readable && mem_blender_t<Destination>::available;
    bool row(raster_dense_row& d, int y) {
        if constexpr (draws_rows) {
            using blender = mem_blender_t<Destination>;
            using P = typename Destination::pixel_type;
            constexpr size_t ps = P::packed_size;
            const gfx_span s = m_dst.span(point16(uint16_t(d.x1), uint16_t(y)));
            if (s.data == nullptr || s.length < uint32_t(d.w) || !blender::ok(s.data)) return false;
            uint8_t* const mem = s.data;
            blender b(m_w.color());
            const uint32_t alpha = m_w.alpha();
            int32_t* const acc = d.acc;
            const int32_t w = d.w;
            // columns i on (n of them), all at coverage a (not 0)
            const auto run = [&](int32_t i, int32_t n, uint32_t a) {
                if (alpha != 255) a = div255(a * alpha);
                uint8_t* p = mem + size_t(i) * ps;
                if (a >= 255) {
                    fill_packed(p, size_t(n), m_w.color());
                } else if (a != 0) {
                    b.put_run(p, n, a);
                }
            };
            if (w <= 32) {
                // a small shape: finding its runs would cost more than its pixels
                const uint32_t bits = d.mask[0];
                if (bits == 0) return true;
                d.mask[0] = 0;
                int32_t i = raster_ctz(bits);
                // the last column a cell or its spill is in: past it, only a sum that's left
                uint32_t rest = bits >> i;
                uint8_t* p = mem + size_t(i) * ps;
                int32_t sum = 0;
                uint32_t a = 0;
                for (; i < w; ++i, p += ps, rest >>= 1) {
                    const int32_t v = acc[i];
                    if (v != 0) {
                        acc[i] = 0;
                        sum += v;
                        a = (sum < 0 ? 0u - uint32_t(sum) : uint32_t(sum)) >> (raster_shift + 1);
                        if (a > 255) a = 255;
                        if (alpha != 255) a = div255(a * alpha);
                    }
                    if (a == 255) {
                        blender::store(p, b.solid);
                        // solid up to the next cell
                        const int32_t n = (rest & 1u) != 0 ? 0 : rest == 0 ? w - 1 - i : raster_ctz(rest) - 1;
                        if (n > 3) {
                            fill_packed(p + ps, size_t(n), m_w.color());
                            i += n;
                            p += size_t(n) * ps;
                            rest >>= n;
                        }
                    } else if (a != 0) {
                        b.put(p, a);
                    } else if (rest == 0) {
                        break;
                    }
                }
                acc[w] = 0;
                return true;
            }
            int32_t sum = 0, prev = 0;  // prev: the first column not drawn yet
            uint32_t carry = 0;         // (as in raster_sweep_dense_rule())
            for (int32_t wd = d.minw; wd <= d.maxw; ++wd) {
                const uint32_t raw = d.mask[wd];
                uint32_t bits = raw | (raw << 1) | carry;
                carry = raw >> 31;
                if (bits == 0) continue;
                d.mask[wd] = 0;
                if (wd == d.maxw) {
                    const int32_t valid = w - wd * 32;
                    if (valid < 32) bits &= (uint32_t(1) << valid) - 1u;
                }
                while (bits != 0) {
                    const int first = raster_ctz(bits);
                    const uint32_t nb = bits + (bits & (0u - bits));
                    bits &= nb;
                    int32_t i = wd * 32 + first;
                    const int32_t end = wd * 32 + (nb == 0 ? 32 : raster_ctz(nb));
                    if (i != prev && sum != 0) {
                        const uint32_t a = raster_alpha_sum<0>(sum, false);
                        if (a != 0) run(prev, i - prev, a);
                    }
                    prev = end;
                    uint8_t* p = mem + size_t(i) * ps;
                    for (; i < end; ++i, p += ps) {
                        sum += acc[i];
                        acc[i] = 0;
                        uint32_t a = (sum < 0 ? 0u - uint32_t(sum) : uint32_t(sum)) >> (raster_shift + 1);
                        if (a == 0) continue;
                        if (a > 255) a = 255;
                        if (alpha != 255) a = div255(a * alpha);
                        if (a == 255) blender::store(p, b.solid);
                        else if (a != 0) b.put(p, a);
                    }
                }
            }
            acc[w] = 0;
            if (sum != 0 && prev < w) {
                const uint32_t a = raster_alpha_sum<0>(sum, false);
                if (a != 0) run(prev, w - prev, a);
            }
            return true;
        } else {
            (void)d, (void)y;
            return false;
        }
    }
    // len pixels from x, each at its own coverage
    gfx_result cover(int x, int y, int len, const uint8_t* cov) {
        if constexpr (readable) {
            return blend_row(m_dst, x, y, len, m_w.color(), cov, m_w.alpha());
        } else {
            int i = 0;
            while (i < len) {
                while (i < len && cov[i] < 128) ++i;
                const int s = i;
                while (i < len && cov[i] >= 128) ++i;
                if (i > s) {
                    const gfx_result r = m_w.hline(x + s, x + i - 1, y);
                    if (r != gfx_result::success) return r;
                }
            }
            return gfx_result::success;
        }
    }
    // w by h pixels from (x, y), all at coverage a (1..255)
    static constexpr bool draws_rects = true;
    gfx_result rect(int x, int y, int w, int h, uint8_t a) {
        if (a == 255 && (!readable || m_w.alpha() == 255)) return m_w.rect(x, y, x + w - 1, y + h - 1);
        if constexpr (draws_rows) {
            using blender = mem_blender_t<Destination>;
            const uint32_t al = div255(uint32_t(a) * m_w.alpha());
            const gfx_span s = m_dst.span(point16(uint16_t(x), uint16_t(y))), n = m_dst.span(point16(uint16_t(x), uint16_t(h > 1 ? y + 1 : y)));
            if (al != 0 && s.data != nullptr && n.data != nullptr && s.length >= uint32_t(w) && blender::ok(s.data) && blender::ok(n.data)) {
                blender b(m_w.color());
                uint8_t* p = s.data;
                for (; h > 0; --h, p += n.data - s.data) b.put_run(p, w, al);
                return gfx_result::success;
            }
        }
        gfx_result r = gfx_result::success;
        for (; h > 0 && r == gfx_result::success; --h, ++y) r = solid(x, y, w, a);
        return r;
    }
    // a row w wide: n pixels at coverages cov, a in the middle, and cov backward. (The
    // sides can share a column)
    static constexpr bool draws_mirrored = draws_rows;
    bool mirrored(int x, int y, int w, const uint8_t* cov, int n, uint8_t a) {
        if constexpr (draws_rows) {
            return blend_mirrored(m_dst, x, y, w, cov, n, a, m_w.color(), m_w.alpha());
        } else {
            (void)x, (void)y, (void)w, (void)cov, (void)n, (void)a;
            return false;
        }
    }
    // and as much of one as is in sight
    bool cropped(const raster_mirrored_row& d) {
        if constexpr (draws_rows) {
            mem_blender_t<Destination> b(m_w.color());
            // (one row's memory is like another's: if the first can be had, so can the next)
            for (int k = 0; k < d.count; ++k)
                if (!blend_cropped(m_dst, d, d.ys[k], b, m_w.color(), m_w.alpha())) return false;
            return true;
        } else {
            (void)d;
            return false;
        }
    }
    // len pixels from x, all at coverage a (1..255)
    gfx_result solid(int x, int y, int len, uint8_t a) {
        if (a == 255) return m_w.hline(x, x + len - 1, y);
        if constexpr (readable) {
            const uint8_t al = uint8_t(div255(uint32_t(a) * m_w.alpha()));
            if (al == 0) return gfx_result::success;
            return blend_row(m_dst, x, y, len, m_w.color(), nullptr, al);
        } else {
            return a >= 128 ? m_w.hline(x, x + len - 1, y) : gfx_result::success;
        }
    }
};

// The renderer for a draw's paint: one color (any pixel) goes to
// solid_span_renderer, exactly as before paints existed. Gradients, textures
// and other paints get paint_span_renderer, from gfx_draw_paint.hpp, which
// specializes this for them.
template <typename T>
struct paint_requires_header {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool paint_requires_header_v = paint_requires_header<T>::value;
template <typename Destination, typename Paint, typename = void>
struct span_renderer_select {
    static_assert(paint_requires_header_v<Paint>,
                  "not a pixel or paint type (gradients and textures need gfx_draw_paint.hpp, which gfx.hpp includes)");
    using type = void;
};
template <typename Destination, typename PixelType>
struct span_renderer_select<Destination, PixelType, enable_if_t<is_pixel_v<PixelType>>> {
    using type = solid_span_renderer<Destination, PixelType>;
};
template <typename Destination, typename Paint>
using span_renderer_t = typename span_renderer_select<Destination, Paint>::type;

}  // namespace helpers

/// @brief A clip shape for the anti-aliased draws: draw only inside shape (any edge
/// source: a generator such as rounded_rectangle_edges, or a polygon), and
/// optionally inside a rectangle too. Coverage is the drawn shape's times the
/// clip shape's, anti-aliased (like SVG clip-path). Make one with
/// clip_to(). The shape is held by value; a polygon's points are not
/// copied, so they must outlive the draw.
template <typename Shape>
struct shape_clip {
    /// @brief The clip shape.
    Shape shape;
    /// @brief How the clip shape's overlapping and self-intersecting areas are decided.
    fill_rule rule;
    /// @brief The clipping rectangle as well, when has_rect is true.
    srect16 rect;
    /// @brief Whether rect also clips.
    bool has_rect;
    /// @brief The clipping rectangle, or null when there is none.
    /// @return a pointer to rect, or null
    const srect16* rect_ptr() const { return has_rect ? &rect : nullptr; }
};

namespace helpers {
template <typename S>
struct is_draw_clip<shape_clip<S>> {
    static constexpr bool value = true;
};
template <typename T>
struct is_shape_clip {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool is_shape_clip_v = is_shape_clip<T>::value;
template <typename S>
struct is_shape_clip<shape_clip<S>> {
    static constexpr bool value = true;
};
}  // namespace helpers

namespace helpers {
// ---- transforms ----

// the root of x * x + y * y, never under it and at most a few parts in 16384 over
inline uint32_t raster_hypot(uint32_t x, uint32_t y) {
    // (15 bits of each, so the squares add up in 32)
    int shift = 0;
    for (uint32_t m = x | y; m > 32767u; m >>= 1) ++shift;
    if (shift != 0) {
        x = (x >> shift) + 1u;
        y = (y >> shift) + 1u;
    }
    if (x == 0 || y == 0) return (x + y) << shift;
    return (math::isqrt32(x * x + y * y) + 1u) << shift;
}
// How much a transform stretches the vector it stretches most, 16.16: 1 for any
// rotation. bound is its max_scale(), which the answer is never over. A hair
// over the exact value at most (see raster_hypot).
inline uint32_t raster_max_stretch(int32_t a, int32_t b, int32_t c, int32_t d, uint32_t bound) {
    // a scale, quarter turned or not: the bound is exact
    if ((b == 0 && c == 0) || (a == 0 && d == 0)) return bound;
    const auto mag = [](int32_t v) { return uint32_t(v < 0 ? -v : v); };
    // (halved first, so nothing overflows)
    a /= 2, b /= 2, c /= 2, d /= 2;
    const uint32_t turn = raster_hypot(mag(a + d), mag(b - c)), skew = raster_hypot(mag(a - d), mag(b + c));
    return skew >= bound || turn >= bound - skew ? bound : turn + skew;
}
// a matrix in the rasterizer's units: 16.16 linear terms and a 24.8
// translation. Points map in 32-bit (fx16_mul splits the products).
struct raster_xform final {
    int32_t a, b, c, d, e, f;
    explicit raster_xform(const matrix& xform)
        : a(xform.a.raw), b(xform.b.raw), c(xform.c.raw), d(xform.d.raw), e(round_div_pow2(xform.e.raw)), f(round_div_pow2(xform.f.raw)) {}
    bool is_identity() const { return a == 65536 && b == 0 && c == 0 && d == 65536 && e == 0 && f == 0; }
    GFX_FORCE_INLINE void map(int32_t x, int32_t y, int32_t* ox, int32_t* oy) const {
        *ox = fx16_mul(a, x) + fx16_mul(c, y) + e;
        *oy = fx16_mul(b, x) + fx16_mul(d, y) + f;
    }
    // an upper bound on how much the transform stretches any vector, 16.16:
    // max(|a| + |b|, |c| + |d|), which bounds |dx'| + |dy'| by (|dx| + |dy|)
    uint32_t max_scale() const {
        const uint32_t sx = uint32_t(a < 0 ? -a : a) + uint32_t(b < 0 ? -b : b), sy = uint32_t(c < 0 ? -c : c) + uint32_t(d < 0 ? -d : d);
        return sx > sy ? sx : sy;
    }
    // how much it stretches the vector it stretches most, 16.16: for cutting curves
    uint32_t max_stretch() const { return raster_max_stretch(a, b, c, d, max_scale()); }

   private:
    // a 16.16 pixel value in 24.8, rounded
    static int32_t round_div_pow2(int32_t v) { return (v + 128) >> 8; }
};
#ifndef GFX_NO_FLOATING_POINT
// a matrixr as it is: each point maps in float, straight to 24.8, so the
// float transform keeps its precision (a large viewBox scaled down a lot)
// and only the vertices pay for float math, never the pixels
struct raster_xformr final {
    float a, b, c, d, e, f;  // e, f in 24.8 units
    explicit raster_xformr(const matrixr& xform) : a(xform.a), b(xform.b), c(xform.c), d(xform.d), e(xform.e * float(raster_one)), f(xform.f * float(raster_one)) {}
    bool is_identity() const { return a == 1 && b == 0 && c == 0 && d == 1 && e == 0 && f == 0; }
    GFX_FORCE_INLINE void map(int32_t x, int32_t y, int32_t* ox, int32_t* oy) const {
        const float fx = float(x), fy = float(y);
        *ox = to24_8(a * fx + c * fy + e);
        *oy = to24_8(b * fx + d * fy + f);
    }
    uint32_t max_scale() const {
        const float s1 = abs_(a) + abs_(b), s2 = abs_(c) + abs_(d), s = s1 > s2 ? s1 : s2;
        return s >= 32767.f ? 0x7FFFFFFFu : uint32_t(s * 65536.f + 0.5f);
    }
    uint32_t max_stretch() const {
        const uint32_t bound = max_scale();
        if (bound == 0x7FFFFFFFu) return bound;
        const auto fx = [](float v) { return int32_t(v * 65536.f); };
        return raster_max_stretch(fx(a), fx(b), fx(c), fx(d), bound);
    }

   private:
    static float abs_(float v) { return v < 0 ? -v : v; }
    // rounded, and clamped to what the rasterizer's 32-bit math takes
    // (|v| < 2^30: far outside any int16 pixel, but no overflow)
    static int32_t to24_8(float v) {
        if (v >= 1073741824.f) return 1073741824;
        if (v <= -1073741824.f) return -1073741824;
        return int32_t(v < 0 ? v - 0.5f : v + 0.5f);
    }
};
#endif
// the rasterizer's form of a transform: 16.16 for matrix, float for matrixr
GFX_FORCE_INLINE raster_xform make_raster_xform(const matrix& xform) { return raster_xform(xform); }
#ifndef GFX_NO_FLOATING_POINT
GFX_FORCE_INLINE raster_xformr make_raster_xform(const matrixr& xform) { return raster_xformr(xform); }
#endif

// true for an edge source with void scale_steps(uint32_t): a generator that
// picks its chord count, told how far a transform stretches it (16.16)
template <typename T, typename = void>
struct has_scale_steps {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_scale_steps_v = has_scale_steps<T>::value;
template <typename T>
struct has_scale_steps<T, void_t<decltype(declval_helper<T&>().scale_steps(uint32_t(0)))>> {
    static constexpr bool value = true;
};
// true for an edge source with gfx_result status() const: one that can fail to
// be made, as text_edges can. Draws return it, when it isn't success
template <typename T, typename = void>
struct has_source_status {
    static constexpr bool value = false;
};
template <typename T>
inline constexpr bool has_source_status_v = has_source_status<T>::value;
template <typename T>
struct has_source_status<T, enable_if_t<is_same_v<decltype(declval_helper<const T&>().status()), gfx_result>>> {
    static constexpr bool value = true;
};
template <typename Source>
GFX_FORCE_INLINE gfx_result source_status(const Source& source) {
    if constexpr (has_source_status_v<Source>) {
        return source.status();
    } else {
        (void)source;
        return gfx_result::success;
    }
}
// the status of a clip's shape. A rectangle, or no clip, can't fail
template <typename Clip>
GFX_FORCE_INLINE gfx_result clip_status(const Clip& clip) {
    if constexpr (is_shape_clip_v<Clip>) {
        return source_status(clip.shape);
    } else {
        (void)clip;
        return gfx_result::success;
    }
}
}  // namespace helpers

/// @brief An edge source drawn through a transform: the inner source's edges, each
/// mapped as the rasterizer asks for it (nothing stored). Make one with
/// transform(). Holds the inner source by value (a polygon's points
/// are not copied, so they must outlive the draw).
template <typename Source, typename Xform>
class transformed_edges final {
    Source m_src;
    Xform m_x;

    template <typename Sink>
    struct mapper final {
        Sink& sink;
        const Xform& x;
        bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
            int32_t a0, b0, a1, b1;
            x.map(x0, y0, &a0, &b0);
            x.map(x1, y1, &a1, &b1);
            return sink.line(a0, b0, a1, b1);
        }
    };

   public:
    /// @brief Wraps src (a generator adds chords for how far x stretches it).
    /// @param src the source
    /// @param x the x coordinate
    transformed_edges(const Source& src, const Xform& x) : m_src(src), m_x(x) {
        if constexpr (helpers::has_scale_steps_v<Source>) m_src.scale_steps(m_x.max_stretch());
    }
    /// @brief Whether the source could be made, when it can say.
    /// @return the source's status
    template <typename S = Source, typename = helpers::enable_if_t<helpers::has_source_status_v<S>>>
    gfx_result status() const {
        return m_src.status();
    }
    /// @brief The pixels the transformed bounds' corners span.
    /// @param out_bounds receives the result
    /// @return false when the transformed shape covers no pixels
    bool bounds(srect16* out_bounds) const {
        srect16 b;
        if (!m_src.bounds(&b)) return false;
        b = b.normalize();
        const int32_t xs[2] = {int32_t(b.x1) * helpers::raster_one, (int32_t(b.x2) + 1) * helpers::raster_one};
        const int32_t ys[2] = {int32_t(b.y1) * helpers::raster_one, (int32_t(b.y2) + 1) * helpers::raster_one};
        int32_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        for (int i = 0; i < 4; ++i) {
            int32_t x, y;
            m_x.map(xs[i & 1], ys[i >> 1], &x, &y);
            if (i == 0 || x < x1) x1 = x;
            if (i == 0 || x > x2) x2 = x;
            if (i == 0 || y < y1) y1 = y;
            if (i == 0 || y > y2) y2 = y;
        }
        auto px = [](int32_t v) -> int16_t {
            v = v >> helpers::raster_shift;  // floor
            return int16_t(v < -32768 ? -32768 : (v > 32767 ? 32767 : v));
        };
        // x2/y2 are corners: the last pixel is the one before, unless it's fractional
        *out_bounds = srect16(px(x1), px(y1), px(x2 - 1), px(y2 - 1));
        return true;
    }
    /// @brief The source's estimate stretched by the transform, when it has one.
    /// @return the result
    template <typename S = Source, typename = helpers::enable_if_t<helpers::has_cells_estimate_v<S>>>
    uint32_t cells_estimate() const {
        const uint32_t est = m_src.cells_estimate(), s = m_x.max_scale();
        if (s <= 65536u) return est;
        const uint32_t whole = s >> 16, frac = s & 0xFFFFu;
        if (whole != 0 && est > 0xFFFFFFFFu / (whole + 1u)) return 0xFFFFFFFFu;
        // est * frac / 65536 in 32-bit: est split at bit 16
        return est * whole + (est >> 16) * frac + (((est & 0xFFFFu) * frac) >> 16) + 1u;
    }
    /// @brief Calls sink.line() for each of the source's edges, transformed.
    /// @param sink receives the edges
    template <typename Sink>
    void edges(Sink& sink) const {
        mapper<Sink> m{sink, m_x};
        m_src.edges(m);
    }
    /// @brief The inner source.
    /// @return the inner source
    const Source& source() const { return m_src; }
};

namespace helpers {
// a user's edge source by reference, so draw::rasterize through a transform
// doesn't copy it
template <typename Source>
class transformed_source_ref final {
    const Source& m_s;

   public:
    explicit transformed_source_ref(const Source& s) : m_s(s) {}
    const Source& source() const { return m_s; }
    bool bounds(srect16* out_bounds) const { return m_s.bounds(out_bounds); }
    template <typename S = Source, typename = enable_if_t<has_cells_estimate_v<S>>>
    uint32_t cells_estimate() const {
        return m_s.cells_estimate();
    }
    template <typename Sink>
    void edges(Sink& sink) const {
        m_s.edges(sink);
    }
};

// the source a runtime identity draws: a user's source unwrapped, so that
// branch reuses the plain draw's instantiation instead of adding one
template <typename Source>
GFX_FORCE_INLINE const Source& raster_plain(const Source& s) {
    return s;
}
template <typename Source>
GFX_FORCE_INLINE const Source& raster_plain(const transformed_source_ref<Source>& s) {
    return s.source();
}

// rasterizes source with paint through clip (none, a rect, or a shape clip),
// with no transform
template <typename Destination, typename Source, typename Paint, typename Clip>
gfx_result raster_draw_plain(Destination& destination, const Source& source, Paint paint, fill_rule rule, draw_cache* cache, const Clip& clip) {
    if constexpr (is_shape_clip_v<Clip>) {
        span_renderer_t<Destination, Paint> rn(destination, paint, clip.rect_ptr(), identity_matrix(), cache);
        if (!rn.visible()) return gfx_result::success;
        return rasterize_clipped(source, rule, clip.shape, clip.rule, rn.clip(), cache, rn);
    } else {
        span_renderer_t<Destination, Paint> rn(destination, paint, clip_rect(clip), identity_matrix(), cache);
        if (!rn.visible()) return gfx_result::success;
        return rasterize(source, rule, rn.clip(), cache, rn);
    }
}
// draws a source through a transform (a matrix that is the identity: none,
// after one check, reusing the plain draw's code). The transform moves the
// drawn shape only: a clip rect or clip shape stays in destination
// coordinates (place a clip shape with transform()).
template <typename Destination, typename Source, typename Paint, typename Transform, typename Clip>
gfx_result rasterize_xf(Destination& destination, const Source& source, Paint paint, fill_rule rule, const Transform& xform, draw_cache* cache, const Clip& clip) {
    const auto x = make_raster_xform(xform);
    if (x.is_identity()) return raster_draw_plain(destination, raster_plain(source), paint, rule, cache, clip);
    if constexpr (is_shape_clip_v<Clip>) {
        span_renderer_t<Destination, Paint> rn(destination, paint, clip.rect_ptr(), xform, cache);
        if (!rn.visible()) return gfx_result::success;
        return rasterize_clipped(transformed_edges<Source, decltype(x)>(source, x), rule, clip.shape, clip.rule, rn.clip(), cache, rn);
    } else {
        span_renderer_t<Destination, Paint> rn(destination, paint, clip_rect(clip), xform, cache);
        if (!rn.visible()) return gfx_result::success;
        return rasterize(transformed_edges<Source, decltype(x)>(source, x), rule, rn.clip(), cache, rn);
    }
}
// The one entry point of every anti-aliased draw: rasterizes source (an edge
// source) with paint (a pixel or a paint) under rule, through xform
// (identity_matrix: no transform, decided at compile time; a matrix or a
// matrixr) and clip (no_clip, an srect16 or a shape_clip). Under a transform
// a source with scale_steps is copied, so its curves can be cut finer for the
// stretch; others are referenced.
template <typename Destination, typename Source, typename Paint, typename Transform, typename Clip>
gfx_result raster_draw(Destination& destination, const Source& source, Paint paint, fill_rule rule, const Transform& xform, draw_cache* cache, const Clip& clip) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    static_assert(is_draw_clip_v<Clip>, "clip must be an srect16 or a clip shape from clip_to()");
    // a shape that's empty because it failed isn't the same as one with nothing in it,
    // and neither is a clip
    gfx_result status = source_status(source);
    if (status == gfx_result::success) status = clip_status(clip);
    if (status != gfx_result::success) return status;
    if constexpr (is_same_v<Transform, identity_matrix>) {
        (void)xform;
        return raster_draw_plain(destination, source, paint, rule, cache, clip);
    } else if constexpr (has_scale_steps_v<Source>) {
        return rasterize_xf(destination, source, paint, rule, xform, cache, clip);
    } else {
        return rasterize_xf(destination, transformed_source_ref<Source>(source), paint, rule, xform, cache, clip);
    }
}
}  // namespace helpers

namespace draw {
// Every anti-aliased draw takes, after its geometry, a paint: a color in any
// pixel type, a gradient, a texture (or any draw source), a solid_paint or an
// any_paint (see gfx_draw_paint.hpp). Its last argument is an optional clip:
// leave it off, pass an srect16 (in destination coordinates), or pass a clip
// shape from clip_to(). Each draw also has a form with a transform
// (matrix::identity, a matrix or a matrixr) before the cache: the transform
// moves the drawn shape and its paint, never the clip.

/// @brief Rasterizes any edge source (see gfx_draw_raster.hpp), anti-aliased.
/// This is what the anti-aliased shapes are built on; use it directly for
/// shapes of your own.
/// @param destination the draw destination
/// @param source the edge source
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw, or the status() of the source or the clip's shape, if it has one and it isn't success
template <typename Destination, typename Source, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> rasterize(Destination& destination, const Source& source, Paint paint,
                                                                        fill_rule rule = fill_rule::non_zero,
                                                                        const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::raster_draw(destination, source, paint, rule, identity_matrix(), helpers::draw_scratch(scratch), clip);
}
/// @brief rasterize() with a draw cache: scratch memory so big shapes and gradients draw faster.
/// @param destination the draw destination
/// @param source the edge source
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Source, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> rasterize(Destination& destination, const Source& source, Paint paint,
                                                                        fill_rule rule, draw_cache& cache,
                                                                        const Clip& clip = Clip()) {
    return helpers::raster_draw(destination, source, paint, rule, identity_matrix(), &cache, clip);
}
/// @brief Rasterizes any edge source through a transform, anti-aliased.
/// @param destination the draw destination
/// @param source the edge source
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param xform matrix::identity (no cost), a matrix or a matrixr
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Source, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> rasterize(Destination& destination, const Source& source,
                                                                                                     Paint paint, fill_rule rule, const Transform& xform, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::raster_draw(destination, source, paint, rule, xform, helpers::draw_scratch(scratch), clip);
}
/// @brief rasterize() with a draw cache: scratch memory so big shapes and gradients draw faster.
/// @param destination the draw destination
/// @param source the edge source
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param xform matrix::identity (no cost), a matrix or a matrixr
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Source, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> rasterize(Destination& destination, const Source& source,
                                                                                                     Paint paint, fill_rule rule, const Transform& xform,
                                                                                                     draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::raster_draw(destination, source, paint, rule, xform, &cache, clip);
}

/// @brief Fills the polygon through a path's points, anti-aliased. Points
/// are pixel corners: the square (0,0) (4,0) (4,4) (0,4) covers pixels 0 to 3
/// exactly, the same pixels fast_filled_polygon fills.
/// @param destination the draw destination
/// @param path the points; the last connects back to the first
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> filled_polygon(Destination& destination, const coord_path& path, Paint paint,
                                                                             fill_rule rule = fill_rule::non_zero,
                                                                             const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::raster_draw(destination, helpers::polygon_edges(path), paint, rule, identity_matrix(), helpers::draw_scratch(scratch), clip);
}
/// @brief filled_polygon() with a draw cache: scratch memory so big shapes and gradients draw faster.
/// @param destination the draw destination
/// @param path the points; the last connects back to the first
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_draw_clip_v<Clip>, gfx_result> filled_polygon(Destination& destination, const coord_path& path, Paint paint,
                                                                             fill_rule rule, draw_cache& cache,
                                                                             const Clip& clip = Clip()) {
    return helpers::raster_draw(destination, helpers::polygon_edges(path), paint, rule, identity_matrix(), &cache, clip);
}
/// @brief filled_polygon() through a transform.
/// @param destination the draw destination
/// @param path the points; the last connects back to the first
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param xform matrix::identity (no cost), a matrix or a matrixr
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> filled_polygon(Destination& destination, const coord_path& path,
                                                                                                          Paint paint, fill_rule rule, const Transform& xform,
                                                                                                          const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::raster_draw(destination, helpers::polygon_edges(path), paint, rule, xform, helpers::draw_scratch(scratch), clip);
}
/// @brief filled_polygon() with a draw cache: scratch memory so big shapes and gradients draw faster.
/// @param destination the draw destination
/// @param path the points; the last connects back to the first
/// @param paint a color in any pixel type, or a paint
/// @param rule how overlapping and self-intersecting areas are decided
/// @param xform matrix::identity (no cost), a matrix or a matrixr
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw
template <typename Destination, typename Paint, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> filled_polygon(Destination& destination, const coord_path& path,
                                                                                                          Paint paint, fill_rule rule, const Transform& xform,
                                                                                                          draw_cache& cache,
                                                                                                          const Clip& clip = Clip()) {
    return helpers::raster_draw(destination, helpers::polygon_edges(path), paint, rule, xform, &cache, clip);
}

}  // namespace draw
/// @brief Makes a clip shape for the anti-aliased draws from any edge source.
/// @param shape the clip shape (an edge source such as ellipse_edges or
///   rounded_rectangle_edges); copied into the clip
/// @param rule how the clip shape's overlapping areas are decided
/// @return the clip, to pass as a draw's clip argument
template <typename Shape, typename = helpers::enable_if_t<!helpers::is_path_v<Shape>>>
shape_clip<Shape> clip_to(const Shape& shape, fill_rule rule = fill_rule::non_zero) {
    return shape_clip<Shape>{shape, rule, srect16(), false};
}
/// @brief Makes a clip shape for the anti-aliased draws from any edge source,
/// cropped to a rectangle as well.
/// @param shape the clip shape; copied into the clip
/// @param rule how the clip shape's overlapping areas are decided
/// @param rect a clipping rectangle as well, in destination coordinates
/// @return the clip, to pass as a draw's clip argument
template <typename Shape, typename = helpers::enable_if_t<!helpers::is_path_v<Shape>>>
shape_clip<Shape> clip_to(const Shape& shape, fill_rule rule, const srect16& rect) {
    return shape_clip<Shape>{shape, rule, rect, true};
}
/// @brief Makes a clip shape from the polygon through a path's points (pixel
/// corners, as filled_polygon). The points must outlive the draw.
/// @param path the points, of any coordinate type, in RAM or PROGMEM
/// @param rule how the polygon's overlapping areas are decided
/// @return the clip, to pass as a draw's clip argument
inline shape_clip<helpers::polygon_edges> clip_to(const coord_path& path, fill_rule rule = fill_rule::non_zero) {
    return shape_clip<helpers::polygon_edges>{helpers::polygon_edges(path), rule, srect16(), false};
}
/// @brief Makes a clip shape from the polygon through a path's points,
/// cropped to a rectangle as well. The points must outlive the draw.
/// @param path the points, of any coordinate type, in RAM or PROGMEM
/// @param rule how the polygon's overlapping areas are decided
/// @param rect a clipping rectangle as well, in destination coordinates
/// @return the clip, to pass as a draw's clip argument
inline shape_clip<helpers::polygon_edges> clip_to(const coord_path& path, fill_rule rule, const srect16& rect) {
    return shape_clip<helpers::polygon_edges>{helpers::polygon_edges(path), rule, rect, true};
}
/// @brief clip_to() for a path.
/// @param path the points (they must outlive the draw)
/// @param rule how the polygon's overlapping areas are decided
/// @return the clip, to pass as a draw's clip argument
template <typename PointT, memory_space Space>
shape_clip<helpers::polygon_edges> clip_to(const basic_path<PointT, Space>& path, fill_rule rule = fill_rule::non_zero) {
    return clip_to(coord_path(path), rule);
}
/// @brief clip_to() for a path, cropped to a rectangle as well.
/// @param path the points (they must outlive the draw)
/// @param rule how the polygon's overlapping areas are decided
/// @param rect a clipping rectangle as well, in destination coordinates
/// @return the clip, to pass as a draw's clip argument
template <typename PointT, memory_space Space>
shape_clip<helpers::polygon_edges> clip_to(const basic_path<PointT, Space>& path, fill_rule rule, const srect16& rect) {
    return clip_to(coord_path(path), rule, rect);
}
/// @brief An edge source through a transform:
/// the shape's edges moved by xform (mapped as the rasterizer asks; nothing
/// stored). Use it to position a clip shape with its own matrix, since a
/// draw's matrix moves only the drawn shape. Generators add chords for how
/// far xform stretches them.
/// @param shape the edge source (copied in; a polygon's points are not)
/// @param xform the transform: matrix::identity returns shape itself
/// @return the shape itself
template <typename Shape, typename = helpers::enable_if_t<!helpers::is_path_v<Shape>>>
Shape transform(const Shape& shape, identity_matrix xform) {
    (void)xform;
    return shape;
}
/// @brief The same, through a 16.16 matrix.
/// @param shape the edge source (copied in; a polygon's points are not)
/// @param xform the transform
/// @return the same, through a 16.16 matrix
template <typename Shape, typename = helpers::enable_if_t<!helpers::is_path_v<Shape>>>
transformed_edges<Shape, helpers::raster_xform> transform(const Shape& shape, const matrix& xform) {
    return transformed_edges<Shape, helpers::raster_xform>(shape, helpers::raster_xform(xform));
}
#ifndef GFX_NO_FLOATING_POINT
/// @brief The same, through a float matrix (each vertex mapped in float).
/// @param shape the edge source (copied in; a polygon's points are not)
/// @param xform the transform
/// @return the same, through a float matrix (each vertex mapped in float)
template <typename Shape, typename = helpers::enable_if_t<!helpers::is_path_v<Shape>>>
transformed_edges<Shape, helpers::raster_xformr> transform(const Shape& shape, const matrixr& xform) {
    return transformed_edges<Shape, helpers::raster_xformr>(shape, helpers::raster_xformr(xform));
}
#endif
/// @brief The polygon through a path's points (pixel corners), as an edge source
/// through a transform (matrix::identity: the polygon as it is). The points
/// must outlive the draw.
/// @param path the points, of any coordinate type, in RAM or PROGMEM
/// @param xform the transform
/// @return the polygon, transformed
template <typename Transform>
auto transform(const coord_path& path, const Transform& xform) -> decltype(transform(helpers::polygon_edges(path), xform)) {
    return transform(helpers::polygon_edges(path), xform);
}
/// @brief transform() for a path.
/// @param path the points (they must outlive the draw)
/// @param xform the transform
/// @return the polygon, transformed
template <typename PointT, memory_space Space, typename Transform>
auto transform(const basic_path<PointT, Space>& path, const Transform& xform) -> decltype(transform(helpers::polygon_edges(coord_path(path)), xform)) {
    return transform(helpers::polygon_edges(coord_path(path)), xform);
}

}  // namespace gfx
#endif
