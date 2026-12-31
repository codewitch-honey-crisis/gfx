#### [← Back to index](index.md)

<a name="7"></a>

# 7. Clip regions

![A photo clipped to a rectangle, a rounded rectangle, a star, text, and a rotated ellipse](images/clips.png)

A clip limits a draw to part of the destination. It's the last argument of the draw, and applies to that draw alone. Leave it off and the whole destination is fair game: nothing is ever drawn outside a target, clip or no clip.

<a name="7.1"></a>

## 7.1 Clipping to a rectangle

Pass a rectangle of any coordinate type. It's in the destination's coordinates, and both corners are inside it. It cuts at whole pixels, so a fraction goes to the nearest one: for a smooth edge, use a [clip shape](#7.2). Every draw takes one:

```cpp
using ink = color<rgb_pixel<16>>;
const srect16 view(40, 40, 159, 119);
draw::fast_filled_ellipse(dst, srect16(20, 20, 119, 119), ink::teal, view);
draw::ellipse(dst, srect16(80, 60, 199, 159), ink::white, 6, view);
draw::text(dst, srect16(40, 40, 400, 80), text_info("A long line of text", face, 28), default_text_layout(), ink::gold, view);
```

It costs nothing, and usually saves: rows and pieces of a shape outside it are skipped, text lines out of view aren't laid out glyph by glyph, and an image isn't decoded past the last row that shows. **When you redraw part of a screen, pass that part as the clip**, rather than drawing everything and copying less.

The clip is taken by reference, so there's no null to pass. For a clip that's optional at run time, use one the size of the destination, `dst.bounds()`.

<a name="7.2"></a>

## 7.2 Clipping to a shape

The anti-aliased draws also take a shape. `clip_to()` makes one from any [edge source](edges.md):

```cpp
// a photo with round corners
const srect16 r(20, 20, 83, 67);
draw::copy(dst, r.top_left(), photo, copy_mode::blend, clip_to(rounded_rectangle_edges(r, 12)));

// stripes inside a circle
const auto porthole = clip_to(ellipse_edges(srect16(120, 20, 219, 119)));
for (int16_t y = 20; y < 120; y += 16) {
    draw::filled_rectangle(dst, srect16(120, y, 219, y + 7), color<rgb_pixel<16>>::light_sky_blue, porthole);
}
```

The edge is smooth, like SVG's `clip-path`: at the boundary, what's drawn is blended by how much of each pixel the clip covers. What you can clip to:

| | |
| --- | --- |
| `ellipse_edges(bounds)` | an ellipse |
| `arc_edges(bounds, start, end)` | a pie wedge |
| `rounded_rectangle_edges(bounds, radii)` | |
| a path, such as `const_spath16(points)` | a polygon |
| a `geometry` | any shape with curves |
| `text_edges(bounds, info, layout)` | [text](fonts.md#10.7) in a vector font |
| `stroke(geometry, style)` | the outline of a shape rather than its inside |
| an `edge_list` | [lines you've kept](edges.md#8.4) |

```cpp
static const spoint16 kite[] = {{230, 20}, {290, 100}, {230, 220}, {170, 100}};
geometry ring(default_allocator());
ring.circle(80, 120, 60);
ring.circle(80, 120, 25);

using ink = color<rgb_pixel<16>>;
draw::filled_rectangle(dst, dst.bounds(), ink::indigo, clip_to(const_spath16(kite)));
draw::filled_rectangle(dst, dst.bounds(), ink::coral, clip_to(ring, fill_rule::even_odd)); // with its hole
```

`clip_to()` takes a [fill rule](drawing.md#4.2), and after that a rectangle to clip to as well as the shape: `clip_to(shape, fill_rule::non_zero, dirty)`.

If the shape couldn't be made, as with `text_edges` in a font that isn't initialized, nothing is drawn, and the draw returns the shape's `status()`. An `edge_list` can't say: check what its `flatten()` returned. A shape with nothing in it isn't an error.

The shape is copied into the clip, but not what it points to. A path's points, a geometry and an `edge_list` have to outlive it.

A clip shape is worked out again for every draw it's used in. That's little for an ellipse. For a long path or text that many draws share, [flatten it](edges.md#8.4) first. Or draw everything to a bitmap without the clip, and copy that through it once, which also avoids blending the edge many times over.

<a name="7.3"></a>

## 7.3 Clips and transforms

A draw's matrix moves what's drawn and leaves the clip alone. So a shape can turn behind a window that stays still:

```cpp
const auto window = clip_to(rounded_rectangle_edges(srect16(60, 60, 179, 179), 20));
draw::filled_rectangle(dst, srect16(110, 20, 129, 219), color<rgb_pixel<16>>::orange,
                       matrix::create_rotate(30, spoint16(120, 120)), window);
```

To move the clip, transform its shape. Use the same matrix for both and they move together:

```cpp
const matrix m = matrix::create_rotate(-20, spoint16(160, 120));
const auto turned = clip_to(transform(rounded_rectangle_edges(srect16(120, 90, 199, 149), 10), m));
draw::copy(dst, spoint16(128, 96), photo, copy_mode::blend, m, resample_mode::automatic, turned);
```

<a name="7.4"></a>

## 7.4 Clip or surface?

A [surface](draw_targets.md#2.4) limits drawing to a rectangle too. The difference is the coordinates:

- With a **clip**, (0, 0) is still the destination's corner. Use one to redraw part of something.
- With a **surface**, (0, 0) is the rectangle's corner, and the code drawing to it doesn't have to know where it is. Use one for a control or a window, and pass it around as a target.

They work together. A clip passed with a surface is in the surface's coordinates.

A surface can also [carry a clip of its own](draw_targets.md#2.4). That one is given when the surface is made, is in the target's coordinates, and applies to every draw on it. Use it when it isn't the drawing code's business where to stop, such as for a control inside a panel. Every draw is limited to it, the `fast_` ones too, along with any clip that's passed to the draw.

[→ Edges and flattening](edges.md)

[← Transformations](transforms.md)
