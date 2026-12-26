#!/usr/bin/env python3
"""Re-saves PNGs so they take less RAM to decode. The pixels don't change.

DEFLATE decoders keep a window of their last output, 32 KB for most files. This
recompresses the picture with a smaller one, and the file grows a little.

    python3 tools/png_window.py icon.png                 (icon_1k.png)
    python3 tools/png_window.py --window 4096 -o out *.png

Needs only Python 3. Interlaced files are refused: save them without it first.
"""
import argparse
import os
import struct
import sys
import zlib

SIGNATURE = b"\x89PNG\r\n\x1a\n"
WINDOWS = (512, 1024, 2048, 4096, 8192, 16384, 32768)  # zlib can't write 256


def read_chunks(data):
    if data[:8] != SIGNATURE:
        raise ValueError("not a PNG")
    chunks, at = [], 8
    while at + 12 <= len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + size]
        crc = data[at + 8 + size:at + 12 + size]
        if len(body) != size or crc != struct.pack(">I", zlib.crc32(kind + body)):
            raise ValueError("damaged")
        chunks.append((kind, body))
        at += 12 + size
        if kind == b"IEND":
            return chunks
    raise ValueError("cut short")


def recompress(raw, window):
    best = None
    for strategy in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FILTERED):
        c = zlib.compressobj(9, zlib.DEFLATED, window.bit_length() - 1, 9, strategy)
        packed = c.compress(raw) + c.flush()
        if best is None or len(packed) < len(best):
            best = packed
    return best


def convert(data, window):
    chunks = read_chunks(data)
    if chunks[0][0] != b"IHDR" or len(chunks[0][1]) != 13:
        raise ValueError("not a PNG")
    if chunks[0][1][12] != 0:
        raise ValueError("interlaced: save it without interlacing first")
    raw = zlib.decompress(b"".join(body for kind, body in chunks if kind == b"IDAT"))
    packed = recompress(raw, window)
    if zlib.decompress(packed) != raw:
        raise ValueError("the result didn't match")
    out, written = [SIGNATURE], False
    for kind, body in chunks:
        if kind == b"IDAT":
            if written:
                continue
            body, written = packed, True
        out.append(struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body)))
    return b"".join(out)


def main():
    p = argparse.ArgumentParser(description="Re-saves PNGs so they take less RAM to decode.")
    p.add_argument("files", nargs="+")
    p.add_argument("-w", "--window", type=int, default=1024, choices=WINDOWS, help="bytes (default 1024)")
    p.add_argument("-o", "--output", help="folder for the results, under the same names (default: beside each file, with the window in the name)")
    args = p.parse_args()
    label = "%dk" % (args.window // 1024) if args.window >= 1024 else str(args.window)
    failed = False
    for path in args.files:
        try:
            with open(path, "rb") as f:
                data = f.read()
            result = convert(data, args.window)
            if args.output:
                os.makedirs(args.output, exist_ok=True)
                target = os.path.join(args.output, os.path.basename(path))
                if os.path.exists(target) and os.path.samefile(target, path):
                    raise ValueError("that would overwrite the original")
            else:
                stem, ext = os.path.splitext(path)
                target = "%s_%s%s" % (stem, label, ext)
            with open(target, "wb") as f:
                f.write(result)
            print("%s: %d -> %d bytes" % (target, len(data), len(result)))
        except (OSError, ValueError, zlib.error) as e:
            print("%s: %s" % (path, e), file=sys.stderr)
            failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
