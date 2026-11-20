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
    for name, count, extra in [("animated", 12, []), ("paused", 5, ["--paused"]),
                               ("preview", 5, ["--workload", "preview"])]:
        stats, capture = folder / (name + ".json"), folder / (name + ".png")
        subprocess.run([str(exe), "--frames", str(count), "--stats", str(stats),
                        "--capture", str(capture), *extra], check=True)
        data = json.loads(stats.read_text())
        assert data["backend"] == "cpu" and data["render_threads"] == 1
        assert data["initial_backend"] == "cpu" and data["model_version"] == "fog-v2"
        assert data["initial_workload"] == ("preview" if name == "preview" else "comparison")
        assert len(data["frames"]) == count
        assert capture.read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
        for frame in data["frames"]:
            assert frame["backend"] == "cpu" and frame["cpu_threads"] == 1
            assert frame["frame_work_ms"] >= frame["render_call_ms"] >= frame["render_ms"] > 0
            assert frame["scene"] == "layered" and frame["fog_size"] == 1
            assert (frame["width"], frame["height"], frame["volume_size"]) == (
                (360,360,64) if name == "preview" else (720,720,256))
            assert abs(frame["step_size"]-(0.05 if name == "preview" else 0.0125)) < 1e-7
        for previous, current in zip(data["frames"], data["frames"][1:]):
            assert current["frame_period_ms"] >= previous["frame_work_ms"]-0.05
            assert current["viewer_fps"] > 0
        frames.append(data["frames"])
    assert len({f["image_hash"] for f in frames[0]}) > 8
    assert len({f["image_hash"] for f in frames[1]}) == 1
    assert all(f["simulation_time"] == 0 for f in frames[1])
print("Viewer smoke tests passed: animation, pause, workload settings, capture, frame-period timing.")
