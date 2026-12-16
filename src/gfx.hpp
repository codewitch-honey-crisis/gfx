#ifndef HTCW_GFX
#define HTCW_GFX
// picks the C++17 or the C++14 flavor of the headers automatically.
// (gfx_cpp14.hpp now just includes this file.) MSVC reports __cplusplus as
// 199711L unless /Zc:__cplusplus is given, so _MSVC_LANG is checked as well.
#if (defined(__cplusplus) && __cplusplus >= 201703L) || (defined(_MSVC_LANG) && _MSVC_LANG >= 201703L)
#define HTCW_GFX_CPP17
#else
#define HTCW_GFX_CPP14
#endif
#include "gfx_core.hpp"
#include "gfx_canvas.hpp"
#include "gfx_encoding.hpp"
#include "gfx_math.hpp"
#include "gfx_pixel.hpp"
#ifdef HTCW_GFX_CPP17
#include "gfx_color.hpp"
#else
#include "gfx_color_cpp14.hpp"
#endif
#include "gfx_positioning.hpp"
#include "gfx_palette.hpp"
#include "gfx_font.hpp"
#include "gfx_win_font.hpp"
#include "gfx_vlw_font.hpp"
#include "gfx_tt_font.hpp"
#include "gfx_image.hpp"
#include "gfx_bitmap.hpp"
#include "gfx_sprite.hpp"
#include "gfx_jpg_image.hpp"
#include "gfx_png_image.hpp"
#include "gfx_draw.hpp"
#endif // HTCW_GFX