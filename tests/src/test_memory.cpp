// gfx_memory: arena, chunked arena, fixed pool, buffer allocator, helpers
#include <gfx.hpp>
#include <stdlib.h>

#include "test_harness.hpp"

using namespace gfx;

namespace {
// a malloc-backed allocator that counts calls and outstanding bytes, and can
// be told to fail, or to have no reallocate
struct tracking_heap {
    size_t allocs = 0, reallocs = 0, frees = 0;
    long outstanding = 0;
    bool fail = false;
    static void* alloc(void* s, size_t size, size_t) {
        auto& h = *(tracking_heap*)s;
        if (h.fail) return nullptr;
        ++h.allocs;
        h.outstanding += long(size);
        return malloc(size);
    }
    static void* realloc_fn(void* s, void* p, size_t old_size, size_t new_size, size_t) {
        auto& h = *(tracking_heap*)s;
        if (h.fail) return nullptr;
        ++h.reallocs;
        void* const r = realloc(p, new_size);
        if (r) h.outstanding += long(new_size) - long(old_size);
        return r;
    }
    static void dealloc(void* s, void* p, size_t size) {
        auto& h = *(tracking_heap*)s;
        ++h.frees;
        h.outstanding -= long(size);
        free(p);
    }
    allocator with_realloc() { return allocator{alloc, realloc_fn, dealloc, this}; }
    allocator without_realloc() { return allocator{alloc, nullptr, dealloc, this}; }
};
bool aligned(const void* p, size_t a) { return (uintptr_t(p) & (a - 1)) == 0; }
}  // namespace

TEST(memory_arena) {
    alignas(16) uint8_t buf[256];
    arena_allocator a(buf, sizeof(buf));
    CHECK_EQ(a.capacity(), 256u);
    uint8_t* p1 = (uint8_t*)a.allocate(3, 1);
    void* p2 = a.allocate(8, 8);
    CHECK(p1 == buf);
    CHECK(aligned(p2, 8) && (uint8_t*)p2 == buf + 8);  // padded up from 3
    CHECK(a.allocate(0, 1) == nullptr);
    CHECK(a.allocate(4, 3) == nullptr);  // not a power of two
    // the top block grows and shrinks in place
    CHECK(a.reallocate(p2, 8, 64, 8) == p2);
    CHECK_EQ(a.used(), 72u);
    CHECK(a.reallocate(p2, 64, 16, 8) == p2);
    CHECK_EQ(a.used(), 24u);
    // an older block moves to the top, keeping its bytes
    memcpy(p1, "abc", 3);
    uint8_t* p3 = (uint8_t*)a.reallocate(p1, 3, 10, 1);
    CHECK(p3 != p1 && memcmp(p3, "abc", 3) == 0);
    // freeing the top gives its space back; freeing others doesn't
    const size_t before = a.used();
    a.deallocate(p3, 10);
    CHECK_EQ(a.used(), before - 10);
    a.deallocate(p1, 3);
    CHECK_EQ(a.used(), before - 10);
    // save / rewind
    const auto m = a.save();
    CHECK(a.allocate(100, 4) != nullptr);
    a.rewind(m);
    CHECK_EQ(a.used(), before - 10);
    // exhaustion: null, and the arena still works
    CHECK(a.allocate(1000, 1) == nullptr);
    void* last = a.allocate(16, 16);
    CHECK(last != nullptr && aligned(last, 16));
    CHECK(a.reallocate(last, 16, 1000, 16) == nullptr);  // the top can't grow past the buffer
    CHECK(a.high_water() >= 72u);
    a.reset();
    CHECK_EQ(a.used(), 0u);
    CHECK(a.allocate(256, 1) == buf);  // the whole buffer
    CHECK(a.allocate(1, 1) == nullptr);
    a.reset();

    // a bitmap from the arena, through allocator&
    auto bmp = create_bitmap<rgb_pixel<16>>(size16(8, 4), a);
    CHECK(bmp.buffer().data == buf);
    CHECK_EQ(a.used(), 64u);
}

TEST(memory_chunked_arena) {
    tracking_heap heap;
    allocator backing = heap.with_realloc();
    {
        alignas(16) uint8_t first[128];
        chunked_arena_allocator a(backing, 256, first, sizeof(first));
        // small work stays in the caller's buffer
        void* s1 = a.allocate(16, 4);
        CHECK(s1 != nullptr && (uint8_t*)s1 >= first && (uint8_t*)s1 < first + sizeof(first));
        CHECK_EQ(heap.allocs, 0u);
        // spill to the backing allocator; earlier pointers stay put and intact
        memset(s1, 0x5A, 16);
        uint8_t* blocks[20];
        for (int i = 0; i < 20; ++i) {
            blocks[i] = (uint8_t*)a.allocate(40, 8);
            CHECK(blocks[i] != nullptr && aligned(blocks[i], 8));
            memset(blocks[i], i, 40);
        }
        CHECK(heap.allocs >= 3u);
        bool intact = ((uint8_t*)s1)[15] == 0x5A;
        for (int i = 0; i < 20; ++i) intact = intact && blocks[i][0] == i && blocks[i][39] == i;
        CHECK(intact);
        // a block bigger than a chunk gets a chunk of its own
        const size_t chunks = a.chunk_count();
        uint8_t* big = (uint8_t*)a.allocate(1000, 8);
        CHECK(big != nullptr);
        CHECK_EQ(a.chunk_count(), chunks + 1);
        // ...and grows by reallocating that chunk through the backing allocator
        for (int i = 0; i < 1000; ++i) big[i] = uint8_t(i);
        const size_t reallocs = heap.reallocs;
        big = (uint8_t*)a.reallocate(big, 1000, 5000, 8);
        CHECK(big != nullptr);
        CHECK_EQ(heap.reallocs, reallocs + 1);
        bool kept = true;
        for (int i = 0; i < 1000; ++i) kept = kept && big[i] == uint8_t(i);
        CHECK(kept);
        // freeing it returns that chunk
        const long out = heap.outstanding;
        a.deallocate(big, 5000);
        CHECK(heap.outstanding < out);
        CHECK_EQ(a.chunk_count(), chunks);
        // reset keeps the caller's buffer and gives every chunk back
        a.reset();
        CHECK_EQ(heap.outstanding, 0);
        CHECK_EQ(a.chunk_count(), 0u);
        CHECK(a.allocate(16, 4) == (void*)s1);
    }
    CHECK_EQ(heap.outstanding, 0);
}

TEST(memory_chunked_arena_growing_array) {
    // the common case: one array grown by pushes, interleaved with nothing else
    tracking_heap heap;
    allocator backing = heap.with_realloc();
    {
        chunked_arena_allocator a(backing, 64);
        allocator& al = a;
        uint32_t* v = nullptr;
        size_t cap = 0, n = 0;
        for (uint32_t i = 0; i < 5000; ++i) {
            if (n == cap) {
                const size_t nc = cap ? cap * 2 : 4;
                uint32_t* nv = reallocate_array(al, v, cap, nc);
                if (nv == nullptr) break;
                v = nv;
                cap = nc;
            }
            v[n++] = i * 7;
        }
        CHECK_EQ(n, 5000u);
        bool ok = true;
        for (uint32_t i = 0; i < 5000; ++i) ok = ok && v[i] == i * 7;
        CHECK(ok);
        // it lives in one chunk, grown by the heap rather than copied around
        CHECK_EQ(a.chunk_count(), 1u);
        CHECK(heap.reallocs > 0u);
        CHECK(a.used() >= 5000u * 4u);
    }
    CHECK_EQ(heap.outstanding, 0);

    // without a reallocate in the backing allocator it still works (by moving)
    allocator plain = heap.without_realloc();
    {
        chunked_arena_allocator a(plain, 64);
        allocator& al = a;
        uint32_t* v = nullptr;
        size_t cap = 0;
        for (size_t nc = 4; nc <= 4096; nc *= 2) {
            uint32_t* nv = reallocate_array(al, v, cap, nc);
            CHECK(nv != nullptr);
            for (size_t i = cap; i < nc; ++i) nv[i] = uint32_t(i);
            v = nv;
            cap = nc;
        }
        bool ok = true;
        for (size_t i = 0; i < cap; ++i) ok = ok && v[i] == uint32_t(i);
        CHECK(ok);
    }
    CHECK_EQ(heap.outstanding, 0);

    // a failing backing allocator: null, and the block is left intact
    {
        chunked_arena_allocator a(backing, 64);
        uint8_t* p = (uint8_t*)a.allocate(32, 4);
        CHECK(p != nullptr);
        memset(p, 7, 32);
        heap.fail = true;
        CHECK(a.allocate(1000, 4) == nullptr);
        CHECK(a.reallocate(p, 32, 1000, 4) == nullptr);
        CHECK(p[31] == 7);
        heap.fail = false;
    }
    CHECK_EQ(heap.outstanding, 0);
}

TEST(memory_fixed_pool) {
    fixed_pool_allocator<24, 4, 8> pool;
    void* b[5];
    for (int i = 0; i < 4; ++i) {
        b[i] = pool.allocate(20, 8);
        CHECK(b[i] != nullptr && aligned(b[i], 8) && pool.owns(b[i]));
    }
    b[4] = pool.allocate(4, 4);
    CHECK(b[4] == nullptr);  // exhausted
    CHECK_EQ(pool.in_use(), 4u);
    CHECK(pool.allocate(25, 1) == nullptr);   // too big for a block
    CHECK(pool.allocate(8, 16) == nullptr);   // over-aligned
    pool.deallocate(b[2], 20);
    CHECK(pool.allocate(1, 1) == b[2]);      // reused
    CHECK(pool.reallocate(b[0], 20, 24, 8) == b[0]);
    CHECK(pool.reallocate(b[0], 24, 25, 8) == nullptr);
    int stack_value = 0;
    pool.deallocate(&stack_value, 4);  // not ours: ignored
    CHECK_EQ(pool.in_use(), 4u);
    CHECK_EQ(pool.high_water(), 4u);
    pool.reset();
    CHECK_EQ(pool.in_use(), 0u);
    // through allocator& with the array helpers
    allocator& al = pool;
    uint16_t* arr = allocate_array<uint16_t>(al, 12);
    CHECK(arr != nullptr);
    CHECK(allocate_array<uint16_t>(al, 13) == nullptr);  // 26 bytes
    deallocate_array(al, arr, 12);
    CHECK_EQ(pool.in_use(), 0u);
}

TEST(memory_heap_allocator) {
    alignas(max_align) static uint8_t buf[8192];
    heap_allocator heap(buf, sizeof(buf));
    CHECK(heap.capacity() > 7000 && heap.used() == 0 && heap.check());
    // all of it in one block, which is what a list by size alone would refuse
    const size_t most = heap.largest_free();
    CHECK(most > 7000);
    CHECK(heap.allocate(most + 1) == nullptr);
    void* all = heap.allocate(most);
    CHECK(all != nullptr && heap.used() == heap.capacity() && heap.largest_free() == 0 && heap.check());
    CHECK(heap.allocate(1) == nullptr);
    heap.deallocate(all, most);
    CHECK(heap.used() == 0 && heap.largest_free() == most && heap.check());
    // freed in any order, it all joins up again
    void* p[3];
    for (void*& q : p) q = heap.allocate(500);
    heap.deallocate(p[0], 500);
    heap.deallocate(p[2], 500);
    CHECK(heap.check() && heap.largest_free() < most);
    heap.deallocate(p[1], 500);
    CHECK(heap.check() && heap.largest_free() == most);
    // growing and shrinking where it is
    uint8_t* a = (uint8_t*)heap.allocate(100);
    for (int i = 0; i < 100; ++i) a[i] = uint8_t(i);
    CHECK(heap.reallocate(a, 100, 3000) == a && heap.check());
    CHECK(heap.reallocate(a, 3000, 100) == a && heap.check());
    // down into what's free before it, when there isn't room after
    void* const before = heap.allocate(2000);
    uint8_t* b = (uint8_t*)heap.allocate(100);
    for (int i = 0; i < 100; ++i) b[i] = uint8_t(i ^ 0x55);
    void* const stop = heap.allocate(heap.largest_free());
    heap.deallocate(before, 2000);
    uint8_t* const c = (uint8_t*)heap.reallocate(b, 100, 2050);
    CHECK(c == before && heap.check());
    bool same = true;
    for (int i = 0; i < 100; ++i) same = same && a[i] == uint8_t(i) && c[i] == uint8_t(i ^ 0x55);
    CHECK(same);
    // a failure leaves the block as it was
    CHECK(heap.reallocate(c, 2050, 6000) == nullptr && c[7] == (7 ^ 0x55) && heap.check());
    // what isn't its own, or is free already, does nothing
    int outside = 0;
    heap.deallocate(&outside, 4);
    heap.deallocate(nullptr, 4);
    CHECK(!heap.owns(&outside) && heap.owns(a));
    const size_t used = heap.used();
    heap.deallocate(stop, 0);
    const size_t less = heap.used();
    heap.deallocate(stop, 0);
    CHECK(less < used && heap.used() == less && heap.check());
    CHECK(heap.high_water() == heap.capacity());
    heap.reset();
    CHECK(heap.used() == 0 && heap.largest_free() == most && heap.check());
    // alignments past max_align
    for (size_t align = 1; align <= 1024; align *= 2) {
        void* const q = heap.allocate(40, align);
        CHECK(q != nullptr && aligned(q, align) && heap.check());
    }
    CHECK(heap.allocate(8, 3) == nullptr && heap.allocate(0) == nullptr && heap.allocate(size_t(-1)) == nullptr && heap.allocate(size_t(-1) / 2) == nullptr);
    // writing past the end of a block is noticed
    heap.reset();
    uint8_t* const d = (uint8_t*)heap.allocate(64);
    memset(d, 0xFF, 64 + 2 * max_align);
    CHECK(!heap.check());
    // too small for anything, and buffers of every size and alignment
    heap_allocator nothing(buf, 16), none(nullptr, 1000);
    CHECK(nothing.allocate(1) == nullptr && nothing.capacity() == 0 && nothing.check() && none.allocate(1) == nullptr && none.largest_free() == 0);
    bool good = true;
    for (size_t size = 0; size < 3000; size += 7) {
        memset(buf, 0xA5, sizeof(buf));
        heap_allocator h(buf + size % 16, size);
        const size_t room = h.largest_free();
        void* const q = h.allocate(room);
        if (q != nullptr) memset(q, 0, room);
        good = good && h.check() && (room == 0) == (q == nullptr);
        for (size_t i = 0; i < size % 16; ++i) good = good && buf[i] == 0xA5;
        for (size_t i = size % 16 + size; i < size % 16 + size + 64; ++i) good = good && buf[i] == 0xA5;
    }
    CHECK(good);
}

TEST(memory_heap_allocator_at_random) {
    alignas(max_align) static uint8_t buf[65536];
    struct held {
        uint8_t* p;
        size_t size;
        uint8_t mark;
    };
    uint32_t seed = 12345;
    const auto next = [&seed](uint32_t below) {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8) % below;
    };
    for (int round = 0; round < 6; ++round) {
        heap_allocator heap(buf, round < 3 ? sizeof(buf) : 4000);
        held blocks[128] = {};
        bool intact = true, placed = true;
        const auto whole = [](const held& h, size_t n) {
            for (size_t i = 0; i < n; ++i)
                if (h.p[i] != h.mark) return false;
            return true;
        };
        for (int step = 0; step < 20000; ++step) {
            held& h = blocks[next(128)];
            const size_t size = 1 + (next(8) == 0 ? next(6000) : next(200)), align = size_t(1) << next(7);
            if (h.p == nullptr) {
                h.p = (uint8_t*)heap.allocate(size, align);
                if (h.p == nullptr) continue;
                placed = placed && aligned(h.p, align);
                h.size = size;
            } else if (next(3) == 0) {
                intact = intact && whole(h, h.size);
                uint8_t* const p = (uint8_t*)heap.reallocate(h.p, h.size, size, align);
                if (p == nullptr) {
                    intact = intact && whole(h, h.size);
                    continue;
                }
                h.p = p;
                placed = placed && aligned(p, align);
                intact = intact && whole(h, h.size < size ? h.size : size);
                h.size = size;
            } else {
                intact = intact && whole(h, h.size);
                heap.deallocate(h.p, h.size);
                h.p = nullptr;
                continue;
            }
            h.mark = uint8_t(step);
            memset(h.p, h.mark, h.size);
            if (step % 50 == 0) intact = intact && heap.check();
        }
        for (held& h : blocks) {
            if (h.p == nullptr) continue;
            intact = intact && whole(h, h.size);
            heap.deallocate(h.p, h.size);
        }
        CHECK(intact && placed);
        CHECK(heap.check() && heap.used() == 0 && heap.high_water() <= heap.capacity());
    }
}

#ifdef GFX_STATIC_HEAP
TEST(memory_static_heap) {
    allocator& own = static_allocator();
    const size_t before = static_heap().used();
    void* const p = own.allocate(own.state, 1000, max_align);
    CHECK(p != nullptr && static_heap().owns(p) && static_heap().used() >= before + 1000);
    own.deallocate(own.state, p, 1000);
    CHECK_EQ(static_heap().used(), before);
    CHECK(static_heap().check() && static_heap().capacity() <= size_t(GFX_STATIC_HEAP));
#ifdef GFX3_TEST_OTHER_DEFAULT
    // it's there, and isn't the default
    allocator& d = default_allocator();
    CHECK(&d == &gfx3_test_allocator());
    void* const q = d.allocate(d.state, 1000, max_align);
    CHECK(q != nullptr && !static_heap().owns(q) && static_heap().used() == before);
    d.deallocate(d.state, q, 1000);
#else
    CHECK(&default_allocator() == &own);
#endif
}
#endif

TEST(memory_buffer_allocator) {
    alignas(8) uint8_t buf[64];
    buffer_allocator b(buf, sizeof(buf));
    void* p = b.allocate(32, 8);
    CHECK(p == buf && b.busy());
    CHECK(b.allocate(1, 1) == nullptr);  // one live block at a time
    CHECK(b.reallocate(p, 32, 64, 8) == p);
    CHECK(b.reallocate(p, 64, 65, 8) == nullptr);
    b.deallocate(p, 64);
    CHECK(!b.busy());
    CHECK(b.allocate(64, 1) == buf);
}

TEST(memory_helpers) {
    // reallocate_or_copy covers allocators without a reallocate
    tracking_heap heap;
    allocator plain = heap.without_realloc();
    uint8_t* p = (uint8_t*)reallocate_or_copy(plain, nullptr, 0, 8, 4);
    CHECK(p != nullptr);
    memcpy(p, "12345678", 8);
    p = (uint8_t*)reallocate_or_copy(plain, p, 8, 100, 4);
    CHECK(p != nullptr && memcmp(p, "12345678", 8) == 0);
    CHECK(reallocate_or_copy(plain, p, 100, 0, 4) == nullptr);  // frees
    CHECK_EQ(heap.outstanding, 0);
    // overflow guards
    CHECK(allocate_array<uint32_t>(plain, size_t(-1) / 2) == nullptr);
    CHECK(allocate_array<uint32_t>(plain, 0) == nullptr);
    // the default heap refuses alignments malloc can't promise
    allocator& d = default_allocator();
    void* q = d.allocate(d.state, 16, max_align);
    CHECK(q != nullptr && aligned(q, max_align));
    d.deallocate(d.state, q, 16);
#if !defined(GFX_STATIC_HEAP) || defined(GFX3_TEST_OTHER_DEFAULT)
    CHECK(d.allocate(d.state, 16, max_align * 2) == nullptr);
#endif
}

TEST(allocator_caps_of_each) {
    alignas(max_align) static uint8_t buf[512];
    const allocator_caps heap = default_allocator().caps;
    CHECK(heap.deallocate && heap.reallocate && heap.fragments);
#if defined(GFX_STATIC_HEAP) && !defined(GFX3_TEST_OTHER_DEFAULT)
    const bool fixed = true;  // (a heap in static memory)
#else
    const bool fixed = false;
#endif
    CHECK(heap.fixed_size == fixed);
    arena_allocator arena(buf, sizeof(buf));
    const allocator_caps ac = arena.as_allocator().caps;
    CHECK(!ac.deallocate && ac.deallocate_recent && !ac.reallocate && ac.reallocate_recent && ac.fixed_size && !ac.fragments);
    chunked_arena_allocator over_heap(default_allocator()), over_arena(arena);
    CHECK(over_heap.as_allocator().caps.fixed_size == fixed && over_arena.as_allocator().caps.fixed_size);
    fixed_pool_allocator<32, 4> pool;
    CHECK(pool.as_allocator().caps.deallocate && pool.as_allocator().caps.fixed_size && !pool.as_allocator().caps.fragments);
    // one that says nothing promises nothing
    tracking_heap h;
    const allocator plain = h.with_realloc();
    CHECK(!plain.caps.deallocate && !plain.caps.reallocate && !plain.caps.fixed_size);
}

TEST(stats_allocator_counts) {
    alignas(max_align) static uint8_t buf[1024];
    arena_allocator arena(buf, sizeof(buf));
    stats_allocator stats(arena);
    allocator& a = stats;
    CHECK(stats.has_totals() && stats.capacity() == 1024 && stats.available() == 1024);
    void* p = a.allocate(a.state, 100, 4);
    void* q = a.allocate(a.state, 50, 4);
    CHECK(p != nullptr && q != nullptr);
    CHECK(stats.live() == 150 && stats.blocks() == 2 && stats.allocations() == 2);
    q = a.reallocate(a.state, q, 50, 80, 4);  // the newest: in place
    CHECK(stats.live() == 180 && stats.moves() == 0);
    p = a.reallocate(a.state, p, 100, 120, 4);  // an older one: moves, stranding 100 bytes
    CHECK(stats.live() == 200 && stats.moves() == 1 && stats.reallocations() == 2);
    CHECK_EQ(stats.wasted(), arena.used() - 200);
    CHECK(stats.wasted() >= 100 && stats.available() == arena.remaining());
    CHECK(a.allocate(a.state, 5000, 4) == nullptr);
    CHECK(stats.failures() == 1 && stats.largest_request() == 5000 && stats.live() == 200);
    a.deallocate(a.state, p, 120);
    CHECK(stats.live() == 80 && stats.blocks() == 1 && stats.peak() == 200 && stats.peak_blocks() == 2 && stats.deallocations() == 1);
    stats.reset_stats();
    CHECK(stats.peak() == 80 && stats.failures() == 0 && stats.live() == 80);
    arena.reset();
    stats.forget_blocks();
    CHECK(stats.live() == 0 && stats.wasted() == 0);
    // over a plain allocator: no totals; caps pass through, and so does having no reallocate
    tracking_heap h;
    allocator inner = h.without_realloc();
    stats_allocator s2(inner);
    CHECK(!s2.has_totals() && s2.capacity() == 0 && s2.as_allocator().reallocate == nullptr);
    stats_allocator s3(default_allocator());
    CHECK(s3.as_allocator().caps.deallocate && s3.as_allocator().reallocate != nullptr);
    // as a draw cache's memory
    {
        draw_cache c(s3);
        CHECK(c.reserve(3000) && s3.live() == 3000);
    }
    CHECK(s3.live() == 0 && s3.peak() == 3000);
}
