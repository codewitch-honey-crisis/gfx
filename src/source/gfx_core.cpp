#include <gfx_core.hpp>
#include <gfx_math.hpp>
#include <gfx_memory.hpp>
#include <gfx_palette.hpp>
#include <stdlib.h>
namespace gfx {
gfx_version version() {
    return gfx_version{GFX_VERSION_MAJOR, GFX_VERSION_MINOR, GFX_VERSION_PATCH};
}
#if !defined(GFX_DEFAULT_ALLOCATOR) && defined(GFX_STATIC_HEAP)
#define GFX_DEFAULT_ALLOCATOR ::gfx::static_allocator()
#endif
#ifdef GFX_DEFAULT_ALLOCATOR
// (nothing here refers to malloc then, so it needn't be linked)
allocator& default_allocator() { return GFX_DEFAULT_ALLOCATOR; }
#else
// malloc only guarantees max_align: larger alignments fail rather than hand
// back misaligned memory
static void* default_allocate(void*, size_t size, size_t align) {
    return align > max_align ? nullptr : ::malloc(size);
}
static void* default_reallocate(void*, void* ptr, size_t, size_t new_size, size_t align) {
    return align > max_align ? nullptr : ::realloc(ptr, new_size);
}
static void default_deallocate(void*, void* ptr, size_t) {
    ::free(ptr);
}
allocator& default_allocator() {
    static allocator result{default_allocate, default_reallocate, default_deallocate, nullptr, allocator_caps::heap()};
    return result;
}
#endif
allocator& no_allocator() {
    static allocator result{[](void*, size_t, size_t) -> void* { return nullptr; }, nullptr, [](void*, void*, size_t) {}, nullptr, allocator_caps{}};
    return result;
}
#ifdef GFX_HAS_PROGMEM
// gfx's tables in flash, one copy each (declared in gfx_math.hpp and
// gfx_palette.hpp; where there's no PROGMEM they're inline constexpr there)
namespace math {
namespace helpers {
const int16_t sin_table[91] GFX_PROGMEM = {GFX_SIN_TABLE_VALUES};
}  // namespace helpers
}  // namespace math
namespace helpers {
const rgb_pixel<24> cga_color_table[16] GFX_PROGMEM = {GFX_CGA_COLOR_TABLE_VALUES};
const uint8_t ega_color_table[16] GFX_PROGMEM = {GFX_EGA_COLOR_TABLE_VALUES};
}  // namespace helpers
#endif
}  // namespace gfx
