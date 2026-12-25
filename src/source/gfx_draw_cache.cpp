#include "gfx_draw_cache.hpp"
namespace gfx {
// in a source file of its own, so a program that never names it doesn't link it
draw_cache draw_cache_none{draw_cache::none_tag{}};
}  // namespace gfx
