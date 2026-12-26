#### [← Back to index](index.md)

<a name="9"></a>

# 9. Memory

UIX takes none by itself. Controls, displays and inputs are objects of yours, and they're linked by pointers inside of them. What's big, or whose size depends on what you give it, comes from a `gfx::allocator`:

| what | where it comes from | how much |
| --- | --- | --- |
| the display's buffers | you | [your choice](display.md#2.2) |
| `graph_line` | your array, or an allocator | 2 bytes a sample |
| `graph`, with a `cache_allocator()` | that | its width times its height, in the display's pixels |
| `image_box`, with a `cache_allocator()` | that | its width times its height, in the cache's pixels |
| `qr_code` | an allocator | 56 bytes for 14 characters, and 3917 at the most |
| the glyph and draw caches | their own allocators | see GFX's docs |
| a theme that isn't `constexpr` | you | about 680 bytes on a 32-bit chip |

**An allocator that's a parameter is `gfx::default_allocator()` if you don't give one.** That's the heap, unless GFX's been [told otherwise](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/memory.md#11.7): with `GFX_STATIC_HEAP` it's a heap of a fixed size, and with `GFX_DEFAULT_ALLOCATOR` it's one of yours. UIX has no setting of its own for it. Nothing has a `cache_allocator()` until you give it one, and it works without: it draws from the start each time.

If there isn't enough memory for a cache, the control draws without it. If there isn't enough for something that it can't do without, you're told: `qr_code::text()` returns `out_of_memory`, and `graph_line::capacity()` is 0.

So on a board with a little fast memory and a lot of slow memory, the buffers go in the first and the caches in the second:

```cpp
alignas(4) static uint8_t fast1[320 * 24 * 2], fast2[320 * 24 * 2];
disp.buffers(uix::update_mode::partial, sizeof(fast1), fast1, fast2);

usage.cache_allocator(&psram);                        // width x height x 2 bytes, at 16 bits a pixel
picture.background_color(uix::uix_pixel(0, 0, 0, 255));
picture.cache_allocator(&psram);
static uix::graph_line day_long(1440, uix::uix_pixel(0, 200, 83, 255), psram);     // 2880 bytes
static uix::qr_code<surface_type> code(psram);
```

**What you don't use isn't linked.** Each control is a template, and scrolling and touch are objects that you make.

To hold it all in one place, make a class that has the controls as members, and sets them up in its constructor. `controls_demo.hpp`, in the test repository's `uix_demo`, does that with every control there is.

[→ Configuration](configuration.md)

[← Writing a control](custom_controls.md)
