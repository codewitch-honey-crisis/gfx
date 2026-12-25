##### honey the codewitch
# GFX 3

GFX is a 2D graphics library for C++17. It draws shapes, text, images, gradients, textures and shadows into memory, or into anything else you can write a pixel to.

**GFX is platform, hardware and compiler agnostic.** It doesn't know what a display is. It has no drivers, no bus code, and nothing in its API that belongs to one chip, board, framework or operating system. What it does is draw to a *draw target*:

- a **bitmap** over memory that you supply, or
- a **custom draw target**: a small class of your own with a handful of members.

Getting the result onto display hardware is up to your code: hand the bitmap's memory to whatever drives the panel, or write a draw target that talks to it. [Section 2.6](draw_targets.md#2.6) shows both. The same drawing code then runs on a microcontroller, a desktop, or a build server that has no screen at all.

All it asks for is a conforming C++17 compiler. It's built with GCC, Clang and MSVC, for targets from 8-bit AVR to 64-bit desktops. There's no need for exceptions, RTTI or the C++ standard library, the arithmetic is integer and fixed point, and every byte of memory can come from buffers that you supply.

![A card with a shadow and the words hello, gfx, over a gradient](images/hello.png)

```cpp
#include <gfx.hpp>
using namespace gfx;

int main() {
    // a 320x180 bitmap, in memory from the default allocator
    auto bmp = create_bitmap<rgb_pixel<16>>(size16(320, 180));
    if (!bmp.initialized()) return 1;

    // a gradient over all of it
    using ink = color<rgb_pixel<16>>;
    const gradient_stop<rgb_pixel<16>> sky[] = {{0.0f, ink::midnight_blue}, {1.0f, ink::dark_slate_blue}};
    draw::filled_rectangle(bmp, bmp.bounds(), linear_gradient(point16(0, 0), point16(0, 180), sky));

    // a card, with a shadow under it
    const srect16 card = srect16(0, 0, 259, 109).center(srect16(bmp.bounds()));
    draw::shadow(bmp, card, rgba_pixel<32>(0, 0, 0, 140), 18, shadow_style({0, 6}, 18));
    draw::filled_rounded_rectangle(bmp, card, ink::white, 18);

    // and some text on it, from a TrueType file
    file_stream file("Poppins-Regular.ttf");
    ttf_font_decoder decoder(file);
    if (decoder.initialize() == gfx_result::success) {
        const vector_font face(decoder);
        draw::text(bmp, card, text_info("hello, gfx", face, 48), default_text_layout(text_justify::center), ink::royal_blue);
    }

    // bmp.cbuffer() is the finished picture: send it wherever you like
    free_bitmap(bmp);
    return 0;
}
```

---

## Getting it

GFX depends on [htcw_io](https://github.com/codewitch-honey-crisis/htcw_io) (streams and text encodings), [htcw_ml](https://github.com/codewitch-honey-crisis/htcw_ml) (the markup reader behind SVG) and [htcw_bits](https://github.com/codewitch-honey-crisis/htcw_bits). The builds below fetch them for you.

**CMake.** The target is `htcw_gfx`. It carries its include folder and the C++17 requirement with it:
```cmake
add_subdirectory(path/to/gfx)
target_link_libraries(my_app PRIVATE htcw_gfx)
```

Or without a copy of your own:
```cmake
include(FetchContent)
FetchContent_Declare(htcw_gfx
    GIT_REPOSITORY https://github.com/codewitch-honey-crisis/gfx.git
    GIT_TAG 3.0.0
    GIT_SHALLOW ON
)
FetchContent_MakeAvailable(htcw_gfx)
target_link_libraries(my_app PRIVATE htcw_gfx)
```

**PlatformIO.** In `platformio.ini`:
```ini
lib_deps = codewitch-honey-crisis/htcw_gfx@^3.0.0
build_unflags = -std=gnu++11 -std=gnu++14
build_flags = -std=gnu++17
```

**ESP-IDF** (5.0 or better). From your project's folder:
```
idf.py add-dependency "codewitch-honey-crisis/htcw_gfx^3.0.0"
```

**Arduino.** Install `htcw_gfx` with the Library Manager, along with the dependencies it offers. Some boards need flags changed first, for C++17: see the [platform notes](platforms.md#15.1).

**Zephyr.** Add `gfx`, `htcw_ml`, `htcw_io` and `htcw_bits` to your manifest (or to `ZEPHYR_EXTRA_MODULES`), and in `prj.conf`:
```
CONFIG_CPP=y
CONFIG_STD_CPP17=y
CONFIG_REQUIRES_FULL_LIBCPP=y
CONFIG_HTCW_BITS=y
CONFIG_HTCW_IO=y
CONFIG_HTCW_ML=y
CONFIG_HTCW_GFX=y
```

**Anything else.** Compile the source files in `src/source/`, put `src/` on the include path, and do the same for the dependencies.

Then:
```cpp
#include <gfx.hpp>
using namespace gfx;
```
`gfx.hpp` includes everything. What you don't use isn't linked: the drawing is mostly templates, and each kind of font and image has a class of its own. You can also include just the headers you want, such as `gfx_draw_fast.hpp`.

## About these docs

They explain the concepts and show them working. The headers are the reference: every public type and function in `src` has a doc comment, which editors show as you type.

In the examples, `using namespace gfx;` is assumed, and these exist unless an example makes its own:

| name | what it is |
| --- | --- |
| `dst` | a draw destination: a 320x240 `bitmap<rgb_pixel<16>>` |
| `face` | a `vector_font` that has been opened ([section 10.2](fonts.md#10.2)) |
| `photo` | a small bitmap with a picture in it |
| `cache` | a `draw_cache` ([section 11.2](memory.md#11.2)) |
| `glyphs` | a `font_glyph_cache` ([section 10.6](fonts.md#10.6)) |

Most calls return a `gfx_result`. The examples leave out the checks where they'd get in the way.

The pictures were drawn by GFX, by the program in [samples](samples/main.cpp).

---

## Contents

1. [Pixels](pixels.md)
    - 1.1 [Declaring common pixels](pixels.md#1.1)
    - 1.2 [Channels](pixels.md#1.2)
    - 1.3 [Byte order](pixels.md#1.3)
    - 1.4 [Named colors](pixels.md#1.4)
    - 1.5 [The alpha channel and blending](pixels.md#1.5)
    - 1.6 [Converting](pixels.md#1.6)
    - 1.7 [Indexed pixels and palettes](pixels.md#1.7)
    - 1.8 [Declaring custom pixels](pixels.md#1.8)
    - 1.9 [Metadata](pixels.md#1.9)
2. [Draw targets](draw_targets.md)
    - 2.1 [Sources and destinations](draw_targets.md#2.1)
    - 2.2 [Bitmaps](draw_targets.md#2.2)
    - 2.3 [Reading and writing pixels](draw_targets.md#2.3)
    - 2.4 [Surfaces](draw_targets.md#2.4)
    - 2.5 [Custom draw targets](draw_targets.md#2.5)
    - 2.6 [Getting pixels to hardware](draw_targets.md#2.6)
3. [Positioning](positioning.md)
    - 3.1 [Points and sizes](positioning.md#3.1)
    - 3.2 [Rectangles](positioning.md#3.2)
    - 3.3 [Paths](positioning.md#3.3)
    - 3.4 [Fractions of a pixel](positioning.md#3.4)
    - 3.5 [Pixels and corners](positioning.md#3.5)
4. [Drawing](drawing.md)
    - 4.1 [How draws are called](drawing.md#4.1)
    - 4.2 [Filled shapes](drawing.md#4.2)
    - 4.3 [Strokes](drawing.md#4.3)
    - 4.4 [Geometry](drawing.md#4.4)
    - 4.5 [Paints](drawing.md#4.5)
    - 4.6 [Copying](drawing.md#4.6)
    - 4.7 [Icons](drawing.md#4.7)
    - 4.8 [Text and images](drawing.md#4.8)
    - 4.9 [Shadows](drawing.md#4.9)
    - 4.10 [Dithering](drawing.md#4.10)
5. [Fast drawing](fast_drawing.md)
    - 5.1 [What the fast_ draws are](fast_drawing.md#5.1)
    - 5.2 [Shapes](fast_drawing.md#5.2)
    - 5.3 [Icons, text and images](fast_drawing.md#5.3)
    - 5.4 [Which to use](fast_drawing.md#5.4)
6. [Transformations](transforms.md)
    - 6.1 [matrix and matrixr](transforms.md#6.1)
    - 6.2 [Drawing through a transform](transforms.md#6.2)
    - 6.3 [Combining transforms](transforms.md#6.3)
    - 6.4 [What moves and what doesn't](transforms.md#6.4)
    - 6.5 [Fitting and resampling](transforms.md#6.5)
    - 6.6 [Quarter turns](transforms.md#6.6)
7. [Clip regions](clipping.md)
    - 7.1 [Clipping to a rectangle](clipping.md#7.1)
    - 7.2 [Clipping to a shape](clipping.md#7.2)
    - 7.3 [Clips and transforms](clipping.md#7.3)
    - 7.4 [Clip or surface?](clipping.md#7.4)
8. [Edges and flattening](edges.md)
    - 8.1 [Edge sources](edges.md#8.1)
    - 8.2 [How the rasterizer works](edges.md#8.2)
    - 8.3 [Curves and tolerance](edges.md#8.3)
    - 8.4 [Flattening](edges.md#8.4)
    - 8.5 [Writing an edge source](edges.md#8.5)
9. [Images](images.md)
    - 9.1 [Raster and vector images](images.md#9.1)
    - 9.2 [Opening an image](images.md#9.2)
    - 9.3 [Drawing an image](images.md#9.3)
    - 9.4 [PNG and JPEG](images.md#9.4)
    - 9.5 [SVG and TinyVG](images.md#9.5)
    - 9.6 [Your own processing](images.md#9.6)
10. [Fonts and text](fonts.md)
    - 10.1 [Raster and vector fonts](fonts.md#10.1)
    - 10.2 [Opening a font](fonts.md#10.2)
    - 10.3 [Sizes and metrics](fonts.md#10.3)
    - 10.4 [Drawing text](fonts.md#10.4)
    - 10.5 [Layout and measuring](fonts.md#10.5)
    - 10.6 [Caches](fonts.md#10.6)
    - 10.7 [Text as a shape](fonts.md#10.7)
    - 10.8 [Encodings](fonts.md#10.8)
11. [Memory](memory.md)
    - 11.1 [Allocators](memory.md#11.1)
    - 11.2 [Draw caches](memory.md#11.2)
    - 11.3 [Staying off the heap](memory.md#11.3)
    - 11.4 [Data in flash](memory.md#11.4)
    - 11.5 [Streams](memory.md#11.5)
    - 11.6 [Threads](memory.md#11.6)
    - 11.7 [A heap in static memory](memory.md#11.7)
12. [Performance](performance.md)
13. [Configuration](configuration.md)
14. [Migrating from GFX 2.x](migrating.md)
    - 14.1 [What to look out for first](migrating.md#14.1)
    - 14.2 [Draws](migrating.md#14.2)
    - 14.3 [Pixels, bitmaps and positioning](migrating.md#14.3)
    - 14.4 [Fonts and images](migrating.md#14.4)
    - 14.5 [The canvas](migrating.md#14.5)
    - 14.6 [In the old docs, and not in 3](migrating.md#14.6)
15. [Platform notes](platforms.md)
    - 15.1 [Arduino](platforms.md#15.1)
    - 15.2 [ESP-IDF](platforms.md#15.2)
    - 15.3 [PlatformIO](platforms.md#15.3)
    - 15.4 [Zephyr](platforms.md#15.4)

[Pixels](pixels.md) →
