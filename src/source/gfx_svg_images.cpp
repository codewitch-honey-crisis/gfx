#include <gfx_auto_image.hpp>
#include <gfx_draw_image.hpp>
#include <gfx_svg_image.hpp>
// (a file of its own: naming enable_embedded_images() is what links it)
namespace gfx {
namespace {
using helpers::paint_rgba;
// A picture's strips, sampled as draw::image() does, into a vector image's draw
template <typename PixelType>
class picture_strips final : public helpers::image_strips {
    const helpers::picture_draw& m_draw;
    matrix m_forward;
    transformed_edges<rounded_rectangle_edges, helpers::raster_xform> m_edges;
    helpers::image_strip_source<PixelType> m_source;
    helpers::image_strip_context<paint_rgba, PixelType> m_context;
    paint_rgba m_px[GFX_PAINT_CHUNK];
    uint8_t m_al[GFX_PAINT_CHUNK];

    gfx_result draw_strip() override {
        const srect16 area = helpers::image_strip_reach(m_strip, m_forward, m_draw.clip);
        const helpers::raster_source_ref edges = helpers::make_raster_source(m_edges);
        const helpers::raster_renderer_ref to = helpers::make_raster_renderer(*this);
        if (m_draw.clip_shape == nullptr) return helpers::raster_rasterize_core(edges, area, fill_rule::non_zero, m_draw.cache, to);
        return helpers::raster_rasterize_clipped_core(edges, fill_rule::non_zero, *m_draw.clip_shape, m_draw.clip_rule, area, m_draw.cache, to, helpers::raster_clip_side::inside);
    }
    gfx_result run(int x, int y, int len, const uint8_t* cov, uint32_t uniform) {
        for (int n; len > 0; x += n, len -= n) {
            n = len < GFX_PAINT_CHUNK ? len : GFX_PAINT_CHUNK;
            m_context.fill(x, y, n, m_px, m_al);
            for (int j = 0; j < n; ++j) m_al[j] = uint8_t(helpers::div255(uint32_t(m_al[j]) * (cov != nullptr ? cov[j] : uniform)));
            const gfx_result r = m_draw.target.pixels(x, y, n, m_px, m_al);
            if (r != gfx_result::success) return r;
            if (cov != nullptr) cov += n;
        }
        return gfx_result::success;
    }

   public:
    picture_strips(const helpers::picture_draw& draw, size16 size, const matrix& placement, allocator& alloc)
        : image_strips(alloc, size), m_draw(draw), m_forward(placement * draw.transform),
          m_edges(rounded_rectangle_edges(coord_rect(draw.from.x, draw.from.y, fixed24_8::from_raw(draw.to.x.raw - 256), fixed24_8::from_raw(draw.to.y.raw - 256)), corner_radii()), helpers::raster_xform(draw.transform)),
          m_source(m_strip), m_context(helpers::image_strip_paint<PixelType>{m_source, m_strip, placement, resample_mode::automatic, draw.opacity}, draw.transform), m_px(), m_al() {}
    // (the rasterizer's)
    gfx_result cover(int x, int y, int len, const uint8_t* cov) { return run(x, y, len, cov, 255); }
    gfx_result solid(int x, int y, int len, uint8_t a) { return run(x, y, len, nullptr, a); }
    bool visible(srect16* out_bounds) const {
        if (m_draw.to.x.raw <= m_draw.from.x.raw || m_draw.to.y.raw <= m_draw.from.y.raw || !m_context.valid() || !m_edges.bounds(out_bounds)) return false;
        *out_bounds = out_bounds->normalize();
        if (!out_bounds->intersects(m_draw.clip)) return false;
        *out_bounds = out_bounds->crop(m_draw.clip);
        return true;
    }
};
template <typename PixelType>
gfx_result draw_strips(const helpers::picture_draw& draw, const raster_image& image, allocator& alloc) {
    const size16 whole = image.dimensions(), size = helpers::image_shrunk(whole, draw.transform, resample_mode::automatic);
    const matrix placement = helpers::image_placement(whole, size, coord_point(0, 0));
    using strips = picture_strips<PixelType>;
    const helpers::image_memory memory(alloc, sizeof(strips), alignof(strips));
    if (memory.data == nullptr) return gfx_result::out_of_memory;
    strips& s = *new (helpers::place{memory.data}) strips(draw, size, placement, alloc);
    const gfx_result r = helpers::image_run_strips(s, image, size, placement, draw.transform, resample_mode::automatic, draw.cache, draw.clip_shape != nullptr, uint8_t(PixelType::packed_size));
    s.~strips();
    return r;
}
class embedded_picture final : public vector_picture {
   public:
    auto_raster_image_decoder decoder;
    raster_image image;
    embedded_picture(stream& in, allocator& alloc) : decoder(in, alloc), image(decoder, alloc) {}
    gfx_result draw_through(const helpers::picture_draw& draw) const override {
        if (image.format() == pixel_format::rgba8888) return draw_strips<rgba_pixel<32, endian::big>>(draw, image, image.memory());
        return draw_strips<rgb_pixel<24, endian::big>>(draw, image, image.memory());
    }
    size16 dimensions() const override { return image.dimensions(); }
    gfx_result render(size16 size, const rect16& window, raster_image_sink& sink) const override { return image.render(size, window, sink); }
};
void close_image(vector_picture* picture, allocator& alloc) {
    embedded_picture* const p = static_cast<embedded_picture*>(picture);
    p->~embedded_picture();
    alloc.deallocate(alloc.state, p, sizeof(embedded_picture));
}
vector_picture* open_image(stream& in, allocator& alloc, allocator& scratch, gfx_result* out_result) {
    void* const m = alloc.allocate(alloc.state, sizeof(embedded_picture), alignof(embedded_picture));
    if (m == nullptr) {
        *out_result = gfx_result::out_of_memory;
        return nullptr;
    }
    embedded_picture* const p = new (helpers::place{m}) embedded_picture(in, scratch);
    *out_result = p->decoder.initialize();
    if (*out_result == gfx_result::success) return p;
    close_image(p, alloc);
    return nullptr;
}
const helpers::svg_images k_images = {open_image, close_image};
}  // namespace
void svg_image_decoder::enable_embedded_images() {
    if (m_images == nullptr) free_embedded();
    m_images = &k_images;
}
}  // namespace gfx
