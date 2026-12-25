// Draws a small picture with gfx and prints it to the serial monitor as text.
// It needs no display, so it's a quick way to see that gfx builds and runs.
// To use a display, send it the bitmap's memory: see section 2.6 of the docs.
#include <gfx.hpp>
using namespace gfx;

// 48x24 gray pixels, in a buffer of its own
static static_bitmap<gsc_pixel<8>, 48, 24> picture;

void setup() {
    Serial.begin(115200);
}

void loop() {
    using ink = color<gsc_pixel<8>>;
    // a character is about twice as tall as it's wide, so a circle is drawn 2:1
    picture.fill(ink::black);
    draw::filled_rounded_rectangle(picture, srect16(0, 0, 47, 23), ink::dim_gray, ssize16(8, 4));
    draw::filled_ellipse(picture, srect16(6, 3, 41, 20), ink::white);
    draw::filled_arc(picture, srect16(10, 5, 37, 18), ink::black, 0, 180);

    static const char shades[] = " .:-=+*#%@";
    for (int y = 0; y < 24; ++y) {
        for (int x = 0; x < 48; ++x) {
            const gsc_pixel<8> px = picture.point(point16(x, y));
            Serial.print(shades[px.channel<channel_name::L>() * 9 / 255]);
        }
        Serial.println();
    }
    Serial.println();
    delay(5000);
}
