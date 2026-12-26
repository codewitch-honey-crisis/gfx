#### [← Back to index](index.md)

<a name="2"></a>

# 2. The display

<a name="2.1"></a>

## 2.1 Setting one up

A display needs a size, at least one buffer, and something that sends pixels:

```cpp
static display_type lcd({320, 240});
alignas(4) static uint8_t buffer1[320 * 24 * 2], buffer2[320 * 24 * 2];

lcd.buffers(uix::update_mode::partial, sizeof(buffer1), buffer1, buffer2);
lcd.on_flush_callback([](const uix::flush_info& info, void*) {
    start_transfer(info.bounds, info.data);         // your driver
});
lcd.root(main_panel);

for (;;) lcd.update();
```

and whatever knows that the transfer is done, usually an interrupt, calls `lcd.flush_complete()`.

<a name="2.2"></a>

## 2.2 Partial and direct mode

`update_mode` says what the buffers are.

**Partial** is for panels with memory of their own: most SPI, I2C and parallel ones. The buffers hold a piece of the display at a time, and a tenth of it is a good size.

![A screen that's outlined where each of its 10 flushes was, and the same screen with only its slider outlined, which is 9% of the pixels](images/strips.png)

These are the flushes of a display whose buffer is a tenth of it. The first frame takes ten. After that, only what's changed is drawn and sent.

| buffers | |
| --- | --- |
| 1 | It's drawn in, then sent, by turns. All there's any use for without DMA. |
| 2 | One is drawn in while the other is sent. |
| 3 | Worth having only when some pieces take a lot longer to draw than others. |

**Direct** is for panels that show the buffers themselves (RGB and MIPI), and for e-paper. Each buffer is the whole display.

| buffers | |
| --- | --- |
| 1 | It's drawn in while it's showing, so there's tearing, unless the panel isn't reading it. E-paper only needs one. |
| 2 | They're swapped at a vsync. A frame that takes longer to draw than the panel takes to show one waits for the next. |
| 3 | For those frames: there's always one to draw in. |

In direct mode UIX keeps track of what each buffer has missed while the others were showing, and brings it up to date. You don't have to copy anything.

```cpp
// two whole frames, in external memory, for an RGB panel of 800x480
static uix::display<gfx::rgb_pixel<16>> wide({800, 480});
const size_t frame = 800 * 480 * 2;
void* const frame1 = psram.allocate(psram.state, frame, 64);
void* const frame2 = psram.allocate(psram.state, frame, 64);
wide.buffers(uix::update_mode::direct, frame, frame1, frame2);
```

`buffers()` can be called again to change them. It's `invalid_state` while the panel has one.

<a name="2.3"></a>

## 2.3 Flushing

The callback is given a `flush_info`:

| member | |
| --- | --- |
| `bounds` | what to send: the area of the display that changed |
| `data` | in partial mode, the pixels in `bounds` and no others. In direct mode, the whole buffer |
| `drawn` | what was drawn in. In direct mode it can be more than `bounds`. If you write back the CPU's cache, it has to be all of this |
| `buffer` | which buffer it is: 0 to 2 |
| `last` | whether it's the last of its frame |

**The display has to be told when the panel's done with a buffer**, by calling `flush_complete()`. Until then it won't draw in that one again, so if it's never called, the picture stops after the first transfer or two. There are three ways to do it:

```cpp
// at once, if your driver waits
disp.on_flush_callback([](const uix::flush_info& info, void* state) {
    send_and_wait(info.bounds, info.data);
    static_cast<display_type*>(state)->flush_complete();
}, &disp);

// from an interrupt: the callback starts it...
disp.on_flush_callback([](const uix::flush_info& info, void*) { start_transfer(info.bounds, info.data); });
// ...and what your driver calls when it's finished does this
const auto on_transfer_done = [] { disp.flush_complete(); };

// or by being asked, if there's no interrupt. It must not wait
disp.on_flush_poll_callback([](void*) { return transfer_is_done(); });
```

**In direct mode with 2 or 3 buffers**, "done" is when the panel has begun to show the new one, and so has let go of the one before.

<a name="2.4"></a>

## 2.4 Calling update()

Call it over and over, even when there's nothing to draw, as it's what reads the inputs.

- `update()` goes on until the frame's finished, or until there's nothing to do but wait for the panel.
- `update(false)` draws and flushes once at most. Use it when something else has to be done often, such as feeding audio. In direct mode, `slice()` says about how many pixels that is.

`state()` says what's left, so that you know when you can sleep:

| | |
| --- | --- |
| `busy` | Call it again. |
| `waiting` | There's more, once the panel's done with a buffer. |
| `idle` | Nothing until something's invalidated. The inputs still have to be read. |

```cpp
for (;;) {
    disp.update();
    if (disp.state() != uix::update_state::busy) sleep_a_little();
}
```

<a name="2.5"></a>

## 2.5 What's drawn again

A control invalidates itself when something about it changes. To have something drawn again yourself:

```cpp
title.invalidate();                          // all of a control
title.invalidate(uix::srect16(0, 0, 9, 9));  // part of one, in its own coordinates
disp.invalidate();                           // everything
```

The display keeps a short list of areas (`UIX_DIRTY_RECTS` of them) and joins those that are cheaper to draw together. It never forgets one: when the list's full, it joins the two that waste the least.

<a name="2.6"></a>

## 2.6 The root panel, and changing screens

`root()` shows a panel, and makes it the size of the display. **To change screens, have a panel for each and give the display another one.** This is what `active_screen()` was in UIX 1:

```cpp
main_panel.controls({&title, &ok});
settings_panel.controls({&volume, &wifi});
disp.root(main_panel);                                // the first one

ok.on_event_callback([](const uix::event& e, uix::control_base&, void*) {
    if (e.type != uix::event_type::click) return false;
    disp.root(settings_panel);                        // and the other, whenever you like
    return true;
});
```

![Two screens, with an arrow each way between them: main_panel has a button that says Settings, and settings_panel has one that says Back](images/screens.png)

It can be done at any time, even in an event handler or the middle of a frame. The panel that was showing keeps its controls and what they hold, so going back to it is only `disp.root(main_panel)`. Fingers that were on it are let go of, with a `cancel`, and it loses the focus.

A panel that shouldn't take up memory while it isn't showing can be made just before it's shown, and destroyed after another's taken its place. (Not in a handler for something that's in it.)

`dimensions()` changes the size, when the display is turned for instance, and the root's with it.

To draw without controls at all, give the display an `on_paint_callback()` instead of a root.

<a name="2.7"></a>

## 2.7 Alignment

Some panels can't be sent just any rectangle. An SSD1306's bytes are 8 pixels high, so its areas have to begin at, and be, a multiple of 8 down:

```cpp
static uix::display<gfx::gsc_pixel<1>> oled({128, 64});
oled.alignment({1, 8});
```

Pixels that are smaller than a byte are kept to whole bytes across without being asked.

<a name="2.8"></a>

## 2.8 Caches

Both are optional, and are shared by all of the controls. Text is a lot faster with the first:

```cpp
static gfx::font_glyph_cache glyphs;
static gfx::static_draw_cache<8192> scratch;
disp.glyph_cache(&glyphs);       // rendered characters. Without one, text is rendered each time that it's drawn
disp.draw_cache(&scratch);       // scratch memory for anti-aliased shapes
```

[GFX's docs](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/memory.md#11.2) have more about the second.

<a name="2.9"></a>

## 2.9 The clock

Events have the time in them, and scrolling goes by it. It works without any help on:

| | |
| --- | --- |
| Arduino | `millis()` |
| ESP-IDF | `esp_timer_get_time()` |
| Zephyr | `k_uptime_get_32()` |
| Windows, Linux, macOS, and anything else with a C++ standard library | `std::chrono::steady_clock` |

To use another, set `on_clock_callback()`, or define [`UIX_MILLISECONDS()`](configuration.md). **It mustn't jump**, so not one that can be set, such as `gettimeofday()`.

[→ Controls and panels](controls.md)

[← How it fits together](architecture.md)
