cmake_minimum_required(VERSION 3.24)
if(NOT DEFINED IDF_TARGET)
    project(htcw_gfx VERSION 3.0.0)

    include(FetchContent)
    # the markup reader, for svg, and brings in htcw_io and htcw_bits
    FetchContent_Declare(htcw_ml
        GIT_REPOSITORY https://github.com/codewitch-honey-crisis/htcw_ml.git
        GIT_TAG 0.3.2
        GIT_SHALLOW ON
        FIND_PACKAGE_ARGS 0.3.2
    )
    FetchContent_MakeAvailable(htcw_ml)

    # (a new source file goes in three lists: this one, the ESP-IDF one below, and
    # zephyr/CMakeLists.txt. PlatformIO and Arduino find theirs.)
    add_library(htcw_gfx STATIC
        src/source/gfx_auto_image.cpp
        src/source/gfx_compression.cpp
        src/source/gfx_core.cpp
        src/source/gfx_draw_cache.cpp
        src/source/gfx_draw_image.cpp
        src/source/gfx_draw_shadow.cpp
        src/source/gfx_font.cpp
        src/source/gfx_image.cpp
        src/source/gfx_jpg_image.cpp
        src/source/gfx_memory.cpp
        src/source/gfx_png_image.cpp
        src/source/gfx_svg_fonts.cpp
        src/source/gfx_svg_image.cpp
        src/source/gfx_svg_images.cpp
        src/source/gfx_svg_raster_fonts.cpp
        src/source/gfx_text.cpp
        src/source/gfx_ttf_font.cpp
        src/source/gfx_tvg_image.cpp
        src/source/gfx_vector_font.cpp
        src/source/gfx_vector_image.cpp
        src/source/gfx_vlw_font.cpp
        src/source/gfx_win_font.cpp
        # The headers, for the editor: VS Code's CMake Tools only tells IntelliSense
        # how to parse files that belong to a target. Unlisted, a header loses its
        # include path as soon as CMake has configured. They aren't compiled.
        src/gfx.h
        src/htcw_gfx.h
        src/gfx.hpp
        src/gfx_auto_image.hpp
        src/gfx_bitmap.hpp
        src/gfx_color.hpp
        src/gfx_compression.hpp
        src/gfx_core.hpp
        src/gfx_dither.hpp
        src/gfx_draw_cache.hpp
        src/gfx_draw_common.hpp
        src/gfx_draw_copy.hpp
        src/gfx_draw_fast.hpp
        src/gfx_draw_icon.hpp
        src/gfx_draw_image.hpp
        src/gfx_draw_paint.hpp
        src/gfx_draw_raster.hpp
        src/gfx_draw_shadow.hpp
        src/gfx_draw_shapes.hpp
        src/gfx_draw_stroke.hpp
        src/gfx_draw_text.hpp
        src/gfx_edges.hpp
        src/gfx_font.hpp
        src/gfx_geometry.hpp
        src/gfx_image.hpp
        src/gfx_jpg_image.hpp
        src/gfx_math.hpp
        src/gfx_matrix.hpp
        src/gfx_memory.hpp
        src/gfx_palette.hpp
        src/gfx_pixel.hpp
        src/gfx_png_image.hpp
        src/gfx_positioning.hpp
        src/gfx_surface.hpp
        src/gfx_svg_image.hpp
        src/gfx_target.hpp
        src/gfx_text.hpp
        src/gfx_ttf_font.hpp
        src/gfx_tvg_image.hpp
        src/gfx_vector_font.hpp
        src/gfx_vector_image.hpp
        src/gfx_vlw_font.hpp
        src/gfx_win_font.hpp
    )
    target_compile_features(htcw_gfx PUBLIC cxx_std_17)
    if(MSVC)
        target_compile_options(htcw_gfx PUBLIC /Zc:__cplusplus)
    endif()
    target_link_libraries(htcw_gfx PUBLIC htcw_bits htcw_io PRIVATE htcw_ml)
    target_include_directories(htcw_gfx PUBLIC
        "${PROJECT_SOURCE_DIR}/src"
    )
else()
    # ESP-IDF component
    idf_component_register(
        SRCS
            "./src/source/gfx_auto_image.cpp"
            "./src/source/gfx_compression.cpp"
            "./src/source/gfx_core.cpp"
            "./src/source/gfx_draw_cache.cpp"
            "./src/source/gfx_draw_image.cpp"
            "./src/source/gfx_draw_shadow.cpp"
            "./src/source/gfx_font.cpp"
            "./src/source/gfx_image.cpp"
            "./src/source/gfx_jpg_image.cpp"
            "./src/source/gfx_memory.cpp"
            "./src/source/gfx_png_image.cpp"
            "./src/source/gfx_svg_fonts.cpp"
            "./src/source/gfx_svg_image.cpp"
            "./src/source/gfx_svg_images.cpp"
            "./src/source/gfx_svg_raster_fonts.cpp"
            "./src/source/gfx_text.cpp"
            "./src/source/gfx_ttf_font.cpp"
            "./src/source/gfx_tvg_image.cpp"
            "./src/source/gfx_vector_font.cpp"
            "./src/source/gfx_vector_image.cpp"
            "./src/source/gfx_vlw_font.cpp"
            "./src/source/gfx_win_font.cpp"
        INCLUDE_DIRS "./src"
        REQUIRES htcw_ml
    )

    # menuconfig's settings (see Kconfig): CONFIG_HTCW_GFX_<name> becomes GFX_<name>.
    # PUBLIC, because gfx and the code that uses it have to see the same ones.
    foreach(option
        NO_FLOATING_POINT STRICT NO_STL NO_DRAW_HEAP
        NO_DIRECT_ROWS RASTER_SMALL PAINT_SMALL NO_THIN_LINES NO_SQUEEZE NO_MIRROR)
        if(CONFIG_HTCW_GFX_${option})
            target_compile_definitions(${COMPONENT_LIB} PUBLIC GFX_${option})
        endif()
    endforeach()
    foreach(option
        DRAW_SCRATCH_SIZE DRAW_CACHE_STACK_SIZE SHADOW_STACK_SIZE SHADOW_MASK_SIZE
        GLYPH_STACK_SIZE IMAGE_STACK_SIZE VECTOR_IMAGE_CACHE_SIZE HUFFMAN_BITS)
        if(CONFIG_HTCW_GFX_${option})
            target_compile_definitions(${COMPONENT_LIB} PUBLIC GFX_${option}=${CONFIG_HTCW_GFX_${option}})
        endif()
    endforeach()
    if(CONFIG_HTCW_GFX_STATIC_HEAP)
        target_compile_definitions(${COMPONENT_LIB} PUBLIC GFX_STATIC_HEAP=${CONFIG_HTCW_GFX_STATIC_HEAP_SIZE})
        if(CONFIG_HTCW_GFX_STATIC_HEAP_IN_PSRAM)
            target_compile_definitions(${COMPONENT_LIB} PRIVATE GFX_STATIC_HEAP_ATTRIBUTE=EXT_RAM_BSS_ATTR)
        endif()
    endif()
endif()
