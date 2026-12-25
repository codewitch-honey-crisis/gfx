#include <gfx_svg_image.hpp>
#include <gfx_ttf_font.hpp>
// (a file of its own: naming enable_embedded_fonts() is what links it)
namespace gfx {
namespace {
bool open_font(stream& in, allocator& alloc, helpers::svg_font* out_font, gfx_result* out_result) {
    // whatever the file calls it, its first bytes say what it is
    if (detect_font(in) != font_format::ttf) return false;
    void* const m = alloc.allocate(alloc.state, sizeof(ttf_font_decoder), alignof(ttf_font_decoder));
    if (m == nullptr) {
        *out_result = gfx_result::out_of_memory;
        return false;
    }
    ttf_font_decoder* const d = new (helpers::place{m}) ttf_font_decoder(in, 0, alloc);
    *out_result = d->initialize();
    if (*out_result == gfx_result::success) {
        *out_font = helpers::svg_font{d, nullptr, nullptr, d};
        return true;
    }
    d->~ttf_font_decoder();
    alloc.deallocate(alloc.state, d, sizeof(ttf_font_decoder));
    return false;
}
void close_font(const helpers::svg_font& font, allocator& alloc) {
    ttf_font_decoder* const d = static_cast<ttf_font_decoder*>(font.held);
    d->~ttf_font_decoder();
    alloc.deallocate(alloc.state, d, sizeof(ttf_font_decoder));
}
const helpers::svg_fonts k_fonts = {open_font, close_font};
}  // namespace
void svg_image_decoder::enable_embedded_fonts() {
    if (m_fonts == nullptr) free_embedded();
    m_fonts = &k_fonts;
}
}  // namespace gfx
