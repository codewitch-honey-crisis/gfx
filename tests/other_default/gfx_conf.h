// The settings for -DGFX3_TEST_OTHER_DEFAULT=ON: a default allocator that isn't gfx's
#ifndef GFX_CONF_H
#define GFX_CONF_H
#define GFX3_TEST_OTHER_DEFAULT
namespace gfx {
struct allocator;
}
gfx::allocator& gfx3_test_allocator();
#define GFX_DEFAULT_ALLOCATOR gfx3_test_allocator()
#endif
