#include <gfx_draw_shadow.hpp>
#include <string.h>
namespace gfx {
namespace helpers {
// The blur kernel (three box filters) summed from its start, at 64 steps over
// its reach, Q15
static const uint16_t shadow_table[65] GFX_PROGMEM = {
    0,     1,     4,     15,    36,    70,    122,   193,   288,   410,   562,   749,   972,   1236,  1544,  1898,  2304,
    2764,  3280,  3858,  4500,  5209,  5989,  6836,  7744,  8706,  9715,  10765, 11848, 12958, 14089, 15233, 16384, 17535,
    18679, 19810, 20920, 22003, 23053, 24062, 25024, 25932, 26779, 27559, 28268, 28910, 29488, 30004, 30464, 30870, 31224,
    31532, 31796, 32019, 32206, 32358, 32480, 32575, 32646, 32698, 32732, 32753, 32764, 32767, 32768};
// the table at u, Q24 steps (0 to 64), interpolated
GFX_FORCE_INLINE int32_t shadow_lookup(uint32_t u) {
    const uint32_t i = u >> 24;
    if (i >= 64) return 32768;
    const uint32_t a = GFX_TABLE_AT(shadow_table, i), b = GFX_TABLE_AT(shadow_table, i + 1);
    return int32_t(a + (((b - a) * ((u >> 8) & 0xFFFFu) + 0x8000u) >> 16));
}

// ---- memory ----

shadow_memory::shadow_memory(draw_cache* cache, size_t want, size_t least, uint8_t* stack, size_t stack_size)
    : m_cache(nullptr), m_stack(stack), m_at(0), m_size(stack_size) {
    if (cache == nullptr || want == 0) return;
    if (cache->hold_more(want, &m_at)) {
        m_cache = cache;
        m_size = want;
        return;
    }
    // it can't have it all: half of what there is, and the rest for the rasterizer
    const size_t half = (cache->size() / 2u) & ~size_t(max_align - 1);
    if (half >= least && half > stack_size && cache->hold_more(half, &m_at)) {
        m_cache = cache;
        m_size = half;
    }
}

// ---- boxes ----

GFX_NOINLINE bool shadow_box_bounds(const raster_round_box& box, const shadow_style& style, srect16* out_bounds) {
    return shadow_box_field(shadow_cast(box, style), style).bounds(out_bounds);
}
// (not inlined: a plain shadow doesn't need it)
GFX_NOINLINE static gfx_result shadow_soft_compose(shadow_box_field& field, const shadow_job& job) {
    return shadow_compose(field, job.shape, job.style, job.area, job.clip, job.clip_rule, job.cache, job.inner);
}
// the soft kind (not inlined: the hard kind has a field of its own)
GFX_NOINLINE static gfx_result shadow_soft(const raster_round_box& box, shadow_job& job) {
    shadow_box_field field(shadow_cast(box, job.style), job.style);
    const size_t want = field.want() < shadow_least ? size_t(shadow_least) : field.want();
    const shadow_memory mem(want > job.stack_size ? job.cache : nullptr, want, job.stack_size < shadow_least ? size_t(shadow_least) : job.stack_size + 1, job.stack, job.stack_size);
    if (!job.enough(mem)) return gfx_result::out_of_memory;
    field.memory(&mem);
    if (job.clip == nullptr && !job.style.inset && job.style.edge == shadow_edge::under) return shadow_box_rows(field, box, job.area, job.inner);
    return shadow_soft_compose(field, job);
}
// a hard edge: the box itself, anti-aliased
GFX_NOINLINE static gfx_result shadow_hard(const raster_round_box& box, shadow_job& job) {
    shadow_style hard = job.style;
    hard.offset = coord_point();
    return shadow_masked(round_box_edges(shadow_cast(box, job.style)), hard, job);
}
gfx_result shadow_boxed(const raster_round_box& box, shadow_job& job) { return shadow_blur(job.style) >= raster_one ? shadow_soft(box, job) : shadow_hard(box, job); }

raster_round_box shadow_cast(const raster_round_box& box, const shadow_style& style) {
    const int32_t s = style.inset ? -style.spread.raw : style.spread.raw;
    const int32_t hw = (box.x2 - box.x1) / 2, hh = (box.y2 - box.y1) / 2;
    const bool ellipse = box.rx >= hw && box.ry >= hh;
    raster_round_box r;
    r.x1 = box.x1 + style.offset.x.raw - s;
    r.y1 = box.y1 + style.offset.y.raw - s;
    r.x2 = box.x2 + style.offset.x.raw + s;
    r.y2 = box.y2 + style.offset.y.raw + s;
    if (r.x2 <= r.x1 || r.y2 <= r.y1) {  // nothing left
        r.x2 = r.x1;
        r.y2 = r.y1;
        r.rx = r.ry = 0;
        return r;
    }
    const int32_t nw = (r.x2 - r.x1) / 2, nh = (r.y2 - r.y1) / 2;
    if (ellipse) {
        r.rx = nw;
        r.ry = nh;
        return r;
    }
    // CSS: a corner grows by the spread, less so when it's smaller than the
    // spread, so that a square one stays square
    auto grow = [s](int32_t radius) -> int32_t {
        if (s <= 0) return radius + s > 0 ? radius + s : 0;
        if (radius >= s) return radius + s;
        uint32_t a = uint32_t(radius), b = uint32_t(s);
        while (b > 0xFFFFu) {
            a >>= 1;
            b >>= 1;
        }
        const uint32_t q = 256u - (a << 8) / b;  // 1 - radius / spread
        return radius + int32_t((uint32_t(s) >> 8) * (256u - ((q * q * q) >> 16)));
    };
    r.rx = box.rx > 0 ? grow(box.rx) : 0;
    r.ry = box.ry > 0 ? grow(box.ry) : 0;
    if (r.rx > nw) r.rx = nw;
    if (r.ry > nh) r.ry = nh;
    if (r.rx == 0 || r.ry == 0) r.rx = r.ry = 0;
    return r;
}

shadow_box_field::shadow_box_field(const raster_round_box& box, const shadow_style& style)
    : m_b(box), m_mem(nullptr), m_cap(0), m_at(0), m_row(0), m_fy(0), m_flip(style.inset ? 255 : 0), m_mid(0), m_line(0), m_ramps(0), m_mixed(false), m_lined(false), m_ramped(false), m_empty(box.x2 <= box.x1 || box.y2 <= box.y1),
      m_blank(true) {
    int32_t blur = shadow_blur(style);
    if (blur < 256) blur = 256;
    m_half = (3 * blur) / 2;  // the three filters reach 3 blurs in all
    m_scale = (uint32_t(64) << 24) / uint32_t(2 * m_half);
    m_shift = 8;
    while ((blur >> m_shift) >= 16) ++m_shift;
    // node 0 is the last at or before the kernel's start, and with whole
    // pixels a node lies on every (1 << (m_shift - 8))th pixel's center
    const int32_t space = int32_t(1) << m_shift;
    m_first = ((m_half + 128 + space - 1) >> m_shift) * space - 128;
    m_j[0] = m_j[1] = k_none;
    // slices of the corners at most an eighth of the reach long
    const int32_t r = m_b.rx > m_b.ry ? m_b.rx : m_b.ry;
    m_n = 0;
    m_da = 0;
    if (r > 0) {
        const int32_t n = (r + (r >> 1) + (r >> 4)) / (m_half / 4 + 1) + 2;
        m_n = n > 256 ? 256 : int(n);
        m_da = (raster_q90 + m_n / 2) / m_n;
        if (m_n <= k_slices) {
            for (int k = 1; k < m_n; ++k) arc_vertex(k, &m_t[k], &m_i[k]);
            m_t[0] = 0;
            m_i[0] = m_b.rx;
            m_t[m_n] = m_b.ry;
            m_i[m_n] = 0;
        }
    }
    m_ax1 = int((m_b.x1 - m_half) >> 8);
    m_ax2 = int((m_b.x1 + m_b.rx + m_half) >> 8);
    m_cx1 = int((m_b.x2 - m_b.rx - m_half) >> 8);
    m_cx2 = int((m_b.x2 + m_half) >> 8);
    if (m_ax2 >= m_cx1) {  // too narrow for a flat middle: the ramps meet at the center
        m_ax2 = int(((m_b.x1 >> 1) + (m_b.x2 >> 1) - 128) >> 8);
        m_cx1 = m_ax2 + 1;
    }
    // through the node past the ramp's last pixel
    m_nodes = int((int32_t(m_ax2) * 256 + 128 - m_b.x1 + m_first) >> m_shift) + 3;
    m_ay1 = int((m_b.y1 - m_half) >> 8);
    m_ay2 = int((m_b.y2 + m_half) >> 8);
}
bool shadow_box_field::bounds(srect16* out_bounds) const {
    // the last of the kernel's tail, a sixteenth of its reach, rounds to nothing
    const int32_t d = m_half - (m_half * 2) / 16;
    *out_bounds = srect16(coord_pixel(m_b.x1 - d), coord_pixel(m_b.y1 - d), coord_pixel(m_b.x2 + d), coord_pixel(m_b.y2 + d));
    return !m_empty;
}
// The memory holds, in this order: a row of 32-bit sums (then the current
// row's nodes), two rows of nodes, and if there's room, the current row's two
// ramps in pixels and the slices' ramps, a row of nodes each.
size_t shadow_box_field::want() const {
    if (m_nodes > 2048) return size_t(2048) * 8u;
    const int px = m_ax2 - m_ax1 + 1;
    size_t r = size_t(m_nodes) * 8u + size_t(px) * 2u;
    if (m_n <= k_slices) r += 1u + size_t(m_nodes) * 2u * size_t(m_n + 1);
    return r;
}
void shadow_box_field::memory(const shadow_memory* mem) {
    m_mem = mem;
    const size_t n = mem->size() / 8u;
    m_cap = n < size_t(m_nodes) ? int(n) : m_nodes;
    if (m_cap < m_nodes) return;
    size_t at = size_t(m_nodes) * 8u;
    const size_t px = size_t(m_ax2 - m_ax1 + 1) * 2u;
    if (at + px > mem->size()) return;
    m_line = int(at);
    at = (at + px + 1u) & ~size_t(1);
    if (m_n <= k_slices && at + size_t(m_nodes) * 2u * size_t(m_n + 1) <= mem->size()) m_ramps = int(at);
}
// how much of the kernel, centered at 0, lies before d (24.8), Q15
int32_t shadow_box_field::before(int32_t d) const {
    if (d <= -m_half) return 0;
    if (d >= m_half) return 32768;
    return shadow_lookup(uint32_t(d + m_half) * m_scale);
}
// corner vertex k: how far it is below the top edge, and in from the side
void shadow_box_field::arc_vertex(int k, int32_t* t, int32_t* i) const {
    int32_t a = int32_t(k) * m_da;
    if (a > raster_q90) a = raster_q90;
    *t = m_b.ry - raster_mul_q15(m_b.ry, sin_q16deg_q1(raster_q90 - a));
    *i = m_b.rx - raster_mul_q15(m_b.rx, sin_q16deg_q1(a));
}
void shadow_box_field::vertex(int k, int32_t* t, int32_t* i) const {
    if (m_n <= k_slices) {
        *t = m_t[k];
        *i = m_i[k];
    } else {
        arc_vertex(k, t, i);
    }
}
// Adds a blurred step up by mass (Q15), at an edge this deep, to the
// differences of the n nodes held
void shadow_box_field::add_edge(int32_t* acc, int n, int32_t edge, int32_t mass) const {
    // from the kernel's start; the first node past it
    const int32_t start = edge - m_half + m_first;
    int k = int(start >> m_shift) + 1 - m_at;
    if (k >= n) return;
    if (k < 0) k = 0;
    int32_t d = int32_t(k + m_at) * (int32_t(1) << m_shift) - start;
    int32_t last = 0;
    const int32_t reach = 2 * m_half, space = int32_t(1) << m_shift;
    if (d < reach) {
        uint32_t u = uint32_t(d) * m_scale;
        const uint32_t step = m_scale << m_shift;
        do {
            const int32_t v = shadow_lookup(u);
            acc[k] += mass * (v - last);
            last = v;
            u += step;
            d += space;
            ++k;
        } while (d < reach && k < n);
    }
    if (k < n) acc[k] += mass * (32768 - last);
}
// adds a slice of the box: in from both sides by this much
void shadow_box_field::add_slice(int32_t* acc, int n, int32_t in, int32_t mass) const {
    add_edge(acc, n, in, mass);
    add_edge(acc, n, m_b.x2 - m_b.x1 - in, -mass);
}
// the slices of the two corners on one edge, seen from a row this deep inside
// it, when there are too many to keep
void shadow_box_field::add_corner(int32_t* acc, int n, int32_t depth) const {
    if (depth - m_half >= m_b.ry || depth + m_half <= 0) return;
    int32_t t, i;
    // the last vertex above the kernel
    int k = 0, hi = m_n;
    while (hi - k > 1) {
        const int mid = (k + hi) / 2;
        arc_vertex(mid, &t, &i);
        if (t <= depth - m_half) {
            k = mid;
        } else {
            hi = mid;
        }
    }
    arc_vertex(k, &t, &i);
    int32_t g = before(t - depth);
    while (k < m_n && g < 32768) {
        const int32_t i0 = i;
        arc_vertex(++k, &t, &i);
        const int32_t g1 = before(t - depth), mass = g1 - g;
        g = g1;
        if (mass != 0) add_slice(acc, n, (i0 + i) >> 1, mass);
    }
}
// works out row j of the nodes held, as alpha in 8.8
void shadow_box_field::nodes(int j) {
    uint8_t* const mem = m_mem->data();
    const int n = m_cap;
    int32_t* const acc = reinterpret_cast<int32_t*>(mem);
    uint16_t* const out = reinterpret_cast<uint16_t*>(mem + size_t(n) * 4u) + ((j & 1) != 0 ? n : 0);
    const int32_t top = int32_t(j) * (int32_t(1) << m_shift) - m_first, bottom = m_b.y2 - m_b.y1 - top;
    uint16_t* const ramps = m_ramps != 0 ? reinterpret_cast<uint16_t*>(mem + m_ramps) : nullptr;
    if (ramps != nullptr && !m_ramped) {
        // slice k's ramp, for a mass of 1; the last is the straight sides'
        for (int k = 0; k <= m_n; ++k) {
            memset(acc, 0, size_t(n) * sizeof(int32_t));
            add_slice(acc, n, k == m_n ? 0 : (m_i[k] + m_i[k + 1]) >> 1, 1);
            int32_t v = 0;
            for (int i = 0; i < n; ++i) {
                v += acc[i];
                ramps[k * n + i] = uint16_t(v);
            }
        }
        m_ramped = true;
    }
    memset(acc, 0, size_t(n) * sizeof(int32_t));
    if (m_n <= k_slices) {
        int32_t gt = before(-top), gb = before(-bottom);
        for (int k = 0; k <= m_n; ++k) {
            int32_t mass;
            if (k == m_n) {
                mass = before(bottom - m_b.ry) - before(m_b.ry - top);
                if (mass < 0) mass = 0;
            } else {
                // both corners' slice k
                const int32_t t1 = before(m_t[k + 1] - top), b1 = before(m_t[k + 1] - bottom);
                mass = t1 - gt + b1 - gb;
                gt = t1;
                gb = b1;
            }
            if (mass == 0) continue;
            if (ramps != nullptr) {
                const uint16_t* const r = ramps + k * n;
                for (int i = 0; i < n; ++i) acc[i] += mass * int32_t(r[i]);
            } else {
                add_slice(acc, n, k == m_n ? 0 : (m_i[k] + m_i[k + 1]) >> 1, mass);
            }
        }
    } else {
        add_corner(acc, n, top);
        add_corner(acc, n, bottom);
        const int32_t mass = before(bottom - m_b.ry) - before(m_b.ry - top);
        if (mass > 0) add_slice(acc, n, 0, mass);
    }
    int32_t v = 0;
    for (int k = 0; k < n; ++k) {
        v = ramps != nullptr ? acc[k] : v + acc[k];
        out[k] = uint16_t(v <= 0 ? 0 : ((uint32_t(v) >> 15) * 65280u + 16384u) >> 15);
    }
    m_j[j & 1] = j;
}
// makes sure the current row's nodes from node to the next are there
void shadow_box_field::hold(int node) {
    const bool inside = node >= m_at && node + 1 < m_at + m_cap;
    if (inside && m_mixed) return;
    if (!inside) {
        // the memory is too small for them all: the piece this one is in
        m_at = (node / (m_cap - 1)) * (m_cap - 1);
        m_j[0] = m_j[1] = k_none;
    }
    if (m_j[m_row & 1] != m_row) nodes(m_row);
    if (m_fy != 0 && m_j[(m_row + 1) & 1] != m_row + 1) nodes(m_row + 1);
    // the current row of the shadow, between the two, where nodes() works
    uint16_t* const out = reinterpret_cast<uint16_t*>(m_mem->data());
    const uint16_t* const rows = out + size_t(m_cap) * 2u;
    const uint16_t* const r0 = rows + ((m_row & 1) != 0 ? m_cap : 0);
    if (m_fy == 0) {
        memcpy(out, r0, size_t(m_cap) * sizeof(uint16_t));
    } else {
        const uint16_t* const r1 = rows + ((m_row & 1) != 0 ? 0 : m_cap);
        const uint32_t f1 = m_fy, f0 = 256u - f1;
        for (int k = 0; k < m_cap; ++k) out[k] = uint16_t((r0[k] * f0 + r1[k] * f1) >> 8);
    }
    m_mixed = true;
}
void shadow_box_field::row(int y) {
    m_blank = m_empty || y < m_ay1 || y > m_ay2;
    if (m_blank) return;
    const int32_t c = int32_t(y) * 256 + 128, top = c - m_b.y1, bottom = m_b.y2 - c;
    int32_t depth = top < bottom ? top : bottom;
    const int32_t v = before(bottom) - before(-top);
    m_mid = uint8_t(uint8_t(v <= 0 ? 0 : (uint32_t(v) * 255u + 16384u) >> 15) ^ m_flip);
    // out of the corners' reach every row is the same
    const int32_t in = m_b.ry + m_half;
    if (depth >= in) {
        const int r = int((in + m_first) >> m_shift);
        if (r != m_row || m_fy != 0) m_mixed = m_lined = false;
        m_row = r;
        m_fy = 0;
        return;
    }
    m_mixed = m_lined = false;
    depth += m_first;
    if (depth < 0) depth = 0;
    m_row = int(depth >> m_shift);
    m_fy = (uint32_t(depth) & ((uint32_t(1) << m_shift) - 1u)) >> (m_shift - 8);
}
// n pixels of a ramp from x: from its outer end in (left) or its inner end out
void shadow_box_field::line(bool left, int x, int n, uint8_t* out_coverage) {
    const int32_t c = int32_t(x) * 256 + 128;
    // the pixel's depth in from the side, from node 0; on the right it shrinks
    int32_t d = (left ? c - m_b.x1 : m_b.x2 - c) + m_first;
    const uint8_t flip = m_flip;
    while (left && n > 0 && d < 0) {
        *out_coverage++ = flip;
        d += 256;
        --n;
    }
    const int32_t mask = (int32_t(1) << m_shift) - 1;
    const int down = m_shift - 8, dir = left ? 1 : -1, each = 1 << down;
    while (n > 0 && d >= 0) {
        int node = int(d >> m_shift);
        hold(node);
        // along to the next node: 8.8 alphas, 8-bit fractions. A row of whole
        // spacings needs its first fraction only: the rest repeat
        const uint16_t* const nodes = reinterpret_cast<const uint16_t*>(m_mem->data()) - m_at;
        const int32_t in = d & mask;
        int m = int((left ? mask - in : in) >> 8) + 1;  // the pixels before the next node
        const int32_t f0 = in >> down, fn = (left ? in & 255 : (mask & ~255) + (in & 255)) >> down;
        const int32_t v0 = nodes[node], d0 = int32_t(nodes[node + 1]) - v0;
        int32_t t = v0 * 256 + d0 * f0 + 0x8000;
        int32_t dt = d0 * dir * (256 >> down);
        const int last = left ? m_at + m_cap - 2 : m_at;  // the last node to start from here
        for (;;) {
            *out_coverage++ = uint8_t(uint8_t(t >> 16) ^ flip);
            d += dir * 256;
            if (--n == 0) return;
            t += dt;
            if (--m == 0) {
                if (node == last) break;
                node += dir;
                const int32_t va = nodes[node], dv = int32_t(nodes[node + 1]) - va;
                t = va * 256 + dv * fn + 0x8000;
                dt = dv * dir * (256 >> down);
                m = each;
            }
        }
    }
    while (n-- > 0) *out_coverage++ = flip;
}
int shadow_box_field::run(int x, int xe, uint8_t* a, const uint8_t** cov) {
    *cov = nullptr;
    *a = m_flip;
    if (m_blank || x > m_cx2) return xe;
    int end;
    if (x < m_ax1) {
        end = m_ax1 - 1;
        return end < xe ? end : xe;
    }
    const bool left = x <= m_ax2;
    if (!left && x < m_cx1) {
        *a = m_mid;
        end = m_cx1 - 1;
        return end < xe ? end : xe;
    }
    end = left ? m_ax2 : m_cx2;
    if (end > xe) end = xe;
    if (m_line == 0) {
        // a piece at a time
        if (end - x >= int(sizeof(m_buf))) end = x + int(sizeof(m_buf)) - 1;
        line(left, x, end - x + 1, m_buf);
        *cov = m_buf;
        return end;
    }
    const int px = m_ax2 - m_ax1 + 1, pr = m_cx2 - m_cx1 + 1;
    uint8_t* const l = m_mem->data() + m_line;
    uint8_t* const r = l + px;
    if (!m_lined) {
        line(true, m_ax1, px, l);
        if (pr == px && m_ax1 + m_cx2 == int((m_b.x1 + m_b.x2) >> 8) - 1 && ((m_b.x1 + m_b.x2) & 255) == 0) {
            for (int i = 0; i < px; ++i) r[i] = l[px - 1 - i];  // the same, turned around
        } else {
            line(false, m_cx1, pr < px ? pr : px, r);
        }
        m_lined = true;
    }
    if (left) {
        *cov = l + (x - m_ax1);
    } else if (x - m_cx1 < px) {
        if (end - m_cx1 >= px) end = m_cx1 + px - 1;
        *cov = r + (x - m_cx1);
    }  // or a pixel more than the left has: at the kernel's very end, so nothing
    return end;
}

gfx_result shadow_box_rows(shadow_box_field& field, const raster_round_box& b, const srect16& area, const raster_renderer_ref& rn) {
    shadow_renderer<shadow_box_field> sr(field, rn);
    for (int y = area.y1; y <= area.y2; ++y) {
        // the pixels the shape wholly covers in this row (a pixel fewer at round corners)
        int l = area.x2 + 1, r = area.x2;
        const int32_t top = int32_t(y) * 256 - b.y1, bottom = b.y2 - int32_t(y) * 256 - 256;
        const int32_t t = top < bottom ? top : bottom;
        if (t >= 0) {
            int32_t in = 0;
            if (t < b.ry) {
                uint32_t k = uint32_t(b.ry - t), ry = uint32_t(b.ry);
                while (ry > 0xFFFFu) {
                    k = (k + 1) >> 1;
                    ry >>= 1;
                }
                uint32_t q = (k << 15) / ry + 1u;
                if (q > 32768u) q = 32768u;
                const uint32_t s = math::isqrt32((uint32_t(1) << 30) - q * q);
                in = b.rx - int32_t(((uint32_t(b.rx) >> 8) * s) >> 7) + 256;
            }
            const int32_t x1 = (b.x1 + in + 255) >> 8, x2 = ((b.x2 - in) >> 8) - 1;
            if (x1 <= x2 && x1 <= area.x2 && x2 >= area.x1) {
                l = int(x1);
                r = int(x2);
            }
        }
        gfx_result res = gfx_result::success;
        if (l > area.x1) res = sr.solid(area.x1, y, l - area.x1, 255);
        if (res == gfx_result::success && r < area.x2) res = sr.solid(r + 1, y, area.x2 - r, 255);
        if (res != gfx_result::success) return res;
    }
    return gfx_result::success;
}

// ---- masks ----
// The filters are w cells wide each. A cell's coverage is one box filter more,
// and the interpolation between cells two, and together with three filters of
// w cells they come to the variance of three w cells wide without them: the
// same shadow the closed form draws.

shadow_mask_field::shadow_mask_field(const shadow_style& style)
    : m_ox(style.offset.x.raw), m_oy(style.offset.y.raw), m_mem(nullptr), m_x0(0), m_cols(0), m_rows(0), m_stride(0), m_cx(0), m_cy(0), m_y0(0), m_r0(nullptr),
      m_r1(nullptr), m_fy(0), m_flip(style.inset ? 255 : 0) {
    int32_t b = shadow_blur(style);
    if (b < 256) b = 256;
    m_w = b > 768 ? 4 : int((b + 255) >> 8);
    m_inv = ((uint32_t(m_w) << 24) + uint32_t(b) / 2u) / uint32_t(b);
}
int shadow_mask_field::reach() const { return int((uint32_t(3 * (m_w - 1) + 4) * 32768u) / m_inv) + 1; }
size_t shadow_mask_field::want(int w, int h) const {
    const uint32_t c = ((uint32_t(w) * (m_inv >> 4)) >> 12) + uint32_t(margin()) + 1u, r = ((uint32_t(h) * (m_inv >> 4)) >> 12) + uint32_t(margin()) + 1u;
    return c * r > uint32_t(GFX_SHADOW_MASK_SIZE) ? size_t(GFX_SHADOW_MASK_SIZE) : size_t(c * r);
}
void shadow_mask_field::tile(int w, int h, int* tw, int* th) const {
    const int m = margin();
    const uint32_t bytes = uint32_t(m_mem->size());
    // full width if that leaves a fair height, or else near square
    uint32_t cols = ((uint32_t(w) * (m_inv >> 4)) >> 12) + uint32_t(m) + 1u;
    const uint32_t full = ((uint32_t(h) * (m_inv >> 4)) >> 12) + uint32_t(m) + 1u;
    uint32_t rows = bytes / cols;
    if (rows < full && rows < uint32_t(2 * m)) {
        const uint32_t side = math::isqrt32(bytes);
        if (cols > side) cols = side;
        rows = bytes / cols;
    }
    if (cols > 0x7FFFu) cols = 0x7FFFu;
    if (rows > 0x7FFFu) rows = 0x7FFFu;
    const uint32_t x = ((cols - uint32_t(m)) << 16) / m_inv + 1u, y = ((rows - uint32_t(m)) << 16) / m_inv + 1u;
    *tw = x < uint32_t(w) ? int(x) : w;
    *th = y < uint32_t(h) ? int(y) : h;
}
raster_xform shadow_mask_field::begin(const srect16& tile, srect16* cells) {
    // where a pixel's center lies among the blurred cells' centers, 16.16. The
    // cells' grid is the destination's, so tiles share it. (64-bit: twice a tile)
    const int64_t shift = int64_t(3 * (m_w - 1) + 1) * 32768;
    const int64_t cx = ((int64_t(2 * int32_t(tile.x1) + 1) * m_inv) >> 1) - shift, cy = ((int64_t(2 * int32_t(tile.y1) + 1) * m_inv) >> 1) - shift;
    const int32_t i0 = int32_t(cx >> 16), j0 = int32_t(cy >> 16);
    m_x0 = tile.x1;
    m_y0 = tile.y1;
    m_cx = uint32_t(cx & 0xFFFF);
    m_cy = uint32_t(cy & 0xFFFF);
    const int taps = 3 * (m_w - 1);
    m_cols = int((m_cx + uint32_t(tile.x2 - tile.x1) * m_inv) >> 16) + 2 + taps;
    m_rows = int((m_cy + uint32_t(tile.y2 - tile.y1) * m_inv) >> 16) + 2 + taps;
    m_stride = m_cols;
    memset(m_mem->data(), 0, size_t(m_cols) * size_t(m_rows));
    *cells = srect16(0, 0, int16_t(m_cols - 1), int16_t(m_rows - 1));
    raster_xform x{matrix()};
    x.a = x.d = int32_t(m_inv);
    x.e = fx16_mul(int32_t(m_inv), m_ox) - i0 * 256;
    x.f = fx16_mul(int32_t(m_inv), m_oy) - j0 * 256;
    return x;
}
gfx_result shadow_mask_field::cover(int x, int y, int len, const uint8_t* cov) {
    memcpy(m_mem->data() + size_t(y) * size_t(m_stride) + size_t(x), cov, size_t(len));
    return gfx_result::success;
}
gfx_result shadow_mask_field::solid(int x, int y, int len, uint8_t a) {
    memset(m_mem->data() + size_t(y) * size_t(m_stride) + size_t(x), a, size_t(len));
    return gfx_result::success;
}
// three filters of w cells over n cells, in place: cell i becomes the sum over
// cells i to i + 3(w - 1)
static void shadow_blur_line(uint8_t* p, int n, int stride, int w, uint32_t mul) {
    uint32_t s1 = 0, s2 = 0, s3 = 0;
    uint16_t d1[4] = {0, 0, 0, 0}, d2[4] = {0, 0, 0, 0}, d3[4] = {0, 0, 0, 0};
    uint8_t* out = p;
    const int lead = 3 * (w - 1);
    int k = 0;
    for (int i = 0; i < n; ++i, p += stride) {
        const uint32_t v = *p;
        s1 += v - d1[k];
        d1[k] = uint16_t(v);
        s2 += s1 - d2[k];
        d2[k] = uint16_t(s1);
        s3 += s2 - d3[k];
        d3[k] = uint16_t(s2);
        if (++k == w) k = 0;
        if (i >= lead) {
            *out = uint8_t((s3 * mul + 0x8000u) >> 16);
            out += stride;
        }
    }
}
void shadow_mask_field::blur() {
    if (m_w > 1) {
        const uint32_t div = uint32_t(m_w * m_w * m_w), mul = (65536u + div / 2u) / div;
        uint8_t* const mem = m_mem->data();
        for (int j = 0; j < m_rows; ++j) {
            uint8_t* const p = mem + size_t(j) * size_t(m_stride);
            int i = 0;
            while (i < m_cols && p[i] == 0) ++i;
            if (i < m_cols) shadow_blur_line(p, m_cols, 1, m_w, mul);
        }
        m_cols -= 3 * (m_w - 1);
        for (int i = 0; i < m_cols; ++i) shadow_blur_line(mem + i, m_rows, m_stride, m_w, mul);
        m_rows -= 3 * (m_w - 1);
    }
}
void shadow_mask_field::row(int y) {
    const uint32_t c = m_cy + uint32_t(y - m_y0) * m_inv;
    m_r0 = m_mem->data() + size_t(c >> 16) * size_t(m_stride);
    m_r1 = m_r0 + m_stride;
    m_fy = ((c & 0xFFFFu) + 128u) >> 8;
}
int shadow_mask_field::run(int x, int xe, uint8_t* a, const uint8_t** cov) {
    uint32_t c = m_cx + uint32_t(x - m_x0) * m_inv;
    int n = 0;
    const int len = xe - x + 1;
    while (n < len && n < int(sizeof(m_buf))) {
        uint32_t i = c >> 16;
        const uint8_t v = m_r0[i];
        if (v == m_r0[i + 1] && v == m_r1[i] && v == m_r1[i + 1]) {
            // flat between these cells
            if (n != 0) break;
            do {
                do {
                    ++n;
                    c += m_inv;
                } while (n < len && (c >> 16) == i);
                i = c >> 16;
            } while (n < len && m_r0[i] == v && v == m_r0[i + 1] && v == m_r1[i] && v == m_r1[i + 1]);
            *a = uint8_t(v ^ m_flip);
            *cov = nullptr;
            return x + n - 1;
        }
        const int32_t va = int32_t(v * (256u - m_fy) + m_r1[i] * m_fy), vb = int32_t(m_r0[i + 1] * (256u - m_fy) + m_r1[i + 1] * m_fy);
        const int32_t t = va * 256 + 0x8000, dv = vb - va;
        do {
            const int32_t f = int32_t((c >> 8) & 0xFFu);
            m_buf[n++] = uint8_t(uint8_t((t + dv * f) >> 16) ^ m_flip);
            c += m_inv;
        } while (n < len && n < int(sizeof(m_buf)) && (c >> 16) == i);
    }
    *cov = m_buf;
    *a = 0;
    return x + n - 1;
}
}  // namespace helpers
}  // namespace gfx
