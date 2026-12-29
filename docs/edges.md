#### [← Back to index](index.md)

<a name="8"></a>

# 8. Edges and flattening

This section is about what's under the anti-aliased draws. You can draw without any of it. It's here for when you want to clip to unusual shapes, draw your own, or make a complicated one quicker.

<a name="8.1"></a>

## 8.1 Edge sources

The rasterizer understands one thing: straight lines that go around a shape. Anything that can supply them is an **edge source**. All of these are:

| | |
| --- | --- |
| `ellipse_edges`, `arc_edges`, `rounded_rectangle_edges` | the basic shapes |
| `geometry`, `geometry16`, `geometryr` | [recorded shapes](drawing.md#4.4) |
| `text_edges`, `glyph_edges` | [text and glyphs](fonts.md#10.7) in a vector font |
| `stroke(shape, style)` | the outline of a geometry or of text |
| `transform(shape, m)` | any of them, moved |
| `edge_list`, `flattened_edges` | [lines that have been kept](#8.4) |

And these take one:

| | |
| --- | --- |
| `draw::rasterize(dst, shape, paint, rule)` | fills it. This is what the filled draws come down to |
| `draw::filled_path(...)` | the same thing by another name |
| `draw::shadow(dst, shape, paint, style)` | its [shadow](drawing.md#4.9) |
| `clip_to(shape, rule)` | a [clip](clipping.md#7.2) |

So they combine. The outline of some text, turned, filled with a gradient:

```cpp
const text_info info("Edges", face, 70);
const default_text_layout layout(text_justify::center);
static const gradient_stop<rgb_pixel<16>> stops[] = {{0, color<rgb_pixel<16>>::red}, {1, color<rgb_pixel<16>>::yellow}};

const text_edges letters(srect16(dst.bounds()), info, layout);
const auto outline = stroke(letters, stroke_style(3, line_cap::butt, line_join::round));
draw::rasterize(dst, transform(outline, matrix::create_rotate(-10, spoint16(160, 120))),
                linear_gradient(point16(60, 0), point16(260, 0), stops));
```

Nothing there builds a list of points. An edge source works out its lines as the rasterizer asks for them, so a big shape takes no more memory than a small one.

<a name="8.2"></a>

## 8.2 How the rasterizer works

For each pixel a line touches, the rasterizer keeps a **cell** that says how much of the pixel the line leaves covered. Going along a row and adding the cells up gives the coverage of every pixel: 0 outside, 255 inside, and something between at the edges. Pixels wholly inside are filled as runs. Those at the edges are blended.

It keeps those cells in memory: a [draw cache](memory.md#11.2) you pass, memory from an allocator, or a small buffer on the stack. If a shape's cells don't all fit, it's done in bands from the top down, and the edge source is asked for its lines once for each band. **The pixels come out the same however many bands there are.** More memory only means fewer walks around the shape.

That's the reason to care how costly it is to walk one. For an ellipse it's nothing. For a dashed stroke of a long curve, or text whose outlines are read from a file, it can be most of the draw.

<a name="8.3"></a>

## 8.3 Curves and tolerance

Curves become lines that stay within about 1/8 of a pixel of the true curve, which is too little to see. It's measured at the size the shape is *drawn*. If a transform enlarges it, the curves are cut finer to match.

A geometry lets you change it:

```cpp
geometry g(default_allocator());
g.tolerance(0.5f); // up to half a pixel off: fewer lines, a little less round
g.move_to(20, 100);
g.quad_to(160, -40, 300, 100);
draw::path(dst, g, color<rgb_pixel<16>>::white, 2);
```

<a name="8.4"></a>

## 8.4 Flattening

*Flattening* is working out a shape's lines once and keeping them. After that, drawing it is a matter of reading them back: no curves to cut, no joins and caps to build, no font file to read.

It's worth it when both of these are true:

- the shape is **costly to walk**: a wide or dashed stroke, text in a vector font, a long path with a lot of curves;
- it's drawn **more than once**, or in bands, or it's a clip that several draws share.

For a plain fill of a simple path there's little to gain, and for the basic shapes nothing.

### flatten_edges()

An `edge_list` is the memory. `flatten_edges()` fills it, and gives you an edge source that uses it:

```cpp
geometry g(default_allocator());
g.move_to(40, 180);
g.cubic_to(120, -60, 200, 260, 280, 60);

static uint8_t buffer[8192];
edge_list lines(buffer, sizeof(buffer)); // or over an allocator, or both

static const int16_t dashes[] = {14, 8};
const auto track = flatten_edges(stroke(g, stroke_style(6, line_cap::round).dashed(dashes)), lines);

for (int16_t frame = 0; frame < 3; ++frame) {
    draw::fast_filled_rectangle(dst, dst.bounds(), color<rgb_pixel<16>>::black);
    draw::rasterize(dst, track, color<rgb_pixel<16>>::orange);
}
printf("kept: %s, %d bytes\n", track.kept() ? "yes" : "no", int(lines.size_bytes()));
```

It can't fail in a way that matters. **If the lines don't fit, it goes back to the shape for them**, as if it had never been flattened. (A shape that couldn't be made, such as text in a font that isn't initialized, isn't kept, and drawing it returns its `status()`.) `kept()` tells you which happened. A line that carries on from the one before it takes 8 bytes, and any other takes 16.

### Flattening and scale

Lines are cut for a size. Enlarge them and the corners show:

![A curve flattened for its own size and enlarged, flattened for the larger size, and flattened with flatten_edges](images/flattening.png)

So there's a last argument for the largest scale you'll draw at:

```cpp
geometry g(default_allocator());
g.circle(20, 20, 18);
edge_list lines(default_allocator());
const auto shape = flatten_edges(g, lines, 4); // good for up to 4 times the size
for (int16_t i = 1; i <= 4; ++i) {
    draw::rasterize(dst, shape, rgba_pixel<32>(255, 255, 255, 60), fill_rule::non_zero, matrix::create_scale(i, i));
}
```

What `flatten_edges()` returns knows the scale it was cut for. Past it, it goes back to the shape, which is what the picture on the right shows. Moving and rotating don't matter: one flattened shape does for any angle.

### Using an edge_list by itself

An `edge_list` is an edge source too. Fill it with `flatten()`, and the shape it came from can go away:

```cpp
edge_list logo(default_allocator());
{
    geometry g(default_allocator());
    g.circle(60, 60, 50);
    g.circle(60, 60, 30);
    if (logo.flatten(g) != gfx_result::success) return 1; // out_of_memory, if it doesn't fit
} // the geometry is gone. The lines aren't
draw::rasterize(dst, logo, color<rgb_pixel<16>>::gold, fill_rule::even_odd);
draw::filled_rectangle(dst, srect16(0, 60, 319, 239), color<rgb_pixel<16>>::navy, clip_to(logo, fill_rule::even_odd)); // the lower half in blue
```

On its own it has nothing to fall back on. It can run out of memory, and it can't go finer when it's enlarged.

A flattened shape, a clip made from one, and a transform of one all refer to the list. It has to outlive them, and not change while they're in use.

<a name="8.5"></a>

## 8.5 Writing an edge source

When a shape is easier to work out than to record, write a class for it. There are two members to supply. Coordinates are in 24.8 fixed point, so 256 is one pixel, and they're [corners](positioning.md#3.5):

```cpp
// a wave along the bottom of a rectangle
struct wave_edges {
    int16_t width, base, height, phase;
    int32_t y_at(int16_t x) const {
        return base * 256 + math::sin_deg(x * 3 + phase) * height / 128; // sin_deg() is -32767 to 32767
    }
    // the pixels it can touch. false if there's nothing to draw
    bool bounds(srect16* out_bounds) const {
        *out_bounds = srect16(0, base - height - 1, width - 1, base + height * 3);
        return true;
    }
    // every edge, once around. Stop if line() returns false
    template <typename Sink>
    void edges(Sink& sink) const {
        const int32_t bottom = (base + height * 3) * 256, right = width * 256;
        int32_t x0 = 0, y0 = y_at(0);
        for (int16_t x = 8; x <= width; x += 8) {
            if (!sink.line(x0, y0, x * 256, y_at(x))) return;
            x0 = x * 256;
            y0 = y_at(x);
        }
        if (!sink.line(right, y0, right, bottom)) return;
        if (!sink.line(right, bottom, 0, bottom)) return;
        sink.line(0, bottom, 0, y_at(0));
    }
};
// in use:
const wave_edges wave{320, 150, 20, 45};
draw::rasterize(dst, wave, rgba_pixel<32>(40, 120, 220, 160));
// and again, mirrored and a little lower
draw::rasterize(dst, transform(wave, matrix(-1, 0, 0, 1, 320, 12)), rgba_pixel<32>(40, 120, 220, 160), fill_rule::non_zero, cache);
```

Two rules: the lines have to close, ending where they started, and `edges()` has to give the same ones each time it's called. The top of `gfx_draw_raster.hpp` has the rest, including optional members that save the rasterizer some work.

[→ Images](images.md)

[← Clip regions](clipping.md)
