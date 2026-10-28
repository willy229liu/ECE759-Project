#!/usr/bin/env python3
"""Convert this renderer's P6 output to PNG using only the Python standard library."""
import argparse
import pathlib
import struct
import zlib


def convert(source, destination):
    with pathlib.Path(source).open("rb") as stream:
        if stream.readline() != b"P6\n":
            raise ValueError("Expected the renderer's binary P6 PPM file")
        width, height = map(int, stream.readline().split())
        if stream.readline() != b"255\n" or width < 1 or height < 1:
            raise ValueError("Expected 8-bit RGB PPM")
        pixels = stream.read()
    if len(pixels) != width * height * 3:
        raise ValueError("PPM pixel count does not match its dimensions")

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)

    stride = width * 3
    scanlines = b"".join(b"\0" + pixels[y * stride:(y + 1) * stride] for y in range(height))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(scanlines))
    png += chunk(b"IEND", b"")
    target = pathlib.Path(destination)
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(png)
    return width, height


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source")
    parser.add_argument("destination")
    args = parser.parse_args()
    w, h = convert(args.source, args.destination)
    print(f"Wrote {w} x {h} PNG: {args.destination}")
