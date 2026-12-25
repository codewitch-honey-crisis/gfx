#### [← Back to index](index.md)

<a name="2"></a>

# 2. Draw targets

A draw target is anything pixels can be drawn to, or read from. A bitmap is one. So is a window onto part of a bitmap, and so is a class you write that sends pixels down a wire.

There's no base class to inherit from. A target is any type with the right members, and GFX checks for them at compile time. What it finds decides how it draws: a target with row memory gets written to directly, and one that only has `point()` gets a pixel at a time. You don't declare capabilities anywhere.

<a name="2.1"></a>

## 2.1 Sources and destinations

- A **draw source** can be read from.
- A **draw destination** can be written to.

Many targets are both, and that matters: **blending has to read what's underneath.** Alpha, and the smooth edges of [anti-aliased](drawing.md) shapes, need a destination that's also a source.

On a destination that can only be written, everything still draws, but there's nothing to blend with. Colors come out solid, and at a shape's edges the pixels it covers at least half of are drawn. When you want smooth output on hardware that can't be read back, draw to a bitmap and send that.

`is_draw_source_v<T>` and `is_draw_destination_v<T>` tell you which a type is.

<a name="2.2"></a>

## 2.2 Bitmaps

A bitmap is a draw target over memory: a size, a pointer, and a pointer to a palette if it's indexed.

**A bitmap doesn't own its memory.** Copying a bitmap copies the reference, not the pixels, and destroying one frees nothing. That's deliberate. Not all memory is equal on small devices, and where a buffer goes (internal RAM, external RAM, memory a DMA controller can reach) is your decision, as is when it's reused.

| type | |
| --- | --- |
| `bitmap<Pixel>` | read and write |
| `const_bitmap<Pixel>` | read only, over an array in flash, say |
| `static_bitmap<Pixel, Width, Height>` | carries its own buffer: no heap. This one *does* copy its pixels |
| `progmem_bitmap<Pixel>` | read only, over [PROGMEM](memory.md#11.4) |

There are three ways to make one. Over a buffer you already have:
```cpp
using bmp_t = bitmap<rgb_pixel<16>>;
constexpr size16 size(64, 32);
static uint8_t buffer[bmp_t::sizeof_buffer(size)];
bmp_t bmp(size, buffer);
```

From an [allocator](memory.md#11.1). Check that it worked, and free it with the same allocator:
```cpp
auto bmp = create_bitmap<rgb_pixel<16>>(size16(64, 32)); // default_allocator() unless you pass one
if (bmp.initialized()) {
    // ...
    free_bitmap(bmp);
}

// the same pixel type and palette as another target
auto like = create_bitmap_from(dst, size16(64, 32));
free_bitmap(like);
```

Or with its size in its type:
```cpp
static static_bitmap<gsc_pixel<4>, 128, 64> oled; // starts zeroed
draw::fast_rectangle(oled, oled.bounds(), gsc_pixel<4>(15));
```

A bitmap over an array of constants:
```cpp
static const uint8_t arrow_bits[] = {0x18, 0x3C, 0x7E, 0xFF, 0x18, 0x18, 0x18, 0x18};
const const_bitmap<alpha_pixel<1>> arrow(size16(8, 8), arrow_bits);
draw::fast_icon(dst, spoint16(10, 10), arrow, color<rgb_pixel<16>>::gold);
```

### Memory layout

Pixels go left to right, then top to bottom. Those that are whole bytes are stored in the [byte order their type says](pixels.md#1.3). Smaller ones are packed from the most significant bit down, and by default a row of them can start partway into a byte.

If something else needs rows to start on a boundary, such as a DMA engine or a Windows DIB, there's a template argument for it:
```cpp
using dib = bitmap<rgb_pixel<24, endian::little>, palette_none<rgb_pixel<24, endian::little>>, 4>; // rows on 4 bytes
static_assert(dib::sizeof_buffer(size16(3, 2)) == 21, "9 bytes, 3 of padding, and 9 more");
```

<a name="2.3"></a>

## 2.3 Reading and writing pixels

For drawing, use [`draw::`](drawing.md). For work on the pixels themselves, bitmaps have these:

```cpp
static static_bitmap<rgb_pixel<16>, 32, 32> bmp;
using ink = color<rgb_pixel<16>>;

bmp.fill(ink::navy);                       // all of it
bmp.fill(rect16(4, 4, 11, 11), ink::red);  // part of it. fill() doesn't blend: it writes
bmp.clear();                               // every bit zero

bmp.point(point16(5, 5), ink::white);      // write one (outside the bitmap is ignored)
auto px = bmp.point(point16(5, 5));        // read one
bmp[point16(6, 5)] = px;                   // the same with no bounds check

for (auto row : bmp.rows()) {              // or go through them
    for (auto&& p : row) p = ink::teal;
}
```

On a bitmap you can write to, `[]` and the loops give you a *reference* to a pixel, so that you can assign through it. To keep a pixel or use its channels, copy it to its own type, `rgb_pixel<16> px = bmp[...]`, and not to `auto`.

<a name="2.3.1"></a>

### Going over things

`pixels()` and `rows()` return *ranges*, and GFX's other views of several things (`array_view`, [paths](positioning.md#3.3), `palette_entries()`) work the same way. They have what you'd expect from the standard library: `begin()`, `end()`, `cbegin()`, `cend()`, `size()`, `empty()`, `front()`, `back()` and `[]`, and types such as `value_type` and `iterator`. They don't need the standard library, but if `<iterator>` is there, its algorithms take them:

```cpp
static static_bitmap<gsc_pixel<8>, 32, 32> bmp;
const auto all = bmp.cpixels();            // read-only
const auto bright = std::count_if(all.begin(), all.end(), [](gsc_pixel<8> p) { return p.channel<0>() > 127; });
if (all.front() == all.back()) bmp.clear();
```

To write an iterator of your own, derive from `random_access_iterator_base`, or from `forward_iterator_base` for something that can only be gone over in order, such as a linked list. You write three small members, and it supplies the operators. `range` makes something to loop over out of two iterators.

### Memory

To get at the memory, `buffer()` and `cbuffer()` give all of it in bytes:
```cpp
const gfx_cbuffer all = dst.cbuffer();
const uint8_t* first = all.cdata;
size_t bytes = all.length;
```

`span(location)` and `cspan(location)` give the pixels from a location to the end of its row. **A span's length is in pixels.** For pixels smaller than a byte, `bit_offset` says where in the first byte they start.

<a name="2.4"></a>

## 2.4 Surfaces

A `surface` is a rectangle of another target that you use as a target itself. Its top left is (0, 0), and nothing drawn through it gets outside it:

```cpp
surface button(dst, srect16(200, 180, 299, 219)); // 100x40
using ink = color<rgb_pixel<16>>;
draw::filled_rounded_rectangle(button, button.bounds(), ink::steel_blue, 8);
draw::text(button, srect16(button.bounds()), text_info("OK", face, 22), default_text_layout(text_justify::center), ink::white);
```

It's a reference and two rectangles, so it costs next to nothing. It has the same fast paths as its target, works at every pixel size, and can be made over another surface. The target has to outlive it.

The rectangle can hang off any side of the target. The parts that land outside are clipped. That makes a surface the way to draw something that's half scrolled off, and it's also how you [draw a screen in strips](#2.6).

### A surface with a clip

![A button inside a panel: whole, scrolled half out without a clip, and the same with one](images/surfaces.png)

A target's edges aren't always where drawing should stop. A button in a scrolled panel should stop at the panel's. For that, give the surface a second rectangle, its clip:

```cpp
using ink = color<rgb_pixel<16>>;
const srect16 panel(40, 40, 199, 139);
draw::fast_filled_rectangle(dst, panel, ink::light_gray);
surface button(dst, srect16(60, 120, 159, 159), panel); // it hangs off the bottom of the panel
draw::filled_rounded_rectangle(button, button.bounds(), ink::steel_blue, 8);
```

The button still draws all of itself from (0, 0), and its `dimensions()` are still 100x40. The part outside the clip is left alone, and skipped early.

**The clip is in the target's coordinates**, as the first rectangle is. So for things inside things, crop as you go down: a child's clip is its parent's clip, cropped to the parent's own rectangle. Every surface is then made over the same target, and is of the same type, however deep it is. (A surface over a surface clips as well, but `surface<surface<...>>` is a new type for each level, and the draws are compiled again for each.)

The clip can also be the part of the screen that's being redrawn. Then nothing outside it can be drawn on by mistake.

`clip()` gives the clip and sets it. `visible_bounds()` is the part of the surface that can be drawn on, in the surface's coordinates.

<a name="2.5"></a>

## 2.5 Custom draw targets

To draw to something that isn't a bitmap, write a class with these members:

| member | needed |
| --- | --- |
| `using pixel_type = ...;` | always |
| `using palette_type = ...;` | always. `palette_none<pixel_type>` if it isn't indexed |
| `size16 dimensions() const` | always |
| `rect16 bounds() const` | always: (0, 0) to the last pixel |
| `const palette_type* palette() const` | when `pixel_type` is indexed |
| `gfx_result point(point16 location, pixel_type pixel)` | for a destination |
| `gfx_result point(point16 location, pixel_type* out_pixel) const` | for a source |

That's enough for everything in GFX to draw to it, `fast_` and anti-aliased alike. Here's a whole one, a destination that keeps count of what's drawn:

```cpp
struct pixel_counter {
    using pixel_type = gsc_pixel<1>;
    using palette_type = palette_none<pixel_type>;
    size_t count = 0;
    size16 dimensions() const { return size16(100, 100); }
    rect16 bounds() const { return dimensions().bounds(); }
    gfx_result point(point16, pixel_type) {
        ++count;
        return gfx_result::success;
    }
};
// in use:
pixel_counter counter;
draw::fast_filled_rectangle(counter, srect16(10, 10, 19, 19), gsc_pixel<1>(1));
printf("%d pixels\n", int(counter.count)); // 100 pixels
```

Add any of these for speed. They're found and used when they're there:

| member | what it's for |
| --- | --- |
| `gfx_result fill(const rect16& area, pixel_type pixel)` | filling a rectangle in one go |
| `gfx_result clear(const rect16& area)` | zeroing one |
| `gfx_span span(point16 location) const` | writable row memory, if there is any. The biggest gain: blending happens in place |
| `gfx_cspan cspan(point16 location) const` | readable row memory |
| `template <typename Source> gfx_result copy_from(const rect16& src_rect, const Source& source, point16 location)` | taking a block of pixels at once: a DMA transfer, a 2D engine |

`copy_from()` is called by [`draw::copy()`](drawing.md#4.6) whenever nothing has to be blended, with everything cropped to fit already. It can return `gfx_result::not_supported` to have the copy done the ordinary way.

Coordinates that reach a target are already clipped to its `bounds()`. A target isn't told when a drawing is finished, so if it holds pixels back, give it a method of its own to send them and call that yourself.

<a name="2.6"></a>

## 2.6 Getting pixels to hardware

GFX stops at the draw target. What's between that and the glass is yours, and it usually takes one of three shapes. In these, `panel_window()` and `panel_write()` stand for whatever your platform has for "set the area" and "send these bytes".

**A whole frame in memory.** Draw to a bitmap and send it. The simplest, if there's room:

```cpp
static static_bitmap<rgb_pixel_be<16>, 160, 128> frame; // the byte order the panel wants
frame.fill(color<rgb_pixel_be<16>>::black);
draw::filled_ellipse(frame, srect16(40, 24, 119, 103), color<rgb_pixel_be<16>>::tomato);
panel_window(0, 0, 159, 127);
panel_write(frame.cbuffer().cdata, frame.cbuffer().length);
```

**A strip at a time.** A 320x240 screen at 16 bits is 150 KB. A strip of it 24 rows high is 15 KB. Draw the whole scene once for each strip, through a surface that lines the strip up with the part of the screen it stands for. The drawing code uses screen coordinates and doesn't know the difference:

```cpp
template <typename Target>
void draw_scene(Target& screen) {
    using ink = color<typename Target::pixel_type>;
    draw::fast_filled_rectangle(screen, screen.bounds(), ink::midnight_blue);
    draw::filled_ellipse(screen, srect16(60, 20, 259, 219), ink::gold);
    draw::line(screen, srect16(0, 239, 319, 0), ink::white, 5);
}
// in use:
static static_bitmap<rgb_pixel_be<16>, 320, 24> strip;
for (int16_t y = 0; y < 240; y += 24) {
    // the screen, as seen from this strip: it starts y rows above it
    surface screen(strip, srect16(0, -y, 319, 239 - y));
    draw_scene(screen);
    panel_window(0, y, 319, y + 23);
    panel_write(strip.cbuffer().cdata, strip.cbuffer().length);
}
```
There are no seams: a shape drawn in strips has the same pixels as one drawn whole. (A window that cuts a small round shape from top to bottom can be a step of a channel off, which can't be seen.) What falls outside the strip is skipped early, so this costs far less than drawing the scene ten times. The same thing works for redrawing just one dirty rectangle.

**A draw target over the device.** When the device takes pixels as you go, or has a frame buffer of its own that you can address, write a [custom target](#2.5) for it. Give it `fill()` and `copy_from()` if the hardware has a quick way to do those:

```cpp
class panel_target {
   public:
    using pixel_type = rgb_pixel_be<16>;
    using palette_type = palette_none<pixel_type>;
    size16 dimensions() const { return size16(320, 240); }
    rect16 bounds() const { return dimensions().bounds(); }
    gfx_result point(point16 location, pixel_type pixel) {
        return fill(rect16(location, size16(1, 1)), pixel);
    }
    gfx_result fill(const rect16& area, pixel_type pixel) {
        panel_window(area.x1, area.y1, area.x2, area.y2);
        for (size_t i = area.area(); i > 0; --i) panel_write(&pixel.value, 2);
        return gfx_result::success;
    }
};
// in use:
panel_target panel;
draw::fast_filled_rectangle(panel, panel.bounds(), color<rgb_pixel<16>>::black);
draw::copy(panel, spoint16(32, 32), photo);
```
This one can't be read, so there's no blending on it: the `fast_` draws and copies are its natural use. Draw what needs smooth edges to a bitmap, and copy that over.

[→ Positioning](positioning.md)

[← Pixels](pixels.md)
