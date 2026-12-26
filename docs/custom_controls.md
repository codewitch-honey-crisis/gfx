#### [← Back to index](index.md)

<a name="8"></a>

# 8. Writing a control

<a name="8.1"></a>

## 8.1 The least there is to it

Derive from `control`, and paint in `on_paint()`:

```cpp
template <typename SurfaceType>
class led : public uix::control<SurfaceType> {
    bool m_on;

   protected:
    void on_paint(SurfaceType& destination, const uix::paint_context& context) override {
        const uix::control_style& s = this->style();
        const uix::srect16 all(uix::spoint16(0, 0), this->dimensions());
        const uix::uix_paint& paint = m_on ? s.accent : s.background;
        gfx::draw::filled_ellipse(destination, all, paint.in(all), context.scratch(), context.clip);
    }

   public:
    led() : m_on(false) {}
    bool on() const { return m_on; }
    void on(bool value) {
        if (value == m_on) return;
        m_on = value;
        this->invalidate();                           // it looks different now
    }
};
```

A setter does three things: it stops if nothing's changed, stores the value, and calls `invalidate()`.

(`this->` is because the base class is a template. If you only have one display, derive from `uix::control<surface_type>` and leave out both.)

![An led that's off and one that's on, framed_panel, sky_panel, and spinner four times as it goes round](images/custom.png)

These are the controls that are written on this page.

<a name="8.2"></a>

## 8.2 Painting

`on_paint()` is given a GFX [surface](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/draw_targets.md#2.4) of the control, so **(0, 0) is the control's own top left**, wherever it is. Anything in `gfx::draw` can draw on it. The `paint_context` has the rest:

| member | |
| --- | --- |
| `clip` | the part that has to be painted, in the control's coordinates |
| `scratch()` | the display's draw cache, or an empty one: pass it to draws that take one |
| `glyphs` | the display's glyph cache, or null |

- **It can be called several times for one frame**, once for each buffer that some of the control is in. So don't change anything in it, and don't count on it being called once.
- **`clip` is a help, not a duty.** Nothing outside of it is drawn, whatever you do. Passing it to draws, and skipping what's outside of it, only saves time.
- **All of `clip` has to be painted if the control says that it's `opaque()`.** What was in the buffer before could be anything.

`style()` is what the theme says about how it looks now: disabled, focused, hovered or normal, and `style(true)` for when it's pressed.

**What's in a style is a [`uix_paint`](themes.md#5.4)**, as it could be a gradient. `paint.in(bounds)` makes it into what GFX's anti-aliased draws take, with `bounds` being what a gradient's to be fitted to: the whole shape, usually, even if you only draw a part of it. For what can only be one color, such as the `fast_` draws, there's `paint.color()`.

With `using namespace uix;`, GFX's types have names in `uix` as well: `angle`, `coord`, `stroke_style`, `linear_gradient` and the rest. They're the same types, so both namespaces can be used at once.

<a name="8.3"></a>

## 8.3 opaque()

Override it if the control paints every pixel in its bounds. Then what's behind it isn't painted, which is often half of the work:

```cpp
class solid_block : public uix::control<surface_type> {
   protected:
    void on_paint(surface_type& destination, const uix::paint_context& context) override {
        gfx::draw::fast_filled_rectangle(destination, context.clip, gfx::color<surface_type::pixel_type>::teal);
    }

   public:
    bool opaque() const override { return true; }
};
```

If it says that it is and it isn't, there's rubbish where it didn't paint. A control with round corners isn't opaque.

<a name="8.4"></a>

## 8.4 Events and size

| override | when it's called |
| --- | --- |
| `on_event(e)` | Before your application's handler has the event. Return `true` if it's been handled: this control's own handler still gets it, but nothing that it's in does. |
| `on_resize()` | Its size has changed. |
| `shadowed()` | To ask which style its shadow's in: `return &style();` if it's drawn as a box that fills its bounds. What it's in draws the shadow. |
| `hit(location)` | To ask if a point's on it, for one that isn't a rectangle. |
| `holds(across)` | To ask if it keeps a finger that's moving that way, so that nothing that it's in scrolls. |

To say that the user has changed a value, raise an event made from the one that did it:

```cpp
class toggle : public uix::control<surface_type> {
    bool m_value = false;

   protected:
    void on_paint(surface_type& destination, const uix::paint_context& context) override {
        gfx::draw::filled_rectangle(destination, context.clip, (m_value ? style().accent : style().background).in(uix::srect16(uix::spoint16(0, 0), dimensions())), context.scratch());
    }
    bool on_event(const uix::event& e) override {
        if (e.type != uix::event_type::click) return false;
        m_value = !m_value;
        invalidate();
        uix::event changed = e;
        changed.type = uix::event_type::value_changed;
        changed.target = this;
        (void)raise(changed);
        return true;
    }
};
```

For a control with a number in a range, derive from `range_control`, which has the range, the steps and the events already.

To use keys, call `focusable(true)` in the constructor, and look for `key_press` in `on_event()`. `e.activates()` is true for the ones that press things. **Return `false` for the keys that you don't use**, so that they can move the focus.

<a name="8.5"></a>

## 8.5 Painting a panel

**A panel paints what's in it by itself**, in `panel::on_paint()`. So a class that's derived from `panel` has nothing to do, unless it overrides `on_paint()`. Then it takes that job over, and there are two ways to do it.

**To draw over the controls, or just to add something,** call the panel's and draw after it:

```cpp
class framed_panel : public uix::panel<surface_type> {
   protected:
    void on_paint(surface_type& destination, const uix::paint_context& context) override {
        uix::panel<surface_type>::on_paint(destination, context);      // the background and the controls
        gfx::draw::fast_rectangle(destination, uix::srect16(uix::spoint16(0, 0), dimensions()), gfx::color<surface_type::pixel_type>::white);
    }
};
```

**To have a background of your own,** paint it, and then call `paint_controls()`:

```cpp
class sky_panel : public uix::panel<surface_type> {
   protected:
    void on_paint(surface_type& destination, const uix::paint_context& context) override {
        uix::control_base* const from = cover(context.clip);
        if (from == nullptr) {
            const uix::gradient_stop<uix::uix_pixel> stops[] = {{0, uix::uix_pixel(10, 20, 60, 255)}, {1, uix::uix_pixel(80, 120, 200, 255)}};
            gfx::draw::filled_rectangle(destination, context.clip, uix::linear_gradient(uix::point16(0, 0), uix::point16(0, uint16_t(dimensions().height)), stops));
        }
        paint_controls(destination, context, from);
    }

   public:
    bool opaque() const override { return true; }
};
```

**If you call neither, nothing in the panel is drawn.**

There are three helpers:

- **`paint_controls(destination, context, from)`** paints the controls, from the back to the front, each cut off at the panel's edges. `from` is the first to paint, or null for all of them.

- **`cover(clip)`** finds how much can be skipped. Suppose that a panel has three things in it, and that the part to be painted is all inside the third:

  ```
  background ─ A ─ B ─ C (opaque, and over all of clip)
                       ▲
                       cover() returns this: nothing before it can be seen
  ```

  ![Rectangles A, B and C, each over the last. Where the clip's all inside C, cover() gives C, and where it's over parts of all three it gives null](images/covering.png)

  So the background needn't be painted, and `paint_controls()` can begin with C. It's null if there's no such control, and then the background shows. **It only saves time.** Without it you'd paint your background and call `paint_controls(destination, context)`, and it would look the same.

- **`placed(control)`** is where a control is to be painted. That's its `bounds()`, except in a panel that's scrolled. Scrolling doesn't change the `bounds()` of what's in a panel, so when it's scrolled down by 250, a control at y = 300 still has bounds that say 300, and `placed()` says 50. You need it if you draw something around a control, such as a mark on the one that's chosen, and not otherwise: `paint_controls()` uses it already.

<a name="8.6"></a>

## 8.6 Things that move

Nothing in UIX moves by itself. For something to change with time there's `ticker`: a class with one function to override, `on_tick()`, that the display calls before each frame with the time in milliseconds. In it you change something, as you would anywhere else, and that invalidates it and has it drawn. It goes on being called until it returns `false`.

There are three steps: derive from `ticker`, make one that lasts, and give it to `display::start()`.

**Something that goes on for ever:** a label that blinks, on for half a second and off for half a second.

```cpp
class blinker : public uix::ticker {
    uix::control_base& m_control;

   public:
    explicit blinker(uix::control_base& control) : m_control(control) {}

   protected:
    bool on_tick(uint32_t now) override {
        m_control.visible(now / 500 % 2 == 0);        // (setting it to what it was already draws nothing)
        return true;                                  // call it again
    }
};

void start_blinking() {
    static blinker blink(given::title);               // it has to last for as long as it's going
    given::disp.start(blink);
}
```

**Something that comes to an end:** a control that slides to a place, and gets there in so many milliseconds however fast the display is. The time isn't known until the first call, so that's when it notes where it's starting from.

```cpp
class slide : public uix::ticker {
    uix::control_base& m_control;
    int m_from, m_to;
    uint32_t m_began, m_length;
    bool m_first;

   public:
    slide(uix::control_base& control, int to, uint32_t length) : m_control(control), m_from(0), m_to(to), m_began(0), m_length(length), m_first(true) {}

   protected:
    bool on_tick(uint32_t now) override {
        if (m_first) {
            m_first = false;
            m_began = now;
            m_from = m_control.bounds().x1;
        }
        const uint32_t gone = now - m_began;
        const int x = gone >= m_length ? m_to : m_from + (m_to - m_from) * int(gone) / int(m_length);
        m_control.bounds(uix::srect16(uix::spoint16(int16_t(x), m_control.bounds().y1), m_control.dimensions()));
        return gone < m_length;                       // false when it's there, and it isn't called any more
    }
};

void slide_in() {
    static slide move(given::ok, 110, 400);           // to x = 110, in 400 milliseconds
    given::disp.start(move);
}
```

**Something of a control's own:** a control can be a ticker as well, so that the application has only one thing to make. This one spins while it's working:

```cpp
class spinner : public uix::control<surface_type>, public uix::ticker {
    int m_angle = 0;

   protected:
    bool on_tick(uint32_t now) override {
        const int angle = int(now / 3 % 360);         // a turn takes 1080 milliseconds
        if (angle == m_angle) return true;
        m_angle = angle;
        invalidate();
        return true;
    }
    void on_paint(surface_type& destination, const uix::paint_context& context) override {
        const uix::srect16 all(uix::spoint16(0, 0), dimensions());
        gfx::draw::arc(destination, all.inflate(-3, -3), style().accent.in(all), m_angle, m_angle + 270, 4, uix::line_cap::round, context.scratch(), context.clip);
    }

   public:
    void working(bool value) {
        if (value && display() != nullptr) display()->start(*this);
        else if (!value && display() != nullptr) display()->stop(*this);
        visible(value);
    }
};
```

- **Go by the time, and not by the number of calls.** There's one call for each frame, and how many of those there are in a second depends on the display and what's on it.
- **All of a frame is of one moment.** It's never called in the middle of one, so a picture that's drawn in strips doesn't come out in pieces from different times.
- **It has to outlive its going.** One that's destroyed stops itself. `ticking()` says whether it's going, and `display::stop()` stops it.
- **While one's going, `display::state()` is never `idle`**, so a loop that sleeps when it is won't.

[→ Memory](memory.md)

[← Scrolling](scrolling.md)
