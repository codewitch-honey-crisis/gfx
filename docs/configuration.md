#### [← Back to index](index.md)

<a name="10"></a>

# 10. Configuration

Define these for the whole build, and not in one file, as they change the size of objects.

**CMake**, after `add_subdirectory()`:
```cmake
target_compile_definitions(htcw_uix PUBLIC UIX_DIRTY_RECTS=32 UIX_NO_SHADOWS)
```

**PlatformIO:**
```ini
build_flags = -std=gnu++17 -DUIX_DIRTY_RECTS=32 -DUIX_NO_SHADOWS
```

| macro | begins as | |
| --- | --- | --- |
| `UIX_DIRTY_RECTS` | 16 | How many areas a display keeps track of, 1 to 255. There are four lists of them, at 8 bytes an area. More of them draw less when a lot of small things change at once. |
| `UIX_CONTACTS` | 10 | The most fingers that a `pointer_input` follows, 1 to 32. |
| `UIX_INPUT_READS` | 16 | The most times that an input's read in one `update()`, when it says that it has more. |
| `UIX_SCROLL_DISTANCE` | 10 | How far a finger moves, in pixels, before it's scrolling. |
| `UIX_MILLISECONDS()` | the platform's | The clock. See [section 2.9](display.md#2.9). |
| `UIX_NO_PAINTS` | not defined | Styles and backgrounds can only be colors: no [gradients or textures](themes.md#5.4). It saves about 21 KB of flash on a Cortex-M4. |
| `UIX_NO_SHADOWS` | not defined | No [shadows](themes.md#5.5). It saves about 11 KB. |

`UIX_VERSION_MAJOR`, `UIX_VERSION_MINOR` and `UIX_VERSION_PATCH` are the headers' version, and `uix::version()` is that of the library that was linked.

GFX has [its own](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/configuration.md). The one that matters most here is `GFX_STATIC_HEAP`, which gives GFX, and so UIX, [a heap of its own](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/memory.md#11.7).

**UIX doesn't need floating point**, and does none itself, so `GFX_NO_FLOATING_POINT` can be defined. Without it, whatever takes a size, an angle or a position in a gradient takes a `float` as well as whole and fixed point numbers: `title.font_size(17.5f)`.

[→ Migrating from UIX 1.x](migrating.md)

[← Memory](memory.md)
