#### [← Back to index](index.md)

<a name="5"></a>

# 5. Fast drawing

![The same shapes drawn by the fast_ draws and by the anti-aliased ones, enlarged](images/fast_and_smooth.png)

<a name="5.1"></a>

## 5.1 What the fast_ draws are

The draws whose names start with `fast_` don't use the [rasterizer](edges.md#8.2). There's no coverage to work out and no edges to sort. They work out runs of pixels with integer math and write them straight to the destination.

What they give up for that:

- **One color.** Any pixel type, with or without alpha, but no gradients or textures.
- **Whole pixels.** Integer coordinates, and lines one pixel wide.
- **Hard edges.** Shapes aren't anti-aliased. (`fast_icon`, `fast_text` and `fast_image` do blend: their smoothness is in the glyphs and pictures themselves.)
- **No matrix.** Text, icons and images can still be [turned by quarter turns](transforms.md#6.6).
- **Clips are rectangles.** There are no [clip shapes](clipping.md#7.2).

What you get:

- **No memory.** The shapes never allocate, and take no cache.
- **Little flash.** A program that only uses these doesn't link the rasterizer.
- **Speed.** Opaque fills on a bitmap are about as quick as writing the memory.
- **They work well on targets that can't be read**, as nothing but alpha needs what's underneath.

They're in `gfx_draw_fast.hpp`, which you can include without the rest.

<a name="5.2"></a>

## 5.2 Shapes

| draw | its own arguments |
| --- | --- |
| `fast_point(dst, location, color)` | |
| `fast_line(dst, line, color)` | the line is a rectangle's two corners, both drawn |
| `fast_rectangle`, `fast_filled_rectangle(dst, bounds, color)` | |
| `fast_ellipse`, `fast_filled_ellipse(dst, bounds, color)` | |
| `fast_arc`, `fast_filled_arc(dst, bounds, color, start_angle, end_angle)` | degrees, clockwise from east |
| `fast_rounded_rectangle`, `fast_filled_rounded_rectangle(dst, bounds, color, radii)` | |
| `fast_polyline`, `fast_polygon(dst, path, color)` | |
| `fast_filled_polygon(dst, path, color, rule)` | |

All of them end with an optional clip rectangle.

**They take what the anti-aliased draws take:** points, rectangles, paths and clips of any coordinate type, one radius or a size, and any angle. So `fast_` can be added to a draw or taken away, and the rest of the call stays as it is. These work in whole pixels and whole degrees, so a fraction goes to the nearest one.

```cpp
using ink = color<rgb_pixel<16>>;
draw::fast_filled_rectangle(dst, dst.bounds(), ink::black);

const srect16 meter(20, 20, 219, 39);
draw::fast_rectangle(dst, meter, ink::gray);
draw::fast_filled_rectangle(dst, srect16(22, 22, 150, 37), ink::lime_green);

draw::fast_filled_ellipse(dst, srect16(240, 20, 259, 39), ink::red);
draw::fast_line(dst, srect16(20, 60, 299, 60), ink::dim_gray);

static const int16_t samples[] = {80, 95, 70, 110, 100, 130, 90, 85};
spoint16 points[8];
for (int16_t i = 0; i < 8; ++i) points[i] = spoint16(20 + i * 40, samples[i]);
draw::fast_polyline(dst, points, ink::cyan, meter.offset(0, 60).inflate(80, 40)); // with a clip
```

A color with alpha blends. Every pixel of a shape is written once, corners and joints included, so a translucent outline is even all the way around:

```cpp
draw::fast_rounded_rectangle(dst, srect16(20, 20, 119, 79), rgba_pixel<32>(255, 255, 255, 128), 10);
```

Shapes can be partly or wholly off the destination. What's outside is skipped.

<a name="5.3"></a>

## 5.3 Icons, text and images

```cpp
using ink = color<rgb_pixel<16>>;
static static_bitmap<alpha_pixel<8>, 24, 24> dot;
draw::filled_ellipse(dot, srect16(dot.bounds()), alpha_pixel<8>(255));

// an alpha map in a color
draw::fast_icon(dst, spoint16(10, 10), dot, ink::orange);

// text, with the glyphs kept between draws
draw::fast_text(dst, srect16(40, 10, 319, 40), text_info("Ready", face, 24), ink::white, glyphs);

// an image at a scale
file_stream file("sprite.png");
png_image_decoder png(file);
if (png.initialize() == gfx_result::success) {
    draw::fast_image(dst, spoint16(10, 60), raster_image(png), 0.5f, rotation::rotate90);
}
```

- **`fast_icon`** is described [with icons](drawing.md#4.7).
- **`fast_text`** draws glyphs as little pictures at whole pixels. It's the way to do text in a user interface. Text that doesn't fit its rectangle is cut off at it. See [section 10.4](fonts.md#10.4).
- **`fast_image`** draws an image at any scale, resizing as it decodes. See [section 9.3](images.md#9.3).

A vector font or a vector image is made of outlines, so for those two the rasterizer comes along after all.

<a name="5.4"></a>

## 5.4 Which to use

Use `fast_` for whatever comes out the same either way: filled rectangles, level and upright one pixel lines, copies, and text in a user interface. Use the others for curves, slanted lines, thick lines, and anything with a gradient. The two agree on which pixels a shape covers, so you can swap one for the other without moving anything.

The one to watch for is the plainest. `filled_rectangle()` at whole pixels in one color looks exactly like `fast_filled_rectangle()`, but goes through the rasterizer to get there, and takes several times as long. Clear backgrounds with the `fast_` one.

[→ Transformations](transforms.md)

[← Drawing](drawing.md)
