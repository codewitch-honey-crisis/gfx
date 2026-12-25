cmake_minimum_required(VERSION 3.24)
# Draws the pictures in docs/images, with gfx itself. The fonts and images it reads
# are in the test repository, https://github.com/codewitch-honey-crisis/gfx3_test
#
#   cmake -S docs/samples -B docs/samples/build -DGFX3_DOC_ASSETS=<path to gfx3_test>
#   cmake --build docs/samples/build --config Release
#   docs/samples/build/gfx3_doc_samples          (Release\ on Visual Studio)
project(gfx3_doc_samples VERSION 0.1 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(NOT TARGET htcw_gfx)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../.." "${CMAKE_CURRENT_BINARY_DIR}/gfx3")
endif()

# (in the test repository, this is the gfx folder in it)
set(GFX3_DOC_ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/../../.." CACHE PATH "The folder with test_fonts and test_images in it")
if(NOT EXISTS "${GFX3_DOC_ASSETS}/test_fonts" OR NOT EXISTS "${GFX3_DOC_ASSETS}/test_images")
    message(FATAL_ERROR "Set GFX3_DOC_ASSETS to a copy of https://github.com/codewitch-honey-crisis/gfx3_test")
endif()

add_executable(gfx3_doc_samples main.cpp png_out.hpp)
if(MSVC)
    target_compile_definitions(gfx3_doc_samples PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
target_compile_definitions(gfx3_doc_samples PRIVATE
    GFX3_DOC_ASSETS="${GFX3_DOC_ASSETS}"
    GFX3_DOC_IMAGES="${CMAKE_CURRENT_SOURCE_DIR}/../images")
target_link_libraries(gfx3_doc_samples PRIVATE htcw_gfx)
