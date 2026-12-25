# Copyright (c) 2023 honey the codewitch
#
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_HTCW_GFX)
zephyr_library()
zephyr_include_directories(../src)
zephyr_library_include_directories(../src)
zephyr_interface_library_named(HTCW_GFX)
zephyr_library_sources(
    ../src/source/gfx_auto_image.cpp
    ../src/source/gfx_compression.cpp
    ../src/source/gfx_core.cpp
    ../src/source/gfx_draw_cache.cpp
    ../src/source/gfx_draw_image.cpp
    ../src/source/gfx_draw_shadow.cpp
    ../src/source/gfx_font.cpp
    ../src/source/gfx_image.cpp
    ../src/source/gfx_jpg_image.cpp
    ../src/source/gfx_memory.cpp
    ../src/source/gfx_png_image.cpp
    ../src/source/gfx_svg_fonts.cpp
    ../src/source/gfx_svg_image.cpp
    ../src/source/gfx_svg_images.cpp
    ../src/source/gfx_svg_raster_fonts.cpp
    ../src/source/gfx_text.cpp
    ../src/source/gfx_ttf_font.cpp
    ../src/source/gfx_tvg_image.cpp
    ../src/source/gfx_vector_font.cpp
    ../src/source/gfx_vector_image.cpp
    ../src/source/gfx_vlw_font.cpp
    ../src/source/gfx_win_font.cpp
)
if(CONFIG_HTCW_GFX_STATIC_HEAP)
    # (for everything, as gfx and the code that uses it have to see the same one)
    zephyr_compile_definitions(GFX_STATIC_HEAP=${CONFIG_HTCW_GFX_STATIC_HEAP_SIZE})
endif()
zephyr_library_link_libraries(HTCW_GFX)
target_link_libraries(HTCW_GFX INTERFACE zephyr_interface)

endif()
