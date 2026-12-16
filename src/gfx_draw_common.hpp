#ifndef HTCW_GFX_DRAW_COMMON_HPP
#define HTCW_GFX_DRAW_COMMON_HPP
#include <gfx_core.hpp>
#include <gfx_palette.hpp>
#include <gfx_pixel.hpp>
#include <gfx_positioning.hpp>
namespace gfx {
namespace helpers {
bool draw_translate(spoint16 in, point16* out);
bool draw_translate(size16 in, ssize16* out);
bool draw_translate(const srect16& in, rect16* out);
bool draw_translate_adjust(const srect16& in, rect16* out);
}
}
#include <gfx_draw_point.hpp>
namespace gfx {
namespace helpers {

template <typename Source, typename Destination>
struct blend_helper {
    static constexpr gfx_result do_blend(
        const Source& src, typename Source::pixel_type spx, Destination& dst,
        point16 dstpnt, typename Destination::pixel_type* out_px) {
        gfx_result r = gfx_result::success;
        typename Destination::pixel_type bgpx;
        r = dst.point(point16(dstpnt), &bgpx);
        if (gfx_result::success != r) {
            return r;
        }
        r = convert_palette(dst, src, spx, out_px, &bgpx);
        if (gfx_result::success != r) {
            return r;
        }
        return gfx_result::success;
    }
};
static inline uint32_t pixel_byte_mul32(uint32_t x, uint32_t a) {
    uint32_t t = (x & 0xff00ff) * a;
    t = (t + ((t >> 8) & 0xff00ff) + 0x800080) >> 8;
    t &= 0xff00ff;
    x = ((x >> 8) & 0xff00ff) * a;
    x = (x + ((x >> 8) & 0xff00ff) + 0x800080);
    x &= 0xff00ff00;
    x |= t;
    return x;
}
// Porter-Duff "over" for straight (non-premultiplied) rgba8888 held as
// R<<24|G<<16|B<<8|A. fg is the color with A = 255, a its effective alpha
// (1..254). An opaque destination is the plain lerp; a transparent one just
// takes the color with alpha a; anything else is the full composite.
static inline uint32_t rgba32_over(uint32_t fg, uint32_t bg, uint32_t a) {
    const uint32_t ba = bg & 0xFFu;
    if (ba == 255u) return pixel_byte_mul32(bg, 255u - a) + pixel_byte_mul32(fg, a);
    if (ba == 0u) return (fg & 0xFFFFFF00u) | a;
    const uint32_t fw = a * 255u;           // fg weight, x255
    const uint32_t bw = ba * (255u - a);    // bg weight, x255
    const uint32_t tw = fw + bw;            // out alpha, x255 (> 0)
    const uint32_t half = tw >> 1;
    uint32_t out = (tw + 127u) / 255u;
    for (int sh = 8; sh <= 24; sh += 8) {
        const uint32_t fc = (fg >> sh) & 0xFFu, bc = (bg >> sh) & 0xFFu;
        out |= ((fc * fw + bc * bw + half) / tw) << sh;
    }
    return out;
}
template <typename Destination, typename Source, bool HasAlpha>
struct blender {
    static gfx_result point(Destination& destination, point16 pt,
                            Source& source, point16 spt,
                            typename Source::pixel_type pixel) {
        (void)spt;
        typename Destination::pixel_type px;
        gfx_result r = convert_palette(destination, source, pixel, &px);
        if (gfx_result::success != r) {
            return r;
        }
        return destination.point(pt, px);
    }
};
template <typename Destination, typename Source>
struct blender<Destination, Source, true> {
    static gfx_result point(Destination& destination, point16 pt,
                            Source& source, point16 spt,
                            typename Source::pixel_type pixel) {
        auto alpha = pixel.opacity8();
        if (0 == alpha) return gfx_result::success;
        if (255 == alpha)
            return blender<Destination, Source, false>::point(
                destination, pt, source, spt, pixel);
        (void)spt;
        // the pixel underneath is the destination's (this used to read the
        // source pixel again, so a translucent pixel was blended with itself)
        typename Destination::pixel_type dpx;
        gfx_result r = destination.point(pt, &dpx);
        if (gfx_result::success != r) {
            return r;
        }
        typename Destination::pixel_type px;
        GFX_IF_CONSTEXPR(Destination::pixel_type::template has_channel_names<channel_name::A>::value) {
            // a destination with its own alpha: composite "over", so the
            // result's alpha grows instead of being averaged
            rgba_pixel<32> bg, fg;
            r = convert_palette_to(destination, dpx, &bg);
            if (gfx_result::success != r) {
                return r;
            }
            r = convert_palette_to(source, pixel, &fg);
            if (gfx_result::success != r) {
                return r;
            }
            fg.template channel<channel_name::A>(255);
            rgba_pixel<32> out;
            out.native_value = rgba32_over(fg.native_value, bg.native_value, alpha);
            r = convert_palette_from(destination, out, &px);
        } else {
            rgb_pixel<HTCW_MAX_WORD> bg;
            r = convert_palette_to(destination, dpx, &bg);
            if (gfx_result::success != r) {
                return r;
            }
            rgb_pixel<HTCW_MAX_WORD> fg;
            r = convert_palette_to(source, pixel, &fg);
            if (gfx_result::success != r) {
                return r;
            }
            r = fg.blend8(bg, alpha, &fg);
            if (gfx_result::success != r) {
                return r;
            }
            r = convert_palette_from(destination, fg, &px);
        }
        if (gfx_result::success != r) {
            return r;
        }
        return destination.point(pt, px);
    }
};
template <typename Destination, typename Source, bool Async>
struct copy_to_helper {};
template <typename Destination, typename Source>
struct copy_to_helper<Destination, Source, false> {
    static gfx_result do_draw(const Source& src, const rect16& rct,
                              Destination& dst, point16 loc) {
        return src.copy_to(rct, dst, loc);
    }
};
template <typename Destination, typename Source>
struct copy_to_helper<Destination, Source, true> {
    static gfx_result do_draw(const Source& src, const rect16& rct,
                              Destination& dst, point16 loc) {
        return src.copy_to_async(rct, dst, loc);
    }
};

template <typename Destination, typename Source>
struct copy_from_impl_helper {
    static gfx_result do_draw(Destination& destination, const rect16& src_rect,
                              const Source& src, point16 location) {
        gfx_result r;
        rect16 srcr = src_rect.normalize().crop(src.bounds());
        rect16 dstr(location, src_rect.dimensions());
        dstr = dstr.crop(destination.bounds());
        if (srcr.width() > dstr.width()) {
            srcr.x2 = srcr.x1 + dstr.width() - 1;
        }
        if (srcr.height() > dstr.height()) {
            srcr.y2 = srcr.y1 + dstr.height() - 1;
        }
        uint16_t w = dstr.dimensions().width;
        uint16_t h = dstr.dimensions().height;
        for (uint16_t y = 0; y < h; ++y) {
            for (uint16_t x = 0; x < w; ++x) {
                typename Source::pixel_type pp;
                r = src.point(point16(x + srcr.x1, y + srcr.y1), &pp);
                if (r != gfx_result::success) return r;
                typename Destination::pixel_type p;
                r = convert_palette_from(destination, pp, &p);
                if (gfx_result::success != r) {
                    return r;
                }
                r = xdraw_point::point(destination, spoint16(x, y), p, nullptr);
                if (gfx_result::success != r) {
                    return r;
                }
            }
        }
        return gfx_result::success;
    }
};
template <typename Destination, typename Source, bool CopyTo>
struct copy_to_fast {};
template <typename Destination, typename Source>
struct copy_to_fast<Destination, Source, false> {
    static gfx_result do_copy(Destination& dst, const Source& src,
                              const rect16& src_rect, point16 location) {
        return copy_from_impl_helper<Destination, Source>::do_draw(
            dst, src_rect, src, location);
    }
};
template <typename Destination, typename Source>
struct copy_to_fast<Destination, Source, true> {
    static gfx_result do_copy(Destination& dst, const Source& src,
                              const rect16& src_rect, point16 location) {
        return src.copy_to(src_rect, dst, location);
    }
};
float cubic_hermite(float A, float B, float C, float D, float t);

bool clamp_point16(point16& pt, const rect16& bounds);

template <typename Source>
gfx_result sample_nearest(const Source& source, const rect16& src_rect, float u,
                          float v, typename Source::pixel_type* out_pixel) {
    // calculate coordinates

    point16 pt(uint16_t(u * src_rect.width() + src_rect.left()),
               uint16_t(v * src_rect.height() + src_rect.top()));

    clamp_point16(pt, src_rect);
    // return pixel
    return source.point(pt, out_pixel);
}
template <typename Source>
gfx_result sample_bilinear(const Source& source, const rect16& src_rect,
                           float u, float v,
                           typename Source::pixel_type* out_pixel) {
    using pixel_type = typename Source::pixel_type;
    using rgba_type = rgba_pixel<HTCW_MAX_WORD>;
    // calculate coordinates -> also need to offset by half a pixel to keep
    // image from shifting down and left half a pixel
    float x = (u * src_rect.width()) - 0.5f + src_rect.left();
    int xint = int(x);
    float xfract = x - floorf(x);

    float y = (v * src_rect.height()) - 0.5f + src_rect.top();
    int yint = int(y);
    float yfract = y - floorf(y);
    gfx_result r;
    // get pixels

    point16 pt00(uint16_t(xint + 0), uint16_t(yint + 0));
    point16 pt10(uint16_t(xint + 1), uint16_t(yint + 0));
    point16 pt01(uint16_t(xint + 0), uint16_t(yint + 1));
    point16 pt11(uint16_t(xint + 1), uint16_t(yint + 1));
    pixel_type px00, px10, px01, px11;
    rgba_type cpx00, cpx10, cpx01, cpx11;
    clamp_point16(pt00, src_rect);
    clamp_point16(pt10, src_rect);
    clamp_point16(pt01, src_rect);
    clamp_point16(pt11, src_rect);
    r = source.point(pt00, &px00);
    if (gfx_result::success != r) {
        return r;
    }
    r = convert_palette_to(source, px00, &cpx00);
    if (gfx_result::success != r) {
        return r;
    }
    r = source.point(pt10, &px10);
    if (gfx_result::success != r) {
        return r;
    }
    r = convert_palette_to(source, px10, &cpx10);
    if (gfx_result::success != r) {
        return r;
    }
    r = source.point(pt01, &px01);
    if (gfx_result::success != r) {
        return r;
    }
    r = convert_palette_to(source, px01, &cpx01);
    if (gfx_result::success != r) {
        return r;
    }
    r = source.point(pt11, &px11);
    if (gfx_result::success != r) {
        return r;
    }
    r = convert_palette_to(source, px11, &cpx11);
    if (gfx_result::success != r) {
        return r;
    }
    // interpolate bi-linearly!
    rgba_type ccol0;
    r = cpx00.blend(cpx10, xfract, &ccol0);
    if (gfx_result::success != r) {
        return r;
    }
    rgba_type ccol1;
    r = cpx01.blend(cpx11, xfract, &ccol1);
    if (gfx_result::success != r) {
        return r;
    }
    rgba_type ccol2;
    r = ccol0.blend(ccol1, yfract, &ccol2);
    if (gfx_result::success != r) {
        return r;
    }
    r = convert_palette_from(source, ccol2, out_pixel);
    return gfx_result::success;
}
template <typename Source>
gfx_result sample_bicubic(const Source& source, const rect16& src_rect, float u,
                          float v, typename Source::pixel_type* out_pixel) {
    using pixel_type = typename Source::pixel_type;
    using rgba_type = rgba_pixel<HTCW_MAX_WORD>;
    // calculate coordinates -> also need to offset by half a pixel to keep
    // image from shifting down and left half a pixel
    float x = (u * src_rect.width()) - 0.5f + src_rect.left();
    int xint = int(x);
    float xfract = x - floorf(x);

    float y = (v * src_rect.height()) - 0.5f + src_rect.top();
    int yint = int(y);
    float yfract = y - floorf(y);

    gfx_result r;

    point16 pt00(uint16_t(xint - 1), uint16_t(yint - 1)), pt10(uint16_t(xint + 0), uint16_t(yint - 1)),
        pt20(uint16_t(xint + 1), uint16_t(yint - 1)), pt30(uint16_t(xint + 2), uint16_t(yint - 1)),
        pt01(uint16_t(xint - 1), uint16_t(yint + 0)), pt11(uint16_t(xint + 0), uint16_t(yint + 0)),
        pt21(uint16_t(xint + 1), uint16_t(yint + 0)), pt31(uint16_t(xint + 2), uint16_t(yint + 0)),
        pt02(uint16_t(xint - 1), uint16_t(yint + 1)), pt12(uint16_t(xint + 0), uint16_t(yint + 1)),
        pt22(uint16_t(xint + 1), uint16_t(yint + 1)), pt32(uint16_t(xint + 2), uint16_t(yint + 1)),
        pt03(uint16_t(xint - 1), uint16_t(yint + 2)), pt13(uint16_t(xint + 0), uint16_t(yint + 2)),
        pt23(uint16_t(xint + 1), uint16_t(yint + 2)), pt33(uint16_t(xint + 2), uint16_t(yint + 2));

    pixel_type px00, px10, px20, px30, px01, px11, px21, px31, px02, px12, px22,
        px32, px03, px13, px23, px33;
    rgba_type cpx00, cpx10, cpx20, cpx30, cpx01, cpx11, cpx21, cpx31, cpx02,
        cpx12, cpx22, cpx32, cpx03, cpx13, cpx23, cpx33;

    rgba_type rpx;

    float d0, d1, d2, d3;

    // interpolate bi-cubically!

    // 1st row
    clamp_point16(pt00, src_rect);
    clamp_point16(pt10, src_rect);
    clamp_point16(pt20, src_rect);
    clamp_point16(pt30, src_rect);
    r = source.point(pt00, &px00);
    if (gfx_result::success != r) return r;
    r = source.point(pt10, &px10);
    if (gfx_result::success != r) return r;
    r = source.point(pt20, &px20);
    if (gfx_result::success != r) return r;
    r = source.point(pt30, &px30);
    if (gfx_result::success != r) return r;

    r = (convert_palette_to(source, px00, &cpx00));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px10, &cpx10));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px20, &cpx20));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px30, &cpx30));
    if (gfx_result::success != r) return r;

    // 2nd row
    clamp_point16(pt01, src_rect);
    clamp_point16(pt11, src_rect);
    clamp_point16(pt21, src_rect);
    clamp_point16(pt31, src_rect);
    r = source.point(pt01, &px01);
    if (gfx_result::success != r) return r;
    r = source.point(pt11, &px11);
    if (gfx_result::success != r) return r;
    r = source.point(pt21, &px21);
    if (gfx_result::success != r) return r;
    r = source.point(pt31, &px31);
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px01, &cpx01));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px11, &cpx11));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px21, &cpx21));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px31, &cpx31));
    if (gfx_result::success != r) return r;

    // 3rd row
    clamp_point16(pt02, src_rect);
    clamp_point16(pt12, src_rect);
    clamp_point16(pt22, src_rect);
    clamp_point16(pt32, src_rect);
    r = source.point(pt02, &px02);
    if (gfx_result::success != r) return r;
    r = source.point(pt12, &px12);
    if (gfx_result::success != r) return r;
    r = source.point(pt22, &px22);
    if (gfx_result::success != r) return r;
    r = source.point(pt32, &px32);
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px02, &cpx02));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px12, &cpx12));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px22, &cpx22));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px32, &cpx32));
    if (gfx_result::success != r) return r;

    // 4th row
    clamp_point16(pt03, src_rect);
    clamp_point16(pt13, src_rect);
    clamp_point16(pt23, src_rect);
    clamp_point16(pt33, src_rect);
    r = source.point(pt03, &px03);
    if (gfx_result::success != r) return r;
    r = source.point(pt13, &px13);
    if (gfx_result::success != r) return r;
    r = source.point(pt23, &px23);
    if (gfx_result::success != r) return r;
    r = source.point(pt33, &px33);
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px03, &cpx03));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px13, &cpx13));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px23, &cpx23));
    if (gfx_result::success != r) return r;
    r = (convert_palette_to(source, px33, &cpx33));
    if (gfx_result::success != r) return r;

    // Clamp the values since the curve can put the value below 0 or above 1
    const int chiR = rgba_type::channel_index_by_name<channel_name::R>::value;
    d0 = cubic_hermite((float)cpx00.template channelr_unchecked<chiR>(),
                       (float)cpx10.template channelr_unchecked<chiR>(),
                       (float)cpx20.template channelr_unchecked<chiR>(),
                       (float)cpx30.template channelr_unchecked<chiR>(), xfract);
    d1 = cubic_hermite((float)cpx01.template channelr_unchecked<chiR>(),
                       (float)cpx11.template channelr_unchecked<chiR>(),
                       (float)cpx21.template channelr_unchecked<chiR>(),
                       (float)cpx31.template channelr_unchecked<chiR>(), xfract);
    d2 = cubic_hermite((float)cpx02.template channelr_unchecked<chiR>(),
                       (float)cpx12.template channelr_unchecked<chiR>(),
                       (float)cpx22.template channelr_unchecked<chiR>(),
                       (float)cpx32.template channelr_unchecked<chiR>(), xfract);
    d3 = cubic_hermite((float)cpx03.template channelr_unchecked<chiR>(),
                       (float)cpx13.template channelr_unchecked<chiR>(),
                       (float)cpx23.template channelr_unchecked<chiR>(),
                       (float)cpx33.template channelr_unchecked<chiR>(), xfract);
    rpx.channelr<channel_name::R>(helpers::clamp(
        cubic_hermite(d0, d1, d2, d3, yfract), 0.0f, 1.0f));

    const size_t chiG =
        rgba_type::channel_index_by_name<channel_name::G>::value;
    d0 = cubic_hermite((float)cpx00.template channelr_unchecked<chiG>(),
                       (float)cpx10.template channelr_unchecked<chiG>(),
                       (float)cpx20.template channelr_unchecked<chiG>(),
                       (float)cpx30.template channelr_unchecked<chiG>(), xfract);
    d1 = cubic_hermite((float)cpx01.template channelr_unchecked<chiG>(),
                       (float)cpx11.template channelr_unchecked<chiG>(),
                       (float)cpx21.template channelr_unchecked<chiG>(),
                       (float)cpx31.template channelr_unchecked<chiG>(), xfract);
    d2 = cubic_hermite((float)cpx02.template channelr_unchecked<chiG>(),
                       (float)cpx12.template channelr_unchecked<chiG>(),
                       (float)cpx22.template channelr_unchecked<chiG>(),
                       (float)cpx32.template channelr_unchecked<chiG>(), xfract);
    d3 = cubic_hermite((float)cpx03.template channelr_unchecked<chiG>(),
                       (float)cpx13.template channelr_unchecked<chiG>(),
                       (float)cpx23.template channelr_unchecked<chiG>(),
                       (float)cpx33.template channelr_unchecked<chiG>(), xfract);
    rpx.channelr<channel_name::G>(helpers::clamp(
        cubic_hermite(d0, d1, d2, d3, yfract), 0.0f, 1.0f));

    const int chiB = rgba_type::channel_index_by_name<channel_name::B>::value;
    d0 = cubic_hermite((float)cpx00.template channelr_unchecked<chiB>(),
                       (float)cpx10.template channelr_unchecked<chiB>(),
                       (float)cpx20.template channelr_unchecked<chiB>(),
                       (float)cpx30.template channelr_unchecked<chiB>(), xfract);
    d1 = cubic_hermite((float)cpx01.template channelr_unchecked<chiB>(),
                       (float)cpx11.template channelr_unchecked<chiB>(),
                       (float)cpx21.template channelr_unchecked<chiB>(),
                       (float)cpx31.template channelr_unchecked<chiB>(), xfract);
    d2 = cubic_hermite((float)cpx02.template channelr_unchecked<chiB>(),
                       (float)cpx12.template channelr_unchecked<chiB>(),
                       (float)cpx22.template channelr_unchecked<chiB>(),
                       (float)cpx32.template channelr_unchecked<chiB>(), xfract);
    d3 = cubic_hermite((float)cpx03.template channelr_unchecked<chiB>(),
                       (float)cpx13.template channelr_unchecked<chiB>(),
                       (float)cpx23.template channelr_unchecked<chiB>(),
                       (float)cpx33.template channelr_unchecked<chiB>(), xfract);
    rpx.channelr<channel_name::B>(helpers::clamp(
        cubic_hermite(d0, d1, d2, d3, yfract), 0.0f, 1.0f));

    const size_t chiA = rgba_type::channel_index_by_name<channel_name::A>::value;
    GFX_IF_CONSTEXPR(-1 < chiA) {
        d0 = cubic_hermite(cpx00.template channelr_unchecked<chiA>(),
                           cpx10.template channelr_unchecked<chiA>(),
                           cpx20.template channelr_unchecked<chiA>(),
                           cpx30.template channelr_unchecked<chiA>(), xfract);
        d1 = cubic_hermite(cpx01.template channelr_unchecked<chiA>(),
                           cpx11.template channelr_unchecked<chiA>(),
                           cpx21.template channelr_unchecked<chiA>(),
                           cpx31.template channelr_unchecked<chiA>(), xfract);
        d2 = cubic_hermite(cpx02.template channelr_unchecked<chiA>(),
                           cpx12.template channelr_unchecked<chiA>(),
                           cpx22.template channelr_unchecked<chiA>(),
                           cpx32.template channelr_unchecked<chiA>(), xfract);
        d3 = cubic_hermite(cpx03.template channelr_unchecked<chiA>(),
                           cpx13.template channelr_unchecked<chiA>(),
                           cpx23.template channelr_unchecked<chiA>(),
                           cpx33.template channelr_unchecked<chiA>(), xfract);
        rpx.channelr<channel_name::A>(helpers::clamp(
            cubic_hermite(d0, d1, d2, d3, yfract), 0.0f, 1.0f));
    }
    return convert_palette_from(source, rpx, out_pixel);
}

}  // namespace helpers
// changes the target's pixel type to an intermediary pixel type and back again.
// Useful for downsampling or converting to grayscale
template <typename TargetType, typename PixelType>
gfx_result resample(TargetType& target) {
    size16 dim = target.dimensions();
    point16 pt;
    gfx_result r;
    for (pt.y = 0; pt.y < dim.height; ++pt.y) {
        for (pt.x = 0; pt.x < dim.width; ++pt.x) {
            typename TargetType::pixel_type px;
            r = target.point(pt, &px);
            if (gfx_result::success != r) {
                return r;
            }
            PixelType dpx;
            r = convert_palette_to(target, px, &dpx);
            if (gfx_result::success != r) {
                return r;
            }
            r = convert_palette_to(target, dpx, &px);
            if (gfx_result::success != r) {
                return r;
            }
            r = target.point(pt, px);
            if (r != gfx_result::success) {
                return r;
            }
        }
    }
    return gfx_result::success;
}

namespace helpers {
// floor/ceil integer division for any sign of numerator and a nonzero divisor
GFX_FORCE_INLINE int32_t aa_floor_div(int32_t n, int32_t d) {
    int32_t q = n / d;
    if ((n % d != 0) && ((n < 0) != (d < 0))) --q;
    return q;
}
GFX_FORCE_INLINE int32_t aa_ceil_div(int32_t n, int32_t d) {
    int32_t q = n / d;
    if ((n % d != 0) && ((n < 0) == (d < 0))) ++q;
    return q;
}
// Narrows [xs, xe] on scanline py to the pixels whose cross product with the
// segment A + t*(dx,dy) satisfies |(px-ax)*dy - (py-ay)*dx| <= thresh. Every
// pixel outside that range gets the "far" distance from the segment SDF
// routines (body and caps alike), so skipping them changes nothing. Returns
// false if no pixel on the row qualifies. The range is widened by one pixel on
// each side as a guard; the per-pixel test still decides.
GFX_FORCE_INLINE bool aa_seg_row_span(int32_t ax, int32_t ay, int32_t dx, int32_t dy,
                                     int32_t py, int32_t thresh, int* xs, int* xe) {
    const int32_t c = (py - ay) * dx;
    int32_t lo, hi;
    if (dy == 0) {
        if (c > thresh || c < -thresh) return false;
        return *xs <= *xe;
    } else if (dy > 0) {
        lo = aa_ceil_div(c - thresh, dy);
        hi = aa_floor_div(c + thresh, dy);
    } else {
        lo = aa_ceil_div(c + thresh, dy);
        hi = aa_floor_div(c - thresh, dy);
    }
    lo += ax - 1;
    hi += ax + 1;
    if (lo > *xs) *xs = (int)lo;
    if (hi < *xe) *xe = (int)hi;
    return *xs <= *xe;
}

// one empty tag type per fast path, plus a generic fallback tag
struct aa_row_565 {};
struct aa_row_rgb24 {};
struct aa_row_rgba32 {};
struct aa_row_indexed {};
struct aa_row_generic {};

// default now categorizes: indexed pixels -> indexed tag, everything else -> generic
template <typename PixelType,
          bool Indexed = PixelType::template has_channel_names<channel_name::index>::value>
struct aa_row_tag { typedef aa_row_generic type; };

template <typename PixelType>
struct aa_row_tag<PixelType, true> { typedef aa_row_indexed type; };

// fast-path overrides — all non-indexed, so the bool defaults to false
template <> struct aa_row_tag<rgb_pixel<16>,  false> { typedef aa_row_565    type; };
template <> struct aa_row_tag<rgb_pixel<24>,  false> { typedef aa_row_rgb24  type; };
template <> struct aa_row_tag<rgba_pixel<32>, false> { typedef aa_row_rgba32 type; };

// --- one overload per tag; each sees only its own code ---

template <typename Destination>
gfx_result aa_row_impl(aa_row_565, Destination& destination, spoint16 location,
                       const uint8_t* cov, size_t width,
                       typename Destination::pixel_type color, uint8_t alpha = 255) {
    if(alpha==0) return gfx_result::success;
    const int16_t minx = location.x, py = location.y;
    int16_t row_w = (int16_t)width;
    rgb_pixel<16> rgb = color;
    const uint16_t fg = rgb.native_value;
    const uint32_t fg_s = (uint32_t)(fg & 0xF81F) | ((uint32_t)(fg & 0x07E0) << 16);

    // run cache: (bg, a5) -> out. a5 is the 5-bit quantized alpha actually used
    // by the blend, so runs of nearby coverage values collapse to one blend.
    uint16_t cache_bg = 0, cache_out = 0;
    uint32_t cache_a5 = 0xFFFFFFFFu;  // impossible a5 (max 31) => first hit misses

    // Walk the row in span-sized chunks. A single span() only reaches the right
    // edge of the backing bitmap, so a row wider than the remaining bitmap row
    // spans multiple fetches. i is the column index into cov[] / the row.
    int i = 0;
    while (i < row_w) {
        gfx_span span = destination.span(point16((int16_t)(minx + i), py));
        // no pixels here (column left of / outside the bitmap): skip one column
        // and retry. this also advances past any leading out-of-bitmap gap.
        if (span.length == 0 || span.data == nullptr) {
            ++i;
            continue;
        }
        uint8_t* d = span.data;
        const int run = (int)(span.length >> 1);     // pixels available in this span
        int k = 0;                                   // pixel index within this span
        for (; k < run && i < row_w; ++k, ++i) {
            uint8_t a = cov != nullptr ? (alpha < 255 ? (uint8_t)(cov[i] * alpha / 255) : cov[i]) : alpha;  // (255*alpha/255 == alpha)
            if (0 == a) continue;
            const int j = k << 1;                    // byte offset within THIS span
            if (a >= 255) {
#ifndef HTCW_GFX_NO_SWAP
                d[j] = (uint8_t)(fg >> 8); d[j+1] = (uint8_t)fg;
#else
                d[j] = (uint8_t)fg;        d[j+1] = (uint8_t)(fg >> 8);
#endif
                continue;
            }
#ifndef HTCW_GFX_NO_SWAP
            const uint16_t bg = ((uint16_t)d[j] << 8) | (uint16_t)d[j+1];
#else
            const uint16_t bg = (uint16_t)d[j] | ((uint16_t)d[j+1] << 8);
#endif
            uint32_t a5 = (uint32_t)(a + 4) >> 3; if (a5 > 31) a5 = 31;
            uint16_t out;
            if (bg == cache_bg && a5 == cache_a5) {
                out = cache_out;
            } else {
                const uint32_t bg_s = (uint32_t)(bg & 0xF81F) | ((uint32_t)(bg & 0x07E0) << 16);
                const uint32_t bl = (bg_s + (((fg_s - bg_s) * a5) >> 5)) & 0x07E0F81F;
                out = (uint16_t)((bl & 0xFFFF) | (bl >> 16));
                cache_bg = bg; cache_a5 = a5; cache_out = out;
            }
#ifndef HTCW_GFX_NO_SWAP
            d[j] = (uint8_t)(out >> 8); d[j+1] = (uint8_t)out;
#else
            d[j] = (uint8_t)out;        d[j+1] = (uint8_t)(out >> 8);
#endif
        }
        // if the span yielded no forward progress, avoid an infinite loop
        if (k == 0) ++i;
    }
    return gfx_result::success;
}
// ============================================================================
// aa_row_rgb24 -- multi-span corrected
// ============================================================================
template <typename Destination>
gfx_result aa_row_impl(aa_row_rgb24, Destination& destination, spoint16 location,
                       const uint8_t* cov, size_t width,
                       typename Destination::pixel_type color, uint8_t alpha = 255) {
    if(alpha==0) return gfx_result::success;
    const int16_t minx = location.x, py = location.y;
    int16_t row_w = (int16_t)width;
    rgb_pixel<24> rgb = color;
    const uint32_t fg = rgb.native_value;

    // run cache: (bg, a) -> blended out
    uint32_t cache_bg = 0, cache_out = 0;
    uint32_t cache_a = 0x100u;  // impossible alpha here (a is always < 255)

    // Walk the row in span-sized chunks. A single span() only reaches the right
    // edge of the backing bitmap, so a row wider than the remaining bitmap row
    // spans multiple fetches. i indexes cov[] / the row.
    int i = 0;
    while (i < row_w) {
        gfx_span span = destination.span(point16((int16_t)(minx + i), py));
        if (span.length == 0 || span.data == nullptr) { ++i; continue; }
        uint8_t* d = span.data;
        const int run = (int)(span.length / 3);   // pixels available in this span
        int k = 0;                                // pixel index within this span
        for (; k < run && i < row_w; ++k, ++i) {
            uint8_t a = cov != nullptr ? (alpha < 255 ? (uint8_t)(cov[i] * alpha / 255) : cov[i]) : alpha;  // (255*alpha/255 == alpha)
            if (0 == a) continue;
            const int j = k * 3;
            uint32_t out;
            if (a >= 255) out = fg;
            else {
#ifndef HTCW_GFX_NO_SWAP
                const uint32_t bg = ((uint32_t)d[j] << 24) | ((uint32_t)d[j+1] << 16) | ((uint32_t)d[j+2] << 8);
#else
                // native rgb24 is R<<16|G<<8|B, stored little endian (B,G,R)
                const uint32_t bg = (uint32_t)d[j] | ((uint32_t)d[j+1] << 8) | ((uint32_t)d[j+2] << 16);
#endif
                if (bg == cache_bg && (uint32_t)a == cache_a) {
                    out = cache_out;
                } else {
                    out = pixel_byte_mul32(bg, 255 - a) + pixel_byte_mul32(fg, a);
                    cache_bg = bg; cache_a = (uint32_t)a; cache_out = out;
                }
            }
#ifndef HTCW_GFX_NO_SWAP
            d[j] = (uint8_t)(out >> 24); d[j+1] = (uint8_t)(out >> 16); d[j+2] = (uint8_t)(out >> 8);
#else
            d[j] = (uint8_t)out;  d[j+1] = (uint8_t)(out >> 8); d[j+2] = (uint8_t)(out >> 16);
#endif
        }
        if (k == 0) ++i;   // no forward progress guard
    }
    return gfx_result::success;
}

// ============================================================================
// aa_row_rgba32 -- multi-span corrected
// ============================================================================
template <typename Destination>
gfx_result aa_row_impl(aa_row_rgba32, Destination& destination, spoint16 location,
                       const uint8_t* cov, size_t width,
                       typename Destination::pixel_type color, uint8_t alpha = 255) {
    if(alpha==0) return gfx_result::success;
    const int16_t minx = location.x, py = location.y;
    int16_t row_w = (int16_t)width;
    rgba_pixel<32> rgba = color;
    rgba.template channel<channel_name::A>(255);
    const uint32_t fg = rgba.native_value;

    // run cache: (bg, a) -> blended out
    uint32_t cache_bg = 0, cache_out = 0;
    uint32_t cache_a = 0x100u;  // impossible alpha here (a is always < 255)

    // Walk the row in span-sized chunks (see rgb24 note above).
    int i = 0;
    while (i < row_w) {
        gfx_span span = destination.span(point16((int16_t)(minx + i), py));
        if (span.length == 0 || span.data == nullptr) { ++i; continue; }
        uint8_t* d = span.data;
        const int run = (int)(span.length >> 2);   // pixels available in this span
        int k = 0;                                 // pixel index within this span
        for (; k < run && i < row_w; ++k, ++i) {
            uint8_t a = cov != nullptr ? (alpha < 255 ? (uint8_t)(cov[i] * alpha / 255) : cov[i]) : alpha;  // (255*alpha/255 == alpha)
            if (0 == a) continue;
            const int j = k << 2;
            uint32_t out;
            if (a >= 255) out = fg;
            else {
#ifndef HTCW_GFX_NO_SWAP
                const uint32_t bg = ((uint32_t)d[j] << 24) | ((uint32_t)d[j+1] << 16) | ((uint32_t)d[j+2] << 8) | d[j+3];
#else
                const uint32_t bg = (uint32_t)d[j] | ((uint32_t)d[j+1] << 8) | ((uint32_t)d[j+2] << 16) | ((uint32_t)d[j+3] << 24);
#endif
                if (bg == cache_bg && (uint32_t)a == cache_a) {
                    out = cache_out;
                } else {
                    out = rgba32_over(fg, bg, (uint32_t)a);
                    cache_bg = bg; cache_a = (uint32_t)a; cache_out = out;
                }
            }
#ifndef HTCW_GFX_NO_SWAP
            d[j] = (uint8_t)(out >> 24); d[j+1] = (uint8_t)(out >> 16); d[j+2] = (uint8_t)(out >> 8); d[j+3] = (uint8_t)out;
#else
            d[j] = (uint8_t)out; d[j+1] = (uint8_t)(out >> 8); d[j+2] = (uint8_t)(out >> 16); d[j+3] = (uint8_t)(out >> 24);
#endif
        }
        if (k == 0) ++i;   // no forward progress guard
    }
    return gfx_result::success;
}
template <typename Destination>
gfx_result aa_row_impl(aa_row_generic, Destination& destination, spoint16 location,
                       const uint8_t* cov, size_t width,
                       typename Destination::pixel_type color, uint8_t alpha = 255) {
    if(alpha==0) return gfx_result::success;
    const int16_t minx = location.x, py = location.y;
    const int16_t row_w = (int16_t)width;
    typename Destination::pixel_type bgpx, dpx;
    gfx_result r;
    // run cache: (bg, cov) -> blended pixel. The read still has to happen, but
    // blend8() on wide/odd formats is the expensive part and this skips it.
    // native_value is left-packed, so the unused low bits of a pixel read back
    // from the destination are undefined -- mask before using it as a key.
    const auto px_mask = Destination::pixel_type::mask;
    typename Destination::pixel_type cache_bg, cache_out;
    uint16_t cache_c8 = 256;  // impossible coverage here (c8 is always < 255)
    for (int i = 0; i < row_w; ++i) {
        uint8_t c8 = cov != nullptr ? (alpha < 255 ? (uint8_t)(cov[i] * alpha / 255) : cov[i]) : alpha;  // (255*alpha/255 == alpha)
        if (0 == c8) continue;
        const point16 p((uint16_t)(minx + i), (uint16_t)py);
        if (c8 < 255) {
            r = destination.point(p, &bgpx);
            if (gfx_result::success != r) return r;
            if ((uint16_t)c8 == cache_c8 &&
                (bgpx.native_value & px_mask) == cache_bg.native_value) {
                dpx = cache_out;
            } else {
                GFX_IF_CONSTEXPR(Destination::pixel_type::template has_channel_names<channel_name::A>::value) {
                    // the destination has its own alpha: composite "over"
                    // (blend8 averages every channel, alpha included)
                    rgba_pixel<32> fg, bg;
                    convert_palette_to(destination, color, &fg);
                    convert_palette_to(destination, bgpx, &bg);
                    fg.template channel<channel_name::A>(255);
                    rgba_pixel<32> o;
                    o.native_value = rgba32_over(fg.native_value, bg.native_value, c8);
                    convert_palette_from(destination, o, &dpx);
                } else {
                    dpx = color.blend8(destination,bgpx, c8);
                }
                cache_bg.native_value = bgpx.native_value & px_mask;
                cache_c8 = (uint16_t)c8; cache_out = dpx;
            }
        } else {
            dpx = color;
        }
        r = destination.point(p, dpx);
        if (gfx_result::success != r) return r;
    }
    return gfx_result::success;
}

template <typename Destination>
gfx_result aa_row_impl(aa_row_indexed, Destination& destination, spoint16 location,
                       const uint8_t* cov, size_t width,
                       typename Destination::pixel_type color, uint8_t alpha = 255) {
    if(alpha==0) return gfx_result::success;
    const int16_t minx = location.x, py = location.y;
    const int16_t row_w = (int16_t)width;
    rgba_pixel<32> fgcol, bgcol;
    convert_palette_to(destination, color, &fgcol);   // resolve fg once
    typename Destination::pixel_type bgpx, dpx;
    gfx_result r;
    // run cache: (bg index, cov) -> resulting index. This is the big one --
    // a hit skips two palette conversions and a nearest-color search.
    // native_value is left-packed, so the unused low bits of a pixel read back
    // from the destination are undefined -- mask before using it as a key.
    const auto px_mask = Destination::pixel_type::mask;
    typename Destination::pixel_type cache_bg, cache_out;
    uint16_t cache_c8 = 256;  // impossible coverage here (c8 is always < 255)
    for (int i = 0; i < row_w; ++i) {
        uint8_t c8 = cov != nullptr ? (alpha < 255 ? (uint8_t)(cov[i] * alpha / 255) : cov[i]) : alpha;  // (255*alpha/255 == alpha)
        if (0 == c8) continue;
        const point16 p((uint16_t)(minx + i), (uint16_t)py);
        if (c8 < 255) {
            r = destination.point(p, &bgpx);
            if (gfx_result::success != r) return r;
            if ((uint16_t)c8 == cache_c8 &&
                (bgpx.native_value & px_mask) == cache_bg.native_value) {
                dpx = cache_out;
            } else {
                convert_palette_to(destination, bgpx, &bgcol);   // palette -> rgba
                bgcol = fgcol.blend8(bgcol, c8);                 // blend in rgba space
                convert_palette_from(destination, bgcol, &dpx);  // rgba -> nearest index
                cache_bg.native_value = bgpx.native_value & px_mask;
                cache_c8 = (uint16_t)c8; cache_out = dpx;
            }
        } else {
            dpx = color;
        }
        r = destination.point(p, dpx);
        if (gfx_result::success != r) return r;
    }
    return gfx_result::success;
}

} // namespace helpers

// public entry: picks the tag at compile time, dispatches to the one live overload
template <typename Destination>
gfx_result aa_rasterize_row(Destination& destination, spoint16 location,
                            const uint8_t* cov, size_t width,
                            typename Destination::pixel_type color, uint8_t alpha = 255) {
    typename helpers::aa_row_tag<typename Destination::pixel_type>::type tag;
    return helpers::aa_row_impl(tag, destination, location, cov, width, color, alpha);
}

}  // namespace gfx
#endif