#### [← Back to index](index.md)

<a name="1"></a>

# 1. How it fits together

<a name="1.1"></a>

## 1.1 The parts

```
your loop ── update() ──► display ──► reads each input ──► events ──► controls ──► your handlers
                            │
                            ├──► moves along whatever's going (scrolling)
                            │
                            └──► paints what's been invalidated, into a buffer ──► your flush callback ──► the panel
```

| | |
| --- | --- |
| **display** | Owns nothing, and knows about everything: the buffers, the areas that have to be drawn again, the inputs, the clock, and the panel that's showing. There's one for each physical display. |
| **control** | Something that's drawn, in a rectangle. Labels, buttons and sliders are controls, and so is what you write yourself. |
| **panel** | A control that has other controls in it. The one that fills the display is its *root*. |
| **input** | Something that tells controls what the user's doing. A touch panel or a mouse is a `pointer_input`, a keyboard is a `key_input`, and a joypad is a `joypad_input`. |
| **theme** | The colors, gradients, outlines, corners and shadows that controls are drawn with. |

There's no "screen" that's apart from these. A screen is a panel, and [changing screens](display.md#2.6) is giving the display another root.

![A display that shows a title and a box with a slider and a button in it, beside a tree: the display has a root panel, that has a label and a framed panel, and the slider and the button are in that](images/parts.png)

In code, that tree is two calls to `controls()` and one to `root()`:

```cpp
static uix::panel<surface_type> card;
card.framed(true);                                  // it's drawn as a box
card.controls({&volume, &ok});
main_panel.controls({&title, &card});
disp.root(main_panel);
```

<a name="1.2"></a>

## 1.2 The display is hardware independent

UIX has no drivers. Two callbacks are where it meets your hardware:

- a **flush callback**, which is given pixels and where they go
- a **read callback** for each input, which says what's being touched, or which keys are down

Everything else is the same on every board, and on a desktop.

<a name="1.3"></a>

## 1.3 Types that depend on the pixels

A display is a template on its pixel type, and that decides what controls are painted on. The controls take that type, called the *surface type*, as their template argument:

```cpp
using display_type = uix::display<gfx::rgb_pixel<16, gfx::endian::big>>;   // the pixels as the panel wants them
using surface_type = display_type::surface_type;                          // what everything on it is painted on

using label_type = uix::label<surface_type>;
using button_type = uix::button<surface_type>;
```

Only painting depends on it, so what doesn't is in base classes that aren't templates, and is only compiled once:

| base | what it has | for |
| --- | --- | --- |
| `control_base` | where a control is, what it's in, its theme, its events | `control<SurfaceType>` |
| `container_base` | the list of controls | `panel<SurfaceType>` |
| `display_base` | buffers, areas and flushes | `display<PixelType>` |

They're what an event handler is given, so one handler can serve controls of any kind, on any display.

Colors don't depend on the display. Controls and themes take a `uix_pixel`, which is RGBA with 8 bits each, whatever the panel is. [Section 1.7](#1.7) is about what alpha means on a panel that hasn't any.

<a name="1.4"></a>

## 1.4 You own every object

UIX never allocates a control, and never copies one. You declare them, usually as globals or as members of a class, and UIX links them together with pointers that are inside of them. So:

- **Objects have to outlive their use.** A control has to be there for as long as it's in a panel. The same is true of a font, a theme, an image, a buffer, and the *text* of a label, which isn't copied.
- **A control is in one place at a time.** Putting it in a panel takes it out of the one that it was in.
- **One that's destroyed takes itself out** of its panel, and off the display.
- **Controls can't be copied.** Setters take a reference to something that you're keeping.

```cpp
static uix::label<surface_type> count_label;
static char count_text[16];                         // (static too: the label points at it)

snprintf(count_text, sizeof(count_text), "%d", 42);
count_label.text(count_text);                       // call it again when the text changes
```

<a name="1.5"></a>

## 1.5 What happens in an update

`update()` is a coroutine. It does as much as it can and returns, keeping its place, and it never waits for the panel. Each call:

1. **Reads the inputs**, which sends events, which runs your handlers.
2. **Moves along what's going**, such as a list that was flicked. Only between frames, so that a whole frame is of one moment.
3. **Paints the areas that have been invalidated**, and flushes them, one frame at most.

Nothing's painted when you change a control. Setting a label's text only *invalidates* it: it marks the area to be drawn, some time later, by `update()`. Setting ten properties draws it once, and setting a property to what it was already draws nothing for most of them.

What's invalidated while a frame is being painted goes in the next one, so it can be done anywhere, even in an `on_paint()`.

<a name="1.6"></a>

## 1.6 Threads

**One thread for each display.** A display and everything on it (its panels, controls, inputs and tickers) has to be used from the same thread, or task, or else under a lock of yours. Two displays can each have a thread of their own, as UIX keeps nothing that they'd share, *except for the default allocator if one isn't specified*. Details below.

What *you* give to both is another matter. These aren't thread safe, so each display needs its own:

- the glyph cache, the draw cache, and any `text_layout_cache`
- fonts, images and their decoders, with the streams that they read: drawing with one moves its stream
- an allocator, unless it has a lock. `malloc` does. GFX's [static heap](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/memory.md#11.7) doesn't until you give it one

A theme can be shared, as long as nothing's changing it.

The exception to all of this is `flush_complete()`, which can be called from an interrupt or from any thread: it only stores a byte.

Calling `update()` inside an event handler does nothing. It's running already.

<a name="1.7"></a>

## 1.7 Colors, and what's behind everything

There are two kinds of color in UIX, and it's worth knowing which is which.

**Controls and themes take a `uix_pixel`, which has alpha.** Alpha is how much of what's *behind* shows through: a button at 50% red is half red and half whatever the panel under it painted. It's mixed as it's drawn, in the buffer, and what comes out is one of the display's own pixels. So the panel never needs an alpha channel, and never sees one.

**The display has a color in its own pixels, which has none.** That's `display::background_color()`. It's at the bottom, with nothing behind it to mix with, so alpha would have no meaning there.

From the back to the front, then:

```
display::background_color()     the display's pixels, solid. Black, until you say otherwise
  └─ the root panel's background()     a uix_pixel, a gradient or a texture
       └─ the controls in it, the first at the back
            └─ if one's a panel: its background(), its controls...
```

So a root panel at 50% red is half red and half the display's background color. Usually you give the root panel a solid background and never think about the display's: it isn't drawn at all then.

```cpp
main_panel.background(uix::uix_pixel(255, 0, 0, 128));                     // half red...
disp.background_color(gfx::color<display_type::pixel_type>::white);        // ...on white, which makes it pink
```

![Four root panels with a button on each: solid red, half red over black which is dark red, half red over white which is pink, and a gradient that fades out to white](images/backgrounds.png)

[→ The display](display.md)

[← Index](index.md)
