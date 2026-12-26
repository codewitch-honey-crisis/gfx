##### honey the codewitch
# UIX 2

UIX is a user interface library for embedded and IoT devices. It draws with [GFX 3](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/index.md), and gives you labels, buttons, sliders, gauges, lists, graphs and more, with touch, keyboards, joypads, scrolling and themes.

**It's platform and hardware agnostic.** It doesn't know what a display is, or a touch panel. You give it a buffer, a function that sends pixels, and a function that says what's being touched. It runs with 1 small buffer over SPI, or with 3 whole frames on an RGB panel.

**It allocates nothing.** Every object is yours.

![The same controls in the dark theme and in the light one: buttons, a switch, sliders, a progress bar, a battery, a knob, a gauge, a list, a drop-down and a QR code](images/gallery.png)

![The words Hello from uix over a button that says OK, on a dark background](images/hello.png)

```cpp
#include <gfx.hpp>
#include <uix.hpp>

using display_type = uix::display<gfx::rgb_pixel<16, gfx::endian::big>>;
using surface_type = display_type::surface_type;

static display_type disp({320, 240});
alignas(4) static uint8_t buffer1[320 * 24 * 2], buffer2[320 * 24 * 2];
static gfx::font_glyph_cache glyphs;

static uix::panel<surface_type> main_panel;
static uix::label<surface_type> title;
static uix::button<surface_type> ok;

static uix::pointer_input touch([](uix::pointer_data& data, void*) {
    uint16_t x, y;
    if (read_touch(&x, &y)) data.add(x, y);                  // your touch driver
});

void setup_ui(const gfx::font& face) {
    title.font(face);
    title.text("Hello from uix");
    title.bounds({20, 40, 299, 99});                         // the text is as big as fits

    ok.font(face);
    ok.font_size(20);
    ok.text("OK");
    ok.bounds({110, 150, 209, 199});
    ok.on_event_callback([](const uix::event& e, uix::control_base&, void*) {
        if (e.type != uix::event_type::click) return false;
        title.text("Clicked");
        return true;                                         // it's been handled
    });

    main_panel.background(uix::uix_pixel(16, 18, 22, 255));
    main_panel.controls({&title, &ok});                      // the first is at the back

    disp.buffers(uix::update_mode::partial, sizeof(buffer1), buffer1, buffer2);
    disp.on_flush_callback([](const uix::flush_info& info, void*) {
        start_transfer(info.bounds, info.data);              // your display driver
    });
    disp.glyph_cache(&glyphs);
    disp.add(touch);
    disp.root(main_panel);
}

// your driver's interrupt, or its callback, for when a transfer has finished. **Without this, nothing's drawn after the first
// one or two transfers.** A driver that waits calls it at the end of the flush callback instead
void on_transfer_done() {
    disp.flush_complete();
}

void loop_ui() {
    disp.update();                                           // over and over
}
```

There's more about `flush_complete()` in [section 2.3](display.md#2.3). For whole screens to begin from, see [the examples](examples.md).

---

## Getting it

The [readme](../README.md#getting-it) has CMake, PlatformIO, ESP-IDF, Zephyr and Arduino. The library is `htcw_uix`, and it needs a C++17 compiler and `htcw_gfx` 3.

`uix.hpp` includes everything, and what you don't use isn't linked.

## About these docs

They explain how UIX works and how to use it. The headers are the reference: every public type and function in `src` has a doc comment, which editors show as you type.

If you're here to find your way around, read [How it fits together](architecture.md) first. It's short, and the rest makes sense after it.

In the examples, these exist unless an example makes its own:

| name | what it is |
| --- | --- |
| `display_type`, `surface_type`, `disp` | as above |
| `main_panel`, `title`, `ok` | a panel that's the display's root, and a label and a button |
| `face` | a font that has been opened |
| `psram` | a `gfx::allocator` for external memory |

Most calls that can fail return a `uix_result`, which is GFX's `gfx_result`. The examples leave out the checks where they'd get in the way.

The pictures were drawn by UIX, by the program in [samples](samples/main.cpp).

---

## Contents

1. [How it fits together](architecture.md)
    - 1.1 [The parts](architecture.md#1.1)
    - 1.2 [The display is hardware independent](architecture.md#1.2)
    - 1.3 [Types that depend on the pixels](architecture.md#1.3)
    - 1.4 [You own every object](architecture.md#1.4)
    - 1.5 [What happens in an update](architecture.md#1.5)
    - 1.6 [Threads](architecture.md#1.6)
    - 1.7 [Colors, and what's behind everything](architecture.md#1.7)
2. [The display](display.md)
    - 2.1 [Setting one up](display.md#2.1)
    - 2.2 [Partial and direct mode](display.md#2.2)
    - 2.3 [Flushing](display.md#2.3)
    - 2.4 [Calling update()](display.md#2.4)
    - 2.5 [What's drawn again](display.md#2.5)
    - 2.6 [The root panel, and changing screens](display.md#2.6)
    - 2.7 [Alignment](display.md#2.7)
    - 2.8 [Caches](display.md#2.8)
    - 2.9 [The clock](display.md#2.9)
3. [Controls and panels](controls.md)
    - 3.1 [Bounds](controls.md#3.1)
    - 3.2 [Showing, enabling and touching](controls.md#3.2)
    - 3.3 [Panels](controls.md#3.3)
    - 3.4 [The controls in a panel](controls.md#3.4)
    - 3.5 [Up the tree](controls.md#3.5)
4. [Control reference](control_reference.md)
    - 4.1 [label](control_reference.md#4.1)
    - 4.2 [button](control_reference.md#4.2)
    - 4.3 [slider and progress_bar](control_reference.md#4.3)
    - 4.4 [knob and gauge](control_reference.md#4.4)
    - 4.5 [switch_control](control_reference.md#4.5)
    - 4.6 [image_box](control_reference.md#4.6)
    - 4.7 [icon_box](control_reference.md#4.7)
    - 4.8 [painter](control_reference.md#4.8)
    - 4.9 [graph](control_reference.md#4.9)
    - 4.10 [qr_code and barcode](control_reference.md#4.10)
    - 4.11 [list and drop_down](control_reference.md#4.11)
    - 4.12 [battery](control_reference.md#4.12)
    - 4.13 [scroll_panel](control_reference.md#4.13)
5. [Themes](themes.md)
    - 5.1 [Styles and themes](themes.md#5.1)
    - 5.2 [Which theme a control has](themes.md#5.2)
    - 5.3 [Making one](themes.md#5.3)
    - 5.4 [Paints: colors, gradients and textures](themes.md#5.4)
    - 5.5 [Shadows](themes.md#5.5)
    - 5.6 [Handles](themes.md#5.6)
6. [Events and input](input.md)
    - 6.1 [Handling events](input.md#6.1)
    - 6.2 [A touch panel](input.md#6.2)
    - 6.3 [Contacts](input.md#6.3)
    - 6.4 [A mouse](input.md#6.4)
    - 6.5 [The focus](input.md#6.5)
    - 6.6 [Keyboards](input.md#6.6)
    - 6.7 [Joypads](input.md#6.7)
    - 6.8 [Other devices](input.md#6.8)
7. [Scrolling](scrolling.md)
    - 7.1 [scroll_panel](scrolling.md#7.1)
    - 7.2 [How it feels](scrolling.md#7.2)
    - 7.3 [From code](scrolling.md#7.3)
    - 7.4 [What it costs](scrolling.md#7.4)
8. [Writing a control](custom_controls.md)
    - 8.1 [The least there is to it](custom_controls.md#8.1)
    - 8.2 [Painting](custom_controls.md#8.2)
    - 8.3 [opaque()](custom_controls.md#8.3)
    - 8.4 [Events and size](custom_controls.md#8.4)
    - 8.5 [Painting a panel](custom_controls.md#8.5)
    - 8.6 [Things that move](custom_controls.md#8.6)
9. [Memory](memory.md)
10. [Configuration](configuration.md)
11. [Migrating from UIX 1.x](migrating.md)
12. [Whole examples](examples.md)
    - 12.1 [A thermostat](examples.md#12.1)
    - 12.2 [A monitor](examples.md#12.2)
    - 12.3 [A page of settings](examples.md#12.3)
    - 12.4 [Running them](examples.md#12.4)

[→ How it fits together](architecture.md)
