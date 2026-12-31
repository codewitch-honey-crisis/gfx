#### [← Back to index](index.md)

<a name="4"></a>

# 4. Drawing

Everything is drawn by the functions in the `draw` namespace. They come in two families:

- **The anti-aliased draws**: `draw::line`, `draw::filled_ellipse`, `draw::text` and so on. Smooth edges, any [paint](#4.5), fractions of a pixel, [transforms](transforms.md) and [clip shapes](clipping.md). They're the subject of this section.
- **The `fast_` draws**: `draw::fast_line`, `draw::fast_filled_ellipse`. One color, hard edges, whole pixels, and no rasterizer. They have [a section of their own](fast_drawing.md).

They mix freely. Both draw to any [draw destination](draw_targets.md), and land on the same pixels.

![Filled and stroked versions of a rectangle, rounded rectangle, ellipse, arc and polygon](images/shapes.png)

<a name="4.1"></a>

## 4.1 How draws are called

The arguments always come in the same order. Leave out what you don't need:

> **destination**, **where**, **paint**, *what shapes it* (radii, angles, width...), *transform*, *cache*, *clip*

```cpp
using ink = color<rgb_pixel<16>>;
const srect16 r(20, 20, 139, 99);

draw::filled_rounded_rectangle(dst, r, ink::teal, 12);                              // the least you can say
draw::filled_rounded_rectangle(dst, r, ink::teal, 12, cache);                       // with scratch memory
draw::filled_rounded_rectangle(dst, r, ink::teal, 12, srect16(0, 0, 79, 239));      // with a clip
draw::filled_rounded_rectangle(dst, r, ink::teal, 12, matrix::create_rotate(10));   // through a transform
draw::filled_rounded_rectangle(dst, r, ink::teal, 12, matrix::create_rotate(10), cache, srect16(0, 0, 79, 239));
```

- **The paint** is a color of any pixel type, or a [gradient, texture](#4.5) or bitmap.
- **The transform** is a [matrix](transforms.md). It moves the shape and its paint.
- **The cache** is [scratch memory](memory.md#11.2). It makes some draws faster and never changes what they look like.
- **The clip** is a rectangle or a [shape](clipping.md), in the destination's coordinates.

Without a cache, the last argument can be an `allocator&` for the draw's scratch memory. See [section 11.3](memory.md#11.3).

Draws return a `gfx_result`: `gfx_result::success`, or what went wrong. Something wholly outside the destination isn't an error. Define `GFX_STRICT` to get a compiler warning for each result you ignore.

A shape is drawn as a whole, so a translucent one never doubles up on itself, even where a line crosses its own path.

<a name="4.2"></a>

## 4.2 Filled shapes

| draw | its own arguments |
| --- | --- |
| `filled_rectangle(dst, bounds, paint)` | |
| `filled_rounded_rectangle(dst, bounds, paint, radii)` | one radius, or a size for uneven corners |
| `filled_ellipse(dst, bounds, paint)` | |
| `filled_arc(dst, bounds, paint, start_angle, end_angle)` | a pie wedge |
| `filled_polygon(dst, path, paint, rule)` | |
| `filled_path(dst, shape, paint, rule)` | a [geometry](#4.4), or any [edge source](edges.md) |

```cpp
using ink = color<rgb_pixel<16>>;
draw::filled_ellipse(dst, srect16(spoint16(60, 60), 40), ink::coral);              // a circle, by center and radius
draw::filled_arc(dst, srect16(120, 20, 199, 99), ink::gold, -90, 30);              // from the top, a third of the way around
draw::filled_rounded_rectangle(dst, srect16(220, 20, 299, 99), ink::plum, ssize16(30, 10));
```

**Angles** are in degrees, start at east (3 o'clock), and go clockwise. Draws go from the start angle to the end angle; if that's 0 or less nothing is drawn, and 360 or more is the whole ellipse. Fractions are fine.

**The fill rule** decides what's inside a shape that crosses itself. `fill_rule::non_zero` is the default. With `fill_rule::even_odd`, places covered twice are holes.

<a name="4.3"></a>

## 4.3 Strokes

Leave `filled_` off and you get the outline, at any width:

| draw | its own arguments |
| --- | --- |
| `line(dst, line, paint, width, cap)` | the line is a rectangle's two corners |
| `polyline(dst, path, paint, width, cap, join, miter_limit)` | open |
| `polygon(dst, path, paint, width, join, miter_limit)` | closed |
| `rectangle(dst, bounds, paint, width, join, miter_limit)` | |
| `rounded_rectangle(dst, bounds, paint, radii, width)` | |
| `ellipse(dst, bounds, paint, width)` | |
| `arc(dst, bounds, paint, start_angle, end_angle, width, cap)` | |
| `path(dst, geometry, paint, width, cap, join, miter_limit)` | |

The width is 1 unless you give one. A stroke is centered on the shape's line, half of it on each side.

![The three line caps, the three line joins, and dashes](images/strokes.png)

Each of them also takes a `stroke_style` where the width would go. That holds the width, cap, join and miter limit together, and it's how you get dashes:

```cpp
using ink = color<rgb_pixel<16>>;
draw::line(dst, srect16(20, 20, 299, 20), ink::white, 6, line_cap::round);

static const int16_t dashes[] = {12, 6}; // 12 on, 6 off. It's held by reference, so it has to outlive the draw
const stroke_style marching = stroke_style(3, line_cap::butt, line_join::round).dashed(dashes);
draw::rounded_rectangle(dst, srect16(40, 40, 199, 139), ink::yellow, 16, marching);

// the third argument to dashed() is where in the pattern to start: change it to make the dashes crawl
draw::rectangle(dst, srect16(220, 40, 299, 139), ink::yellow, stroke_style(2).dashed(dashes, 2, 9));
```

Dashes of length 0 with round caps make dots.

<a name="4.4"></a>

## 4.4 Geometry

A `geometry` is a shape of any kind, recorded as commands: moves, lines, curves, arcs, and whole basic shapes. The commands are SVG's, so what you'd write in a path's `d` attribute goes across one for one.

```cpp
geometry heart(default_allocator());
heart.move_to(44, 80);                       // M 44 80
heart.cubic_to(-30, 30, 14, -20, 44, 18);    // C -30 30, 14 -20, 44 18
heart.cubic_to(74, -20, 118, 30, 44, 80);
heart.close();                               // Z

using ink = color<rgb_pixel<16>>;
draw::filled_path(dst, heart, ink::crimson);
draw::path(dst, heart, ink::white, 3, line_cap::round, line_join::round);
```

| | |
| --- | --- |
| lines | `move_to`, `line_to`, `horizontal_line_to`, `vertical_line_to`, `close` |
| curves | `quad_to`, `smooth_quad_to`, `cubic_to`, `smooth_cubic_to`, `arc_to` |
| shapes | `rectangle`, `ellipse`, `circle`, `line`, `polyline`, `polygon` |

- Each path command takes a last argument that's `true` unless you say otherwise. `false` makes its coordinates relative to where the last one ended, like SVG's lowercase letters.
- Coordinates are [corners, not pixels](positioning.md#3.5).
- Memory is a buffer, an allocator, or a buffer first and then an allocator. A command that doesn't fit returns `gfx_result::out_of_memory` and leaves the geometry as it was. `clear()` empties it for reuse.
- `geometry` keeps coordinates in 24.8 fixed point. `geometry16` takes half the memory, for shapes within 2047 pixels. `geometryr` is in floats.

Only the commands are kept. Curves are cut into lines as the shape is drawn, finely enough for the size it comes out at. [Section 8](edges.md) is about how, and about keeping the lines when it's worth it.

<a name="4.5"></a>

## 4.5 Paints

Wherever an anti-aliased draw takes a color, it takes a paint.

![A linear, radial and conic gradient, a texture, and the four ways to spread](images/paints.png)

### Gradients

A gradient runs through an array of stops, each a position from 0 to 1 and a color. The stops are held by reference, so keep them around:

```cpp
using ink = color<rgb_pixel<24>>;
static const gradient_stop<rgb_pixel<24>> stops[] = {{0.0f, ink::royal_blue}, {0.5f, ink::khaki}, {1.0f, ink::crimson}};

const srect16 r(20, 20, 139, 99);
draw::filled_rectangle(dst, r, linear_gradient(r, stops));                                        // from one corner to the other
draw::filled_ellipse(dst, r.offset(140, 0), radial_gradient(spoint16(220, 60), 60, stops));       // a center and a radius
draw::arc(dst, srect16(100, 120, 199, 219), conic_gradient(spoint16(150, 170), 135, stops), 135, 405, 14); // a sweep, for gauges
```

`radial_gradient` also has SVG's full form, with a focal point. Colors with alpha work, so a gradient can fade to nothing.

`spread_method` says what happens past the ends: `pad` carries the end color on, `repeat` starts over, `reflect` goes back and forth, and `none` draws nothing.

**A paint's coordinates are the shape's**, not relative to it. Two shapes drawn with one gradient share it, as if they were cut from the same sheet.

### Textures

Any draw source can be a paint. A `texture` places it:

```cpp
const srect16 r(20, 20, 179, 119);
draw::filled_rounded_rectangle(dst, r, texture(photo, r.top_left()), 16);                  // tiled from the corner
draw::filled_ellipse(dst, r, texture(photo, photo.bounds(), r));                           // stretched to fit
draw::filled_rectangle(dst, r, texture(photo, matrix::create_rotate(30).scale(0.5f, 0.5f))); // turned and tiled
```

After the placement come the spread, how it's [resampled](transforms.md#6.5), and an opacity from 0 to 255. Passing a bitmap itself as the paint is a texture tiled from (0, 0).

### Choosing at run time

Each kind of paint is a type of its own. `any_paint` holds whichever you put in it, with no heap:

```cpp
using color_t = rgba_pixel<32>;
static const gradient_stop<color_t> stops[] = {{0.0f, color<color_t>::white}, {1.0f, color<color_t>::black}};
const bool fancy = true;
any_paint<color_t> paint = color<color_t>::gray;
if (fancy) paint = linear_gradient(rect16(0, 0, 0, 100), stops);
draw::filled_rectangle(dst, srect16(0, 0, 99, 99), paint);
```

<a name="4.6"></a>

## 4.6 Copying

`draw::copy()` puts pixels from any draw source onto any destination. It converts formats, blends if the source has alpha, and takes the fastest way the two types allow.

```cpp
draw::copy(dst, spoint16(10, 10), photo);                                 // all of it
draw::copy(dst, spoint16(90, 10), photo, rect16(8, 8, 39, 39));           // part of it
draw::copy(dst, spoint16(150, 10), photo, copy_mode::blend, 128);         // at half opacity
draw::copy(dst, spoint16(0, 0), photo, copy_mode::blend,                  // stretched to a rectangle
           matrix::create_fit_to(ssize16(photo.dimensions()), srect16(10, 80, 169, 199)));
draw::copy(dst, spoint16(190, 80), photo, copy_mode::blend,               // cut to a shape
           clip_to(ellipse_edges(srect16(190, 80, 253, 127))));
```

- Every copy has its arguments in the same order: `copy(dst, location, source, source_rect, mode, opacity, transform, resample, ...)`, then a clip, or a cache and a clip. `source_rect`, `opacity` and the transform can each be left out. `dither(source)` goes wherever a source does.
- `copy_mode::blend` is the default. `copy_mode::replace` writes the source's pixels as they are, alpha included: for putting back something you saved, say.
- Source and destination can be the same bitmap, and can overlap. That's how you scroll.
- With a transform, a third choice is how to [resample](transforms.md#6.5).
- A bitmap with alpha does what sprites are for: `rgba_pixel<32>`, or anything smaller that has an alpha channel.

<a name="4.7"></a>

## 4.7 Icons

An icon is a picture made of alpha alone. It says how opaque each pixel is, and you supply the color when you draw. An 8-bit icon is an `alpha_pixel<8>` bitmap; 1, 2 and 4 bits work as well.

![An icon in a color, turned, in a gradient, rotated, and inverted](images/icons.png)

```cpp
static static_bitmap<alpha_pixel<4>, 32, 32> dot; // draw one with any draw
draw::filled_ellipse(dot, srect16(2, 2, 29, 29), alpha_pixel<4>(15));

using ink = color<rgb_pixel<16>>;
draw::icon(dst, spoint16(10, 10), dot, ink::orange);
draw::icon(dst, spoint16(50, 10), dot, ink::orange, matrix::create_scale(1.5f, 1.5f));
draw::fast_icon(dst, spoint16(120, 10), dot, ink::orange, rotation::rotate90);
```

`draw::icon()` takes any paint and transform. `draw::fast_icon()` takes one color, whole pixels, and [quarter turns](transforms.md#6.6).

<a name="4.8"></a>

## 4.8 Text and images

These have pages of their own, but they're draws like the rest and take the same paints, transforms, caches and clips:

```cpp
const default_text_layout centered(text_justify::center);
draw::text(dst, srect16(0, 0, 319, 99), text_info("Hello", face, 60), centered, color<rgb_pixel<16>>::white);

file_stream file("photo.jpg");
any_image picture;
if (image::open(file, &picture) == gfx_result::success) {
    draw::image(dst, spoint16(0, 100), picture, matrix::create_scale(0.4f, 0.4f));
}
```

See [Fonts and text](fonts.md) and [Images](images.md).

<a name="4.9"></a>

## 4.9 Shadows

`draw::shadow()` draws the soft shadow of a shape. It's a draw of its own: put it down first, then the shape on top.

![Shadows with different blurs, a spread, an inset one, and the shadow of a heart](images/shadows.png)

```cpp
const srect16 card(40, 40, 199, 139);
const rgba_pixel<32> shade(0, 0, 0, 110);          // its alpha is how strong the shadow is
const shadow_style soft({0, 4}, 16);               // moved down 4, with a blur of 16

draw::shadow(dst, card, shade, 12, soft);          // 12: the corners' radius
draw::filled_rounded_rectangle(dst, card, color<rgb_pixel<16>>::white, 12);

// an inset one goes on after the shape
draw::shadow(dst, card, shade, 12, soft.as_inset());

// what to redraw when it changes
srect16 dirty;
if (shadow_dirty_rect(card, soft, &dirty)) {
    // ...
}
```

The numbers mean what they do in CSS's `box-shadow`: offset, blur and spread. `shadow_style::like_lvgl()` takes LVGL's instead.

It takes any shape: a rectangle, a rounded one, or an [edge source](edges.md) such as `ellipse_edges`, a geometry or text. Rectangles and ellipses are the fast ones, and the only ones that take a spread. For a translucent shape, set the style's `edge` to `shadow_edge::cutout`, so that the shadow stops where the shape starts.

<a name="4.10"></a>

## 4.10 Dithering

When a destination has few colors, `dither()` mixes the ones it has to suggest the ones it hasn't. Wrap it around any paint, or a source for `copy()`, or an [image](images.md):

![A photo in EGA's colors and in black and white: nearest color, ordered dithering, and Floyd-Steinberg](images/dithering.png)

```cpp
static static_bitmap<gsc_pixel<1>, 200, 100> panel;
static const gradient_stop<gsc_pixel<8>> fade[] = {{0, gsc_pixel<8>(0)}, {1, gsc_pixel<8>(255)}};

draw::filled_rectangle(panel, srect16(0, 0, 199, 49), dither(linear_gradient(rect16(0, 0, 200, 0), fade)));
draw::copy(panel, spoint16(0, 50), dither(photo));
draw::copy(panel, spoint16(100, 50), dither<dither_mode::floyd_steinberg>(photo), cache);
```

| | |
| --- | --- |
| `dither_mode::bayer` | An ordered pattern, and the default. The pattern is fixed to the destination, so parts redrawn on their own always match. The one for user interfaces. |
| `dither_mode::floyd_steinberg` | Error diffusion: more detail, for a picture drawn in one go. Draw it in pieces and the seams show. It needs memory for a row, from a cache or the heap. |

For small text on a 1-bit panel, `dither(paint, dither_edges::threshold)` keeps edges crisp. Where the destination already has 8 bits to a channel, `dither()` does nothing and costs nothing.

[→ Fast drawing](fast_drawing.md)

[← Positioning](positioning.md)
