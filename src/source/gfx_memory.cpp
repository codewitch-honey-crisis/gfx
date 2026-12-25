// heap_allocator, and the heap that GFX_STATIC_HEAP makes.
//
// Each block begins with a header of one size_t: its extent (a multiple of `unit`, with the header in it) and two flags in the
// low bits. The memory that's handed out comes straight after. A free block has two links there, and its extent again
// in its last word, so that the block after it can find where it begins.
#include <gfx_memory.hpp>
#if defined(GFX_STATIC_HEAP) && defined(ESP_PLATFORM)
#include <esp_attr.h>
#endif

namespace gfx {
struct heap_allocator::node {
    node* next;
    node* prev;
};
// the lists: 8 for each doubling
struct heap_allocator::bins {
    uint32_t rows;     // which rows have anything in them
    unsigned count;    // how many rows there are
    uint8_t* maps() { return (uint8_t*)(this + 1); }                          // which lists of each row do
    node** heads() { return (node**)(void*)(maps() + ((count + sizeof(node*) - 1) / sizeof(node*)) * sizeof(node*)); }
};

namespace {
constexpr size_t k_free = 1, k_prev_free = 2, k_flags = 3;
// (a block is addressed by its memory, and not by its header)
size_t& header(uint8_t* block) { return *(size_t*)(void*)(block - sizeof(size_t)); }
size_t extent_of(uint8_t* block) { return header(block) & ~k_flags; }
// the extent that a free block leaves for the one after it
size_t& footer_before(uint8_t* block) { return *(size_t*)(void*)(block - 2 * sizeof(size_t)); }
unsigned highest(size_t v) {
    unsigned n = 0;
#if SIZE_MAX > 0xFFFFFFFFu
    if (v >> 32) v >>= 32, n += 32;
#endif
#if SIZE_MAX > 0xFFFFu
    if (v >> 16) v >>= 16, n += 16;
#endif
    if (v >> 8) v >>= 8, n += 8;
    if (v >> 4) v >>= 4, n += 4;
    if (v >> 2) v >>= 2, n += 2;
    return n + unsigned(v >> 1);
}
unsigned lowest(uint32_t v) { return highest(size_t(v & (~v + 1u))); }
}  // namespace

// What a request takes, or 0 if it's more than there could ever be
size_t heap_allocator::extent(size_t size) {
    if (size > (size_t(-1) >> 1)) return 0;
    const size_t e = (size + word + unit - 1) & ~(unit - 1);
    return e < least ? least : e;
}
// The list that a free block of an extent goes in. The first row has a list for each unit up to 7
unsigned heap_allocator::bin_of(size_t extent) {
    const size_t u = extent / unit;
    if (u < 8) return unsigned(u);
    const unsigned top = highest(u);
    return (top - 2) * 8 + unsigned((u >> (top - 3)) & 7u);
}
void heap_allocator::insert(uint8_t* block, size_t extent) {
    header(block) = extent | k_free | (header(block) & k_prev_free);
    uint8_t* const after = block + extent;
    footer_before(after) = extent;
    header(after) |= k_prev_free;
    const unsigned b = bin_of(extent), row = b / 8;
    node*& head = m_bins->heads()[b];
    node* const n = (node*)(void*)block;
    n->prev = nullptr;
    n->next = head;
    if (head != nullptr) head->prev = n;
    head = n;
    m_bins->maps()[row] = uint8_t(m_bins->maps()[row] | 1u << (b & 7u));
    m_bins->rows |= uint32_t(1) << row;
}
void heap_allocator::remove(uint8_t* block) {
    node* const n = (node*)(void*)block;
    const size_t extent = extent_of(block);
    if (n->next != nullptr) n->next->prev = n->prev;
    if (n->prev != nullptr) {
        n->prev->next = n->next;
    } else {
        const unsigned b = bin_of(extent), row = b / 8;
        m_bins->heads()[b] = n->next;
        if (n->next == nullptr) {
            m_bins->maps()[row] = uint8_t(m_bins->maps()[row] & ~(1u << (b & 7u)));
            if (m_bins->maps()[row] == 0) m_bins->rows &= ~(uint32_t(1) << row);
        }
    }
    header(block) &= ~k_free;
    header(block + extent) &= ~k_prev_free;
}
uint8_t* heap_allocator::find(size_t extent) const {
    // the first list where anything will do
    const size_t u = extent / unit;
    const size_t up = u < 8 ? u : u + (size_t(1) << (highest(u) - 3)) - 1;
    const unsigned b = bin_of(up * unit);
    unsigned row = b / 8;
    if (row < m_bins->count) {
        unsigned map = m_bins->maps()[row] & (0xFFu << (b & 7u)) & 0xFFu;
        if (map == 0) {
            const uint32_t rows = row >= 31 ? 0 : m_bins->rows & (~uint32_t(0) << (row + 1));
            if (rows != 0) {
                row = lowest(rows);
                map = m_bins->maps()[row];
            }
        }
        if (map != 0) return (uint8_t*)m_bins->heads()[row * 8 + lowest(map)];
    }
    // or else the one where something might
    const unsigned own = bin_of(extent);
    if (own / 8 >= m_bins->count) return nullptr;
    for (node* n = m_bins->heads()[own]; n != nullptr; n = n->next)
        if (extent_of((uint8_t*)n) >= extent) return (uint8_t*)n;
    return nullptr;
}
// Uses the start of a block that's in no list, and gives back what it doesn't need. What's after it isn't free
void heap_allocator::take(uint8_t* block, size_t extent, size_t wanted) {
    if (extent - wanted >= least) {
        header(block) = wanted | (header(block) & k_prev_free);
        header(block + wanted) = 0;
        insert(block + wanted, extent - wanted);
    } else {
        header(block) = extent | (header(block) & k_prev_free);
        header(block + extent) &= ~k_prev_free;
    }
}
// Frees a block, along with what's free on each side
void heap_allocator::give_back(uint8_t* block) {
    size_t extent = extent_of(block);
    header(block) |= k_free;  // (its header can end up inside of a bigger block. This way, freeing it twice is still noticed)
    uint8_t* const after = block + extent;
    if (header(after) & k_free) {
        extent += extent_of(after);
        remove(after);
    }
    if (header(block) & k_prev_free) {
        const size_t before = footer_before(block);
        block -= before;
        extent += before;
        remove(block);
    }
    insert(block, extent);
}

heap_allocator::heap_allocator(void* buffer, size_t size)
    : m_bins(nullptr), m_begin(nullptr), m_end(nullptr), m_size(0), m_used(0), m_high_water(0), m_alloc{do_allocate, do_reallocate, do_deallocate, this, allocator_caps{true, true, true, true, true, true}} {
    if (buffer == nullptr) return;
    const uintptr_t first = math::align_up(uintptr_t(buffer), alignof(bins) > alignof(node*) ? alignof(bins) : alignof(node*));
    const uintptr_t end = uintptr_t(buffer) + size;
    if (first >= end || size / unit < 8) return;
    bins* const lists = (bins*)first;
    unsigned rows = bin_of(size / unit * unit) / 8 + 1;
    if (rows > 32) rows = 32;
    const uintptr_t maps = first + sizeof(bins) + ((rows + sizeof(node*) - 1) / sizeof(node*)) * sizeof(node*);
    const uintptr_t begin = math::align_up(maps + rows * 8 * sizeof(node*) + word, unit);
    if (begin >= end || end - begin < least) return;
    lists->count = rows;
    m_bins = lists;
    m_begin = (uint8_t*)begin;
    m_size = size_t(end - begin) / unit * unit;
    m_end = m_begin + m_size;
    reset();
}
void heap_allocator::reset() {
    if (m_bins == nullptr) return;
    m_bins->rows = 0;
    memset(m_bins->maps(), 0, m_bins->count);
    for (unsigned i = 0; i < m_bins->count * 8; ++i) m_bins->heads()[i] = nullptr;
    header(m_begin) = 0;
    header(m_end) = 0;
    insert(m_begin, m_size);
    m_used = 0;
}
void* heap_allocator::allocate(size_t size, size_t align) {
    const size_t wanted = extent(size);
    if (size == 0 || m_bins == nullptr || wanted == 0 || wanted > m_size || !math::is_pow2(align)) return nullptr;
    // (with room to move up to where it's aligned, and to leave a block before it)
    const size_t slack = align > unit ? align + least : 0;
    if (slack > m_size - wanted) return nullptr;
    uint8_t* block = find(wanted + slack);
    if (block == nullptr) return nullptr;
    size_t e = extent_of(block);
    remove(block);
    if (slack != 0) {
        uintptr_t at = math::align_up(uintptr_t(block), align);
        if (at != uintptr_t(block) && at - uintptr_t(block) < least) at += align;
        const size_t before = size_t(at - uintptr_t(block));
        if (before != 0) {
            header(block + before) = 0;
            insert(block, before);
            block += before;
            e -= before;
        }
    }
    take(block, e, wanted);
    note_used(0, extent_of(block));
    return block;
}
void* heap_allocator::reallocate(void* ptr, size_t old_size, size_t new_size, size_t align) {
    if (ptr == nullptr) return allocate(new_size, align);
    if (new_size == 0) {
        deallocate(ptr, old_size);
        return nullptr;
    }
    uint8_t* const block = (uint8_t*)ptr;
    const size_t wanted = extent(new_size);
    if (!owns(ptr) || (header(block) & k_free) || wanted == 0 || wanted > m_size || !math::is_pow2(align)) return nullptr;
    const size_t had = extent_of(block);
    const bool aligned = (uintptr_t(block) & (align - 1)) == 0;
    uint8_t* const after = block + had;
    const size_t next = (header(after) & k_free) ? extent_of(after) : 0;
    if (aligned && wanted <= had + next) {
        // where it is
        if (next != 0) remove(after);
        take(block, had + next, wanted);
        note_used(had, extent_of(block));
        return block;
    }
    if (align <= unit && (header(block) & k_prev_free)) {
        const size_t before = footer_before(block);
        if (wanted <= before + had + next) {
            // down into what's before it
            uint8_t* const to = block - before;
            if (next != 0) remove(after);
            remove(to);
            memmove(to, block, had - word);
            take(to, before + had + next, wanted);
            note_used(had, extent_of(to));
            return to;
        }
    }
    void* const p = allocate(new_size, align);
    if (p == nullptr) return nullptr;
    const size_t room = had - word;
    memcpy(p, ptr, room < new_size ? room : new_size);
    deallocate(ptr, old_size);
    return p;
}
void heap_allocator::deallocate(void* ptr, size_t /*size*/) {
    if (ptr == nullptr || !owns(ptr) || (uintptr_t(ptr) & (unit - 1)) != 0) return;
    uint8_t* const block = (uint8_t*)ptr;
    if (header(block) & k_free) return;
    note_used(extent_of(block), 0);
    give_back(block);
}
size_t heap_allocator::largest_free() const {
    if (m_bins == nullptr || m_bins->rows == 0) return 0;
    const unsigned row = highest(size_t(m_bins->rows));
    size_t most = 0;
    for (node* n = m_bins->heads()[row * 8 + highest(m_bins->maps()[row])]; n != nullptr; n = n->next) {
        const size_t e = extent_of((uint8_t*)n);
        if (e > most) most = e;
    }
    return most - word;
}
bool heap_allocator::check() const {
    if (m_bins == nullptr) return true;
    size_t used = 0, spare = 0, listed = 0;
    bool was_free = false;
    uint8_t* block = m_begin;
    while (block < m_end) {
        const size_t e = extent_of(block);
        if (e < least || e % unit != 0 || e > size_t(m_end - block)) return false;
        const bool is_free = (header(block) & k_free) != 0;
        if (((header(block) & k_prev_free) != 0) != was_free || (is_free && was_free)) return false;
        if (is_free && footer_before(block + e) != e) return false;
        if (is_free) ++spare; else used += e;
        was_free = is_free;
        block += e;
    }
    if (((header(m_end) & k_prev_free) != 0) != was_free || used != m_used) return false;
    for (unsigned i = 0; i < m_bins->count * 8; ++i) {
        const bool marked = (m_bins->maps()[i / 8] >> (i & 7u) & 1u) != 0;
        if (marked != (m_bins->heads()[i] != nullptr)) return false;
        const node* before = nullptr;
        for (node* n = m_bins->heads()[i]; n != nullptr; before = n, n = n->next) {
            if (!owns(n) || !(header((uint8_t*)n) & k_free) || n->prev != before || bin_of(extent_of((uint8_t*)n)) != i || ++listed > spare) return false;
        }
    }
    return listed == spare;
}

#ifdef GFX_STATIC_HEAP
static_assert((GFX_STATIC_HEAP) >= 512, "GFX_STATIC_HEAP is a size in bytes, and has to be at least 512");
#ifndef GFX_STATIC_HEAP_ATTRIBUTE
#define GFX_STATIC_HEAP_ATTRIBUTE
#endif
#ifndef GFX_STATIC_HEAP_LOCK
#define GFX_STATIC_HEAP_LOCK() ((void)0)
#endif
#ifndef GFX_STATIC_HEAP_UNLOCK
#define GFX_STATIC_HEAP_UNLOCK() ((void)0)
#endif
namespace {
alignas(max_align) GFX_STATIC_HEAP_ATTRIBUTE uint8_t static_heap_memory[GFX_STATIC_HEAP];
// (made when it's first used, as something global may allocate before main. It's never destroyed, as
// something global may free after it)
heap_allocator& the_static_heap() {
    static heap_allocator result(static_heap_memory, sizeof(static_heap_memory));
    return result;
}
}  // namespace
const heap_allocator& static_heap() { return the_static_heap(); }
allocator& static_allocator() {
    static allocator result{
        [](void*, size_t size, size_t align) -> void* {
            GFX_STATIC_HEAP_LOCK();
            void* const p = the_static_heap().allocate(size, align);
            GFX_STATIC_HEAP_UNLOCK();
            return p;
        },
        [](void*, void* ptr, size_t old_size, size_t new_size, size_t align) -> void* {
            GFX_STATIC_HEAP_LOCK();
            void* const p = the_static_heap().reallocate(ptr, old_size, new_size, align);
            GFX_STATIC_HEAP_UNLOCK();
            return p;
        },
        [](void*, void* ptr, size_t size) {
            GFX_STATIC_HEAP_LOCK();
            the_static_heap().deallocate(ptr, size);
            GFX_STATIC_HEAP_UNLOCK();
        },
        nullptr, allocator_caps{true, true, true, true, true, true}};
    return result;
}
#endif
}  // namespace gfx
