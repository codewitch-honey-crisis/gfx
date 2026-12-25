#include <stdlib.h>

#include <gfx.hpp>

gfx::allocator& gfx3_test_allocator() {
    static gfx::allocator result{[](void*, size_t size, size_t align) -> void* { return align > gfx::max_align ? nullptr : malloc(size); },
                                 [](void*, void* p, size_t, size_t size, size_t align) -> void* { return align > gfx::max_align ? nullptr : realloc(p, size); },
                                 [](void*, void* p, size_t) { free(p); }, nullptr, gfx::allocator_caps::heap()};
    return result;
}
