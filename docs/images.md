#### [← Back to index](index.md)

<a name="9"></a>

# 9. Images

An image is a picture in a file format: PNG, JPEG, SVG or TinyVG. It comes from a [stream](memory.md#11.5), so it can be in flash, on an SD card, or anywhere else you can read and seek.

**An image holds no pixels.** It's decoded each time you draw it, from the top down, and the pieces go straight to the destination. So you can draw a picture that's far bigger than your RAM. It also means an image isn't a [draw source](draw_targets.md#2.1), and you can't ask it for a pixel. If you draw the same one often, draw it to a bitmap once and `copy()` that.

<a name="9.1"></a>

## 9.1 Raster and vector images

![A 24x24 icon enlarged seven times: as pixels, as smoothed pixels, and as a vector image](images/raster_and_vector_images.png)

| | raster | vector |
| --- | --- | --- |
| formats | PNG, JPEG | SVG, TinyVG |
| made of | pixels | shapes: paths, gradients, strokes |
| class | `raster_image` | `vector_image` |
| at other sizes | resampled: shrinks well, blurs when enlarged | redrawn from its outlines: sharp at any size and angle |
| good for | photos, screenshots, detailed art | icons, logos, dials, diagrams |
| time depends on | how many pixels are decoded | how many shapes, and how big they come out |
| memory for a draw | a few rows, and tables of a few KB (up to about 40 KB for a PNG) | the coordinates of its biggest shape, 1 or 2 KB, and a cache to rasterize in |
| edges | whatever is in the file | always anti-aliased |

`dimensions()` is the picture's own size in both cases. For a vector image that's only the size it asks to be drawn at.

They're drawn by the same calls, and both derive from `image`. Code that takes a `const image&` doesn't need to know which it has.

<a name="9.2"></a>

## 9.2 Opening an image

There are three layers: a stream has the file, a **decoder** reads it, and an **image** is what you draw. The stream and the decoder have to outlive the image.

When you know the format, name its decoder. That's all that gets linked:

```cpp
file_stream file("photo.jpg");
jpg_image_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1; // not a jpeg, or a kind it doesn't read

const raster_image photo(decoder);
printf("%dx%d\n", photo.dimensions().width, photo.dimensions().height);
draw::fast_image(dst, spoint16(0, 0), photo);
```

| format | decoder | image |
| --- | --- | --- |
| PNG | `png_image_decoder` | `raster_image` |
| JPEG | `jpg_image_decoder` | `raster_image` |
| SVG | `svg_image_decoder` | `vector_image` |
| TinyVG | `tvg_image_decoder` | `vector_image` |

When it could be anything, `image::open()` works it out and does the rest:

```cpp
file_stream file("harbor.svg");
any_image picture;
if (image::open(file, &picture) == gfx_result::success) {
    draw::fast_image(dst, spoint16(0, 0), picture);
}
```

That links every decoder. For just the two raster ones, there's `auto_raster_image_decoder`. `detect_image()` looks at a stream and says what kind of file it is.

`initialize()` only reads the headers, so asking for an image's size is cheap.

<a name="9.3"></a>

## 9.3 Drawing an image

**`draw::fast_image()`** places an image at whole pixels, at a scale, and turned by quarter turns:

```cpp
file_stream file("sprite.png");
png_image_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1;
const raster_image sprite(decoder);

draw::fast_image(dst, spoint16(10, 10), sprite);                              // its own size
draw::fast_image(dst, spoint16(90, 10), sprite, 0.5f);                        // half
draw::fast_image(dst, spoint16(140, 10), sprite, 1.5f, rotation::rotate90);   // bigger, on its side

const size16 size = image_size(sprite, 1.5f, rotation::rotate90);             // what that comes to
```
A scale of 0 fits it, as large as it can be, to the space from the location to the destination's bottom right.

**`draw::image()`** takes everything else: fractions of a pixel, any [transform](transforms.md), [clip shapes](clipping.md#7.2), an opacity, and [dithering](drawing.md#4.10).

```cpp
file_stream file("photo.jpg");
jpg_image_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1;
const raster_image photo(decoder);

// as large as fits in a box, with round corners
const srect16 box(20, 20, 199, 154);
draw::image(dst, spoint16(0, 0), photo, matrix::create_fit_preserve(ssize16(photo.dimensions()), box),
            resample_mode::automatic, clip_to(rounded_rectangle_edges(box, 16)));

// turned, at 60% opacity
draw::image(dst, spoint16(0, 0), photo, 153, matrix::create_scale(0.3f, 0.3f) * matrix::create_rotate(15) * matrix::create_translate(210, 20));

// for a display with few colors
static static_bitmap<gsc_pixel<1>, 128, 96> oled;
draw::image(oled, spoint16(0, 0), dither(photo), matrix::create_scale(0.4f, 0.4f));
```

Alpha in the file is blended. A matrix that only moves, scales and turns by quarter turns takes the same quick route as `fast_image()`.

Pass a [clip](clipping.md) when only part of a picture shows. What's outside it isn't converted or resized, and rows below it aren't decoded at all.

<a name="9.4"></a>

## 9.4 PNG and JPEG

**Resizing.** Shrinking averages all the pixels that land on each new one, so thumbnails look right. Enlarging is bilinear. For pixel art, ask for hard edges:

```cpp
file_stream file("sprite.png");
png_image_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1;
raster_image sprite(decoder);
sprite.interpolation(resample_mode::nearest);
draw::fast_image(dst, spoint16(0, 0), sprite, 3);
```

**JPEG** files are decoded a block at a time, so a draw takes about 8 KB whatever the picture's size. They can also be halved up to three times *as they're decoded*. A JPEG at 1/2, 1/4 or 1/8 is much quicker than at full size, and GFX does this for you.
- Baseline files are read, in gray, YCbCr or RGB. Progressive ones, 12-bit and CMYK aren't: `initialize()` returns `gfx_result::not_supported`.
- A photo's EXIF orientation isn't applied. Pass a `rotation`.

**PNG** files of every color type and depth are read, with transparency. A draw takes about 4 KB, two rows, and up to 32 KB for the compression's window. Files saved with a smaller window take less. An interlaced PNG can't be decoded from the top down, so the part being drawn is held whole: save without interlacing.

**On an AVR** the tables are smaller, and the PNG window is what decides whether a picture fits. Most programs save with a 32 KB window. `tools/png_window.py` re-saves a file with a smaller one. The pixels stay the same, and it needs only Python 3:

```
python3 tools/png_window.py icon.png                    # a 1 KB window, as icon_1k.png
python3 tools/png_window.py --window 4096 -o out *.png  # 4 KB, into a folder
```

Decoding 160x110 pictures on an ATmega2560 (in simavr) took this much, apart from what resizing and drawing add:

| File | Allocated | Stack |
|---|---|---|
| PNG, RGB, 1 KB window | 3540 bytes | about 450 bytes |
| JPEG, 4:4:4 | 3404 bytes | about 400 bytes |
| JPEG, 4:2:0 | 4556 bytes | about 400 bytes |

A PNG also takes two more bytes for each byte in a row, so a wider one needs more. A JPEG's width doesn't matter. A PNG with little in it needs no re-saving: its window is never much bigger than its unpacked rows. When there isn't enough memory the draw returns `out_of_memory`.

The memory comes from an [allocator](memory.md#11.1) and goes back when the draw ends. The decoder takes one for the decoding, and the image one for the resizing:

```cpp
static uint8_t workspace[48 * 1024];
arena_allocator arena(workspace, sizeof(workspace));
file_stream file("photo.png");
png_image_decoder decoder(file, arena);
if (decoder.initialize() != gfx_result::success) return 1;
const raster_image photo(decoder, arena);
const gfx_result r = draw::fast_image(dst, spoint16(0, 0), photo); // out_of_memory, if that's not enough
printf("%s, %d bytes at most\n", r == gfx_result::success ? "ok" : "failed", int(arena.high_water()));
```

<a name="9.5"></a>

## 9.5 SVG and TinyVG

These are drawn by the anti-aliased rasterizer, a shape at a time as they're read. Only the shape being drawn is in memory, not the picture.

```cpp
file_stream file("dial.svg");
svg_image_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1;
const vector_image dial(decoder); // 24x24 in the file

draw::fast_image(dst, spoint16(10, 10), dial);          // small
draw::fast_image(dst, spoint16(50, 10), dial, 6);       // big, and just as sharp
draw::image(dst, spoint16(0, 0), dial, matrix::create_scale(4, 4) * matrix::create_rotate(20) * matrix::create_translate(230, 10));
```

**TinyVG** ([tinyvg.tech](https://tinyvg.tech)) is a small binary format, made for this. It's the lighter of the two to read and to store. Everything in version 1.0 of it is supported, apart from custom color formats.

**SVG** is read directly, with no conversion step:

- Paths, basic shapes, groups, `use`, linear and radial gradients, clip paths, text, dashes, transforms, and style sheets with simple selectors.
- Not masks, patterns, markers or filters. Those elements are skipped.
- Things have to be defined before what refers to them, as nearly all files do. `use` is the exception.

By default a value it can't read stops the draw, and it can tell you where:

```cpp
static const char markup[] =
    "<svg width='100' height='60' xmlns='http://www.w3.org/2000/svg'>"
    "<rect width='100' height='60' rx='8' fill='steelblue'/>"
    "<text x='50' y='38' text-anchor='middle' font-size='24' fill='white'>SVG</text></svg>";
const_buffer_stream file((const uint8_t*)markup, sizeof(markup) - 1);
svg_image_decoder decoder(file);
decoder.skip_unreadable(false);       // true: leave out what can't be read and carry on, as browsers do
decoder.fallback_font(face);          // for text whose font isn't in the file. Without one it isn't drawn
if (decoder.initialize() == gfx_result::success) draw::fast_image(dst, spoint16(10, 10), vector_image(decoder), 2);
if (decoder.has_error()) printf("line %d, column %d\n", int(decoder.error_location().line), int(decoder.error_location().column));
```

Files can carry their own fonts and pictures as base64. Reading those takes more code, so you turn it on: `enable_embedded_fonts()`, `enable_embedded_raster_fonts()` and `enable_embedded_images()`. A program that doesn't call them doesn't link them.

<a name="9.6"></a>

## 9.6 Your own processing

To do something with a raster image's pixels other than draw them, call `render()` with a sink. It's given the picture in pieces, at any size:

```cpp
struct brightness final : raster_image_sink {
    uint32_t total = 0, count = 0;
    gfx_result block(const image_block& b) override {
        for (int y = 0; y < b.bounds.height(); ++y) {
            const uint8_t* p = b.data + y * b.stride;
            for (int x = 0; x < b.bounds.width() * int(b.format); ++x, ++count) total += p[x];
        }
        return gfx_result::success; // anything else stops it
    }
};
// in use:
file_stream file("photo.jpg");
jpg_image_decoder decoder(file);
if (decoder.initialize() != gfx_result::success) return 1;
const raster_image photo(decoder);
brightness sink;
if (photo.render(size16(80, 60), rect16(0, 0, 79, 59), sink) == gfx_result::success) {
    printf("average level %d of 255\n", int(sink.total / sink.count));
}
```

`format` says what the pixels are: `gray8`, `rgb888` or `rgba8888`. Its value is also the number of bytes in each.

To support another file format, derive from `raster_image_decoder` or `vector_image_decoder`. The images and draws work with any decoder.

[→ Fonts and text](fonts.md)

[← Edges and flattening](edges.md)
