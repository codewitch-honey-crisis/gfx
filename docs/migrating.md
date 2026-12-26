#### [← Back to index](index.md)

<a name="11"></a>

# 11. Migrating from UIX 1.x

UIX 2 is a rewrite, on GFX 3. The feel is the same: you own the controls, the display is yours to drive, and `update()` is called in a loop. [GFX's own page](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/migrating.md) is about the drawing.

| 1.x | 2 |
| --- | --- |
| `screen<>`, and `display.active_screen(s)` | There's no screen. A screen is a panel, and [`display.root(panel)`](display.md#2.6) shows one, whenever you like, and `display<PixelType>` has the size and the pixel type. |
| `screen.register_control(c)` | `panel.controls({&a, &b})`, or `panel.controls().push_back(c)` |
| `screen.unregister_controls()` | `panel.controls().clear()` |
| `control_surface_type` | `display_type::surface_type` |
| `canvas_control` | `control`. Draw with GFX's anti-aliased draws in `on_paint()` |
| `on_paint(destination, clip)` | `on_paint(destination, context)`, with the clip and the caches in the context |
| constructors that take the parent | They take nothing. A control is on a display when what it's in is. |
| `vlabel`, `vbutton`, `vslider`, `vswitch` | `label` and `button` with a `text_orientation()`. `slider` and `switch_control` with an `orientation()` |
| `on_pressed_changed_callback` and the like | [One handler](input.md#6.1), and events |
| the touch callback on a display | a [`pointer_input`](input.md#6.2) |
| `on_wait_flush_callback` | `on_flush_poll_callback`, which mustn't wait |
| `screen_update_mode` | `update_mode`. Direct mode can have 1 to 3 buffers |
| colors in the display's pixels | `uix_pixel` everywhere, but for `display.background_color()`, which is what a screen's was. [Section 1.7](architecture.md#1.7) says why |

This is all of a screen with one button, in 2:

```cpp
static uix::button<surface_type> go;
go.font(face);
go.text("Go");
go.bounds({110, 150, 209, 199});
go.on_event_callback([](const uix::event& e, uix::control_base&, void*) {
    if (e.type != uix::event_type::click) return false;       // what on_pressed_changed_callback was for
    save_settings();
    return true;
});
main_panel.controls({&go});                                   // register_control()
main_panel.background(uix::uix_pixel(0, 0, 0, 255));          // background_color()
disp.root(main_panel);                                        // active_screen()
```

**These are easy to miss:**

- **Text isn't copied**, as it wasn't. But a label whose text was changed in place needs `text()` called again.
- **A control has no size until it's given one**, and `bounds()` are in the panel that it's in, and not in the display.
- **Labels let touches through.** Call `touchable(true)` if one should take them.

The color picker isn't in 2 yet.

[→ Whole examples](examples.md)

[← Configuration](configuration.md)
