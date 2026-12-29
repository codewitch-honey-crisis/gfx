#### [← Back to index](index.md)

<a name="10"></a>

# 10. Fonts and text

Drawing text takes three things: a **font**, a `text_info` that says what to write in it and how big, and a **layout** that decides where each glyph goes. The first two are yours to supply. There's a default for the third.

<a name="10.1"></a>

## 10.1 Raster and vector fonts

![Text in a .fon, a .vlw and a .ttf font, at their own size, enlarged, and rotated](images/raster_and_vector_fonts.png)

In a **raster font** each glyph is a picture. In a **vector font** each glyph is an outline.

| | raster | vector |
| --- | --- | --- |
| files | `.fon`, `.fnt` (Windows 3.x), `.vlw` (Processing, TFT_eSPI) | `.ttf`, `.otf`, `.ttc` |
| class | `raster_font` | `vector_font` |
| sizes | the ones in the file. Others are made by resizing | any, fractions included |
| anti-aliased | `.vlw` yes, 8 bits. `.fon` no, 1 bit | yes |
| through a [transform](transforms.md) | the pictures are resampled, and soften | outlines are transformed, and stay sharp |
| as a [shape](#10.7): outlined, clipped to, given a precise shadow | no | yes |
| kerning | no | yes |
| cost of a glyph | reading it | reading its outline, cutting it into lines, and rasterizing it |
| needs the rasterizer | no, with `fast_text` | yes |
| file size | small, for each size | larger, but one file does for every size |

In short:

- **`.fon`** is the smallest and quickest, and crisp on low resolution and 1-bit screens. Many hold several sizes.
- **`.vlw`** is smooth and still cheap. Make one for each size you need.
- **`.ttf`** and **`.otf`** are for when you want many sizes, big text, rotation, or effects. With a [glyph cache](#10.6), text that's redrawn costs the same as from a raster font.

They all derive from `font`, and code that takes a `const font&` works with any.

<a name="10.2"></a>

## 10.2 Opening a font

As with [images](images.md#9.2), there's a stream, a decoder that reads the file, and the font itself. The stream and decoder have to outlive the font.

```cpp
file_stream file("Poppins-Regular.ttf");
ttf_font_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1;
const vector_font face(decoder);
draw::text(dst, srect16(dst.bounds()), text_info("Hello", face, 32), default_text_layout(), color<rgb_pixel<16>>::white);
```

| file | decoder | |
| --- | --- | --- |
| `.ttf`, `.otf`, `.ttc` | `ttf_font_decoder` | a second argument picks a font from a `.ttc` |
| `.fon`, `.fnt` | `win_font_decoder` | every size in the file |
| `.vlw` | `vlw_font_decoder` | |

`detect_font()` looks at a stream and says which kind it is.

Fonts are read from the stream as glyphs are needed. The decoder keeps very little, so a slow stream makes for slow text. An array in flash is the usual choice:

```cpp
#include "test_fonts.hpp" // arrays of bytes: xxd -i will make you one
const_buffer_stream file(test_fonts::fixed_fon, sizeof(test_fonts::fixed_fon));
win_font_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1;
const raster_font fixed(decoder);
draw::fast_text(dst, srect16(dst.bounds()), text_info("C:\\>", fixed, fixed.size_at(0)), color<rgb_pixel<16>>::light_gray);
```

If you have a typeface as several raster files, one `raster_font` can take them all. It picks the best size each time:

```cpp
file_stream small_file("fixed.fon"), large_file("NotoSansBold15.vlw");
win_font_decoder small(small_file);
vlw_font_decoder large(large_file);
if (small.initialize() != gfx_result::success || large.initialize() != gfx_result::success) return 1;
raster_font_decoder* const files[] = {&small, &large};
const raster_font both(files);
for (size_t i = 0; i < both.sizes(); ++i) printf("%d ", int(both.size_at(i).round())); // 13 16
```

<a name="10.3"></a>

## 10.3 Sizes and metrics

**A font's size is the height of its cell in pixels**: from the top of the tallest letters to the bottom of the lowest, ascent plus descent. So text of size 20 needs 20 rows.

Most other programs, and CSS, give the size of an *em* instead, which comes out smaller for the same number. To match one of those, convert:

```cpp
const fixed24_8 size = face.em_size(16); // like font-size: 16px
draw::text(dst, srect16(0, 0, 319, 99), text_info("16px", face, size), default_text_layout(), color<rgb_pixel<16>>::white);

font_metrics m;
if (face.metrics(size, &m) == gfx_result::success) {
    printf("ascent %.1f, descent %.1f, from line to line %.1f\n", m.ascent.to_float(), m.descent.to_float(), m.line_advance.to_float());
}
```

A raster font looks best at its own sizes: `sizes()` says how many there are, and `size_at()` which. Asked for one it doesn't have, it shrinks the next one up. It only enlarges if there's nothing bigger. `interpolation()` sets how:

- `resample_mode::automatic` averages when shrinking, and is bilinear when enlarging.
- `resample_mode::nearest` keeps hard edges. It's the one for whole multiples of a `.fon` size.
- `resample_mode::none` doesn't resize. You get the nearest size there is.

<a name="10.4"></a>

## 10.4 Drawing text

| | `draw::fast_text` | `draw::text` |
| --- | --- | --- |
| paint | one color | any [paint](drawing.md#4.5), running across the whole text |
| transform | quarter turns, from the layout | any |
| clip | a rectangle | a rectangle or a [shape](clipping.md#7.2) |
| glyphs land on | whole pixels | fractions of a pixel, for a vector font with no glyph cache |
| text outside its rectangle | cut off | allowed. Pass the rectangle as the clip to cut it off |
| for | user interfaces | headings, effects, anything rotated |

```cpp
using ink = color<rgb_pixel<16>>;
const srect16 box(10, 10, 309, 79);
const text_info info("Speed 88", face, 48);

draw::fast_text(dst, box, info, ink::white);           // from the top left
draw::fast_text(dst, box, info, ink::white, glyphs);   // the same, keeping the glyphs for next time

static const gradient_stop<rgb_pixel<16>> stops[] = {{0, ink::orange_red}, {1, ink::gold}};
draw::text(dst, box.offset(0, 80), info, default_text_layout(text_justify::center),
           linear_gradient(point16(10, 0), point16(309, 0), stops));
```

A `text_info` holds pointers to the text and the font. For text that isn't null-terminated, give its length in bytes after it. A size of 0 means the largest that fits the rectangle.

<a name="10.5"></a>

## 10.5 Layout and measuring

![Text justified three ways, turned, and sized to fit](images/text_layouts.png)

`default_text_layout` places lines in a rectangle. Set one up and use it for any text:

```cpp
default_text_layout layout(text_justify::center);
layout.wrap = text_wrap::word;           // or character, or none
layout.margins = {8, 4, 8, 4};           // left, top, right, bottom
layout.turned = rotation::none;          // or any quarter turn
layout.tab_width = 4;                    // in capital Ms

const text_info info("Words wrap where they have to.", face, 24);
const srect16 box(20, 20, 199, 139);
draw::fast_text(dst, box, info, layout, color<rgb_pixel<16>>::white);
```

To find out how much room text takes, ask the layout:

```cpp
const default_text_layout layout(text_justify::center);
srect16 area;
fixed24_8 size;
if (layout.measure(text_info("Fits", face), srect16(0, 0, 199, 99), &area, &size) == gfx_result::success) {
    printf("%dx%d at size %d\n", area.width(), area.height(), int(size.floor()));
    draw::fast_filled_rounded_rectangle(dst, area.inflate(6, 2), color<rgb_pixel<16>>::navy, 6);
}
```
`area` is where the lines will be, in the coordinates of the rectangle you gave. `size` is what was chosen for a size of 0.

**To edit text, or to find what's under a finger,** a layout can say where its lines are:

| member | |
| --- | --- |
| `lines(info, bounds, callback, state)` | gives each line to a callback, as a `text_line`: where it starts and ends in the text, in bytes, and how wide it is |
| `offset_at(info, bounds, line, position, &offset)` | how many pixels along a line a position is, for a caret |
| `position_at(info, bounds, line, offset, &position)` | the other way: the position that's nearest to a point |

```cpp
const text_info info("Words wrap where they have to.", face, 24);
const srect16 box(20, 20, 199, 139);
const default_text_layout layout;
layout.lines(info, box, [](const text_line& line, void*) {
    printf("line %d is bytes %d to %d\n", int(line.index), int(line.start), int(line.end));
    return gfx_result::success;
}, nullptr);
```

Any line can be laid out by itself, from its `start`, so a long text needn't be gone over from the top each time. A layout of your own needn't have these: they return `not_supported` if it doesn't.

For any other arrangement, derive from `text_layout`. A layout gives each glyph's place to a callback, and every text draw takes any layout. What GFX doesn't do is *shape* text: there are no ligatures, and scripts that join or reorder their letters won't come out right.

<a name="10.6"></a>

## 10.6 Caches

Text draws without any. For text that's drawn more than once, two of them help:

**`font_glyph_cache`** keeps rendered glyphs. This is the one that matters most, above all for vector fonts and slow streams. One serves every font and size you use. When it's full, it drops what was used least recently:

```cpp
static font_glyph_cache glyph_cache(default_allocator(), 16 * 1024); // at most 16 KB
const text_info info("12:45", face, 40);
for (int i = 0; i < 3; ++i) {
    draw::fast_text(dst, srect16(0, 0, 199, 49), info, color<rgb_pixel<16>>::white, glyph_cache);
}
printf("%d glyphs, %d bytes\n", int(glyph_cache.entries()), int(glyph_cache.memory_size()));
```
A vector font's glyphs are 8 bits a pixel. `vector_font::depth(font_bit_depth::alpha4)` halves what they take.

**`text_layout_cache`** remembers glyphs' measurements. It's worth having for text that wraps or is centered, since that's gone over more than once: `layout.cache = &my_layout_cache;`

`draw::text()` takes a glyph cache too, followed by a [draw cache](memory.md#11.2). With one and no transform, it uses the kept pictures. Without one, or through a transform, it draws a vector font from its outlines.

<a name="10.7"></a>

## 10.7 Text as a shape

Text in a vector font is made of outlines, so it can go anywhere a shape can. `text_edges` is laid out text as an [edge source](edges.md):

![Text filled with a gradient, outlined, and with a soft shadow](images/text_effects.png)

```cpp
using ink = color<rgb_pixel<16>>;
const srect16 box(0, 40, 319, 199);
const text_info info("GFX", face, 140);
const default_text_layout layout(text_justify::center);
const text_edges letters(box, info, layout);

draw::shadow(dst, letters, rgba_pixel<32>(0, 0, 0, 160), shadow_style({4, 6}, 8));               // its shadow
draw::rasterize(dst, letters, ink::white);                                                        // filled
draw::rasterize(dst, stroke(letters, stroke_style(3, line_cap::butt, line_join::round)), ink::red); // outlined
draw::filled_rectangle(dst, srect16(0, 120, 319, 239), ink::sky_blue, clip_to(letters));          // as a clip
```

Outlines are read from the font each time the shape is walked, so for something like this that's drawn repeatedly, [flatten it](edges.md#8.4). A paragraph of outlines in one shape can ask for a lot of memory at once; give the draw a [cache with a limit](memory.md#11.2) and it's done in bands.

**Make a `text_edges` after the decoder's `initialize()`.** It measures the text when it's made, so a global one, made before `setup()` or `main()`, never has anything in it. `status()` says so, and any draw or flattening of it returns the same: `invalid_state`.

`text_edges` needs a vector font. With a raster font, `status()` and the draws say it isn't supported, and nothing is drawn. `glyph_edges` is the same for a single glyph.

<a name="10.8"></a>

## 10.8 Encodings

Text is UTF-8 unless you say otherwise. An encoding is the last argument to `text_info`:

```cpp
static const char dos[] = "\xC9\xCD\xBB"; // a corner, a line and a corner, in code page 437
file_stream file("fixed.fon");
win_font_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1;
const raster_font fixed(decoder);
draw::fast_text(dst, srect16(dst.bounds()), text_info(dos, fixed, 13, text_encoding::cp437), color<rgb_pixel<16>>::white);
```

There's `utf8`, `utf16le`, `utf16be`, `latin1`, `cp437` and `cp1252`, and you can derive your own from `text_encoder`.

`.fon` files are drawn in one of the PC code pages. The decoder works out which from the file, and maps Unicode to it, so UTF-8 text with accents comes out right. If a file is wrong about itself, pass an encoding to `win_font_decoder`.

[→ Memory](memory.md)

[← Images](images.md)
