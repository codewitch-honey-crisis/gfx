#### [← Back to index](index.md)

<a name="13"></a>

# 13. Configuration

GFX has no required settings. These preprocessor symbols change what's compiled. Define them in your build's flags, or in a file called `gfx_conf.h` on the include path, which is included first if it's there. **Every file has to see the same ones**, GFX's own sources included.

- **With Arduino**, put `gfx_conf.h` in your sketchbook's `libraries` folder. A sketch's own folder won't do: see the [platform notes](platforms.md#15.1.settings).
- **With ESP-IDF**, use `idf.py menuconfig` instead ([section 15.2](platforms.md#15.2)).
- **`IO_NO_FS` has to be a build flag.** htcw_io doesn't read `gfx_conf.h`.

**Features**

| symbol | |
| --- | --- |
| `GFX_NO_FLOATING_POINT` | Leaves out everything that takes or gives a `float`: `channelr`, `pointr`, `matrixr`, `geometryr` and so on. The drawing itself is fixed point either way. |
| `GFX_STRICT` | Makes ignoring any `gfx_result` a compiler warning. Without it, only calls that allocate or do I/O warn. |
| `GFX_NO_STL` | Doesn't include `<iterator>`, the only standard library header GFX uses. Its iterators then don't work with `std::` algorithms. |
| `IO_NO_FS` | From htcw_io: no `file_stream`. |

**Memory**

| symbol | default | |
| --- | --- | --- |
| `GFX_STATIC_HEAP` | | A size in bytes. GFX's default allocator is then a heap of that size in static memory, rather than `malloc` ([section 11.7](memory.md#11.7)). 65536 is a fair place to start. |
| `GFX_DEFAULT_ALLOCATOR` | | An expression for an allocator of yours, for `default_allocator()` to be. It comes before `GFX_STATIC_HEAP`: with both, the static heap is made, and only `static_allocator()` uses it. |
| `GFX_STATIC_HEAP_LOCK()`, `GFX_STATIC_HEAP_UNLOCK()` | nothing | What to do before and after each use of the static heap, if more than one thread allocates. |
| `GFX_STATIC_HEAP_ATTRIBUTE` | nothing | An attribute for the static heap's array, to put it in a particular kind of memory. |
| `GFX_NO_DRAW_HEAP` | | Draws without a cache use the stack rather than the heap ([section 11.3](memory.md#11.3)). |
| `GFX_DRAW_ALLOCATOR` | `default_allocator()` | An expression for the allocator that they use instead. |
| `GFX_DRAW_SCRATCH_SIZE` | 4096 | The most they take from it, in bytes. |
| `GFX_DRAW_CACHE_STACK_SIZE` | 512 | The stack buffer used when there's no other memory. |
| `GFX_SHADOW_STACK_SIZE` | 512 | The same, for shadows. |
| `GFX_SHADOW_MASK_SIZE` | 8192 | The most of a cache that a shadow's mask takes. |
| `GFX_GLYPH_STACK_SIZE` | 256 (64 on AVR) | The stack buffer that glyphs are read through when they aren't cached. |
| `GFX_IMAGE_STACK_SIZE` | 512 (64 on AVR) | The stack buffer for image pixels, on targets with a `copy_from()`. |
| `GFX_VECTOR_IMAGE_CACHE_SIZE` | 16384 (1024 on AVR) | The most a vector image takes to rasterize in, when it's drawn without a cache. |
| `GFX_HUFFMAN_BITS` | 9 (6 on AVR) | The size of the PNG and JPEG decoders' tables, from 4 to 12. Smaller is slower and takes less RAM. |

**Smaller code**

These trade speed for flash. AVR has the first three on already.

| symbol | |
| --- | --- |
| `GFX_NO_DIRECT_ROWS` | Leaves out the loops that write straight to a bitmap's rows. |
| `GFX_RASTER_SMALL` | A smaller rasterizer, without the shortcuts for rectangles, thin lines and small round shapes. |
| `GFX_PAINT_SMALL` | Smaller gradients and textures. Texture filtering comes out very slightly different. |
| `GFX_NO_THIN_LINES` | Leaves out the shortcut for thin lines. |
| `GFX_NO_SQUEEZE` | Leaves out the shortcut for the straight sides of rectangles. |
| `GFX_NO_MIRROR` | Leaves out the shortcut for small round shapes, which draws them by quarters. About 4 KB, and 1 KB or so more for each destination pixel type. |

**Platform**

GFX works these out for itself. They're here for toolchains where it can't.

| symbol | |
| --- | --- |
| `GFX_LITTLE_ENDIAN`, `GFX_BIG_ENDIAN` | The machine's byte order. |
| `GFX_HAS_PROGMEM`, `GFX_NO_PROGMEM` | Whether constants in flash need [reading specially](memory.md#11.4). |
| `GFX_MAX_ALIGN` | The alignment `malloc` guarantees, for a toolchain with no `max_align_t`. |
| `GFX_ATOMIC_INCREMENT(p)` | Adds 1 to the `uint32_t` at `p` atomically and gives the result. Only needed if you make fonts on several threads at once, on a chip without atomic instructions. |

[→ Migrating from GFX 2.x](migrating.md)

[← Performance](performance.md)
