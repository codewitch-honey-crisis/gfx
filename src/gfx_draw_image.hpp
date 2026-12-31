#ifndef GFX_DRAW_IMAGE_HPP
#define GFX_DRAW_IMAGE_HPP
/// @file gfx_draw_image.hpp
/// Drawing images: draw::fast_image() at whole pixels, scaled and turned by
/// quarter turns, and draw::image() through any transform and clip, dithered
/// if you like.
///
/// The picture is decoded as it's drawn, from the top down. What's outside the
/// clip isn't converted or resized, and nothing below it is decoded at all.
///
/// Memory, on top of the decoder's own, comes from the raster_image's allocator
/// for the length of the draw:
/// - None for fast_image() at the image's size, or a JPEG's at 1/2, 1/4 or 1/8.
/// - A few rows for fast_image() at any other size.
/// - The same for draw::image() through a matrix that only scales, flips and
///   turns by quarter turns (matrix::create_fit_preserve(), say), unless it has
///   a clip shape or dithers: it's drawn as fast_image() would. See image().
/// - A strip of the picture (16 rows or so, as wide as what's visible) for
///   draw::image() when it resamples, clips to a shape or dithers. Every pixel
///   is drawn from one strip, so there are no seams.
#include "gfx_dither.hpp"
#include "gfx_draw_icon.hpp"
#include "gfx_image.hpp"

/// The stack buffer image pixels are converted in for a destination with a
/// copy_from() of its own (a display driver's), in bytes.
#ifndef GFX_IMAGE_STACK_SIZE
#ifdef __AVR__
#define GFX_IMAGE_STACK_SIZE 64
#else
#define GFX_IMAGE_STACK_SIZE 512
#endif
#endif

namespace gfx {
/// @brief An image to draw dithered. Make one with dither(img).
/// @tparam Mode how
template <dither_mode Mode>
struct dithered_image final {
    /// @brief The image.
    const image& source;
    /// @brief What happens at edges.
    dither_edges edges;
};
/// @brief Dithers an image, for draw::image(). floyd_steinberg needs a draw cache,
/// and an image that isn't turned or flipped upside down.
/// @tparam Mode how: bayer unless you say
/// @param source the image (it must outlive the draw)
/// @param edges what to do at anti-aliased edges
/// @return what to pass to draw::image()
template <dither_mode Mode = dither_mode::bayer>
dithered_image<Mode> dither(const image& source, dither_edges edges = dither_edges::blend) {
    return dithered_image<Mode>{source, edges};
}

namespace helpers {
// ---- whole pixels ----

// a length scaled by a 16.16 factor, rounded; 0 for none, 65535 for too long
inline uint32_t image_scaled(uint16_t length, int32_t factor) {
    if (factor <= 0) return 0;
    const uint32_t whole = uint32_t(factor) >> 16, part = uint32_t(factor) & 0xFFFFu;
    const uint32_t n = uint32_t(length) * whole + ((uint32_t(length) * part + 32768u) >> 16);
    return n > 32767 ? 65535u : n == 0 && length != 0 ? 1u : n;
}

// the largest size with a picture's proportions that fits in room; {0, 0} for no room
inline size16 image_fitted(size16 size, int32_t width, int32_t height) {
    if (width <= 0 || height <= 0 || size.width == 0 || size.height == 0) return size16(0, 0);
    const uint32_t w = size.width, h = size.height, rw = uint32_t(width > 65535 ? 65535 : width), rh = uint32_t(height > 65535 ? 65535 : height);
    const bool tall = w * rh <= h * rw;  // it runs out of height first
    const uint32_t fw = tall ? w * rh / h + (w * rh % h >= h - h / 2 ? 1u : 0u) : rw, fh = tall ? rh : h * rw / w + (h * rw % w >= w - w / 2 ? 1u : 0u);
    return size16(uint16_t(fw == 0 ? 1 : fw), uint16_t(fh == 0 ? 1 : fh));
}

// Puts an image's pieces on a destination, turned, converted and blended.
template <typename Destination>
class image_put final : public raster_image_sink {
    using destination_pixel_type = typename Destination::pixel_type;
    using row_pixel_type = rgb_pixel<24>;
    static constexpr bool mem = destination_pixel_type::byte_aligned && has_span_v<Destination>;
    static constexpr bool readable = is_draw_source_v<Destination>;
    Destination& m_dst;
    srect16 m_clip;  // inside the destination
    spoint16 m_location;
    size16 m_size;  // upright
    rotation m_rotation;
    uint8_t m_opacity;
    // the last color, for destinations where converting one is a search
    uint32_t m_last;
    destination_pixel_type m_last_out;
    bool m_have;

    GFX_FORCE_INLINE gfx_result color(uint32_t r, uint32_t g, uint32_t b, destination_pixel_type* out_pixel) {
        const row_pixel_type c{uint8_t(r), uint8_t(g), uint8_t(b)};
        if constexpr (destination_pixel_type::is_indexed) {
            const uint32_t key = r << 16 | g << 8 | b;
            if (!m_have || key != m_last) {
                const gfx_result res = convert_palette_from(m_dst, c, &m_last_out);
                if (res != gfx_result::success) return res;
                m_last = key;
                m_have = true;
            }
            *out_pixel = m_last_out;
        } else {
            *out_pixel = convert<destination_pixel_type>(c);
        }
        return gfx_result::success;
    }
    // a run of the destination's row y from x: s is its first pixel, and the next is step on
    gfx_result opaque(int x, int y, int count, const uint8_t* s, ptrdiff_t step, unsigned g, unsigned b) {
        row_writer<Destination, mem> wr{m_dst, nullptr};
        if (!wr.begin(x, y)) return gfx_result::invalid_state;
        for (int i = 0; i < count; ++i, s += step) {
            destination_pixel_type px;
            gfx_result r = color(s[0], s[g], s[b], &px);
            if (r == gfx_result::success) r = wr.put(x + i, y, i, px);
            if (r != gfx_result::success) return r;
        }
        return gfx_result::success;
    }
    gfx_result blended(int x, int y, int count, const uint8_t* s, ptrdiff_t step, unsigned g, unsigned b, bool alpha) {
        row_writer<Destination, mem> wr{m_dst, nullptr};
        if (!wr.begin(x, y)) return gfx_result::invalid_state;
        for (int i = 0; i < count; ++i, s += step) {
            uint32_t a = alpha ? s[3] : 255u;
            if (m_opacity != 255) a = div255(a * m_opacity);
            if (a == 0) continue;
            destination_pixel_type px;
            gfx_result r = gfx_result::success;
            if constexpr (!readable) {
                if (a < 128) continue;
                r = color(s[0], s[g], s[b], &px);
            } else if constexpr (destination_pixel_type::is_indexed) {
                rgba_pixel<32> c(s[0], s[g], s[b], 255);
                if (a < 255) {
                    rgba_pixel<32> under;
                    r = convert_palette_to(m_dst, wr.get(x + i, y, i), &under);
                    if (r != gfx_result::success) return r;
                    c = c.blend8(under, uint8_t(a));
                }
                r = convert_palette_from(m_dst, c, &px);
            } else {
                r = color(s[0], s[g], s[b], &px);
                if (a < 255) px = blend_px(typename blend_tag<Destination>::type{}, px, wr.get(x + i, y, i), a);
            }
            if (r == gfx_result::success) r = wr.put(x + i, y, i, px);
            if (r != gfx_result::success) return r;
        }
        return gfx_result::success;
    }
    // through the destination's own copy_from(), a stack buffer at a time
    static constexpr bool by_copy() {
        if constexpr (destination_pixel_type::is_indexed || !destination_pixel_type::byte_aligned || mem) {
            return false;
        } else {
            return has_copy_from_v<Destination, const_bitmap<destination_pixel_type>>;
        }
    }
    gfx_result copied(int x1, int y1, int x2, int y2, const image_block& b, ptrdiff_t across, unsigned gi, unsigned bi) {
        constexpr int room = int(GFX_IMAGE_STACK_SIZE / destination_pixel_type::packed_size);
        alignas(uint32_t) uint8_t buffer[GFX_IMAGE_STACK_SIZE];
        for (int x = x1; x <= x2; x += room) {
            const int w = x2 - x + 1 < room ? x2 - x + 1 : room, rows = room / w;
            for (int y = y1; y <= y2; y += rows) {
                const int h = y2 - y + 1 < rows ? y2 - y + 1 : rows;
                uint8_t* d = buffer;
                for (int j = 0; j < h; ++j) {
                    const uint8_t* s = from(b, x, y + j);
                    for (int i = 0; i < w; ++i, s += across, d += destination_pixel_type::packed_size) {
                        destination_pixel_type px;
                        (void)color(s[0], s[gi], s[bi], &px);
                        pixel_store<destination_pixel_type>::store(d, px);
                    }
                }
                const gfx_result r = draw::copy(m_dst, spoint16(int16_t(x), int16_t(y)), const_bitmap<destination_pixel_type>(size16(uint16_t(w), uint16_t(h)), buffer), copy_mode::replace);
                if (r != gfx_result::success) return r;
            }
        }
        return gfx_result::success;
    }
    // where in a piece the pixel for (x, y) is
    const uint8_t* from(const image_block& b, int x, int y) const {
        const icon_walk w = icon_locate(m_rotation, m_size.width, m_size.height, int32_t(x) - m_location.x, int32_t(y) - m_location.y);
        return b.data + ptrdiff_t(w.sy - b.bounds.y1) * ptrdiff_t(b.stride) + ptrdiff_t(w.sx - b.bounds.x1) * ptrdiff_t(b.format);
    }

   public:
    image_put(Destination& destination, spoint16 location, size16 size, rotation rot, uint8_t opacity)
        : m_dst(destination), m_clip(), m_location(location), m_size(size), m_rotation(rot), m_opacity(opacity), m_last(0), m_last_out(), m_have(false) {}
    // the part of the upright picture that shows; false for none
    bool window(const srect16* clip, rect16* out_bounds) {
        srect16 c;
        if (!draw_clip(m_dst, clip, &c)) return false;
        // (a surface can hang off its target)
        const rect16 dv = reachable_bounds(m_dst);
        if (dv.x1 > dv.x2 || dv.y1 > dv.y2 || !c.intersects((srect16)dv)) return false;
        c = c.crop((srect16)dv);
        int x1, y1, x2, y2;
        if (!icon_visible(m_location, rotate_size(m_size, m_rotation), c, &x1, &y1, &x2, &y2)) return false;
        m_clip = srect16(int16_t(x1), int16_t(y1), int16_t(x2), int16_t(y2));
        const icon_walk a = icon_locate(m_rotation, m_size.width, m_size.height, int32_t(x1) - m_location.x, int32_t(y1) - m_location.y);
        const icon_walk b = icon_locate(m_rotation, m_size.width, m_size.height, int32_t(x2) - m_location.x, int32_t(y2) - m_location.y);
        *out_bounds = rect16(uint16_t(a.sx), uint16_t(a.sy), uint16_t(b.sx), uint16_t(b.sy)).normalize();
        return true;
    }
    /// @brief A piece of the picture, good until this returns.
    /// @param block the piece
    /// @return anything but success stops the decoding, and is what it returns
    gfx_result block(const image_block& b) override {
        // the piece's corners, turned
        const int32_t w = m_size.width, h = m_size.height;
        auto turn = [&](int32_t x, int32_t y, int32_t* ox, int32_t* oy) {
            if ((uint8_t(m_rotation) & 4) != 0) x = w - 1 - x;
            switch (uint8_t(m_rotation) & 3) {
                case 0: *ox = x; *oy = y; break;
                case 1: *ox = h - 1 - y; *oy = x; break;
                case 2: *ox = w - 1 - x; *oy = h - 1 - y; break;
                default: *ox = y; *oy = w - 1 - x; break;
            }
            *ox += m_location.x;
            *oy += m_location.y;
        };
        int32_t ax, ay, bx, by;
        turn(b.bounds.x1, b.bounds.y1, &ax, &ay);
        turn(b.bounds.x2, b.bounds.y2, &bx, &by);
        int32_t x1 = ax < bx ? ax : bx, x2 = ax < bx ? bx : ax, y1 = ay < by ? ay : by, y2 = ay < by ? by : ay;
        if (x1 < m_clip.x1) x1 = m_clip.x1;
        if (y1 < m_clip.y1) y1 = m_clip.y1;
        if (x2 > m_clip.x2) x2 = m_clip.x2;
        if (y2 > m_clip.y2) y2 = m_clip.y2;
        if (x1 > x2 || y1 > y2) return gfx_result::success;
        const icon_walk wk = icon_locate(m_rotation, w, h, 0, 0);  // (its steps are the same everywhere)
        const ptrdiff_t step = ptrdiff_t(wk.dx) * ptrdiff_t(b.format) + ptrdiff_t(wk.dy) * ptrdiff_t(b.stride);
        // gray is a color whose channels are all in one place
        const unsigned g = b.format == pixel_format::gray8 ? 0 : 1, bl = g * 2;
        const bool alpha = b.format == pixel_format::rgba8888;
        if constexpr (by_copy()) {
            if (!alpha && m_opacity == 255) return copied(int(x1), int(y1), int(x2), int(y2), b, step, g, bl);
        }
        for (int32_t y = y1; y <= y2; ++y) {
            const uint8_t* const s = from(b, int(x1), int(y));
            const int n = int(x2 - x1 + 1);
            const gfx_result r = alpha || m_opacity != 255 ? blended(int(x1), int(y), n, s, step, g, bl, alpha) : opaque(int(x1), int(y), n, s, step, g, bl);
            if (r != gfx_result::success) return r;
        }
        return gfx_result::success;
    }
};
template <typename Destination>
GFX_NOINLINE gfx_result image_put_all(Destination& destination, spoint16 location, const raster_image& source, size16 size, rotation rot, uint8_t opacity, const srect16* clip,
                         resample_mode how) {
    image_put<Destination> put(destination, location, size, rot, opacity);
    rect16 window;
    return put.window(clip, &window) ? source.render(size, window, put, how) : gfx_result::success;
}

// ---- shapes ----

// Where a vector image's pixels go. It's virtual so that the drawing isn't compiled for
// each kind of destination: only this is.
class shapes_target {
   protected:
    ~shapes_target() = default;

   public:
    // what cover() and solid() draw in, until the next
    virtual void color(rgba_pixel<32> value) = 0;
    virtual gfx_result cover(int x, int y, int len, const uint8_t* cov) = 0;
    virtual gfx_result solid(int x, int y, int len, uint8_t a) = 0;
    // colors, each with an alpha that has its coverage in it (at most GFX_PAINT_CHUNK)
    virtual gfx_result pixels(int x, int y, int len, const paint_rgba* colors, const uint8_t* alphas) = 0;
};
// a vector image's draw
struct shapes_draw final {
    shapes_target& target;
    matrix transform;  // the picture to the destination
    srect16 clip;      // the pixels it can touch
    const raster_source_ref* clip_shape;  // or null
    fill_rule clip_rule;
    uint8_t opacity;
    draw_cache* cache;  // or null
};
// a picture in one, through a transform
struct picture_draw final {
    shapes_target& target;
    matrix transform;      // its pixels to the destination
    coord_point from, to;  // the part that shows, in its pixels
    srect16 clip;
    const raster_source_ref* clip_shape;  // or null
    fill_rule clip_rule;
    uint8_t opacity;
    draw_cache* cache;
};
// a chunk of a row as a paint: one color, or a color a pixel
struct shapes_row final {
    const paint_rgba* colors;  // null for one color
    paint_rgba one;
    int x;  // the first's
};
struct shapes_row_paint final {
    static constexpr bool is_paint = true;
    using pixel_type = paint_rgba;
    using palette_type = palette_none<paint_rgba>;
    const shapes_row* row;
};
template <typename W>
class shapes_row_context final {
    const shapes_row& m_row;

   public:
    explicit shapes_row_context(const shapes_row_paint& p) : m_row(*p.row) {}
    bool valid() const { return true; }
    void fill(int x, int, int n, W* px, uint8_t* al) {
        for (int i = 0; i < n; ++i) {
            const paint_rgba c = m_row.colors != nullptr ? m_row.colors[x - m_row.x + i] : m_row.one;
            px[i] = paint_from_rgba<W>(uint32_t(c.logical_value()));
            al[i] = m_row.colors != nullptr ? uint8_t(255) : c.opacity8();
        }
    }
};
template <typename W>
struct paint_context_select<W, shapes_row_paint, void> {
    using type = shapes_row_context<W>;
    template <typename Xf>
    static type make(const shapes_row_paint& p, const Xf&, draw_cache*, bool = false) {
        return type(p);
    }
};
template <typename Destination, typename Wrap>
class shapes_put final : public shapes_target {
    using wrapped_type = decltype(declval_helper<const Wrap&>()(declval_helper<const shapes_row_paint&>()));
    using solid_type = solid_span_renderer<Destination, paint_rgba>;
    Destination& m_dst;
    srect16 m_clip;
    shapes_row m_row;
    span_renderer_t<Destination, wrapped_type> m_pixels;
    // the current color's renderer, made anew for each (it has nothing to destroy)
    union solid_room {
        solid_type renderer;
        solid_room() {}
        ~solid_room() {}
    } m_solid;

   public:
    shapes_put(Destination& destination, const srect16& clip, const Wrap& wrap, draw_cache* cache)
        : m_dst(destination), m_clip(clip), m_row{nullptr, paint_rgba(), 0}, m_pixels(destination, wrap(shapes_row_paint{&m_row}), &m_clip, identity_matrix(), cache), m_solid() {}
    shapes_put(const shapes_put&) = delete;
    shapes_put& operator=(const shapes_put&) = delete;
    void color(rgba_pixel<32> value) override {
        m_row.colors = nullptr;
        m_row.one = value;
        if constexpr (!Wrap::dithers) new (place{&m_solid.renderer}) solid_type(m_dst, value, &m_clip);
    }
    gfx_result cover(int x, int y, int len, const uint8_t* cov) override {
        if constexpr (Wrap::dithers) {
            return m_pixels.cover(x, y, len, cov);
        } else {
            return m_solid.renderer.cover(x, y, len, cov);
        }
    }
    gfx_result solid(int x, int y, int len, uint8_t a) override {
        if constexpr (Wrap::dithers) {
            return m_pixels.solid(x, y, len, a);
        } else {
            return m_solid.renderer.solid(x, y, len, a);
        }
    }
    gfx_result pixels(int x, int y, int len, const paint_rgba* colors, const uint8_t* alphas) override {
        m_row.colors = colors;
        m_row.x = x;
        return m_pixels.cover(x, y, len, alphas);
    }
};
// The matrix that takes a picture to size (before it's turned) at a location, turned:
// where image_put puts it.
matrix image_landing(size16 picture, size16 size, rotation rot, spoint16 location);
// cuts a rectangle down to the pixels a picture reaches through xform; false if that's none
bool image_extent(const matrix& xform, size16 size, srect16* in_out_area);

// draws an image that isn't made of pixels; xform has its location in it
template <typename Destination, typename Wrap, typename Clip>
GFX_NOINLINE gfx_result image_draw_shapes(Destination& destination, const image& img, const matrix& xform, uint8_t opacity, const Wrap& wrap, draw_cache* cache, const Clip& clip) {
    const size16 size = img.dimensions();
    if (size.width == 0) return gfx_result::invalid_state;
    const gfx_result status = clip_status(clip);
    if (status != gfx_result::success) return status;
    if (opacity == 0) return gfx_result::success;
    // (the errors it carries go down the picture once, and this goes over it for each shape)
    if (Wrap::in_order) return gfx_result::not_supported;
    srect16 area;
    const srect16* rect;
    raster_source_ref shape{};
    fill_rule rule = fill_rule::non_zero;
    if constexpr (is_shape_clip_v<Clip>) {
        rect = clip.rect_ptr();
        shape = make_raster_source(clip.shape);
        rule = clip.rule;
    } else {
        rect = clip_rect(clip);
    }
    if (!draw_clip(destination, rect, &area) || !image_extent(xform, size, &area)) return gfx_result::success;
    if constexpr (is_shape_clip_v<Clip>) {
        srect16 b;
        if (!clip.shape.bounds(&b)) return gfx_result::success;
        b = b.normalize();
        if (!b.intersects(area)) return gfx_result::success;
        area = area.crop(b);
    }
    shapes_put<Destination, Wrap> put(destination, area, wrap, cache);
    return img.draw_shapes(shapes_draw{put, xform, area, is_shape_clip_v<Clip> ? &shape : nullptr, rule, opacity, cache});
}

// ---- strips ----

// the part of a picture that's in memory, and the part of that to draw from
struct image_strip final {
    const uint8_t* data;  // held's top left, 3 or 4 bytes to a pixel
    size_t stride;
    rect16 held;
    size16 size;       // the whole picture's
    int32_t from, to;  // the rows whose pixels it draws, 16.16: from <= v < to
};
// it as a draw source the size of the picture, for a texture to sample
template <typename PixelType>
class image_strip_source final {
    const image_strip* m_strip;

   public:
    using type = image_strip_source;
    using pixel_type = PixelType;
    using palette_type = palette_none<PixelType>;
    explicit image_strip_source(const image_strip& strip) : m_strip(&strip) {}
    size16 dimensions() const { return m_strip->size; }
    rect16 bounds() const { return dimensions().bounds(); }
    gfx_cspan cspan(point16 at) const {
        const image_strip& s = *m_strip;
        const uint16_t x = at.x < s.held.x1 ? s.held.x1 : at.x > s.held.x2 ? s.held.x2 : at.x;
        const uint16_t y = at.y < s.held.y1 ? s.held.y1 : at.y > s.held.y2 ? s.held.y2 : at.y;
        return gfx_cspan{s.data + size_t(y - s.held.y1) * s.stride + size_t(x - s.held.x1) * PixelType::packed_size, uint16_t(s.held.x2 - x + 1)};
    }
    gfx_result point(point16 at, pixel_type* out_pixel) const {
        *out_pixel = pixel_store<PixelType>::load(cspan(at).cdata);
        return gfx_result::success;
    }
};
// a paint of the strip's own pixels, transparent everywhere else
template <typename PixelType>
struct image_strip_paint final {
    static constexpr bool is_paint = true;
    using pixel_type = PixelType;
    using palette_type = palette_none<PixelType>;
    const image_strip_source<PixelType>& source;
    const image_strip& strip;
    matrix placement;
    resample_mode interpolation;
    uint8_t opacity;
};
template <typename W, typename PixelType>
class image_strip_context final {
    const image_strip& m_strip;
    paint_mapper m_map;
    texture_context<W, image_strip_source<PixelType>> m_texture;

    // Which strip a pixel is drawn from depends on the pixel alone, not on the
    // run it comes in, so strips neither overlap nor leave gaps.
    int32_t row_at(int x, int y) const {
        int32_t u, v;
        m_map.at(x, y, &u, &v);
        return v;
    }

   public:
    template <typename Xf>
    image_strip_context(const image_strip_paint<PixelType>& p, const Xf& m)
        : m_strip(p.strip), m_map(), m_texture(texture<image_strip_source<PixelType>>(p.source, p.placement, spread_method::pad, p.interpolation, p.opacity), m) {
        matrix inv;
        if (paint_inverse(p.placement, m, &inv)) m_map.set(inv);
    }
    bool valid() const { return m_texture.valid(); }
    void fill(int x, int y, int n, W* px, uint8_t* al) {
        // rows go one way along a run: the pixels in this strip are together
        auto mine = [&](int i) {
            const int32_t v = row_at(x + i, y);
            return v < m_strip.from ? -1 : v >= m_strip.to ? 1 : 0;
        };
        int a = 0, b = n;
        const int first = mine(0), last = m_map.b == 0 || n == 1 ? first : mine(n - 1);
        if (first != 0 || last != 0) {
            if (first == last) {
                b = 0;
            } else {
                const int up = first < last ? 1 : -1;
                // the first pixel that's past the start, and the first past the end
                auto search = [&](int past) {
                    int lo = 0, hi = n;
                    while (lo < hi) {
                        const int mid = (lo + hi) / 2;
                        if (mine(mid) * up >= past) hi = mid;
                        else lo = mid + 1;
                    }
                    return lo;
                };
                a = search(0);
                b = search(1);
            }
        }
        for (int i = 0; i < a && i < n; ++i) al[i] = 0;
        if (b > a) m_texture.fill(x + a, y, b - a, px + a, al + a);
        for (int i = b > a ? b : 0; i < n; ++i) al[i] = 0;
    }
};
template <typename W, typename PixelType>
struct paint_context_select<W, image_strip_paint<PixelType>, void> {
    using type = image_strip_context<W, PixelType>;
    template <typename Xf>
    static type make(const image_strip_paint<PixelType>& p, const Xf& m, draw_cache*, bool = false) {
        return type(p, m);
    }
};

// the pixels in all that a strip can reach. forward: the picture's pixels to the destination's
srect16 image_strip_reach(const image_strip& strip, const matrix& forward, const srect16& all);
// Gathers an image's pieces into strips, and has each drawn.
class image_strips : public raster_image_sink {
    allocator& m_alloc;
    uint8_t* m_memory;
    size_t m_size;
    rect16 m_window;
    uint32_t m_first, m_next;  // the rows held: m_first <= y < m_next
    uint32_t m_rows;           // the most there's room for
    uint8_t m_overlap;         // the rows sampling reaches past a pixel's own
    uint8_t m_channels;
    size_t m_scratch;  // what's left at the end for the rasterizer

    void put(const image_block& b, const rect16& part, uint32_t y);
    gfx_result flush(bool last);

   protected:
    image_strip m_strip;
    ~image_strips();
    virtual gfx_result draw_strip() = 0;
    // memory for the rasterizer, after the rows
    void* scratch(size_t* out_size) const {
        *out_size = m_scratch;
        return m_memory + (m_size - m_scratch);
    }

   public:
    image_strips(allocator& alloc, size16 size);
    image_strips(const image_strips&) = delete;
    image_strips& operator=(const image_strips&) = delete;
    bool reserve(const rect16& window, uint8_t channels, uint16_t block_height, uint8_t overlap, size_t scratch);
    /// @brief A piece of the picture, good until this returns.
    /// @param block the piece
    /// @return anything but success stops the decoding, and is what it returns
    gfx_result block(const image_block& b) override;
};

struct image_plain final {
    template <typename Paint>
    Paint operator()(const Paint& p) const {
        return p;
    }
    static constexpr bool dithers = false, in_order = false;
};
template <dither_mode Mode>
struct image_dither final {
    dither_edges edges;
    template <typename Paint>
    dithered_paint<Paint, Mode> operator()(const Paint& p) const {
        return dithered_paint<Paint, Mode>{p, edges};
    }
    static constexpr bool dithers = true, in_order = Mode == dither_mode::floyd_steinberg;
};

// a transform as a matrix (rounded, for a float one)
inline matrix image_matrix(const identity_matrix&) { return matrix::create_translate(0, 0); }
inline matrix image_matrix(const matrix& xform) { return xform; }
#ifndef GFX_NO_FLOATING_POINT
inline matrix image_matrix(const matrixr& xform) {
    return matrix::from_raw(paint_float_raw(xform.a), paint_float_raw(xform.b), paint_float_raw(xform.c), paint_float_raw(xform.d), paint_float_raw(xform.e), paint_float_raw(xform.f));
}
#endif

// Draws the strips: the picture's edges, painted with each in turn. One
// renderer lasts the whole draw, so Floyd-Steinberg carries on from strip to strip.
template <typename Destination, typename PixelType, typename Edges, typename Wrap, typename Clip>
class image_strip_draw final : public image_strips {
    using strip_paint_type = image_strip_paint<PixelType>;
    using wrapped_type = decltype(declval_helper<const Wrap&>()(declval_helper<const strip_paint_type&>()));
    const Edges& m_edges;
    matrix m_forward;  // the picture's pixels to the destination's, near enough
    draw_cache* m_cache;
    const Clip& m_clip;
    image_strip_source<PixelType> m_source;
    span_renderer_t<Destination, wrapped_type> m_renderer;

    static const srect16* rect_of(const Clip& clip) {
        if constexpr (is_shape_clip_v<Clip>) {
            return clip.rect_ptr();
        } else {
            return clip_rect(clip);
        }
    }
    gfx_result draw_strip() override {
        // (with no cache to work in, it works beside the strip: the stack is the decoder's too)
        size_t size;
        void* const memory = scratch(&size);
        draw_cache own(memory, size);
        draw_cache* const cache = size != 0 ? &own : m_cache;
        const srect16 area = image_strip_reach(m_strip, m_forward, m_renderer.clip());
        if constexpr (is_shape_clip_v<Clip>) {
            return rasterize_clipped(m_edges, fill_rule::non_zero, m_clip.shape, m_clip.rule, area, cache, m_renderer);
        } else {
            return rasterize(m_edges, fill_rule::non_zero, area, cache, m_renderer);
        }
    }

   public:
    template <typename Transform>
    image_strip_draw(Destination& destination, size16 size, const Edges& edges, const matrix& placement, const Transform& xform, resample_mode interpolation, uint8_t opacity,
                     const Wrap& wrap, draw_cache* cache, const Clip& clip, allocator& alloc)
        : image_strips(alloc, size), m_edges(edges), m_forward(placement * image_matrix(xform)), m_cache(cache), m_clip(clip), m_source(m_strip),
          m_renderer(destination, wrap(strip_paint_type{m_source, m_strip, placement, interpolation, opacity}), rect_of(clip), xform, cache) {}
    // what's visible; false for nothing
    bool visible(srect16* out_bounds) const {
        srect16 b;
        if (!m_renderer.visible() || !m_edges.bounds(&b)) return false;
        b = b.normalize();
        if (!b.intersects(m_renderer.clip())) return false;
        b = b.crop(m_renderer.clip());
        if constexpr (is_shape_clip_v<Clip>) {
            srect16 c;
            if (!m_clip.shape.bounds(&c)) return false;
            c = c.normalize();
            if (!b.intersects(c)) return false;
            b = b.crop(c);
        }
        *out_bounds = b;
        return true;
    }
};
// what sampling through a mapping (the destination's pixels to the picture's)
// needs: the picture's window behind area, and how many rows past a pixel's own
void image_window(const matrix& inverse, size16 size, const srect16& area, resample_mode interpolation, rect16* out_window, uint8_t* out_overlap);
// Where a picture lands through a transform that only scales, flips and makes
// quarter turns, in whole pixels, and which way it's turned: xform is the transform,
// and corners are where it takes the picture's first and last corners (24.8).
// False for any other transform, or when it's under half a pixel. out_exact: it
// was on whole pixels to begin with
bool image_upright(size16 size, const matrix& xform, const int32_t* corners, srect16* out_bounds, rotation* out_rotation, bool* out_exact);
// a size to shrink the picture to before a transform that would shrink it more
size16 image_shrunk(size16 size, const matrix& xform, resample_mode interpolation);
// a shrunk picture's pixels to the full size one's, then moved
matrix image_placement(size16 size, size16 shrunk, const coord_point& location);

inline raster_xform image_xform(const identity_matrix& xform) { return raster_xform(image_matrix(xform)); }
// the same type, doing nothing
inline raster_xform image_still(const raster_xform&) { return raster_xform(matrix()); }
#ifndef GFX_NO_FLOATING_POINT
inline raster_xformr image_still(const raster_xformr&) { return raster_xformr(matrixr()); }
#endif
template <typename Transform>
auto image_xform(const Transform& xform) {
    return make_raster_xform(xform);
}

// works out what's needed of a picture for a strip draw, and decodes it
template <typename Strips, typename Transform>
gfx_result image_run_strips(Strips& strips, const raster_image& source, size16 size, const matrix& placement, const Transform& xform, resample_mode interpolation,
                            const draw_cache* cache, bool shape_clip, uint8_t channels) {
    srect16 area;
    rect16 window;
    uint8_t overlap;
    {
        matrix inverse;
        if (!strips.visible(&area) || !paint_inverse(placement, xform, &inverse)) return gfx_result::success;
        image_window(inverse, size, area, interpolation, &window, &overlap);
    }
    // room for one row of the rasterizer's sums and a few edges, or for a clip shape's cells
    const bool lent = cache != nullptr && (cache->size() != 0 || cache->can_grow());
    const size_t scratch = lent ? 0 : size_t(area.width()) * (shape_clip ? 32u : 4u) + 512u;
    if (!strips.reserve(window, channels, source.block_height(size), overlap, scratch)) return gfx_result::out_of_memory;
    return source.render(size, window, strips);
}
// memory from an allocator, given back at the end of the scope
struct image_memory final {
    allocator& alloc;
    size_t size;
    void* data;
    image_memory(allocator& a, size_t n, size_t align) : alloc(a), size(n), data(a.allocate(a.state, n, align)) {}
    ~image_memory() {
        if (data != nullptr) alloc.deallocate(alloc.state, data, size);
    }
    image_memory(const image_memory&) = delete;
    image_memory& operator=(const image_memory&) = delete;
};
template <typename PixelType, typename Destination, typename Edges, typename Transform, typename Wrap, typename Clip>
GFX_NOINLINE gfx_result image_draw_strips(Destination& destination, const raster_image& source, size16 size, const Edges& edges, const matrix& placement, const Transform& xform,
                             resample_mode interpolation, uint8_t opacity, const Wrap& wrap, draw_cache* cache, const Clip& clip) {
    // (a few hundred bytes with its renderer, and the decoder and the rasterizer run on top of it)
    using strips_type = image_strip_draw<Destination, PixelType, Edges, Wrap, Clip>;
    const image_memory memory(source.memory(), sizeof(strips_type), alignof(strips_type));
    if (memory.data == nullptr) return gfx_result::out_of_memory;
    strips_type& strips = *new (helpers::place{memory.data}) strips_type(destination, size, edges, placement, xform, interpolation, opacity, wrap, cache, clip, source.memory());
    const gfx_result r = image_run_strips(strips, source, size, placement, xform, interpolation, cache, is_shape_clip_v<Clip>, uint8_t(PixelType::packed_size));
    strips.~strips_type();
    return r;
}
// draw::image's body
template <typename Destination, typename Location, typename Transform, typename Wrap, typename Clip>
gfx_result image_draw(Destination& destination, const Location& location, const image& img, uint8_t opacity, const Transform& xform, resample_mode interpolation,
                      const Wrap& wrap, draw_cache* cache, const Clip& clip) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    const raster_image* const source = img.raster();
    if (source == nullptr) {
        const coord_point at(location);
        return image_draw_shapes(destination, img, matrix::create_translate(at.x, at.y) * image_matrix(xform), opacity, wrap, cache, clip);
    }
    const size16 whole = source->dimensions();
    if (whole.width == 0) return gfx_result::invalid_state;
    const gfx_result status = clip_status(clip);
    if (status != gfx_result::success) return status;
    if (opacity == 0) return gfx_result::success;
    if constexpr (is_same_v<Transform, identity_matrix> && is_whole_point_v<Location> && is_rect_clip_v<Clip> && !Wrap::dithers) {
        // whole pixels, as they come
        return image_put_all(destination, (spoint16)location, *source, whole, rotation::none, opacity, clip_rect(clip), interpolation);
    } else {
        if (whole.width > 32767 || whole.height > 32767) return gfx_result::not_supported;
        const matrix mx = image_matrix(xform);
        if (Wrap::in_order && (mx.b.raw != 0 || mx.c.raw != 0 || mx.d.raw <= 0)) return gfx_result::not_supported;
        const coord_point at(location);
        coord_rect landing;
        if (!copy_landing(at, whole.width, whole.height, &landing)) return gfx_result::success;
        using xform_type = decltype(image_xform(xform));
        const xform_type x = image_xform(xform);
        if constexpr (is_rect_clip_v<Clip> && !Wrap::dithers) {
            int32_t corners[4];
            x.map(landing.x1.raw, landing.y1.raw, &corners[0], &corners[1]);
            x.map(landing.x2.raw + raster_one, landing.y2.raw + raster_one, &corners[2], &corners[3]);
            srect16 bounds;
            rotation rot;
            bool exact;
            // Unless a fraction was asked for: by a location with one, or by
            // naming how to sample between pixels
            const bool smooth = interpolation == resample_mode::bilinear || interpolation == resample_mode::bicubic;
            const bool whole_at = ((at.x.raw | at.y.raw) & (raster_one - 1)) == 0;
            if (interpolation != resample_mode::bicubic && image_upright(whole, mx, corners, &bounds, &rot, &exact) && (exact || (!smooth && whole_at))) {
                const size16 size = rotate_size(size16(uint16_t(int32_t(bounds.x2) - bounds.x1 + 1), uint16_t(int32_t(bounds.y2) - bounds.y1 + 1)), rot);
                return image_put_all(destination, bounds.point1(), *source, size, rot, opacity, clip_rect(clip), interpolation);
            }
        }
        const size16 size = image_shrunk(whole, mx, interpolation);
        const matrix placement = image_placement(whole, size, at);
        // (one type of edges for both kinds below, so there's one copy of the draw)
        using edges_type = transformed_edges<rounded_rectangle_edges, xform_type>;
        auto run = [&](const edges_type& edges, const matrix& place, const auto& through) {
            if (source->format() == pixel_format::rgba8888) {
                return image_draw_strips<rgba_pixel<32, endian::big>>(destination, *source, size, edges, place, through, interpolation, opacity, wrap, cache, clip);
            }
            return image_draw_strips<rgb_pixel<24, endian::big>>(destination, *source, size, edges, place, through, interpolation, opacity, wrap, cache, clip);
        };
        srect16 snapped;
        if (copy_snap_bounds(x, landing, &snapped)) {
            // it lands on whole pixels: exact edges, and exact pixels when it's already the right size
            const edges_type edges(rounded_rectangle_edges(snapped, corner_radii()), image_still(x));
            const int32_t w = int32_t(snapped.x2) - snapped.x1 + 1, h = int32_t(snapped.y2) - snapped.y1 + 1;
            if (mx.a.raw > 0 && mx.d.raw > 0 && w == size.width && h == size.height) return run(edges, matrix::create_translate(snapped.x1, snapped.y1), identity_matrix());
            return run(edges, placement * mx, identity_matrix());
        }
        return run(edges_type(rounded_rectangle_edges(landing, corner_radii()), x), placement, xform);
    }
}
}  // namespace helpers

namespace draw {
// (gfx::image, never image: MSVC looks a template's names up again when it's used,
// and finds draw::image() instead of the class)

/// @brief Draws an image at whole pixels, at a size of its own or scaled, and turned
/// by quarter turns: the fast way for user interfaces. Its alpha blends.
///
/// Shrinking averages the pixels each new one covers (a JPEG is halved as it's
/// decoded first, which is faster than drawing it whole), and enlarging is
/// bilinear: raster_image::interpolation() can make it hard-edged instead.
/// @param destination the draw destination
/// @param at where the top left of the picture lands, once it's scaled and turned, in any coordinate type
///   (a fraction goes to the nearest pixel)
///   (or, for a scale of 0, the top left of the box it's fitted to)
/// @param img the image
/// @param scale how much to scale it by: any number type, held as 16.16. 0 fits it to
///   the destination: as large as it can be in its own proportions, and centered, in the
///   box from there to the destination's right and bottom edges (the clip makes no
///   difference). That's what matrix::create_fit_preserve() does. Mind an animation that shrinks to 0: skip that frame. A negative scale
///   draws nothing. image_size() gives the size it comes out
/// @param rot which way to turn it (TFT_eSPI's 0 to 7)
/// @param clip an optional clipping rectangle
/// @return the result of the draw
template <typename Destination, typename Clip = no_clip>
helpers::enable_if_t<helpers::fast_clip_check_v<Clip, helpers::is_draw_clip_v<Clip>>, gfx_result> fast_image(Destination& destination, const pixel_point& at, const gfx::image& img,
                                                                                                              scalar scale = 1, rotation rot = rotation::none,
                                                                                                              const Clip& clip = Clip()) {
    static_assert(is_draw_destination_v<Destination>, "destination must be a draw destination (see gfx_target.hpp)");
    spoint16 location = at;
    const raster_image* const source = img.raster();
    const size16 d = img.dimensions();
    if (d.width == 0) return gfx_result::invalid_state;
    uint32_t w = d.width, h = d.height;
    if (scale.raw == 0) {
        const size16 room = destination.dimensions();
        const int32_t rw = int32_t(room.width) - location.x, rh = int32_t(room.height) - location.y;
        const bool swap = rotation_swaps_axes(rot);
        const size16 f = helpers::image_fitted(d, swap ? rh : rw, swap ? rw : rh);
        w = f.width;
        h = f.height;
        if (w != 0) {
            // centered (half a pixel goes right and down, as it does through a matrix)
            location.x = int16_t(location.x + (rw - int32_t(swap ? h : w) + 1) / 2);
            location.y = int16_t(location.y + (rh - int32_t(swap ? w : h) + 1) / 2);
        }
    } else if (scale.raw != 65536) {
        w = helpers::image_scaled(d.width, scale.raw);
        h = helpers::image_scaled(d.height, scale.raw);
    }
    if (w == 0 || h == 0) return gfx_result::success;
    if (scale.raw != 65536 && (w > 32767 || h > 32767)) return gfx_result::not_supported;
    if (source == nullptr) {
        const matrix m = helpers::image_landing(d, size16(uint16_t(w), uint16_t(h)), rot, location);
        return helpers::image_draw_shapes(destination, img, m, uint8_t(255), helpers::image_plain(), nullptr, helpers::clip_arg(clip));
    }
    return helpers::image_put_all(destination, location, *source, size16(uint16_t(w), uint16_t(h)), rot, uint8_t(255), helpers::clip_rect(helpers::clip_arg(clip)), source->interpolation());
}
}  // namespace draw
/// @brief The size fast_image() draws an image at, for placing it.
/// @param img the image
/// @param scale the scale (for 0, see the overload that takes a size)
/// @param rot which way it's turned
/// @return the size in pixels
inline size16 image_size(const gfx::image& img, scalar scale = 1, rotation rot = rotation::none) {
    const size16 d = img.dimensions();
    if (scale.raw == 65536) return rotate_size(d, rot);
    return rotate_size(size16(uint16_t(helpers::image_scaled(d.width, scale.raw)), uint16_t(helpers::image_scaled(d.height, scale.raw))), rot);
}
/// @brief The size fast_image() fits an image to when its scale is 0.
/// @param img the image
/// @param room the destination's size, less the location
/// @param rot which way it's turned
/// @return the size in pixels
inline size16 image_size(const gfx::image& img, size16 room, rotation rot = rotation::none) {
    const size16 r = rotate_size(room, rot);
    return rotate_size(helpers::image_fitted(img.dimensions(), r.width, r.height), rot);
}
namespace helpers {
// draw::image() of an image, or of dither(image)
template <typename Destination, typename Location, typename Transform, typename Clip>
gfx_result image_any(Destination& destination, const Location& location, const gfx::image& img, uint8_t opacity, const Transform& xform, resample_mode interpolation, draw_cache* cache, const Clip& clip) {
    return image_draw(destination, location, img, opacity, xform, interpolation, image_plain(), cache, clip);
}
template <typename Destination, typename Location, dither_mode Mode, typename Transform, typename Clip>
gfx_result image_any(Destination& destination, const Location& location, const dithered_image<Mode>& img, uint8_t opacity, const Transform& xform, resample_mode interpolation, draw_cache* cache, const Clip& clip) {
    return image_draw(destination, location, img.source, opacity, xform, interpolation, image_dither<Mode>{img.edges}, cache, clip);
}
}  // namespace helpers
namespace draw {
// Every image() takes the same arguments in the same order:
//
//   image(destination, location, img [, opacity] [, xform [, interpolation]],
//         then clip and an allocator, or a cache and clip)

/// @brief Draws an image at its own size. Its alpha blends.
///
/// dither(img) draws it dithered. Bayer's pattern takes any transform. Floyd-Steinberg takes one that
/// moves and scales.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param img the image, or dither() of one
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw: for a floyd_steinberg image, not_supported through a turn or a
///   flip upside down, and out_of_memory without enough scratch memory
template <typename Location = spoint16, typename Destination, typename Image, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> image(Destination& destination, const Location& location, const Image& img, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::image_any(destination, location, img, uint8_t(255), identity_matrix(), resample_mode::automatic, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Draws an image at its own size, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param img the image, or dither() of one
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw: for a floyd_steinberg image, not_supported through a turn or a
///   flip upside down, and out_of_memory without enough scratch memory
template <typename Location = spoint16, typename Destination, typename Image, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> image(Destination& destination, const Location& location, const Image& img, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::image_any(destination, location, img, uint8_t(255), identity_matrix(), resample_mode::automatic, &cache, helpers::clip_arg(clip));
}
/// @brief Draws an image at an opacity.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param img the image, or dither() of one
/// @param opacity 0 (invisible) to 255
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw: for a floyd_steinberg image, not_supported through a turn or a
///   flip upside down, and out_of_memory without enough scratch memory
template <typename Location = spoint16, typename Destination, typename Image, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> image(Destination& destination, const Location& location, const Image& img, uint8_t opacity, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::image_any(destination, location, img, opacity, identity_matrix(), resample_mode::automatic, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Draws an image at an opacity, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples)
/// @param img the image, or dither() of one
/// @param opacity 0 (invisible) to 255
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw: for a floyd_steinberg image, not_supported through a turn or a
///   flip upside down, and out_of_memory without enough scratch memory
template <typename Location = spoint16, typename Destination, typename Image, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && helpers::is_draw_clip_v<Clip>, gfx_result> image(Destination& destination, const Location& location, const Image& img, uint8_t opacity, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::image_any(destination, location, img, opacity, identity_matrix(), resample_mode::automatic, &cache, helpers::clip_arg(clip));
}
/// @brief Draws an image through a transform, which moves, scales and turns it (not the
/// clip). Where the transform shrinks it, its pixels are averaged first.
///
/// A matrix that only scales, flips and turns by quarter turns takes a fast way,
/// as fast_image() does, unless there's a clip shape. Its edges are rounded to
/// whole pixels: matrix::create_fit_preserve() often centers a picture on half
/// of one. To keep the fraction (a slow pan, say), pass bilinear or bicubic, or
/// a location with a fraction.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param img the image, or dither() of one
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the image, and not the clip
/// @param interpolation how to resample (automatic: averaged shrinking and bilinear
///   enlarging on the fast way; else bilinear, bicubic enlarging)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw: for a floyd_steinberg image, not_supported through a turn or a
///   flip upside down, and out_of_memory without enough scratch memory
template <typename Location = spoint16, typename Destination, typename Image, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> image(Destination& destination, const Location& location, const Image& img, const Transform& xform, resample_mode interpolation = resample_mode::automatic, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::image_any(destination, location, img, uint8_t(255), xform, interpolation, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Draws an image through a transform, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param img the image, or dither() of one
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the image, and not the clip
/// @param interpolation how to resample (automatic: averaged shrinking and bilinear
///   enlarging on the fast way; else bilinear, bicubic enlarging)
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw: for a floyd_steinberg image, not_supported through a turn or a
///   flip upside down, and out_of_memory without enough scratch memory
template <typename Location = spoint16, typename Destination, typename Image, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> image(Destination& destination, const Location& location, const Image& img, const Transform& xform, resample_mode interpolation, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::image_any(destination, location, img, uint8_t(255), xform, interpolation, &cache, helpers::clip_arg(clip));
}
/// @brief Draws an image at an opacity, through a transform.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param img the image, or dither() of one
/// @param opacity 0 (invisible) to 255
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the image, and not the clip
/// @param interpolation how to resample (automatic: averaged shrinking and bilinear
///   enlarging on the fast way; else bilinear, bicubic enlarging)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @param scratch where the draw's scratch memory comes from (no_allocator(): the stack)
/// @return the result of the draw: for a floyd_steinberg image, not_supported through a turn or a
///   flip upside down, and out_of_memory without enough scratch memory
template <typename Location = spoint16, typename Destination, typename Image, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> image(Destination& destination, const Location& location, const Image& img, uint8_t opacity, const Transform& xform, resample_mode interpolation = resample_mode::automatic, const Clip& clip = Clip(), allocator& scratch = GFX_DRAW_ALLOCATOR) {
    return helpers::image_any(destination, location, img, opacity, xform, interpolation, helpers::draw_scratch(scratch), helpers::clip_arg(clip));
}
/// @brief Draws an image at an opacity, through a transform, with a draw cache.
/// @param destination the draw destination
/// @param location where its top left lands, in any coordinate type (a fraction resamples), before the transform
/// @param img the image, or dither() of one
/// @param opacity 0 (invisible) to 255
/// @param xform matrix::identity (no cost), a matrix or a matrixr. It moves the image, and not the clip
/// @param interpolation how to resample (automatic: averaged shrinking and bilinear
///   enlarging on the fast way; else bilinear, bicubic enlarging)
/// @param cache scratch memory for the draw (draw_cache_none: the same as leaving it out)
/// @param clip an optional clipping rectangle or clip shape (see clip_to())
/// @return the result of the draw: for a floyd_steinberg image, not_supported through a turn or a
///   flip upside down, and out_of_memory without enough scratch memory
template <typename Location = spoint16, typename Destination, typename Image, typename Transform, typename Clip = no_clip>
helpers::enable_if_t<helpers::is_point_v<Location> && is_transform_v<Transform> && helpers::is_draw_clip_v<Clip>, gfx_result> image(Destination& destination, const Location& location, const Image& img, uint8_t opacity, const Transform& xform, resample_mode interpolation, draw_cache& cache, const Clip& clip = Clip()) {
    return helpers::image_any(destination, location, img, opacity, xform, interpolation, &cache, helpers::clip_arg(clip));
}
}  // namespace draw
}  // namespace gfx
#endif  // GFX_DRAW_IMAGE_HPP
