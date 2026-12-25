#include <gfx_auto_image.hpp>
namespace gfx {
auto_image_decoder::auto_image_decoder(stream& source, allocator& alloc)
    : m_stream(&source), m_alloc(&alloc), m_decoder(nullptr), m_svg(nullptr), m_format(image_format::unknown), m_lenient(false), m_either() {}
gfx_result auto_image_decoder::initialize() {
    if (initialized()) return gfx_result::success;
    deinitialize();  // (one that failed)
    m_format = detect_image(*m_stream);
    switch (m_format) {
        case image_format::png: m_decoder = new (helpers::place{&m_either.png}) png_image_decoder(*m_stream, *m_alloc); break;
        case image_format::jpg: m_decoder = new (helpers::place{&m_either.jpg}) jpg_image_decoder(*m_stream, *m_alloc); break;
        case image_format::svg:
            m_svg = new (helpers::place{&m_either.svg}) svg_image_decoder(*m_stream, *m_alloc);
            m_svg->skip_unreadable(m_lenient);
            m_decoder = m_svg;
            break;
        case image_format::tvg: m_decoder = new (helpers::place{&m_either.tvg}) tvg_image_decoder(*m_stream, *m_alloc); break;
        default: return gfx_result::not_supported;
    }
    return m_decoder->initialize();
}
void auto_image_decoder::deinitialize() {
    // (the others have nothing to destroy)
    if (m_svg != nullptr) m_svg->~svg_image_decoder();
    m_svg = nullptr;
    m_decoder = nullptr;
}

any_image::any_image() : m_image(nullptr), m_owned(nullptr), m_alloc(nullptr), m_either() {}
void any_image::close() {
    m_image = nullptr;
    if (m_owned == nullptr) return;
    m_owned->~auto_image_decoder();
    m_alloc->deallocate(m_alloc->state, m_owned, sizeof(auto_image_decoder));
    m_owned = nullptr;
}
gfx_result any_image::set(image_decoder& decoder, allocator& alloc) {
    const gfx_result r = decoder.initialize();
    if (r != gfx_result::success) return r;
    if (const raster_image_decoder* const pixels = decoder.raster()) {
        m_image = new (helpers::place{&m_either.pixels}) raster_image(*pixels, alloc);
    } else if (const vector_image_decoder* const shapes = decoder.vector()) {
        m_image = new (helpers::place{&m_either.shapes}) vector_image(*shapes, alloc);
    } else {
        return gfx_result::not_supported;
    }
    return gfx_result::success;
}

gfx_result image::open(image_decoder& decoder, any_image* out_image, allocator& alloc) {
    if (out_image == nullptr) return gfx_result::invalid_argument;
    out_image->close();
    return out_image->set(decoder, alloc);
}
gfx_result image::open(stream& source, any_image* out_image, allocator& alloc) {
    if (out_image == nullptr) return gfx_result::invalid_argument;
    out_image->close();
    void* const memory = alloc.allocate(alloc.state, sizeof(auto_image_decoder), alignof(auto_image_decoder));
    if (memory == nullptr) return gfx_result::out_of_memory;
    out_image->m_owned = new (helpers::place{memory}) auto_image_decoder(source, alloc);
    out_image->m_alloc = &alloc;
    const gfx_result r = out_image->set(*out_image->m_owned, alloc);
    if (r != gfx_result::success) out_image->close();
    return r;
}
}  // namespace gfx
