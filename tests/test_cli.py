#!/usr/bin/env python3
"""End-to-end export and input validation checks; no third-party dependencies."""
import importlib.util
import json
import math
import pathlib
import struct
import subprocess
import sys
import tempfile
import zlib

binary = pathlib.Path(sys.argv[1]).resolve()
root = pathlib.Path(__file__).resolve().parents[1]


def run(*args, success=True):
    result = subprocess.run([str(binary), *map(str, args)], capture_output=True, text=True)
    assert (result.returncode == 0) == success, (args, result.stdout, result.stderr)
    return result


def read_pfm(path):
    with path.open("rb") as stream:
        assert stream.readline() == b"PF\n"
        w, h = map(int, stream.readline().split())
        assert stream.readline() == b"-1.0\n"
        data = stream.read()
    assert len(data) == w * h * 12
    values = struct.unpack("<" + "f" * (w * h * 3), data)
    assert all(math.isfinite(v) and v >= 0 for v in values)
    return w, h, values


with tempfile.TemporaryDirectory(prefix="fog-tests-") as directory:
    path = pathlib.Path(directory)
    ppm, pfm, metrics = path / "frame.ppm", path / "frame.pfm", path / "run.json"
    base = ["--width", 37, "--height", 21, "--volume-size", 16, "--step-size", 0.08,
            "--output", ppm, "--linear-output", pfm]
    run(*base, "--warmup", 1, "--repeats", 3, "--metrics", metrics)
    data = json.loads(metrics.read_text())
    assert data["cpu_threads"] == 1 and data["backend"] == "cpu"
    assert data["model_version"] == "fog-v1" and data["warmup"] == 1
    assert len(data["samples"]) == data["repeats"] == 3
    assert all(s["call_wall_ms"] >= s["render_ms"] > 0 for s in data["samples"])
    assert data["render_median_ms"] == sorted(s["render_ms"] for s in data["samples"])[1]
    assert data["render_iqr_ms"] >= 0
    with ppm.open("rb") as stream:
        assert stream.readline() == b"P6\n" and stream.readline() == b"37 21\n"
        assert stream.readline() == b"255\n"
        display_pixels = stream.read()
    assert len(display_pixels) == 37 * 21 * 3 and len(set(display_pixels)) > 20
    assert read_pfm(pfm)[:2] == (37, 21)
    original_pfm = pfm.read_bytes()
    run(*base)
    assert pfm.read_bytes() == original_pfm
    run(*base, "--scene", "empty")
    empty = pfm.read_bytes()
    assert empty != original_pfm
    run(*base, "--density", 0)
    assert pfm.read_bytes() == empty
    run(*base, "--extinction", 0)
    assert pfm.read_bytes() == empty
    run(*base, "--scene", "uniform", "--camera", "front", "--no-ground")
    assert pfm.read_bytes() != original_pfm
    run(*base, "--scene", "layered")
    layered = pfm.read_bytes()
    run(*base, "--scene", "layered", "--density", 0)
    layered_background = pfm.read_bytes()
    assert layered != layered_background
    run(*base, "--scene", "layered", "--extinction", 0)
    assert pfm.read_bytes() == layered_background

    spec = importlib.util.spec_from_file_location("png", root / "scripts/ppm_to_png.py")
    png = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(png)
    target = path / "preview.png"
    png.convert(ppm, target)
    encoded = target.read_bytes()
    assert encoded[:8] == b"\x89PNG\r\n\x1a\n"
    offset, compressed = 8, b""
    while offset < len(encoded):
        size = struct.unpack(">I", encoded[offset:offset + 4])[0]
        kind = encoded[offset + 4:offset + 8]
        payload = encoded[offset + 8:offset + 8 + size]
        crc = struct.unpack(">I", encoded[offset + 8 + size:offset + 12 + size])[0]
        assert zlib.crc32(kind + payload) & 0xffffffff == crc
        if kind == b"IDAT":
            compressed += payload
        offset += 12 + size
    assert len(zlib.decompress(compressed)) == 21 * (1 + 37 * 3)

    native = path / "native.png"
    run(*base, "--output", native)
    encoded = native.read_bytes()
    assert encoded[:8] == b"\x89PNG\r\n\x1a\n"
    offset, compressed = 8, b""
    while offset < len(encoded):
        size = struct.unpack(">I", encoded[offset:offset + 4])[0]
        kind = encoded[offset + 4:offset + 8]
        payload = encoded[offset + 8:offset + 8 + size]
        crc = struct.unpack(">I", encoded[offset + 8 + size:offset + 12 + size])[0]
        assert zlib.crc32(kind + payload) & 0xffffffff == crc
        if kind == b"IDAT":
            compressed += payload
        offset += 12 + size
    raw = zlib.decompress(compressed)
    assert raw == b"".join(b"\0" + display_pixels[y*37*3:(y+1)*37*3] for y in range(21))

    assert "single-threaded" in run("--list-backends").stdout
    assert "Usage:" in run("--help").stdout
    for bad in (["--backend", "cuda"], ["--width", -1], ["--width", "32bad"],
                ["--step-size", 0], ["--step-size", "nan"], ["--volume-size", 1],
                ["--repeats", 0], ["--scene", "unknown"], ["--camera", "unknown"],
                ["--exposure", -1], ["--output", "wrong.jpg"], ["--height"]):
        assert "Error:" in run(*bad, success=False).stderr

print("CLI tests passed: export, metrics, presets, PNG integrity, invalid inputs, unavailable backend.")
