#### [← Back to index](index.md)

<a name="15"></a>

# 15. Platform notes

GFX itself is the same everywhere. What differs is how each platform builds a library, and most of what's here is about Arduino.

- 15.1 [Arduino](#15.1)
- 15.2 [ESP-IDF](#15.2)
- 15.3 [PlatformIO](#15.3)
- 15.4 [Zephyr](#15.4)

<a name="15.1"></a>

## 15.1 Arduino

Install `htcw_gfx` with the Library Manager, along with the dependencies it offers. There's a sketch to try in `examples/hello_ascii`. It draws to the serial monitor, so it needs no display.

### The board's core has to compile as C++17

If it doesn't, the build stops with *gfx3 requires C++17 or better*. The core sets the language version, and Arduino gives a library no way to ask for another. Some cores also have no `FS.h`, which htcw_io includes unless `IO_NO_FS` is defined, so on those the error is *FS.h: No such file or directory*.

| core | flags to add |
| --- | --- |
| ESP32 3.x, ESP8266 3.x, RP2040 (arduino-pico), STM32, Teensy 4 | none |
| UNO R4 | `-DIO_NO_FS` |
| ESP32 2.x | `-std=gnu++17` |
| AVR, SAMD, Mbed | `-std=gnu++17 -DIO_NO_FS` |

To add them, make a file called `platform.local.txt` in the same folder as the core's `platform.txt`, with this in it:
```
compiler.cpp.extra_flags=-std=gnu++17 -DIO_NO_FS
```
The core is in the `packages` folder of Arduino's data folder, under `<vendor>/hardware/<architecture>/<version>`. The data folder is:

| | |
| --- | --- |
| Windows | `%LOCALAPPDATA%\Arduino15` |
| macOS | `~/Library/Arduino15` |
| Linux | `~/.arduino15` |

Each version of a core has a folder of its own, so the file has to be made again when the core is updated. With `arduino-cli` you can leave the core alone, and pass it with each build:
```
arduino-cli compile --build-property "compiler.cpp.extra_flags=-std=gnu++17 -DIO_NO_FS" ...
```

<a name="15.1.settings"></a>

### Settings go in `gfx_conf.h`, beside the library

Arduino has no place for a sketch to define the [configuration symbols](configuration.md), and defining them in the sketch doesn't work: GFX's own source files wouldn't see them. Put them in a file called `gfx_conf.h` in your sketchbook's `libraries` folder, beside GFX's folder and not inside it:
```
Arduino/libraries/gfx_conf.h
Arduino/libraries/htcw_gfx/
```
It's an ordinary header:
```cpp
#pragma once
#define GFX_NO_DRAW_HEAP
#define GFX_HUFFMAN_BITS 6
```

- **It can't go in the sketch's folder.** Arduino doesn't let libraries see that one.
- **It applies to every sketch.**
- **After you add or delete it, do a clean build**: `arduino-cli compile --clean`, or build for another board and then switch back. Otherwise some of GFX may be left as it was. Edits to it are picked up without that.
- **It can't set the C++ standard or `IO_NO_FS`.** The first is the compiler's, and htcw_io doesn't read this file. Those need the flags above.

### Arduino's `round` and `abs` are macros

On AVR both are, and on SAMD `abs` is. A macro takes over any function of the same name, so in a sketch these don't compile there. Parentheses around the name keep the macro out, and work on every platform:
```cpp
fixed24_8 v(2);
int a = (v.round)();       // not v.round()
int b = (math::abs)(-3);   // not math::abs(-3)
```

### Files are opened first

`file_stream` takes an open Arduino `File`, and not a name as it does elsewhere. The `File` has to outlive the stream:
```cpp
File f = SPIFFS.open("/Poppins-Regular.ttf");
file_stream file(f);
ttf_font_decoder decoder(file);
```
With `IO_NO_FS` there's no `file_stream`. Fonts and images can come from flash instead, through a `const_buffer_stream`, or a `progmem_stream` on AVR and the ESP8266 ([section 11.4](memory.md#11.4)).

### Everything is under `src`

Arduino only compiles what's in a library's `src` folder, and only that folder goes on the include path. That's why GFX's headers are in `src` and its source files in `src/source`, rather than in `include` and `source`.

<a name="15.2"></a>

## 15.2 ESP-IDF

Use `idf.py menuconfig` for the [configuration symbols](configuration.md). They're under *Component config*, *HTCW GFX Configuration*. In `sdkconfig` each has `CONFIG_HTCW_` in front of its name: `GFX_STRICT` is `CONFIG_HTCW_GFX_STRICT`.

The menu passes them to GFX and to every component that requires it, so don't define the same ones by hand as well. It doesn't have `IO_NO_FS`, the platform symbols, or those that are code: `GFX_DRAW_ALLOCATOR`, `GFX_DEFAULT_ALLOCATOR` and the static heap's lock.

`GFX_STATIC_HEAP` is two settings there: whether to have one, and its size, which can be any number of bytes (64 KB to begin with). There's a third to put it in PSRAM, if *Allow .bss segment placed in external memory* is on.

<a name="15.3"></a>

## 15.3 PlatformIO

Many platforms still default to C++11 or C++14. The library asks for C++17 for its own files, but your project has to ask for itself:
```ini
build_unflags = -std=gnu++11 -std=gnu++14
build_flags = -std=gnu++17
```
Configuration symbols go in `build_flags` too, such as `-DGFX_NO_DRAW_HEAP`. They reach GFX, its dependencies and your code alike, with the Arduino framework as well, so `IO_NO_FS` works there.

<a name="15.4"></a>

## 15.4 Zephyr

GFX and its dependencies are four modules, and each has to be enabled in `prj.conf`: `CONFIG_HTCW_BITS`, `CONFIG_HTCW_IO`, `CONFIG_HTCW_ML` and `CONFIG_HTCW_GFX`. It also needs `CONFIG_STD_CPP17` or later, because Zephyr's default is older, and `CONFIG_REQUIRES_FULL_LIBCPP`.

[← Migrating from GFX 2.x](migrating.md)

[Back to index](index.md)
