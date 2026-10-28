#!/usr/bin/env python3
"""Opt-in app smoke checks. Requires a desktop display; not part of headless CTest."""
import json
import pathlib
import subprocess
import sys
import tempfile

exe = pathlib.Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="fog-viewer-") as directory:
    folder = pathlib.Path(directory)
    frames = []
    for name, count, extra in [("animated", 12, []), ("paused", 5, ["--paused"])]:
        stats, capture = folder / (name + ".json"), folder / (name + ".png")
        subprocess.run([str(exe), "--frames", str(count), "--stats", str(stats),
                        "--capture", str(capture), *extra], check=True)
        data = json.loads(stats.read_text())
        assert data["backend"] == "cpu" and data["render_threads"] == 1
        assert len(data["frames"]) == count
        assert capture.read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
        for frame in data["frames"]:
            assert frame["frame_work_ms"] >= frame["render_call_ms"] >= frame["render_ms"] > 0
        frames.append(data["frames"])
    assert len({f["image_hash"] for f in frames[0]}) > 8
    assert len({f["image_hash"] for f in frames[1]}) == 1
    assert all(f["simulation_time"] == 0 for f in frames[1])
print("Viewer smoke tests passed: changing animation, frozen pause, image capture, timing scopes.")
