# writes img.bin: a 200x168 rgb565 image (67,200 bytes, little endian) whose
# pixel at (x, y) is x*7 + y*13 + (x*y >> 3), as avr_test.cpp expects
import sys
W, H = 200, 168
out = bytearray()
for y in range(H):
    for x in range(W):
        v = (x * 7 + y * 13 + ((x * y) >> 3)) & 0xFFFF
        out += bytes([v & 255, v >> 8])
open(sys.argv[1] if len(sys.argv) > 1 else "img.bin", "wb").write(out)
