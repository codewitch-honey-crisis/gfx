#ifndef GFX_DRAW_CACHE_HPP
#define GFX_DRAW_CACHE_HPP
/// @file gfx_draw_cache.hpp
/// draw_cache: scratch memory for the anti-aliased draws (rasterizer cells,
/// and a gradient's color table held at its front for the draw). A draw works in the
/// cache it is given, or in scratch memory it gives back when it is given none. A cache only buys speed: when a shape doesn't fit, the rasterizer
/// splits it into bands, so every draw succeeds with any cache.
///
/// Ways to build one:
/// - Over a fixed buffer: never grows. `draw_cache c(buf, sizeof(buf));`
/// - With its own storage: `static static_draw_cache<4096> c;` (a global, a
///   class member, or on a stack that can afford it).
/// - Over an allocator: grows when a shape needs more, up to an optional limit,
///   and keeps its memory between draws. `draw_cache c(default_allocator());`
///   Any gfx_memory allocator works, such as an arena over a static buffer.
/// - A buffer first, then an allocator: small shapes never touch the allocator.
///
/// A draw that's given no cache takes scratch memory from an allocator while it draws:
/// GFX_DRAW_SCRATCH_SIZE at most, from its last argument, which is the heap unless you
/// say otherwise. To keep draws off the heap, pass draw_cache_none or no_allocator(), or
/// define GFX_NO_DRAW_HEAP before including gfx for all of them (see
/// GFX_DRAW_ALLOCATOR). They then work in GFX_DRAW_CACHE_STACK_SIZE bytes of stack, as
/// they do when the allocator has nothing left. The pixels are the same either way.
///
/// Every anti-aliased draw comes with and without a cache, taken by reference:
/// `draw::line(dst, r, ink, 3, line_cap::round, cache)`. Code that must pass one
/// but has none passes draw_cache_none.
///
/// One cache does for a whole application, whatever it draws: 64 KB or 128 KB, or a
/// growable one with that for its limit. A draw keeps nothing in it for the next, so sharing
/// it costs nothing. What can't share it is another thread, and vector_font::scratch(),
/// which works while a draw does. (font_glyph_cache and text_layout_cache aren't
/// this: what they hold is kept between draws, and they have memory of their own.)
///
/// high_water() is the most memory any one draw wanted. A cache at least that
/// big draws those shapes without banding.
///
/// A cache serves one draw at a time; it is not thread safe.
#include <string.h>

#include "gfx_memory.hpp"

namespace gfx {
namespace helpers {
struct stroke_thin;
}
/// @brief The stack buffer the anti-aliased draws use when they are given no cache,
/// in bytes. Every draw works with it; larger shapes are drawn in more bands.
#ifndef GFX_DRAW_CACHE_STACK_SIZE
#define GFX_DRAW_CACHE_STACK_SIZE 512
#endif

/// @brief Scratch memory for the anti-aliased draws. See gfx_draw_cache.hpp.
class draw_cache {
    friend struct helpers::stroke_thin;  // (reads the limit)
    allocator* m_alloc;  // grows through this; null when fixed
    uint8_t* m_first;    // the caller's buffer, if any (never freed)
    size_t m_first_size;
    uint8_t* m_data;  // the current block: m_first, or one from m_alloc
    size_t m_size;
    size_t m_max;  // growth limit in bytes (0: none)
    size_t m_high_water;
    size_t m_front;  // bytes held at the front for this draw (a paint's table)

    // draw_cache_none: a cache no draw writes to, so everything can share it
    static constexpr size_t none_max = size_t(-1);
    bool is_none() const { return m_max == none_max && m_alloc == nullptr; }

    bool owns_block() const { return m_data != nullptr && m_data != m_first; }
    void free_block() {
        if (owns_block()) m_alloc->deallocate(m_alloc->state, m_data, m_size);
        m_data = m_first;
        m_size = m_first ? m_first_size : 0;
    }
    static uint8_t* aligned(void* p, size_t* size) {
        if (p == nullptr) {
            *size = 0;
            return nullptr;
        }
        const uintptr_t a = math::align_up(uintptr_t(p), max_align);
        const size_t pad = size_t(a - uintptr_t(p));
        *size = (a == 0 || pad > *size) ? 0 : *size - pad;
        return *size ? (uint8_t*)a : nullptr;
    }

   public:
    /// @cond
    // draw_cache_none's constructor: constexpr, so it's ready before any other
    // static object draws
    struct none_tag final {};
    constexpr explicit draw_cache(none_tag)
        : m_alloc(nullptr), m_first(nullptr), m_first_size(0), m_data(nullptr), m_size(0), m_max(none_max), m_high_water(0), m_front(0) {}
    /// @endcond
    /// @brief Constructs a cache over a fixed buffer. It never grows; shapes that
    /// don't fit are drawn in bands.
    /// @param buffer the memory (any alignment; it is aligned to max_align inside)
    /// @param size the buffer's size in bytes
    draw_cache(void* buffer, size_t size) : m_alloc(nullptr), m_first(nullptr), m_first_size(size), m_data(nullptr), m_size(0), m_max(0), m_high_water(0), m_front(0) {
        m_first = aligned(buffer, &m_first_size);
        m_data = m_first;
        m_size = m_first_size;
    }
    /// @brief Constructs a cache that takes its memory from an allocator, which must
    /// outlive it. It grows when a shape needs more, up to max_size, and keeps
    /// its memory between draws (release() returns it). If the allocator
    /// fails, the shape is drawn in bands in whatever the cache already has.
    /// @param alloc the allocator
    /// @param initial_size bytes to allocate now (0: on first use)
    /// @param max_size the most it may grow to (0: no limit). Big shapes with many
    ///   edges, a paragraph as one shape say, can ask for hundreds of kilobytes, so
    ///   set one on a small heap: they're drawn in bands within it.
    explicit draw_cache(allocator& alloc, size_t initial_size = 0, size_t max_size = 0)
        : m_alloc(&alloc), m_first(nullptr), m_first_size(0), m_data(nullptr), m_size(0), m_max(max_size), m_high_water(0), m_front(0) {
        if (initial_size != 0) (void)reserve(initial_size);
    }
    /// @brief Constructs a cache that uses a caller buffer first and takes memory
    /// from an allocator only when a shape doesn't fit in it.
    /// @param buffer the first memory to use (never freed by the cache)
    /// @param size the buffer's size in bytes
    /// @param alloc the allocator for anything bigger
    /// @param max_size the most it may grow to (0: no limit)
    draw_cache(void* buffer, size_t size, allocator& alloc, size_t max_size = 0)
        : m_alloc(&alloc), m_first(nullptr), m_first_size(size), m_data(nullptr), m_size(0), m_max(max_size), m_high_water(0), m_front(0) {
        m_first = aligned(buffer, &m_first_size);
        m_data = m_first;
        m_size = m_first_size;
    }
    /// @brief Not copyable.
    draw_cache(const draw_cache&) = delete;
    /// @brief Not copyable.
    /// @return *this
    draw_cache& operator=(const draw_cache&) = delete;
    /// @brief Returns any memory taken from the allocator.
    ~draw_cache() { free_block(); }

    /// @brief The cache's memory, aligned to max_align (null when it has none yet),
    /// after any part held by hold_front().
    /// @return the cache's memory, aligned to max_align (null when it has none yet), after any part held by hold_front()
    void* data() const { return m_data == nullptr || m_size <= m_front ? nullptr : m_data + m_front; }
    /// @brief The size of data() in bytes.
    /// @return the size of data() in bytes
    size_t size() const { return m_size > m_front ? m_size - m_front : 0; }
    /// @brief True if the cache can take more memory from an allocator.
    /// @return true if the cache can take more memory from an allocator
    bool can_grow() const { return m_alloc != nullptr && (m_max == 0 || m_size < m_max); }
    /// @brief The most bytes any one draw wanted (whether it got them or not).
    /// @return the most bytes any one draw wanted (whether it got them or not)
    size_t high_water() const { return m_high_water; }
    /// @brief Records that a draw wanted bytes, for high_water(). reserve() does this.
    /// @param bytes the number of bytes
    void note_wanted(size_t bytes) {
        if (bytes > m_high_water && !is_none()) m_high_water = bytes;
    }
    /// @brief Makes size() at least bytes if it can, growing through the allocator.
    /// The contents are not kept, except a part held by hold_front(), which
    /// moves with the memory. Growing is capped by the cache's limit; a fixed
    /// cache never grows. Whatever it returns, data() may have moved: get it again.
    /// @param bytes the number of bytes
    /// @return true if size() is now at least bytes
    bool reserve(size_t bytes) {
        const size_t total = bytes + m_front;
        note_wanted(total);
        if (total <= m_size) return true;
        if (m_alloc == nullptr) return false;
        size_t want = total;
        if (m_max != 0) {
            if (m_size >= m_max) return false;
            if (want > m_max) want = m_max;
        }
        // with nothing held the contents don't matter: free first, so the
        // allocator can reuse the space
        const size_t had = owns_block() && m_front == 0 ? m_size : 0;
        if (m_front == 0) free_block();
        void* p = m_alloc->allocate(m_alloc->state, want, max_align);
        if (p == nullptr && had != 0) {
            // no room to grow: take back as much as there was
            want = had;
            p = m_alloc->allocate(m_alloc->state, want, max_align);
        }
        if (p == nullptr || want <= m_size) {
            // failed, or no bigger than what's here (the caller's buffer, which
            // free_block() put back): keep what's here
            if (p != nullptr) m_alloc->deallocate(m_alloc->state, p, want);
            return total <= m_size;
        }
        // a held front part moves to the new block
        if (m_front != 0) {
            memcpy(p, m_data, m_front);
            free_block();
        }
        m_data = (uint8_t*)p;
        m_size = want;
        return total <= m_size;
    }
    /// @brief Holds the first bytes of the cache for the rest of a draw (a paint's
    /// color table), growing it if it must. data() and size() then describe
    /// what's left, which the rasterizer uses; if the cache grows during the
    /// draw, the held part moves with it. One hold at a time.
    /// @param bytes how much to hold (rounded up to max_align)
    /// @return the held memory, or null if the cache can't give it
    void* hold_front(size_t bytes) {
        if (m_front != 0 || bytes == 0) return nullptr;
        bytes = size_t(math::align_up(uintptr_t(bytes), max_align));
        if (!reserve(bytes)) return nullptr;
        m_front = bytes;
        return m_data;
    }
    /// @brief Holds bytes after whatever is held already. Release them in the
    /// opposite order, with release_to().
    /// @param bytes how much to hold (rounded up to max_align)
    /// @param out_offset receives where they start, from front()
    /// @return false if the cache can't give them
    bool hold_more(size_t bytes, size_t* out_offset) {
        if (bytes == 0) return false;
        bytes = size_t(math::align_up(uintptr_t(bytes), max_align));
        if (!reserve(bytes)) return false;
        *out_offset = m_front;
        m_front += bytes;
        return true;
    }
    /// @brief Gives back what hold_more() held at an offset, and anything after it.
    /// @param offset the offset it gave
    void release_to(size_t offset) {
        if (m_front > offset) m_front = offset;
    }
    /// @brief Where the part held by hold_front() is now (it moves when the cache
    /// grows), or null when nothing is held.
    /// @return the held part, or null when nothing is held
    void* front() const { return m_front != 0 ? m_data : nullptr; }
    /// @brief Gives back what hold_front() held.
    void release_front() {
        if (m_front != 0) m_front = 0;  // no write to draw_cache_none
    }
    /// @brief Returns memory taken from the allocator (keeping a caller buffer).
    void release() {
        if (is_none()) return;
        m_front = 0;
        free_block();
    }
};

/// @brief No cache: pass it where a draw_cache is wanted and there isn't one, and
/// the draw works in its stack buffer, as the overloads without a cache do.
/// `draw_cache& c = have_ram ? big : draw_cache_none;`. It holds no memory and
/// no draw changes it, so any number of threads can share it.
extern draw_cache draw_cache_none;

/// @brief The most scratch memory an anti-aliased draw that's given no draw_cache takes from
/// its allocator, in bytes. Shapes that want more are drawn in bands within it. (Growing
/// to it can take the old block and the new at once, for a moment.)
#ifndef GFX_DRAW_SCRATCH_SIZE
#define GFX_DRAW_SCRATCH_SIZE 4096
#endif
namespace helpers {
// a draw's own cache, for as long as the draw: nothing is allocated until it's needed, and
// without an allocator that can give some, the draw works in its stack buffer
class draw_scratch final {
    draw_cache m_cache;

   public:
    explicit draw_scratch(allocator& alloc) : m_cache(alloc, 0, GFX_DRAW_SCRATCH_SIZE) {}
    operator draw_cache*() { return &m_cache; }
};
}  // namespace helpers

/// @brief A draw_cache with its own storage of Size bytes, for a static or global
/// cache: `static static_draw_cache<4096> cache;`. Pass it anywhere a
/// draw_cache is taken. It never grows. On AVR, declare it at namespace
/// scope (or build with -fno-threadsafe-statics): a function-local static
/// with a constructor needs __cxa_guard_acquire, which avr-libc doesn't have.
/// @tparam Size the storage in bytes
template <size_t Size>
class static_draw_cache final : public draw_cache {
    static_assert(Size >= 64, "a draw cache needs at least 64 bytes to be useful");
    // over-allocated rather than alignas: draw_cache aligns its buffer itself,
    // and an alignas member padded the class (MSVC C4324). Same footprint.
    uint8_t m_storage[Size + max_align - 1];

   public:
    /// @brief Constructs the cache over its own storage: Size bytes, aligned to max_align.
    static_draw_cache() : draw_cache((void*)math::align_up(uintptr_t(m_storage), max_align), Size) {}
};
}  // namespace gfx
#endif
