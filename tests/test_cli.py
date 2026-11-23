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
    assert data["model_version"] == "fog-v2" and data["warmup"] == 1
    assert len(data["samples"]) == data["repeats"] == 3
    assert all(s["call_wall_ms"] >= s["render_ms"] > 0 for s in data["samples"])
    assert data["render_median_ms"] == sorted(s["render_ms"] for s in data["samples"])[1]
    assert data["render_iqr_ms"] >= 0 and data["backend_init_ms"] >= 0
    assert data["call_wall_median_ms"] == sorted(s["call_wall_ms"] for s in data["samples"])[1]
    assert all(s["cpu_threads"] == 1 and "kernel_ms" not in s for s in data["samples"])
    with ppm.open("rb") as stream:
        assert stream.readline() == b"P6\n" and stream.readline() == b"37 21\n"
        assert stream.readline() == b"255\n"
        display_pixels = stream.read()
    assert len(display_pixels) == 37 * 21 * 3 and len(set(display_pixels)) > 20
    assert read_pfm(pfm)[:2] == (37, 21)
    original_pfm = pfm.read_bytes()
    run(*base)
    assert pfm.read_bytes() == original_pfm
    compare = [sys.executable, str(root / "scripts/compare_pfm.py"), str(pfm)]
    exact = subprocess.run([*compare, str(pfm), "--max-abs", "0"], capture_output=True, text=True)
    assert exact.returncode == 0 and "RMSE 0 | max abs 0" in exact.stdout
    modified = bytearray(original_pfm)
    start = len(modified) - 37 * 21 * 12
    struct.pack_into("<f", modified, start + 4, 20.0)
    other = path / "modified.pfm"
    other.write_bytes(modified)
    mismatch = subprocess.run([*compare, str(other), "--max-abs", "0.1"], capture_output=True, text=True)
    assert mismatch.returncode == 1 and "worst (0, 20, G)" in mismatch.stdout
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

    listing = run("--list-backends").stdout
    assert "cpu: single-threaded C++ reference renderer [available]" in listing
    for name in ("openmp", "cuda"):
        line = next(line for line in listing.splitlines() if line.startswith(name + ":"))
        if "[unavailable:" in line:
            assert "unavailable" in run("--backend", name, success=False).stderr
    if "openmp: OpenMP CPU renderer [available]" in listing:
        run(*base, "--backend", "openmp", "--threads", 3, "--warmup", 1, "--repeats", 2, "--metrics", metrics)
        assert pfm.read_bytes() == original_pfm
        data = json.loads(metrics.read_text())
        assert data["backend"] == "openmp" and data["cpu_threads"] == 3 and data["requested_threads"] == 3
        assert all(s["cpu_threads"] == 3 and s["call_wall_ms"] >= s["render_ms"] > 0 for s in data["samples"])
        run(*base, "--backend", "openmp", "--metrics", metrics)
        data = json.loads(metrics.read_text())
        assert data["requested_threads"] == 0 and data["cpu_threads"] >= 1
        assert pfm.read_bytes() == original_pfm
    assert "Usage:" in run("--help").stdout
    for bad in (["--backend", "unknown"], ["--threads", 0], ["--density-access", "invalid"],
                ["--backend", "cuda", "--block-x", 1024, "--block-y", 2], ["--width", -1], ["--width", "32bad"],
                ["--step-size", 0], ["--step-size", "nan"], ["--volume-size", 1],
                ["--repeats", 0], ["--scene", "unknown"], ["--camera", "unknown"],
                ["--exposure", -1], ["--output", "wrong.jpg"], ["--height"]):
        assert "Error:" in run(*bad, success=False).stderr

print("CLI tests passed: export, metrics, presets, PNG integrity, invalid inputs, unavailable backend.")
