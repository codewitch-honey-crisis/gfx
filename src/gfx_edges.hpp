#ifndef GFX_EDGES_HPP
#define GFX_EDGES_HPP
/// @file gfx_edges.hpp
/// Flattened edges: an edge source's lines worked out once and kept, for
/// shapes drawn again and again.
///
/// An edge source (see gfx_draw_raster.hpp) works its lines out every time
/// the rasterizer walks it: curves are cut, strokes built, files read. That
/// needs no memory, but a draw may walk a shape several times, and the next
/// draw starts over. There are two ways to keep the lines:
///
/// - edge_list holds the lines of any edge source in the caller's memory. It
///   stands alone: once filled, the shape it came from can go away.
/// - flattened_edges is an edge source with an edge_list behind it. It
///   replays the list when it holds the shape, and otherwise streams the
///   lines from the shape as they are produced, so the draw never fails for
///   lack of memory. flatten_edges() fills the list and makes one.
///
/// Both are edge sources, so draw::rasterize(), transform() and
/// clip_to() take them, and the pixels are the same as the shape's.
///
/// Curves are cut for the size they are drawn at. A transform that enlarges
/// kept lines shows their corners, so flatten for the largest scale the shape
/// will be drawn at. flattened_edges knows its scale, and past it streams
/// from the shape again, which cuts its curves finer.
#include "gfx_draw_raster.hpp"
#include "gfx_memory.hpp"

namespace gfx {
/// @brief A view of kept edges, and an edge source. It is small and copyable
/// (clip_to() and transform() keep a copy), and must not outlive
/// the edge_list it came from, or a change to it.
class edge_view final {
    friend class edge_list;
    // a point; one that starts a new run of lines has the low bit of x set
    struct vertex final {
        int32_t x2;  // 2x, plus 1 at a start
        int32_t y;
    };
    const vertex* m_points;
    size_t m_count;
    uint32_t m_cells;
    srect16 m_bounds;
    bool m_any;

   public:
    /// @brief No edges.
    constexpr edge_view() : m_points(nullptr), m_count(0), m_cells(0), m_bounds(), m_any(false) {}
    /// @brief The pixels the shape can touch.
    /// @param out_bounds receives the result
    /// @return false when there is nothing to draw
    bool bounds(srect16* out_bounds) const {
        *out_bounds = m_bounds;
        return m_any;
    }
    /// @brief An upper bound on the cells the edges touch (saves the rasterizer a walk).
    /// @return an upper bound on the cells the edges touch
    uint32_t cells_estimate() const { return m_cells; }
    /// @brief Calls sink.line(x0, y0, x1, y1) (24.8) for each edge, in the order
    /// the shape produced them.
    /// @param sink receives the edges
    template <typename Sink>
    void edges(Sink& sink) const {
        int32_t x = 0, y = 0, top = -0x7FFFFFFF, bottom = 0x7FFFFFFF;
        // a banded walk only wants the lines that reach its rows
        if constexpr (helpers::has_band_v<Sink>) sink.band(&top, &bottom);
        for (const vertex *p = m_points, *end = m_points + m_count; p != end; ++p) {
            const int32_t nx = p->x2 >> 1, ny = p->y;
            if ((p->x2 & 1) == 0 && !((y < top && ny < top) || (y > bottom && ny > bottom)) && !sink.line(x, y, nx, ny)) return;
            x = nx;
            y = ny;
        }
    }
};

/// @brief The lines of an edge source, kept in memory. It is an edge source
/// itself: pass it to draw::rasterize(), clip_to() or transform()
/// (the last two hold a view of it, so it must outlive what they return).
///
/// Memory is a caller buffer, an allocator with an optional limit, or a
/// buffer first and then an allocator. A line that carries on from the one
/// before costs 8 bytes, any other 16.
class edge_list final {
    using vertex_type = edge_view::vertex;
    vertex_type* m_data;
    size_t m_cap;
    vertex_type* m_buffer;  // the caller's
    size_t m_buffer_cap;
    allocator* m_alloc;
    size_t m_max;  // in vertices; 0: no limit
    edge_view m_view;

    bool owns() const { return m_data != nullptr && m_data != m_buffer; }
    bool grow() {
        if (m_alloc == nullptr || (m_max != 0 && m_cap >= m_max)) return false;
        size_t cap = m_cap < 16 ? 32 : m_cap * 2;
        if (cap <= m_cap || cap > size_t(~size_t(0)) / sizeof(vertex_type)) return false;
        if (m_max != 0 && cap > m_max) cap = m_max;
        vertex_type* p;
        if (owns()) {
            p = reallocate_array<vertex_type>(*m_alloc, m_data, m_cap, cap);
        } else {
            p = allocate_array<vertex_type>(*m_alloc, cap);
            if (p != nullptr && m_view.m_count != 0) memcpy(static_cast<void*>(p), m_data, m_view.m_count * sizeof(vertex_type));
        }
        if (p == nullptr) return false;
        m_data = p;
        m_cap = cap;
        return true;
    }
    bool put(int32_t x, int32_t y, bool start) {
        if (m_view.m_count == m_cap && !grow()) return false;
        m_data[m_view.m_count++] = vertex_type{x * 2 + (start ? 1 : 0), y};
        return true;
    }
    // collects lines
    struct collector final {
        edge_list& list;
        helpers::raster_estimate_sink cells;
        int32_t x, y;
        bool any, full;
        bool line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
            if ((!any || x0 != x || y0 != y) && !list.put(x0, y0, true)) return !(full = true);
            if (!list.put(x1, y1, false)) return !(full = true);
            any = true;
            x = x1;
            y = y1;
            return cells.line(x0, y0, x1, y1);
        }
    };

   public:
    /// @brief A list over a caller's buffer. It never grows.
    /// @param buffer the memory (any alignment)
    /// @param size its size in bytes
    edge_list(void* buffer, size_t size) : edge_list(buffer, size, nullptr, 0) {}
    /// @brief A list over an allocator.
    /// @param alloc the allocator (it must outlive the list)
    /// @param max_size the most bytes to take (0: no limit)
    explicit edge_list(allocator& alloc = default_allocator(), size_t max_size = 0) : edge_list(nullptr, 0, &alloc, max_size) {}
    /// @brief A list over a caller's buffer first, then an allocator.
    /// @param buffer the memory (any alignment)
    /// @param size its size in bytes
    /// @param alloc the allocator (it must outlive the list)
    /// @param max_size the most bytes to take (0: no limit)
    edge_list(void* buffer, size_t size, allocator& alloc, size_t max_size = 0) : edge_list(buffer, size, &alloc, max_size) {}
    /// @brief Not copyable. (Copy view(), which is.)
    edge_list(const edge_list&) = delete;
    /// @brief Not copyable. (Copy view(), which is.)
    /// @return nothing
    edge_list& operator=(const edge_list&) = delete;
    /// @brief Gives back what the allocator gave.
    ~edge_list() { clear(true); }

    /// @brief Replaces the list with a shape's lines.
    /// @param source the edge source: a geometry, a stroke, a glyph, anything draw::rasterize() takes
    /// @param scale the most the shape will be enlarged when it's drawn (1: not at all), so curves are cut fine enough for it
    /// @return out_of_memory if the lines don't fit, or the source's status() if it has one and it isn't success (the list is then empty)
    template <typename Source>
    [[nodiscard]] gfx_result flatten(const Source& source, scalar scale = 1) {
        using view_type = helpers::source_view_t<Source>;
        if constexpr (helpers::has_scale_steps_v<view_type>) {
            if (scale.raw > 65536) {
                view_type finer(helpers::source_view<Source>::get(source));
                finer.scale_steps(uint32_t(scale.raw));
                return collect(finer);
            }
        } else {
            (void)scale;
        }
        return collect(source);
    }
    /// @brief Empties the list. Its memory is kept, for the next shape, unless you say.
    /// @param release true to give back the memory taken from the allocator too
    void clear(bool release = false) {
        if (release) {
            if (owns()) deallocate_array(*m_alloc, m_data, m_cap);
            m_data = m_buffer;
            m_cap = m_buffer_cap;
        }
        m_view = edge_view();
    }
    /// @brief The lines, as a small copyable edge source.
    /// @return a view, good until the list changes
    edge_view view() const { return m_view; }
    /// @brief True if there is nothing in the list.
    /// @return true if there is nothing in the list
    bool empty() const { return m_view.m_count == 0; }
    /// @brief The bytes the lines take.
    /// @return the bytes the lines take
    size_t size_bytes() const { return m_view.m_count * sizeof(vertex_type); }
    /// @brief The bytes the list holds, used or not.
    /// @return the bytes the list holds
    size_t capacity_bytes() const { return m_cap * sizeof(vertex_type); }

    /// @brief The pixels the shape can touch.
    /// @param out_bounds receives the result
    /// @return false when there is nothing to draw
    bool bounds(srect16* out_bounds) const { return m_view.bounds(out_bounds); }
    /// @brief An upper bound on the cells the edges touch.
    /// @return an upper bound on the cells the edges touch
    uint32_t cells_estimate() const { return m_view.cells_estimate(); }
    /// @brief Calls sink.line(x0, y0, x1, y1) (24.8) for each edge.
    /// @param sink receives the edges
    template <typename Sink>
    void edges(Sink& sink) const {
        m_view.edges(sink);
    }

   private:
    edge_list(void* buffer, size_t size, allocator* alloc, size_t max_size)
        : m_data(nullptr), m_cap(0), m_buffer(nullptr), m_buffer_cap(0), m_alloc(alloc), m_max(max_size / sizeof(vertex_type)), m_view() {
        if (max_size != 0 && m_max == 0) m_max = 1;  // too small to hold a line, but still a limit
        const uintptr_t skip = (0u - uintptr_t(buffer)) & uintptr_t(alignof(vertex_type) - 1);
        if (buffer != nullptr && size >= skip + sizeof(vertex_type)) {
            m_buffer = reinterpret_cast<vertex_type*>(static_cast<uint8_t*>(buffer) + skip);
            m_buffer_cap = (size - size_t(skip)) / sizeof(vertex_type);
        }
        m_data = m_buffer;
        m_cap = m_buffer_cap;
    }
    template <typename Source>
    gfx_result collect(const Source& source) {
        clear();
        const gfx_result status = helpers::source_status(source);
        if (status != gfx_result::success) return status;
        srect16 b;
        if (!source.bounds(&b)) return gfx_result::success;  // nothing to draw
        collector c{*this, {}, 0, 0, false, false};
        source.edges(c);
        if (c.full) {
            clear();
            return gfx_result::out_of_memory;
        }
        m_view.m_points = m_data;
        m_view.m_cells = c.cells.cells;
        m_view.m_bounds = b.normalize();
        m_view.m_any = true;
        return gfx_result::success;
    }
};

/// @brief An edge source that replays kept lines when it has them, and streams
/// them from the shape as they're produced when it doesn't (they didn't fit,
/// or a transform enlarges the shape past the scale they were cut for). Made
/// by flatten_edges(). It copies the shape (as clip_to() does) and
/// must not outlive the edge_list, or a change to it.
/// @tparam Source the shape's edge source type
template <typename Source>
class flattened_edges final {
    Source m_source;
    edge_view m_view;
    uint32_t m_scale;  // the scale the lines were cut for, 16.16
    bool m_kept;

   public:
    /// @brief A shape and its lines. (flatten_edges() makes one.)
    /// @param source the shape
    /// @param kept its lines (ignored when is_kept is false)
    /// @param scale the scale they were cut for
    /// @param is_kept whether they are there
    flattened_edges(const Source& source, const edge_view& kept, scalar scale, bool is_kept)
        : m_source(source), m_view(kept), m_scale(scale.raw > 65536 ? uint32_t(scale.raw) : 65536u), m_kept(is_kept) {}
    /// @brief True if draws replay kept lines, false if they stream from the shape.
    /// @return true if draws replay kept lines
    bool kept() const { return m_kept; }
    /// @brief Whether the shape could be made, when it can say.
    /// @return the shape's status
    template <typename S = Source, typename = helpers::enable_if_t<helpers::has_source_status_v<S>>>
    gfx_result status() const {
        return m_source.status();
    }
    /// @brief The pixels the shape can touch.
    /// @param out_bounds receives the result
    /// @return false when there is nothing to draw
    bool bounds(srect16* out_bounds) const { return m_kept ? m_view.bounds(out_bounds) : m_source.bounds(out_bounds); }
    /// @brief An upper bound on the cells the edges touch.
    /// @return an upper bound on the cells the edges touch
    uint32_t cells_estimate() const {
        if (m_kept) return m_view.cells_estimate();
        if constexpr (helpers::has_cells_estimate_v<Source>) {
            return m_source.cells_estimate();
        } else {
            helpers::raster_estimate_sink est;
            m_source.edges(est);
            return est.cells;
        }
    }
    /// @brief Prepares for a transform that stretches the shape by up to scale.
    /// Past the scale the lines were cut for, it goes back to the shape.
    /// @param scale how far the transform stretches the shape, 16.16 (65536: not at all)
    void scale_steps(uint32_t scale) {
        if constexpr (helpers::has_scale_steps_v<Source>) {
            // (a rotation can come out a hair over 1, see raster_hypot(): too little to see)
            if (scale > m_scale && scale - m_scale > m_scale / 64u) m_kept = false;
            m_source.scale_steps(scale);
        } else {
            (void)scale;
        }
    }
    /// @brief Calls sink.line(x0, y0, x1, y1) (24.8) for each edge.
    /// @param sink receives the edges
    template <typename Sink>
    void edges(Sink& sink) const {
        if (m_kept) {
            m_view.edges(sink);
        } else {
            m_source.edges(sink);
        }
    }
};

/// @brief Works a shape's lines out into a list, if they fit, and makes an edge
/// source that replays them (or streams them from the shape if they don't).
/// Keep it and draw it as often as you like:
///
///   edge_list lines(buffer, sizeof(buffer));
///   const auto shape = flatten_edges(stroke(g, style), lines);
///   draw::rasterize(dst, shape, paint);
///
/// @param source the edge source (copied in; a geometry's commands are not, so it must outlive the result)
/// @param list where the lines go; it must outlive the result, unchanged
/// @param scale the most the shape will be enlarged when it's drawn (1: not at all)
/// @return the edge source
template <typename Source>
flattened_edges<helpers::source_view_t<Source>> flatten_edges(const Source& source, edge_list& list, scalar scale = 1) {
    const bool kept = list.flatten(source, scale) == gfx_result::success;
    return flattened_edges<helpers::source_view_t<Source>>(helpers::source_view<Source>::get(source), list.view(), scale, kept);
}
/// @brief clip_to() for kept edges.
/// @param list the edges (they must outlive the clip, unchanged)
/// @param rule how the clip shape's overlapping areas are decided
/// @return the clip, to pass as a draw's clip argument
inline shape_clip<edge_view> clip_to(const edge_list& list, fill_rule rule = fill_rule::non_zero) { return clip_to(list.view(), rule); }
/// @brief clip_to() for kept edges, cropped to a rectangle as well.
/// @param list the edges (they must outlive the clip, unchanged)
/// @param rule how the clip shape's overlapping areas are decided
/// @param rect a clipping rectangle as well, in destination coordinates
/// @return the clip, to pass as a draw's clip argument
inline shape_clip<edge_view> clip_to(const edge_list& list, fill_rule rule, const pixel_rect& rect) { return clip_to(list.view(), rule, rect); }
/// @brief transform() for kept edges.
/// @param list the edges (they must outlive the result, unchanged)
/// @param xform the transform
/// @return the edges, transformed
inline transformed_edges<edge_view, helpers::raster_xform> transform(const edge_list& list, const matrix& xform) { return transform(list.view(), xform); }
#ifndef GFX_NO_FLOATING_POINT
/// @brief transform() for kept edges, through a float matrix.
/// @param list the edges (they must outlive the result, unchanged)
/// @param xform the transform
/// @return the edges, transformed
inline transformed_edges<edge_view, helpers::raster_xformr> transform(const edge_list& list, const matrixr& xform) { return transform(list.view(), xform); }
#endif
}  // namespace gfx
#endif  // GFX_EDGES_HPP
