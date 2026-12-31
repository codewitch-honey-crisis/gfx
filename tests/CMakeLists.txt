cmake_minimum_required(VERSION 3.24)

project(gfx3_test VERSION 0.1)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_STATIC_LIBRARY_PREFIX "")
set(CMAKE_SHARED_LIBRARY_PREFIX "")

# gfx itself, which pulls its dependencies. The library's CMakeLists.txt knows
# nothing of this project: the tests are only built from this folder, as
# .github/workflows/tests.yml does.
if(NOT TARGET htcw_gfx)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_BINARY_DIR}/gfx")
endif()

add_executable(gfx3_test
    src/main.cpp
    src/test_api.cpp
    src/test_arguments.cpp
    src/test_positioning.cpp
    src/test_pixel.cpp
    src/test_bitmap.cpp
    src/test_direct_rows.cpp
    src/test_draw_fast.cpp
    src/test_math.cpp
    src/test_draw_copy.cpp
    src/test_iterators.cpp
    src/test_memory.cpp
    src/test_progmem.cpp
    src/test_draw_raster.cpp
    src/test_draw_shapes.cpp
    src/test_matrix.cpp
    src/test_geometry.cpp
    src/test_draw_stroke.cpp
    src/test_draw_paint.cpp
    src/test_draw_icon.cpp
    src/test_draw_fixed.cpp
    src/test_edges.cpp
    src/test_font.cpp
    src/test_vector_font.cpp
    src/test_dither.cpp
    src/test_shadow.cpp
    src/test_image.cpp
    src/test_vector_image.cpp
    src/test_svg.cpp
    src/test_draw_scratch.cpp
    src/test_harness.hpp
    src/test_clip.hpp
    src/test_near.hpp
    src/bmp_out.hpp
)

if(MSVC)
    # /Zc:__cplusplus so __cplusplus reports the real language level.
    # C4127 (constant condition) fires on CHECK() of compile-time values in tests.
    target_compile_options(gfx3_test PRIVATE /W4 /Zc:__cplusplus /wd4127)
    target_compile_definitions(gfx3_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(gfx3_test PRIVATE -Wall -Wextra)
endif()

# (a test makes fonts on several threads)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
target_link_libraries(gfx3_test htcw_gfx Threads::Threads)

# -DGFX3_TEST_PROGMEM_EMULATE=ON builds everything with GFX_PROGMEM_EMULATE:
# the PROGMEM code paths (memory_space::progmem as its own type, memcpy_P
# reads, no constexpr trig) run on the desktop, with plain memory, and the
# flash reads are counted. Build it in its own build folder.
option(GFX3_TEST_PROGMEM_EMULATE "Take gfx's PROGMEM code paths on the desktop" OFF)
if(GFX3_TEST_PROGMEM_EMULATE)
    target_compile_definitions(htcw_gfx PUBLIC GFX_PROGMEM_EMULATE)
endif()

# -DGFX3_TEST_STATIC_HEAP=<bytes> runs everything with GFX_STATIC_HEAP, with gfx's memory in a static array. The tests
# need a big one: 268435456. With GFX3_TEST_OTHER_DEFAULT=ON as well, there's a GFX_DEFAULT_ALLOCATOR too, which wins.
# Give it a build folder of its own.
set(GFX3_TEST_STATIC_HEAP "" CACHE STRING "Run gfx on a static heap of this many bytes")
option(GFX3_TEST_OTHER_DEFAULT "Give gfx a default allocator of the tests' own" OFF)
if(GFX3_TEST_STATIC_HEAP)
    target_compile_definitions(htcw_gfx PUBLIC GFX_STATIC_HEAP=${GFX3_TEST_STATIC_HEAP})
endif()
if(GFX3_TEST_OTHER_DEFAULT)
    # (gfx_conf.h in there defines it)
    target_include_directories(htcw_gfx PUBLIC "${PROJECT_SOURCE_DIR}/other_default")
    target_sources(gfx3_test PRIVATE other_default/other_default.cpp)
elseif(GFX3_TEST_STATIC_HEAP)
    # (gfx_conf.h in there locks the heap: a test allocates on several threads)
    target_include_directories(htcw_gfx PUBLIC "${PROJECT_SOURCE_DIR}/static_heap")
endif()
target_include_directories(gfx3_test PRIVATE
    "${PROJECT_SOURCE_DIR}/src"
)

enable_testing()
add_test(NAME gfx3_test COMMAND gfx3_test WORKING_DIRECTORY "${PROJECT_BINARY_DIR}")
