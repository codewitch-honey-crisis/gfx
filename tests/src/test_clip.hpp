// Draws take an optional clip by reference. with_clip(clip, f) adapts a
// clip that may be null: it calls f(*clip), or f(gfx::no_clip()) when there
// is none, and f passes its argument straight on as the draw's clip.
#ifndef TEST_CLIP_HPP
#define TEST_CLIP_HPP
#include <gfx.hpp>
namespace test {
template <typename F>
auto with_clip(const gfx::srect16* clip, F f) -> decltype(f(gfx::no_clip())) {
    return clip != nullptr ? f(*clip) : f(gfx::no_clip());
}
}  // namespace test
#endif
