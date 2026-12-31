#### [← Back to index](index.md)

<a name="14"></a>

# 14. Migrating from GFX 2.x

GFX 3 is a rewrite with the same ideas. Pixels, bitmaps, draw sources and destinations, positioning, and one `draw::` for everything are all still here. This page is what to change. If you're new to GFX you can skip it.

It's written against 2.11. The published 2.x docs describe some older features that 2.11 had already dropped; those are at the [end](#14.6).

<a name="14.1"></a>

## 14.1 What to look out for first

Most differences are compile errors, and easy to find. **These compile and do something else**, or are easy to get wrong while fixing the errors:

- **`draw::line()`, `rectangle()`, `ellipse()` and the other plain names are now the anti-aliased draws.** The old plain draws are the `fast_` ones, and the old `aa_` draws have lost their prefix. Rename the plain ones to `fast_` *before* you take `aa_` off the others.
- **Pixels are stored in the machine's own byte order**, where 2.x stored them big endian. If a bitmap's memory goes to a display, or comes from a file, use `rgb_pixel_be<16>` and its relatives. `HTCW_GFX_NO_SWAP` is gone. The type says it now.
- **`channel<...>(value)` returns a changed copy.** In 2.x it changed the pixel. Ignoring the result is a warning. `channel_in_place` does what it used to.
- **`matrix` takes degrees.** 2.x's took radians. `matrixr` is the one that still does.
- **Font sizes are the height of the cell.** 2.x's `tt_font` measured in ems unless told otherwise, so the same number now gives smaller text. Use [`em_size()`](fonts.md#10.3) for the old meaning.
- **Rounded corners are in pixels, after the color.** The plain 2.x draws took a ratio, `.1` say, before it. A `.1` that's only moved is a radius of a tenth of a pixel.
- **Arcs take angles.** The plain 2.x `arc()` drew a quarter, chosen by the rectangle's orientation. The convention is the same as `aa_arc()`'s.

<a name="14.2"></a>

## 14.2 Draws

| 2.x | 3 |
| --- | --- |
| `draw::point`, `line`, `rectangle`, `filled_ellipse`... | `draw::fast_point`, `fast_line`, `fast_rectangle`, `fast_filled_ellipse`... |
| `draw::aa_line`, `aa_arc`, `aa_polyline`... | `draw::line`, `arc`, `polyline`... |
| `draw::bitmap(dst, rect, src, src_rect)` | `draw::copy(dst, location, src, src_rect)` |
| `draw::bitmap(...)` with a resize type | `draw::copy(...)` with `matrix::create_fit_to()` and a `resample_mode` |
| `draw::bitmap(...)` with a transparent color | a source with alpha |
| `draw::sprite` and `sprite<>` | `draw::copy` from a bitmap with alpha |
| `draw::icon(dst, at, icon, color)` | `draw::fast_icon(dst, at, icon, color)`. There's no back color: fill the rectangle first |
| `draw::image(dst, rect, img)` | `draw::fast_image(dst, location, img, scale)`, or `draw::image` with a matrix |
| `draw::text(dst, rect, info, color)` | `draw::fast_text(dst, rect, info, color)` |
| `draw::dithered` | `dither(paint)`, in [any anti-aliased draw](drawing.md#4.10) |
| `draw::canvas` | nothing: see [below](#14.5) |
| `mask_draw_cache` | `draw_cache` |

**Clips and caches are references.** Where 2.x took a pointer that could be null, 3 takes the object, or you leave it off:

```cpp
using ink = color<rgb_pixel<16>>;
const srect16 r(20, 20, 119, 99), window(0, 0, 79, 239);
// 2.x: draw::filled_rounded_rectangle(dst, r, .1, color, &window);
draw::fast_filled_rounded_rectangle(dst, r, ink::teal, 8, window);
// 2.x: draw::aa_filled_rounded_rectangle(dst, r, color, 8, &cache, &window);
draw::filled_rounded_rectangle(dst, r, ink::teal, 8, cache, window);
// 2.x: draw::aa_filled_rounded_rectangle(dst, r, color, 8, nullptr, &window);
draw::filled_rounded_rectangle(dst, r, ink::teal, 8, window);
```

**From 3.1:** these changed, and what's still written the old way doesn't compile.

| 3.1 | now |
| --- | --- |
| `linear_gradient(from, to, stops)` | `linear_gradient(rect, stops)`: the two points are a rectangle's corners, as for `draw::line` |
| `geometry::line(from, to)` | `geometry::line(rect)` |
| `copy(dst, at, dither(src), clip)` | `copy(dst, at, dither(src), copy_mode::blend, clip)`, as with any other source |
| `copy(dst, at, dither(src), src_rect, matrix, ...)` | `copy(dst, at, dither(src), src_rect, copy_mode::blend, matrix, ...)` |

<a name="14.3"></a>

## 14.3 Pixels, bitmaps and positioning

| 2.x | 3 |
| --- | --- |
| `_inplace` | `_in_place` |
| `px.channel<R>(v)` | `px = px.channel<R>(v)`, or `px.channel_in_place<R>(v)` |
| `px.native_value` | `px.value` for the bytes as stored, `px.logical_value()` for the number |
| `color_max::red` | `color<rgb_pixel<24>>::red`, or whichever type you need |
| `pointf`, `sizef`, `rectf` | `pointr`, `sizer`, `rectr` |
| `spoint16::zero()` | `spoint16::zero` |
| `spath16` for a read-only path | `const_spath16`. Draws take an array of points as it is |
| `bmp.begin()` | `bmp.buffer().data`, `bmp.cbuffer().cdata` |
| `create_bitmap<P>(size)` and `free(bmp.begin())` | `create_bitmap<P>(size)` and `free_bitmap(bmp)` |
| a `malloc` replacement passed to `create_bitmap` | an [`allocator`](memory.md#11.1) |
| `gfx_caps<...>` in a draw target | nothing. [Members are detected](draw_targets.md#2.5) |

`gfx_cpp14.hpp` is gone. GFX 3 is C++17 and up.

<a name="14.4"></a>

## 14.4 Fonts and images

In 2.x, a font was opened from a stream at a size. In 3, the file's **decoder** is separate from the font, and the size goes with the text:

```cpp
// 2.x: tt_font fnt(stream, 24, font_size_units::px, true);
//      text_info info("Hello", fnt);
//      draw::text(dst, rect, info, color);
file_stream stream("Poppins-Regular.ttf");
ttf_font_decoder decoder(stream);
if (decoder.initialize() != gfx_result::success) return 1;
const vector_font fnt(decoder);
draw::fast_text(dst, srect16(10, 10, 309, 49), text_info("Hello", fnt, 24), color<rgb_pixel<16>>::white);
```

| 2.x | 3 |
| --- | --- |
| `tt_font` | `ttf_font_decoder` and `vector_font` |
| `win_font`, `vlw_font` | `win_font_decoder`, `vlw_font_decoder` and `raster_font` |
| `fnt.line_height()`, `line_advance()`, `base_line()` | `fnt.metrics(size, &m)` |
| `fnt.measure(width, info, &area)` | `layout.measure(info, bounds, &area)`: the [layout](fonts.md#10.5) measures |
| `text_info`'s tab width | the layout's |
| `font_draw_cache` | `font_glyph_cache` |
| `font_measure_cache` | `text_layout_cache` |
| `png_image`, `jpg_image` | `png_image_decoder`, `jpg_image_decoder` and `raster_image` |
| `img.draw(bounds, callback, state)` | `img.render(size, window, sink)` |
| `canvas::render_svg`, `render_tvg` | `svg_image_decoder`, `tvg_image_decoder` and `vector_image` |

<a name="14.5"></a>

## 14.5 The canvas

The `canvas` is gone, along with the callbacks and the separate renderer behind it. What it did, the ordinary draws do, straight onto any destination:

| 2.x canvas | 3 |
| --- | --- |
| `move_to`, `line_to`, `cubic_to`... then `render()` | the same commands on a [`geometry`](drawing.md#4.4), then `draw::filled_path` or `draw::path` |
| `canvas_path` | `geometry` |
| `fill_color`, `fill_gradient`, `fill_texture` | the [paint](drawing.md#4.5) you pass |
| `stroke_width`, `stroke_line_cap`, `stroke_dash`... | a [`stroke_style`](drawing.md#4.3) |
| `transform(m)` | the draw's [transform](transforms.md) |
| `font`, `font_size`, `text` | `draw::text`, or [`text_edges`](fonts.md#10.7) |
| `opacity` | an alpha channel, or `opacity` on a texture, gradient or image |

There's no state to set and put back. Each draw is told all it needs. Filling and stroking are two calls:

```cpp
geometry g(default_allocator());
g.move_to(40, 200);
g.cubic_to(100, 20, 220, 20, 280, 200);
g.close();
draw::filled_path(dst, g, color<rgb_pixel<16>>::light_steel_blue);
draw::path(dst, g, color<rgb_pixel<16>>::navy, stroke_style(4));
```

<a name="14.6"></a>

## 14.6 In the old docs, and not in 3

| | instead |
| --- | --- |
| viewports | [transforms](transforms.md) for rotation, [surfaces](draw_targets.md#2.4) for an offset |
| large (segmented) bitmaps | a [strip](draw_targets.md#2.6) at a time, or a [custom target](draw_targets.md#2.5) over several bitmaps |
| `draw::suspend`, `draw::resume` | draw to a bitmap, or put methods like them on your own target and call those |
| `draw::batch` | draw to a bitmap, or give your target `fill()` and `copy_from()` |
| `_async` draws | up to your target. Send from one bitmap while you draw to another |
| `open_font`, `font` | [`vector_font` and `raster_font`](fonts.md) |

The last few have something in common: they were about talking to displays. GFX 3 leaves that to your code ([section 2.6](draw_targets.md#2.6)).

[→ Platform notes](platforms.md)

[← Configuration](configuration.md)

[Back to index](index.md)
