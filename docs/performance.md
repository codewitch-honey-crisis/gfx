#### [← Back to index](index.md)

<a name="12"></a>

# 12. Performance

GFX picks the quickest way it can for each draw from the types involved. This is what you can do to give it better choices, with what usually matters most first.

## Draw less

- **Pass a clip** when you're redrawing part of something. Shapes, text and images all skip what's outside it. See [section 7.1](clipping.md#7.1).
- **Don't cover what you've just drawn.** Fill the parts of a background that will show, rather than all of it. `rectx::split()` helps with that.
- **Keep what doesn't change** in a bitmap, and `copy()` it. That goes for images above all: they're decoded on every draw.

## Match pixel types

- When source and destination have the **same pixel type and palette**, a copy moves whole rows of memory. Otherwise every pixel is converted.
- Give bitmaps the byte order your display wants ([section 1.3](pixels.md#1.3)), and they never need swapping.
- Colors are converted once for each draw. It isn't worth converting them yourself.
- Colors for an indexed target are looked up by nearest match. Do it once with `color_for()` if you draw many small things in the same color.

## Draw to memory

- Blending into a bitmap happens in place, a row at a time. The formats with loops of their own are RGB565, RGB888, RGBA8888 and 8-bit gray, in either byte order.
- A custom target without `span()` is drawn to pixel by pixel. If you have a quick way to fill or to take a block, add `fill()` and `copy_from()` ([section 2.5](draw_targets.md#2.5)).
- On devices with slow external RAM, a [strip](draw_targets.md#2.6) in internal RAM is often quicker than a whole frame outside it, even though the scene is drawn several times.
- Alpha costs a read and some arithmetic for every pixel. Where something is opaque, use a pixel type with no alpha channel.

## Choose the right draw

- Use the [`fast_` draws](fast_drawing.md) for whole-pixel rectangles, level and upright thin lines, and interface text.
- One color is quicker than a gradient. A gradient is quicker than a texture that's been rotated.
- A [transform](transforms.md) costs little on a shape, and rather more on pixels, which have to be resampled. For quarter turns use a [`rotation`](transforms.md#6.6).
- Shadows have a quick way for rectangles, rounded rectangles and ellipses. Other shapes go through a small mask.

## Use the caches

| | for |
| --- | --- |
| [`font_glyph_cache`](fonts.md#10.6) | any text that's drawn more than once. Usually the biggest single gain |
| [`draw_cache`](memory.md#11.2) | anti-aliased shapes, gradients, dithering |
| [`text_layout_cache`](fonts.md#10.6) | text that wraps or is centered |
| [`edge_list`](edges.md#8.4) | dashed and wide strokes, outlines of text, and clips used many times |

## Feed the decoders

- Read fonts and images from memory if you can. From an SD card, a glyph cache is worth more than anything else.
- Draw JPEGs at 1/2, 1/4 or 1/8 when you can choose. Those sizes come straight out of the decoder.
- TinyVG is quicker to read than SVG.

## Measure

`draw_cache::high_water()` tells you how much a draw wanted. A `stats_allocator` tells you what a piece of code really uses:

```cpp
stats_allocator stats(default_allocator());
draw_cache measured(stats);
draw::ellipse(dst, srect16(10, 10, 309, 229), color<rgb_pixel<16>>::white, stroke_style(12), measured);
printf("%d bytes at most, in %d allocations\n", int(stats.peak()), int(stats.allocations()));
```

Build with optimization on when you time things. Most of GFX is templates that count on being inlined, and a debug build can be many times slower.

[→ Configuration](configuration.md)

[← Memory](memory.md)
