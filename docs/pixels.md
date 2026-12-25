#### [← Back to index](index.md)

<a name="1"></a>

# 1. Pixels

A pixel in GFX is a small value type that holds a color in an exact binary format. The format is the type: `rgb_pixel<16>` and `gsc_pixel<4>` are different types, and which one a [draw target](draw_targets.md) uses decides how its memory is laid out. You can draw with any kind of pixel onto any kind of target. GFX converts.

Everything here is `constexpr`, so a color known at compile time costs what a number does.

<a name="1.1"></a>

## 1.1 Declaring common pixels

There are aliases for the usual color models. `N` is the size of the whole pixel in bits:

| alias | channels |
| --- | --- |
| `rgb_pixel<N>` | red, green, blue. `rgb_pixel<16>` is 5:6:5 |
| `rgba_pixel<N>`, `argb_pixel<N>` | the same with alpha, last or first |
| `rgb666_pixel<>` | three bytes with six bits used in each, as many 18-bit displays take it |
| `gsc_pixel<N>` | gray. `gsc_pixel<1>` is monochrome |
| `alpha_pixel<N>` | alpha alone, for masks and [icons](drawing.md#4.7) |
| `indexed_pixel<N>` | an index into a [palette](#1.7) |
| `hsv_pixel`, `hsl_pixel`, `yuv_pixel`, `ycbcr_pixel`, `cmyk_pixel`, `rgbw_pixel` | other models. Most have a form with alpha: `hsva_pixel`, `yuva_pixel` and so on |

Bits are shared out evenly, and one channel gets what's left over: green in RGB.

```cpp
rgb_pixel<16> orange(31, 40, 0);         // a value for each channel, in the channel's own range
rgba_pixel<32> glass(255, 255, 255, 96); // red, green, blue, alpha
hsv_pixel<24> hue(128, 255, 255);        // hue, saturation, value
draw::filled_rectangle(dst, srect16(0, 0, 99, 49), hue); // converted for you
```

Channel values are clamped to their range. A default constructed pixel has every channel at its default: black, and opaque if there's an alpha channel.

<a name="1.2"></a>

## 1.2 Channels

You read and write a pixel by its channels, by name or by index. There are three scales to choose from:

| | scale |
| --- | --- |
| `channel<...>()` | the channel's own integers: 0 to 31 for the red of a 5:6:5 pixel |
| `channel8<...>()` | 0 to 255, whatever the channel's depth |
| `channelr<...>()` | a real number from 0 to 1. Left out by [GFX_NO_FLOATING_POINT](configuration.md) |

```cpp
rgb_pixel<16> px(31, 0, 0);

auto r = px.channel<channel_name::R>();      // 31
auto r8 = px.channel8<channel_name::R>();    // 255
float g = px.channelr<channel_name::G>();    // 0.0
auto first = px.channel<0>();                // by index: the first channel declared

// setting one gives you a changed copy
px = px.channel<channel_name::G>(63);
px = px.channel8<channel_name::B>(128);

// or change it where it is
px.channel_in_place<channel_name::G>(20);
```

That last pair is a rule throughout GFX: **a plain verb returns a modified copy, and a verb ending in `_in_place` changes the object.** The copies are `[[nodiscard]]`, so forgetting to use one is a compiler warning.

In a template, where the pixel's type is a parameter, C++ needs the word `template` in the call: `px.template channel<channel_name::R>()`.

<a name="1.3"></a>

## 1.3 Byte order

Byte order is part of a pixel's type. Every alias takes it as a second argument, and it's `endian::native` unless you say:

```cpp
using native565 = rgb_pixel<16>;           // the byte order of the machine this runs on
using panel565 = rgb_pixel<16, endian::big>;
using same565 = rgb_pixel_be<16>;          // a shorter way to write that
static_assert(native565::bit_depth == 16 && panel565::packed_size == 2, "both take two bytes");
```

This matters when something other than GFX reads the memory. **Many displays take 16-bit color with the high byte first.** Give a bitmap for one of those the type `rgb_pixel_be<16>` and its memory can be sent as it is, with nothing to swap on the way out.

A pixel has two integer forms:

- `value` is the pixel's bytes as they sit in memory.
- `logical_value()` has the channels in the order they were declared, first channel highest: `0x00RRGGBB` for `rgb_pixel<24>`. `from_logical()` goes the other way.

For a native pixel they're the same.

```cpp
constexpr rgb_pixel_be<16> red = rgb_pixel_be<16>::from_logical(0xF800);
static_assert(red.logical_value() == 0xF800, "the same number on every machine");
static_assert(red == color<rgb_pixel_be<16>>::red, "and the same color");
```

Only pixels that are a whole number of bytes, and more than one, have a byte order. Smaller and odd sized ones are packed into rows starting from the most significant bit.

<a name="1.4"></a>

## 1.4 Named colors

`color<>` has the X11 and CSS color names, for any pixel type that isn't indexed. They're worked out at compile time:

```cpp
using ink = color<rgb_pixel<16>>;
constexpr auto a = ink::cornflower_blue;
constexpr auto b = color<gsc_pixel<4>>::old_lace;     // as a gray
constexpr auto c = color<rgba_pixel<32>>::red;        // opaque
constexpr auto none = color<rgba_pixel<32>>::transparent;
```

It takes a draw target as well, for its pixel type. With an indexed target, that gives the nearest color in its palette ([section 1.7](#1.7)).

<a name="1.5"></a>

## 1.5 The alpha channel and blending

Alpha is opacity: none is invisible, full is solid. Draw with a pixel that has some and it's blended over what's already there:

```cpp
auto half_red = color<rgba_pixel<32>>::red.opacity8(128); // 0 to 255
half_red.opacity_in_place(0.5f);                          // or 0 to 1
draw::filled_ellipse(dst, srect16(20, 20, 119, 99), half_red);
```

Blending reads the destination, so it takes a target that can be [read as well as written](draw_targets.md#2.1). On one that can only be written, a color draws solid.

To mix two pixels yourself:
```cpp
using ink = color<rgb_pixel<24>>;
auto mid = ink::red.blend8(ink::blue, 64);  // 64/255 red, the rest blue
auto same = ink::red.blend(ink::blue, 0.25f);
```

Alpha is *straight*: color channels aren't multiplied by it. Where something needs premultiplied color, there's `premultiply()` and `unpremultiply()`.

<a name="1.6"></a>

## 1.6 Converting

Draws convert colors for you. To do it yourself, use `convert`:

```cpp
rgb_pixel<24> px(200, 120, 40);
auto as565 = convert<rgb_pixel<16>>(px);
auto gray = convert<gsc_pixel<8>>(px);

// a color with alpha, over a background
rgba_pixel<32> glass(255, 255, 255, 96);
auto seen = convert<rgb_pixel<24>>(glass, px);
```

It works between any color models, depths, channel orders and byte orders. If you don't give a background, converting to a type with no alpha channel drops the alpha. Indexed pixels are the exception: they need a palette.

<a name="1.7"></a>

## 1.7 Indexed pixels and palettes

An indexed pixel is a number that means nothing without a palette to look it up in. Color e-paper works this way, and so did a good many old video cards. The palette belongs to the [draw target](draw_targets.md): it's part of the target's type, and the target keeps a pointer to it.

| palette | what it is |
| --- | --- |
| `palette<Pixel, Color>` | colors you can change, stored inside the object |
| `const_palette<Pixel, Color>` | over a table of yours |
| `ega_palette<Color>`, `cga_palette<Color>` | the classic PC ones |
| `gsc_palette<N>` | indexes that are gray levels |

```cpp
// six colors, as a color e-paper panel might have
using epd_pixel = pixel<endian::native, channel_traits<channel_name::index, 4, 0, 5>>;
using epd_palette = const_palette<epd_pixel, rgb_pixel<24>>;
static constexpr rgb_pixel<24> table[] = {{0, 0, 0}, {255, 255, 255}, {0, 128, 0}, {0, 0, 255}, {255, 0, 0}, {255, 255, 0}};
static const epd_palette colors(table);

auto epd = create_bitmap<epd_pixel, epd_palette>(size16(128, 64), default_allocator(), &colors);
epd.fill(color_for(epd, color<rgb_pixel<24>>::white));

// draw with any color: the nearest entry is used
draw::filled_ellipse(epd, srect16(4, 4, 59, 59), color<rgb_pixel<24>>::crimson);

// or dither, to suggest colors the palette doesn't have
draw::filled_ellipse(epd, srect16(68, 4, 123, 59), dither(color<rgb_pixel<24>>::orange));
free_bitmap(epd);
```

- `color_for(target, color)` finds a color in a target's palette.
- `color<Target>::red` does it at compile time, when the palette's type says what its colors are: `ega_palette`, `cga_palette` and `gsc_palette`.
- `convert_palette_to()`, `convert_palette_from()` and `convert_palette()` convert pixels through targets' palettes.
- [Dithering](drawing.md#4.10) mixes the colors there are, to look like ones there aren't.

A palette can be any type with the right members. The top of `gfx_palette.hpp` lists them.

<a name="1.8"></a>

## 1.8 Declaring custom pixels

The aliases are all `pixel<>` with a byte order and a list of channels. When a format isn't covered, write the list yourself. The first channel gets the highest bits:

```cpp
// 32 bits, blue first, with a byte that isn't used
using bgrx = pixel<endian::little,
                   channel_traits<channel_name::nop, 8>,
                   channel_traits<channel_name::R, 8>,
                   channel_traits<channel_name::G, 8>,
                   channel_traits<channel_name::B, 8>>;
bgrx px(255, 128, 0); // padding is left out
```

A `channel_traits` is a name and a depth, and then optionally a minimum, maximum, default and scale. `nop` is padding.

The names are what tell GFX the color model. Channels called `R`, `G` and `B` in any order are RGB, and convert to and from everything else.

<a name="1.9"></a>

## 1.9 Metadata

Pixel types answer questions about themselves at compile time. These are the ones you're most likely to want in a template:

```cpp
using px = rgba_pixel<32>;
static_assert(px::bit_depth == 32, "bits in all");
static_assert(px::byte_aligned && px::packed_size == 4, "whole bytes, and how many");
static_assert(px::has_alpha && !px::is_indexed, "what it has");
static_assert(px::is_color_model_v<channel_name::R, channel_name::G, channel_name::B>, "it's rgb, in whatever order");
static_assert(px::channel_by_name<channel_name::G>::max == 255, "a channel's limits");
```

[→ Draw targets](draw_targets.md)

[← Index](index.md)
