#!/bin/sh
# Builds avr_test.cpp for an ATmega1284 and runs it in simavr. Needs avr-g++
# (gcc-avr, avr-libc), simavr and python3, and the htcw_io, htcw_bits and htcw_ml sources
# that the test program's build fetched (configure tests/ first).
#   tests/avr/run.sh [build folder, relative to the repository, default tests/build]
set -e
here="$(cd "$(dirname "$0")" && pwd)"
root="$here/../.."
deps="$root/${1:-tests/build}/_deps"
out="${TMPDIR:-/tmp}/gfx3_avr_test"
mkdir -p "$out"
python3 "$here/make_image.py" "$out/img.bin"
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    -DIMG_BIN="\"$out/img.bin\"" \
    "$here/avr_test.cpp" "$here/img.S" "$root/src/source/gfx_core.cpp" "$root/src/source/gfx_draw_cache.cpp" -o "$out/avr_test.elf"
avr-size "$out/avr_test.elf"
# the program prints its results on UART0, then sleeps with interrupts off,
# which ends the simulation
simavr -m atmega1284 -f 16000000 "$out/avr_test.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log.txt"
grep -q ' 0 failed' "$out/log.txt"
# the matrix checks: a program of their own (the first one's flash is full)
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_matrix.cpp" "$root/src/source/gfx_core.cpp" "$root/src/source/gfx_draw_cache.cpp" -o "$out/avr_test_matrix.elf"
avr-size "$out/avr_test_matrix.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_matrix.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_matrix.txt"
grep -q ' 0 failed' "$out/log_matrix.txt"
# the geometry checks: a program of their own too
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_geometry.cpp" "$root/src/source/gfx_core.cpp" "$root/src/source/gfx_draw_cache.cpp" -o "$out/avr_test_geometry.elf"
avr-size "$out/avr_test_geometry.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_geometry.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_geometry.txt"
grep -q ' 0 failed' "$out/log_geometry.txt"
# the stroke checks: a program of their own too
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_stroke.cpp" "$root/src/source/gfx_core.cpp" "$root/src/source/gfx_draw_cache.cpp" -o "$out/avr_test_stroke.elf"
avr-size "$out/avr_test_stroke.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_stroke.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_stroke.txt"
grep -q ' 0 failed' "$out/log_stroke.txt"
# the paint checks: a program of their own too (relaxed, or its flash is full)
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -mrelax -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_paint.cpp" "$root/src/source/gfx_core.cpp" "$root/src/source/gfx_draw_cache.cpp" -o "$out/avr_test_paint.elf"
avr-size "$out/avr_test_paint.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_paint.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_paint.txt"
grep -q ' 0 failed' "$out/log_paint.txt"
# the icon checks: a program of their own too
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_icon.cpp" "$root/src/source/gfx_core.cpp" "$root/src/source/gfx_draw_cache.cpp" -o "$out/avr_test_icon.elf"
avr-size "$out/avr_test_icon.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_icon.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_icon.txt"
grep -q ' 0 failed' "$out/log_icon.txt"
# the font checks: a program of their own too (without the code it doesn't use,
# as Arduino builds: it links all of gfx's sources)
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_font.cpp" "$root/src/source/"*.cpp "$deps/htcw_io-src/src/source/io_text_encoding.cpp" "$deps/htcw_ml-src/src/source/ml_reader_fa.cpp" -o "$out/avr_test_font.elf"
avr-size "$out/avr_test_font.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_font.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_font.txt"
grep -q ' 0 failed' "$out/log_font.txt"
# the TrueType checks: a program of their own too (without the code it doesn't
# use, as Arduino builds)
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_ttf.cpp" "$root/src/source/"*.cpp "$deps/htcw_io-src/src/source/io_text_encoding.cpp" "$deps/htcw_ml-src/src/source/ml_reader_fa.cpp" -o "$out/avr_test_ttf.elf"
avr-size "$out/avr_test_ttf.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_ttf.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_ttf.txt"
grep -q ' 0 failed' "$out/log_ttf.txt"
# the dithering checks: a program of their own too (without the code it doesn't
# use, as Arduino builds)
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_dither.cpp" "$root/src/source/"*.cpp "$deps/htcw_io-src/src/source/io_text_encoding.cpp" "$deps/htcw_ml-src/src/source/ml_reader_fa.cpp" -o "$out/avr_test_dither.elf"
avr-size "$out/avr_test_dither.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_dither.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_dither.txt"
grep -q ' 0 failed' "$out/log_dither.txt"
# the shadow checks: a program of their own too (without the code it doesn't
# use, as Arduino builds)
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_shadow.cpp" "$root/src/source/"*.cpp "$deps/htcw_io-src/src/source/io_text_encoding.cpp" "$deps/htcw_ml-src/src/source/ml_reader_fa.cpp" -o "$out/avr_test_shadow.elf"
avr-size "$out/avr_test_shadow.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_shadow.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_shadow.txt"
grep -q ' 0 failed' "$out/log_shadow.txt"
# the image checks: a program of their own too (without the code it doesn't
# use, as Arduino builds)
avr-g++ -std=gnu++17 -mmcu=atmega1284 -Os -Wall -Wextra -DGFX_NO_STL -DIO_NO_FS -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/src" -I"$deps/htcw_io-src/src" -I"$deps/htcw_bits-src" -I"$deps/htcw_ml-src/src" \
    "$here/avr_test_image.cpp" "$root/src/source/"*.cpp "$deps/htcw_io-src/src/source/io_text_encoding.cpp" "$deps/htcw_ml-src/src/source/ml_reader_fa.cpp" -o "$out/avr_test_image.elf"
avr-size "$out/avr_test_image.elf"
simavr -m atmega1284 -f 16000000 "$out/avr_test_image.elf" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v '^Loaded' | tee "$out/log_image.txt"
grep -q ' 0 failed' "$out/log_image.txt"
