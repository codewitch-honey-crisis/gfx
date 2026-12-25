// The settings for -DGFX3_TEST_STATIC_HEAP=<bytes>: a lock around the static heap, as font_ids_across_threads
// allocates from it on several threads at once
#ifndef GFX_CONF_H
#define GFX_CONF_H
#include <mutex>
inline std::mutex gfx3_test_heap_mutex;
#define GFX_STATIC_HEAP_LOCK() gfx3_test_heap_mutex.lock()
#define GFX_STATIC_HEAP_UNLOCK() gfx3_test_heap_mutex.unlock()
#endif
