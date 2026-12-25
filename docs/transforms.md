#### [← Back to index](index.md)

<a name="6"></a>

# 6. Transformations

![A card drawn as it is, rotated, scaled, skewed, and scaled and rotated](images/transforms.png)

A transform moves, scales, rotates or skews what you draw. It isn't a setting on the target: you pass a matrix to the draw that needs one, and nothing carries over to the next.

What's drawn is the transformed *shape*. It isn't a picture that's been rotated, so edges are as sharp at 37 degrees as they are upright.

<a name="6.1"></a>

## 6.1 matrix and matrixr

| | numbers | angles |
| --- | --- | --- |
| `matrix` | 16.16 fixed point | degrees |
| `matrixr` | `float` | **radians** |

They have the same functions, and every draw that takes one takes the other. `matrix` is the usual choice. It never touches floating point, though you can write its arguments as floats.

```cpp
matrix a = matrix::create_translate(40, 20);
matrix b = matrix::create_scale(1.5f, 1.5f);
matrix c = matrix::create_rotate(30);                       // about (0, 0), clockwise
matrix d = matrix::create_rotate(30, spoint16(160, 120));   // about a point
matrix e = matrix::create_skew_x(-15);                      // leaning, like italics
```

Six numbers make up a matrix. It maps a point with `x' = a*x + c*y + e` and `y' = b*x + d*y + f`, the same as SVG and the HTML canvas, and there's a constructor for them:
```cpp
matrix mirror(-1, 0, 0, 1, 320, 0); // flips a 320 pixel wide picture left to right

spoint16 where;
mirror.map_point(spoint16(20, 50), &where); // (300, 50)

matrix undo;
if (matrix::invert(mirror, &undo)) {
    // undo takes a point on the screen back to the picture: for hit testing
}
```

`matrix::identity` is a type of its own. A draw that's given it is compiled as one with no transform at all, so in a template you can pass it at no cost.

<a name="6.2"></a>

## 6.2 Drawing through a transform

The matrix goes after the shape's own arguments, and before the cache and the clip:

```cpp
using ink = color<rgb_pixel<16>>;
const srect16 r(110, 80, 209, 159);
const matrix tilt = matrix::create_rotate(-12, spoint16(160, 120));

draw::filled_rounded_rectangle(dst, r, ink::steel_blue, 10, tilt);
draw::rounded_rectangle(dst, r, ink::white, 10, 2, tilt);
draw::text(dst, r, text_info("Tilt", face, 40), default_text_layout(text_justify::center), ink::white, tilt);
draw::copy(dst, spoint16(10, 10), photo, copy_mode::blend, tilt);
```

In C++ you can't skip an argument, so give the ones that come before it. For a `polyline`, that's the width, cap, join and miter limit; a `stroke_style` stands in for all four.

For an [edge source](edges.md), there's a function: `transform(shape, m)` gives you a new edge source, moved. It stores nothing, and it's how you transform something that isn't being drawn directly, such as a [clip](clipping.md#7.3) or a shadow's shape.

```cpp
const auto leaf = transform(ellipse_edges(srect16(0, 0, 99, 39)), matrix::create_rotate(-30).translate(20, 100));
draw::shadow(dst, leaf, rgba_pixel<32>(0, 0, 0, 120), shadow_style({2, 3}, 6));
draw::rasterize(dst, leaf, color<rgb_pixel<16>>::olive_drab);
```

<a name="6.3"></a>

## 6.3 Combining transforms

**`A * B` is A first, then B.** Read a chain from left to right:

```cpp
// scale a 100x100 shape about its own center (50, 50), rotate it, and put it at (160, 120)
const matrix m = matrix::create_translate(-50, -50)
               * matrix::create_scale(1.2f, 0.8f)
               * matrix::create_rotate(20)
               * matrix::create_translate(160, 120);
draw::filled_rounded_rectangle(dst, srect16(0, 0, 99, 99), color<rgb_pixel<16>>::salmon, 12, m);
```

Order matters: scaling and rotation happen about (0, 0), so moving first is different from moving after. Center on the origin, transform, move into place.

**The member functions work the other way.** `m.rotate(20)` is the rotation *first* and then `m`, which suits working from the outside in, as with a scene of nested parts. Each part starts from the one it's attached to:

```cpp
using ink = color<rgb_pixel<16>>;
const matrix body = matrix::create_translate(160, 200);
const matrix arm = body.rotate(-60);                       // turned, and then attached to the body
const matrix hand = arm.translate(90, 0).rotate(35);       // at the end of the arm

draw::filled_ellipse(dst, srect16(spoint16(0, 0), 20), ink::gray, body);
draw::line(dst, srect16(0, 0, 90, 0), ink::silver, 12, line_cap::round, arm);
draw::line(dst, srect16(0, 0, 40, 0), ink::gold, 8, line_cap::round, hand);
```

The functions return copies. `rotate_in_place()` and the like change the matrix.

<a name="6.4"></a>

## 6.4 What moves and what doesn't

- **The shape moves**, with its stroke. A scale widens a line, and an uneven one makes a pen that's wider one way than the other, as in SVG.
- **The paint moves with it.** A gradient stays where it was on the shape. A paint can have a matrix of its own as well, which applies first: `gradient.transformed(m)`, or a texture's placement.
- **The clip stays put.** It's in the destination's coordinates. [Section 7.3](clipping.md#7.3) shows how to move that too.

<a name="6.5"></a>

## 6.5 Fitting and resampling

To fit something of one size to a rectangle:

```cpp
const ssize16 size(photo.dimensions());
const srect16 box(20, 20, 219, 219);
const matrix stretched = matrix::create_fit_to(size, box);        // fills it
const matrix whole = matrix::create_fit_preserve(size, box);      // keeps its proportions, centered
draw::copy(dst, spoint16(0, 0), photo, copy_mode::blend, whole, resample_mode::bilinear);
```

Outlines don't lose anything when they're enlarged, but pixels have to be worked out from their neighbors. `resample_mode` says how:

![A small picture enlarged by nearest, bilinear and bicubic resampling](images/resampling.png)

| | |
| --- | --- |
| `automatic` | Works it out: nothing for moves by whole pixels, bilinear to shrink, bicubic to enlarge. The default. |
| `nearest` | The nearest pixel. Quick, and what you want for pixel art. |
| `bilinear` | Mixes four pixels. |
| `bicubic` | Mixes sixteen: sharper, and slower. |

It applies to textures, `copy()`, `icon()`, [images](images.md) made of pixels, and [raster fonts](fonts.md#10.1).

`copy()` and textures mix the nearest pixels and no more, so shrinking to well under half size skips some and looks rough. Images average everything a pixel covers when they shrink, so when you have the file, draw it at the size you want instead.

<a name="6.6"></a>

## 6.6 Quarter turns

For text, icons and images turned by 90 degrees at a time, you don't need a matrix. `rotation` covers the four ways up, and the four mirrored ones: `none`, `rotate90`, `rotate180`, `rotate270`, `mirror`, `mirror_rotate90` and so on. Turns are clockwise.

```cpp
default_text_layout sideways(text_justify::center);
sideways.turned = rotation::rotate270; // reads upward
draw::fast_text(dst, srect16(0, 0, 29, 239), text_info("Temperature", face, 20), sideways, color<rgb_pixel<16>>::white);
```

Pixels land on pixels, so nothing is resampled and it costs about what upright does. `fast_icon` and `fast_image` take one as an argument. For text it belongs to the [layout](fonts.md#10.5).

[→ Clip regions](clipping.md)

[← Fast drawing](fast_drawing.md)
