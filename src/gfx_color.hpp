#ifndef GFX_COLOR_HPP
#define GFX_COLOR_HPP
/// @file gfx_color.hpp
/// Named colors (the X11/CSS set) for any non-indexed pixel type, or for a draw target.
///
///     auto c = color<rgb_pixel<16>>::cornflower_blue;
///
/// Each color is computed at compile time from exact 8-bit RGB values.
#include "gfx_pixel.hpp"

namespace gfx {
namespace helpers {
// what a named color comes to in a pixel type, or on a kind of draw target
template <typename T, bool Pixel = is_pixel_v<T>>
struct color_from {
    static_assert(!T::is_indexed, "an indexed pixel needs a palette to have colors: use color<> of the draw target");
    using pixel_type = T;
    static constexpr pixel_type get(rgb_pixel<24> rgb) { return convert<pixel_type>(rgb); }
    static constexpr pixel_type transparent() { return pixel_type::from_logical(0); }
};
template <typename Target>
struct color_from<Target, false> {
    using pixel_type = typename Target::pixel_type;
    static constexpr pixel_type get(rgb_pixel<24> rgb) {
        if constexpr (pixel_type::is_indexed) {
            using palette_type = typename Target::palette_type;
            static_assert(__is_empty(palette_type), "this target's palette has its colors in an object, so its type doesn't say what they are: use color_for(target, color)");
            pixel_type result;
            (void)palette_type().nearest(convert<typename palette_type::mapped_pixel_type>(rgb), &result);
            return result;
        } else {
            return convert<pixel_type>(rgb);
        }
    }
    static constexpr pixel_type transparent() {
        if constexpr (pixel_type::is_indexed) {
            return get(rgb_pixel<24>(0, 0, 0));
        } else {
            return pixel_type::from_logical(0);
        }
    }
};
}  // namespace helpers
/// @brief Named colors for a pixel type, or for a kind of draw target. Each is constexpr.
///
/// With a target that's indexed they're the nearest indexes in its palette:
///
///     using epd_type = bitmap<indexed_pixel<4>, ega_palette<rgb_pixel<24>>>;
///     constexpr auto c = color<epd_type>::red;
///
/// That takes a palette whose type says what its colors are (cga_palette, ega_palette,
/// gsc_palette, or one of your own with constexpr members and no data). Where they're only in
/// an object (palette, const_palette), color_for(target, color) looks them up. On a
/// chip with GFX_HAS_PROGMEM the CGA and EGA tables are in flash, so there it's
/// color_for() for those as well.
/// @tparam T a pixel type that isn't indexed, or a draw target type
template <typename T>
struct color final {
    /// @brief The pixel type the colors are expressed in.
    using pixel_type = typename helpers::color_from<T>::pixel_type;
    /// @brief The type the colors are defined in before conversion.
    using source_type = rgb_pixel<24>;
    /// @brief All channels zero: transparent for pixels with alpha, black otherwise.
    static constexpr pixel_type transparent = helpers::color_from<T>::transparent();
    /// @brief alice blue (#F0F8FF).
    static constexpr pixel_type alice_blue = helpers::color_from<T>::get(source_type(240, 248, 255));
    /// @brief antique white (#FAEBD7).
    static constexpr pixel_type antique_white = helpers::color_from<T>::get(source_type(250, 235, 215));
    /// @brief aqua (#00FFFF).
    static constexpr pixel_type aqua = helpers::color_from<T>::get(source_type(0, 255, 255));
    /// @brief aquamarine (#7FFFD4).
    static constexpr pixel_type aquamarine = helpers::color_from<T>::get(source_type(127, 255, 212));
    /// @brief azure (#F0FFFF).
    static constexpr pixel_type azure = helpers::color_from<T>::get(source_type(240, 255, 255));
    /// @brief beige (#F5F5DC).
    static constexpr pixel_type beige = helpers::color_from<T>::get(source_type(245, 245, 220));
    /// @brief bisque (#FFE4C4).
    static constexpr pixel_type bisque = helpers::color_from<T>::get(source_type(255, 228, 196));
    /// @brief black (#000000).
    static constexpr pixel_type black = helpers::color_from<T>::get(source_type(0, 0, 0));
    /// @brief blanched almond (#FFEBCD).
    static constexpr pixel_type blanched_almond = helpers::color_from<T>::get(source_type(255, 235, 205));
    /// @brief blue (#0000FF).
    static constexpr pixel_type blue = helpers::color_from<T>::get(source_type(0, 0, 255));
    /// @brief blue violet (#8A2BE2).
    static constexpr pixel_type blue_violet = helpers::color_from<T>::get(source_type(138, 43, 226));
    /// @brief brown (#A52A2A).
    static constexpr pixel_type brown = helpers::color_from<T>::get(source_type(165, 42, 42));
    /// @brief burly wood (#DEB887).
    static constexpr pixel_type burly_wood = helpers::color_from<T>::get(source_type(222, 184, 135));
    /// @brief cadet blue (#5F9EA0).
    static constexpr pixel_type cadet_blue = helpers::color_from<T>::get(source_type(95, 158, 160));
    /// @brief chartreuse (#7FFF00).
    static constexpr pixel_type chartreuse = helpers::color_from<T>::get(source_type(127, 255, 0));
    /// @brief chocolate (#D2691E).
    static constexpr pixel_type chocolate = helpers::color_from<T>::get(source_type(210, 105, 30));
    /// @brief coral (#FF7F50).
    static constexpr pixel_type coral = helpers::color_from<T>::get(source_type(255, 127, 80));
    /// @brief cornflower blue (#6495ED).
    static constexpr pixel_type cornflower_blue = helpers::color_from<T>::get(source_type(100, 149, 237));
    /// @brief cornsilk (#FFF8DC).
    static constexpr pixel_type cornsilk = helpers::color_from<T>::get(source_type(255, 248, 220));
    /// @brief crimson (#DC143C).
    static constexpr pixel_type crimson = helpers::color_from<T>::get(source_type(220, 20, 60));
    /// @brief cyan (#00FFFF).
    static constexpr pixel_type cyan = helpers::color_from<T>::get(source_type(0, 255, 255));
    /// @brief dark blue (#00008B).
    static constexpr pixel_type dark_blue = helpers::color_from<T>::get(source_type(0, 0, 139));
    /// @brief dark cyan (#008B8B).
    static constexpr pixel_type dark_cyan = helpers::color_from<T>::get(source_type(0, 139, 139));
    /// @brief dark goldenrod (#B8860B).
    static constexpr pixel_type dark_goldenrod = helpers::color_from<T>::get(source_type(184, 134, 11));
    /// @brief dark gray (#A9A9A9).
    static constexpr pixel_type dark_gray = helpers::color_from<T>::get(source_type(169, 169, 169));
    /// @brief dark green (#006400).
    static constexpr pixel_type dark_green = helpers::color_from<T>::get(source_type(0, 100, 0));
    /// @brief dark khaki (#BDB76B).
    static constexpr pixel_type dark_khaki = helpers::color_from<T>::get(source_type(189, 183, 107));
    /// @brief dark magenta (#8B008B).
    static constexpr pixel_type dark_magenta = helpers::color_from<T>::get(source_type(139, 0, 139));
    /// @brief dark olive green (#556B2F).
    static constexpr pixel_type dark_olive_green = helpers::color_from<T>::get(source_type(85, 107, 47));
    /// @brief dark orange (#FF8C00).
    static constexpr pixel_type dark_orange = helpers::color_from<T>::get(source_type(255, 140, 0));
    /// @brief dark orchid (#9932CC).
    static constexpr pixel_type dark_orchid = helpers::color_from<T>::get(source_type(153, 50, 204));
    /// @brief dark red (#8B0000).
    static constexpr pixel_type dark_red = helpers::color_from<T>::get(source_type(139, 0, 0));
    /// @brief dark salmon (#E9967A).
    static constexpr pixel_type dark_salmon = helpers::color_from<T>::get(source_type(233, 150, 122));
    /// @brief dark sea green (#8FBC8B).
    static constexpr pixel_type dark_sea_green = helpers::color_from<T>::get(source_type(143, 188, 139));
    /// @brief dark slate blue (#483D8B).
    static constexpr pixel_type dark_slate_blue = helpers::color_from<T>::get(source_type(72, 61, 139));
    /// @brief dark slate gray (#2F4F4F).
    static constexpr pixel_type dark_slate_gray = helpers::color_from<T>::get(source_type(47, 79, 79));
    /// @brief dark turquoise (#00CED1).
    static constexpr pixel_type dark_turquoise = helpers::color_from<T>::get(source_type(0, 206, 209));
    /// @brief dark violet (#9400D3).
    static constexpr pixel_type dark_violet = helpers::color_from<T>::get(source_type(148, 0, 211));
    /// @brief deep pink (#FF1493).
    static constexpr pixel_type deep_pink = helpers::color_from<T>::get(source_type(255, 20, 147));
    /// @brief deep sky blue (#00BFFF).
    static constexpr pixel_type deep_sky_blue = helpers::color_from<T>::get(source_type(0, 191, 255));
    /// @brief dim gray (#696969).
    static constexpr pixel_type dim_gray = helpers::color_from<T>::get(source_type(105, 105, 105));
    /// @brief dodger blue (#1E90FF).
    static constexpr pixel_type dodger_blue = helpers::color_from<T>::get(source_type(30, 144, 255));
    /// @brief firebrick (#B22222).
    static constexpr pixel_type firebrick = helpers::color_from<T>::get(source_type(178, 34, 34));
    /// @brief floral white (#FFFAF0).
    static constexpr pixel_type floral_white = helpers::color_from<T>::get(source_type(255, 250, 240));
    /// @brief forest green (#228B22).
    static constexpr pixel_type forest_green = helpers::color_from<T>::get(source_type(34, 139, 34));
    /// @brief fuchsia (#FF00FF).
    static constexpr pixel_type fuchsia = helpers::color_from<T>::get(source_type(255, 0, 255));
    /// @brief gainsboro (#DCDCDC).
    static constexpr pixel_type gainsboro = helpers::color_from<T>::get(source_type(220, 220, 220));
    /// @brief ghost white (#F8F8FF).
    static constexpr pixel_type ghost_white = helpers::color_from<T>::get(source_type(248, 248, 255));
    /// @brief gold (#FFD700).
    static constexpr pixel_type gold = helpers::color_from<T>::get(source_type(255, 215, 0));
    /// @brief goldenrod (#DAA520).
    static constexpr pixel_type goldenrod = helpers::color_from<T>::get(source_type(218, 165, 32));
    /// @brief gray (#808080).
    static constexpr pixel_type gray = helpers::color_from<T>::get(source_type(128, 128, 128));
    /// @brief green (#008000).
    static constexpr pixel_type green = helpers::color_from<T>::get(source_type(0, 128, 0));
    /// @brief green yellow (#ADFF2F).
    static constexpr pixel_type green_yellow = helpers::color_from<T>::get(source_type(173, 255, 47));
    /// @brief honeydew (#F0FFF0).
    static constexpr pixel_type honeydew = helpers::color_from<T>::get(source_type(240, 255, 240));
    /// @brief hot pink (#FF69B4).
    static constexpr pixel_type hot_pink = helpers::color_from<T>::get(source_type(255, 105, 180));
    /// @brief indian red (#CD5C5C).
    static constexpr pixel_type indian_red = helpers::color_from<T>::get(source_type(205, 92, 92));
    /// @brief indigo (#4B0082).
    static constexpr pixel_type indigo = helpers::color_from<T>::get(source_type(75, 0, 130));
    /// @brief ivory (#FFFFF0).
    static constexpr pixel_type ivory = helpers::color_from<T>::get(source_type(255, 255, 240));
    /// @brief khaki (#F0E68C).
    static constexpr pixel_type khaki = helpers::color_from<T>::get(source_type(240, 230, 140));
    /// @brief lavender (#E6E6FA).
    static constexpr pixel_type lavender = helpers::color_from<T>::get(source_type(230, 230, 250));
    /// @brief lavender blush (#FFF0F5).
    static constexpr pixel_type lavender_blush = helpers::color_from<T>::get(source_type(255, 240, 245));
    /// @brief lawn green (#7CFC00).
    static constexpr pixel_type lawn_green = helpers::color_from<T>::get(source_type(124, 252, 0));
    /// @brief lemon chiffon (#FFFACD).
    static constexpr pixel_type lemon_chiffon = helpers::color_from<T>::get(source_type(255, 250, 205));
    /// @brief light blue (#ADD8E6).
    static constexpr pixel_type light_blue = helpers::color_from<T>::get(source_type(173, 216, 230));
    /// @brief light coral (#F08080).
    static constexpr pixel_type light_coral = helpers::color_from<T>::get(source_type(240, 128, 128));
    /// @brief light cyan (#E0FFFF).
    static constexpr pixel_type light_cyan = helpers::color_from<T>::get(source_type(224, 255, 255));
    /// @brief light goldenrod yellow (#FAFAD2).
    static constexpr pixel_type light_goldenrod_yellow = helpers::color_from<T>::get(source_type(250, 250, 210));
    /// @brief light green (#90EE90).
    static constexpr pixel_type light_green = helpers::color_from<T>::get(source_type(144, 238, 144));
    /// @brief light gray (#D3D3D3).
    static constexpr pixel_type light_gray = helpers::color_from<T>::get(source_type(211, 211, 211));
    /// @brief light pink (#FFB6C1).
    static constexpr pixel_type light_pink = helpers::color_from<T>::get(source_type(255, 182, 193));
    /// @brief light salmon (#FFA07A).
    static constexpr pixel_type light_salmon = helpers::color_from<T>::get(source_type(255, 160, 122));
    /// @brief light sea green (#20B2AA).
    static constexpr pixel_type light_sea_green = helpers::color_from<T>::get(source_type(32, 178, 170));
    /// @brief light sky blue (#87CEFA).
    static constexpr pixel_type light_sky_blue = helpers::color_from<T>::get(source_type(135, 206, 250));
    /// @brief light slate gray (#778899).
    static constexpr pixel_type light_slate_gray = helpers::color_from<T>::get(source_type(119, 136, 153));
    /// @brief light steel blue (#B0C4DE).
    static constexpr pixel_type light_steel_blue = helpers::color_from<T>::get(source_type(176, 196, 222));
    /// @brief light yellow (#FFFFE0).
    static constexpr pixel_type light_yellow = helpers::color_from<T>::get(source_type(255, 255, 224));
    /// @brief lime (#00FF00).
    static constexpr pixel_type lime = helpers::color_from<T>::get(source_type(0, 255, 0));
    /// @brief lime green (#32CD32).
    static constexpr pixel_type lime_green = helpers::color_from<T>::get(source_type(50, 205, 50));
    /// @brief linen (#FAF0E6).
    static constexpr pixel_type linen = helpers::color_from<T>::get(source_type(250, 240, 230));
    /// @brief magenta (#FF00FF).
    static constexpr pixel_type magenta = helpers::color_from<T>::get(source_type(255, 0, 255));
    /// @brief maroon (#800000).
    static constexpr pixel_type maroon = helpers::color_from<T>::get(source_type(128, 0, 0));
    /// @brief medium aquamarine (#66CDAA).
    static constexpr pixel_type medium_aquamarine = helpers::color_from<T>::get(source_type(102, 205, 170));
    /// @brief medium blue (#0000CD).
    static constexpr pixel_type medium_blue = helpers::color_from<T>::get(source_type(0, 0, 205));
    /// @brief medium orchid (#BA55D3).
    static constexpr pixel_type medium_orchid = helpers::color_from<T>::get(source_type(186, 85, 211));
    /// @brief medium purple (#9370DB).
    static constexpr pixel_type medium_purple = helpers::color_from<T>::get(source_type(147, 112, 219));
    /// @brief medium sea green (#3CB371).
    static constexpr pixel_type medium_sea_green = helpers::color_from<T>::get(source_type(60, 179, 113));
    /// @brief medium slate blue (#7B68EE).
    static constexpr pixel_type medium_slate_blue = helpers::color_from<T>::get(source_type(123, 104, 238));
    /// @brief medium spring green (#00FA9A).
    static constexpr pixel_type medium_spring_green = helpers::color_from<T>::get(source_type(0, 250, 154));
    /// @brief medium turquoise (#48D1CC).
    static constexpr pixel_type medium_turquoise = helpers::color_from<T>::get(source_type(72, 209, 204));
    /// @brief medium violet red (#C71585).
    static constexpr pixel_type medium_violet_red = helpers::color_from<T>::get(source_type(199, 21, 133));
    /// @brief midnight blue (#191970).
    static constexpr pixel_type midnight_blue = helpers::color_from<T>::get(source_type(25, 25, 112));
    /// @brief mint cream (#F5FFFA).
    static constexpr pixel_type mint_cream = helpers::color_from<T>::get(source_type(245, 255, 250));
    /// @brief misty rose (#FFE4E1).
    static constexpr pixel_type misty_rose = helpers::color_from<T>::get(source_type(255, 228, 225));
    /// @brief moccasin (#FFE4B5).
    static constexpr pixel_type moccasin = helpers::color_from<T>::get(source_type(255, 228, 181));
    /// @brief navajo white (#FFDEAD).
    static constexpr pixel_type navajo_white = helpers::color_from<T>::get(source_type(255, 222, 173));
    /// @brief navy (#000080).
    static constexpr pixel_type navy = helpers::color_from<T>::get(source_type(0, 0, 128));
    /// @brief old lace (#FDF5E6).
    static constexpr pixel_type old_lace = helpers::color_from<T>::get(source_type(253, 245, 230));
    /// @brief olive (#808000).
    static constexpr pixel_type olive = helpers::color_from<T>::get(source_type(128, 128, 0));
    /// @brief olive drab (#6B8E23).
    static constexpr pixel_type olive_drab = helpers::color_from<T>::get(source_type(107, 142, 35));
    /// @brief orange (#FFA500).
    static constexpr pixel_type orange = helpers::color_from<T>::get(source_type(255, 165, 0));
    /// @brief orange red (#FF4500).
    static constexpr pixel_type orange_red = helpers::color_from<T>::get(source_type(255, 69, 0));
    /// @brief orchid (#DA70D6).
    static constexpr pixel_type orchid = helpers::color_from<T>::get(source_type(218, 112, 214));
    /// @brief pale goldenrod (#EEE8AA).
    static constexpr pixel_type pale_goldenrod = helpers::color_from<T>::get(source_type(238, 232, 170));
    /// @brief pale green (#98FB98).
    static constexpr pixel_type pale_green = helpers::color_from<T>::get(source_type(152, 251, 152));
    /// @brief pale turquoise (#AFEEEE).
    static constexpr pixel_type pale_turquoise = helpers::color_from<T>::get(source_type(175, 238, 238));
    /// @brief pale violet red (#DB7093).
    static constexpr pixel_type pale_violet_red = helpers::color_from<T>::get(source_type(219, 112, 147));
    /// @brief papaya whip (#FFEFD5).
    static constexpr pixel_type papaya_whip = helpers::color_from<T>::get(source_type(255, 239, 213));
    /// @brief peach puff (#FFDAB9).
    static constexpr pixel_type peach_puff = helpers::color_from<T>::get(source_type(255, 218, 185));
    /// @brief peru (#CD853F).
    static constexpr pixel_type peru = helpers::color_from<T>::get(source_type(205, 133, 63));
    /// @brief pink (#FFC0CB).
    static constexpr pixel_type pink = helpers::color_from<T>::get(source_type(255, 192, 203));
    /// @brief plum (#DDA0DD).
    static constexpr pixel_type plum = helpers::color_from<T>::get(source_type(221, 160, 221));
    /// @brief powder blue (#B0E0E6).
    static constexpr pixel_type powder_blue = helpers::color_from<T>::get(source_type(176, 224, 230));
    /// @brief purple (#800080).
    static constexpr pixel_type purple = helpers::color_from<T>::get(source_type(128, 0, 128));
    /// @brief red (#FF0000).
    static constexpr pixel_type red = helpers::color_from<T>::get(source_type(255, 0, 0));
    /// @brief rosy brown (#BC8F8F).
    static constexpr pixel_type rosy_brown = helpers::color_from<T>::get(source_type(188, 143, 143));
    /// @brief royal blue (#4169E1).
    static constexpr pixel_type royal_blue = helpers::color_from<T>::get(source_type(65, 105, 225));
    /// @brief saddle brown (#8B4513).
    static constexpr pixel_type saddle_brown = helpers::color_from<T>::get(source_type(139, 69, 19));
    /// @brief salmon (#FA8072).
    static constexpr pixel_type salmon = helpers::color_from<T>::get(source_type(250, 128, 114));
    /// @brief sandy brown (#F4A460).
    static constexpr pixel_type sandy_brown = helpers::color_from<T>::get(source_type(244, 164, 96));
    /// @brief sea green (#2E8B57).
    static constexpr pixel_type sea_green = helpers::color_from<T>::get(source_type(46, 139, 87));
    /// @brief sea shell (#FFF5EE).
    static constexpr pixel_type sea_shell = helpers::color_from<T>::get(source_type(255, 245, 238));
    /// @brief sienna (#A0522D).
    static constexpr pixel_type sienna = helpers::color_from<T>::get(source_type(160, 82, 45));
    /// @brief silver (#C0C0C0).
    static constexpr pixel_type silver = helpers::color_from<T>::get(source_type(192, 192, 192));
    /// @brief sky blue (#87CEEB).
    static constexpr pixel_type sky_blue = helpers::color_from<T>::get(source_type(135, 206, 235));
    /// @brief slate blue (#6A5ACD).
    static constexpr pixel_type slate_blue = helpers::color_from<T>::get(source_type(106, 90, 205));
    /// @brief slate gray (#708090).
    static constexpr pixel_type slate_gray = helpers::color_from<T>::get(source_type(112, 128, 144));
    /// @brief snow (#FFFAFA).
    static constexpr pixel_type snow = helpers::color_from<T>::get(source_type(255, 250, 250));
    /// @brief spring green (#00FF7F).
    static constexpr pixel_type spring_green = helpers::color_from<T>::get(source_type(0, 255, 127));
    /// @brief steel blue (#4682B4).
    static constexpr pixel_type steel_blue = helpers::color_from<T>::get(source_type(70, 130, 180));
    /// @brief tan (#D2B48C).
    static constexpr pixel_type tan = helpers::color_from<T>::get(source_type(210, 180, 140));
    /// @brief teal (#008080).
    static constexpr pixel_type teal = helpers::color_from<T>::get(source_type(0, 128, 128));
    /// @brief thistle (#D8BFD8).
    static constexpr pixel_type thistle = helpers::color_from<T>::get(source_type(216, 191, 216));
    /// @brief tomato (#FF6347).
    static constexpr pixel_type tomato = helpers::color_from<T>::get(source_type(255, 99, 71));
    /// @brief turquoise (#40E0D0).
    static constexpr pixel_type turquoise = helpers::color_from<T>::get(source_type(64, 224, 208));
    /// @brief violet (#EE82EE).
    static constexpr pixel_type violet = helpers::color_from<T>::get(source_type(238, 130, 238));
    /// @brief wheat (#F5DEB3).
    static constexpr pixel_type wheat = helpers::color_from<T>::get(source_type(245, 222, 179));
    /// @brief white (#FFFFFF).
    static constexpr pixel_type white = helpers::color_from<T>::get(source_type(255, 255, 255));
    /// @brief white smoke (#F5F5F5).
    static constexpr pixel_type white_smoke = helpers::color_from<T>::get(source_type(245, 245, 245));
    /// @brief yellow (#FFFF00).
    static constexpr pixel_type yellow = helpers::color_from<T>::get(source_type(255, 255, 0));
    /// @brief yellow green (#9ACD32).
    static constexpr pixel_type yellow_green = helpers::color_from<T>::get(source_type(154, 205, 50));
};
}  // namespace gfx
#endif
