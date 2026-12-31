#### [← Back to index](index.md)

<a name="3"></a>

# 3. Positioning

Points, sizes, rectangles and paths say where things go. They're templates over their coordinate type, with aliases for the useful ones:

| | signed 16-bit | unsigned 16-bit | signed 32-bit | real |
| --- | --- | --- | --- | --- |
| point | `spoint16` | `point16` | `spoint32` | `pointr` |
| size | `ssize16` | `size16` | `ssize32` | `sizer` |
| rectangle | `srect16` | `rect16` | `srect32` | `rectr` |
| path | `spath16` | `path16` | `spath32` | `pathr` |
| read-only path | `const_spath16` | `const_path16` | `const_spath32` | `const_pathr` |

"Real" is `float`, and an `r` on the end of a name in GFX always means that.

Signed ones are the usual choice for drawing, since a shape can start off the edge. A target's own dimensions are unsigned. **Every draw takes any of them, for any point, rectangle, path or clip**, so `bmp.bounds()` can be passed as it is. To convert one yourself, use a cast: `(srect16)bmp.bounds()`.

As with [pixels](pixels.md#1.2), a plain verb returns a changed copy and an `_in_place` one changes the object.

<a name="3.1"></a>

## 3.1 Points and sizes

```cpp
spoint16 pt(5, 7);
pt = pt.offset(-5, 3);        // (0, 10)
pt.offset_in_place(1, 1);     // (1, 11)

size16 sz(320, 240);
rect16 r = sz.bounds();       // (0, 0) to (319, 239)
size16 turned = sz.flip();    // 240x320
```

<a name="3.2"></a>

## 3.2 Rectangles

A rectangle is two corners, and **both are inside it**. `srect16(0, 0, 9, 9)` is 10 pixels wide.

```cpp
srect16 a(10, 10, 109, 59);                       // corners
srect16 b(spoint16(10, 10), ssize16(100, 50));    // the same, as a location and a size
srect16 circle(spoint16(60, 60), 20);             // a square of 40 around a center

const srect16 screen(dst.bounds());
srect16 mid = a.center(screen);                   // moved to the middle
srect16 inner = mid.inflate(-4, -4);              // 4 smaller on every side
srect16 below = inner.offset(0, 60);
srect16 seen = below.crop(screen);                // the part on the screen
bool overlap = inner.intersects(below);
bool hit = inner.intersects(spoint16(160, 120));  // is a point in it?
bool holds = mid.contains(inner);
srect16 both = inner.merge(below);                // the smallest around the two
```

`split()` gives you the pieces left when one rectangle is cut out of another, which is useful for working out what to redraw.

Corners can be in either order. That's how a rectangle doubles as a line: `draw::line(dst, srect16(0, 100, 50, 0), ...)` runs up and to the right. `normalize()` puts them in order.

<a name="3.3"></a>

## 3.3 Paths

A path is a view of an array of points: a pointer and a count. It doesn't copy or own them, so the array has to outlive it. Most draws take the array itself:

```cpp
static const spoint16 triangle[] = {{160, 40}, {240, 180}, {80, 180}};
draw::filled_polygon(dst, triangle, color<rgb_pixel<16>>::sea_green);

const_spath16 path(triangle);
srect16 around = path.bounds();
bool inside = path.intersects(spoint16(160, 100), true); // true: as a filled polygon
```

As a path is a view, there are no copies to return, and everything that changes one ends in `_in_place`:
```cpp
spoint16 points[] = {{0, 0}, {40, 0}, {20, 30}};
spath16 path(points);
path.offset_in_place(100, 50); // moves the points in the array
```

You can go over a path, as you can [anything else like it](draw_targets.md#2.3.1). One in flash gives you copies of its points, and any other the points themselves:
```cpp
static const spoint16 points[] = {{0, 0}, {40, 0}, {20, 30}};
int lowest = 0;
for (const spoint16& p : const_spath16(points)) lowest = p.y > lowest ? p.y : lowest;
```

For shapes with curves, see [geometry](drawing.md#4.4).

<a name="3.4"></a>

## 3.4 Fractions of a pixel

The [anti-aliased draws](drawing.md) place things more finely than a pixel. Rather than have a version of each for every number type, they take small types that convert from anything:

| parameter type | takes | held as |
| --- | --- | --- |
| `coord` | a width, a radius, a position | 24.8 fixed point |
| `coord_point`, `coord_rect`, `coord_path` | any point, rectangle or path | 24.8 |
| `pixel_point`, `pixel_rect` | any point or rectangle, for what works in whole pixels: the `fast_` draws, text and clips | whole pixels: the nearest |
| `source_area` | any rectangle, for the part of a source to copy. It can go past the source's edges | whole pixels: the nearest |
| `scalar_rect` | any rectangle, for the two ends of a `linear_gradient` | 16.16 |
| `corner_radii` | one radius, or a size with two | 24.8 |
| `scalar`, `scalar_point` | matrix terms, scales, gradient points | 16.16 |
| `angle` | degrees, clockwise from east (3 o'clock) | 16.16 |

You don't need to name them. Pass an integer, a `float`, or a fixed-point number, and it converts:

```cpp
using ink = color<rgb_pixel<16>>;
draw::line(dst, srect16(10, 10, 200, 60), ink::white, 3);             // integers
draw::line(dst, rectr(10, 30.5f, 200, 80.25f), ink::white, 2.5f);     // floats
draw::arc(dst, srect16(40, 100, 119, 179), ink::orange, 0, 112.5f, 6);

const fixed24_8 width = fixed24_8(5) / fixed24_8(2);                  // 2.5, with no floating point
draw::line(dst, srect16(10, 50, 200, 100), ink::white, width);
```

Floats are only a way to write the number. They're converted once, and the drawing itself is integer math. On a chip with no FPU, integers and `fixed24_8` avoid them altogether, and [GFX_NO_FLOATING_POINT](configuration.md) makes sure of it.

The `fast_` draws and clip rectangles take whole numbers only.

<a name="3.5"></a>

## 3.5 Pixels and corners

There are two ways to read a coordinate, and GFX uses both. It's worth knowing which is which.

**Rectangles name pixels.** `(x1, y1)` and `(x2, y2)` are pixels that are both in the shape. So a filled `srect16(10, 10, 19, 19)` covers ten pixels each way. This goes for every draw that takes a rectangle, and for the lines of `polyline()` and `polygon()`, which run through the centers of the pixels they name. The anti-aliased draws land on the same pixels as their `fast_` twins, with smoother edges. A fraction moves an edge by that much.

A line's ends are the one surprise. `draw::line()` runs from the center of the first pixel to the center of the last, so with the default `line_cap::butt` it covers half of each. `line_cap::square` covers them wholly, as `fast_line()` does.

**Geometry names corners.** In a [`geometry`](drawing.md#4.4), and for the points of `filled_polygon()`, coordinates are the lines between pixels, as in SVG. A square from (10, 10) to (20, 20) covers pixels 10 to 19.

```cpp
using ink = color<rgb_pixel<16>>;
// these two cover the same 10x10 pixels
draw::filled_rectangle(dst, srect16(10, 10, 19, 19), ink::red);
geometry square(default_allocator());
square.rectangle(10, 10, 10, 10); // x, y, width, height
draw::filled_path(dst, square, ink::red);
```

[→ Drawing](drawing.md)

[← Draw targets](draw_targets.md)
