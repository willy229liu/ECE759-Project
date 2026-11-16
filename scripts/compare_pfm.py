#!/usr/bin/env python3
"""Compare the linear RGB PFM images written by Fog Lab."""

import argparse
from array import array
import math
from pathlib import Path
import sys


def read_pfm(path):
    with path.open("rb") as stream:
        if stream.readline().strip() != b"PF":
            raise ValueError(f"{path} is not an RGB PFM")
        width, height = map(int, stream.readline().split())
        scale = float(stream.readline())
        if width < 1 or height < 1 or scale != -1:
            raise ValueError(f"{path} must use the Fog Lab PFM format (scale -1, little-endian)")
        data = stream.read()
    if len(data) != width * height * 12:
        raise ValueError(f"{path} has an invalid RGB payload length")
    pixels = array("f")
    pixels.frombytes(data)
    if sys.byteorder != "little":
        pixels.byteswap()
    return (width, height), pixels


def compare(reference, candidate):
    (width, height), expected = read_pfm(reference)
    size, actual = read_pfm(candidate)
    if size != (width, height):
        raise ValueError("Image dimensions differ")
    sum_squares = max_abs = 0.0
    worst = 0
    for i, (a, b) in enumerate(zip(expected, actual)):
        diff = abs(a - b)
        if not math.isfinite(diff):
            raise ValueError(f"Nonfinite pixel value at stored RGB index {i}")
        sum_squares += diff * diff
        if diff > max_abs:
            max_abs, worst = diff, i
    row, x = divmod(worst // 3, width)
    return math.sqrt(sum_squares / len(expected)), max_abs, (x, height - 1 - row, "RGB"[worst % 3])


def limit(value):
    threshold = float(value)
    if not math.isfinite(threshold) or threshold < 0:
        raise argparse.ArgumentTypeError("Threshold must be finite and nonnegative")
    return threshold


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--max-rmse", type=limit)
    parser.add_argument("--max-abs", type=limit, help="maximum absolute channel difference")
    args = parser.parse_args()
    try:
        rmse, max_abs, (x, y, channel) = compare(args.reference, args.candidate)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    print(f"RMSE {rmse:.9g} | max abs {max_abs:.9g} | worst ({x}, {y}, {channel}), top-left origin")
    if (args.max_rmse is not None and rmse > args.max_rmse) or (args.max_abs is not None and max_abs > args.max_abs):
        print("Image error exceeds the requested threshold.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
