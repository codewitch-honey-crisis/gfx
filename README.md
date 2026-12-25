# gfx

![gfx](logo.png)

A device independent graphics library for embedded and IoT devices

Draw on anything

GFX draws shapes, text, images, gradients, textures and shadows into memory, or into anything else you can write a pixel to. It has no display drivers and isn't tied to a platform or framework. It needs a C++17 compiler.

**[Documentation](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/index.md)**

![A card with a shadow and the words hello, gfx, over a gradient](docs/images/hello.png)

## Getting it

The library is `htcw_gfx` everywhere. Its one direct dependency is [htcw_ml](https://github.com/codewitch-honey-crisis/htcw_ml), which brings in [htcw_io](https://github.com/codewitch-honey-crisis/htcw_io) and [htcw_bits](https://github.com/codewitch-honey-crisis/htcw_bits).

**PlatformIO**
```ini
lib_deps = codewitch-honey-crisis/htcw_gfx@^3.0.0
build_unflags = -std=gnu++11 -std=gnu++14
build_flags = -std=gnu++17
```

**ESP-IDF** (5.0 or better)
```
idf.py add-dependency "codewitch-honey-crisis/htcw_gfx^3.0.0"
```

**Arduino**

Install `htcw_gfx` with the Library Manager. The board's core has to compile as C++17 or better. Current ESP32, ESP8266, RP2040 (arduino-pico), STM32 and Teensy 4 cores do. Others need [a change to their flags](https://github.com/codewitch-honey-crisis/gfx/blob/master/docs/platforms.md).

**Zephyr**

Add `gfx`, `htcw_ml`, `htcw_io` and `htcw_bits` as modules, and in `prj.conf`:
```
CONFIG_CPP=y
CONFIG_STD_CPP17=y
CONFIG_REQUIRES_FULL_LIBCPP=y
CONFIG_HTCW_BITS=y
CONFIG_HTCW_IO=y
CONFIG_HTCW_ML=y
CONFIG_HTCW_GFX=y
```

**CMake**
```cmake
include(FetchContent)
FetchContent_Declare(htcw_gfx
    GIT_REPOSITORY https://github.com/codewitch-honey-crisis/gfx.git
    GIT_TAG 3.0.0
    GIT_SHALLOW ON
)
FetchContent_MakeAvailable(htcw_gfx)
target_link_libraries(my_app PRIVATE htcw_gfx)
```

Then, on any of them:
```cpp
#include <gfx.hpp>
using namespace gfx;
```

## Tools and documentation

https://codewitch-honey-crisis.github.io/gfx_web/

## Tests

They're a CMake project of their own, which building the library never touches:
```
cmake -S tests -B tests/build -DCMAKE_BUILD_TYPE=Release
cmake --build tests/build --config Release
ctest --test-dir tests/build -C Release --output-on-failure
```
