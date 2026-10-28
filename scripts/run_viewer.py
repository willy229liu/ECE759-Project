#!/usr/bin/env python3
"""Build with CMake and launch the same Fog Lab app on macOS, Windows, or Linux."""
import pathlib
import shutil
import subprocess
import sys

root = pathlib.Path(__file__).resolve().parents[1]
tools_dir = root / ".venv-build" / ("Scripts" if sys.platform == "win32" else "bin")
suffix = ".exe" if sys.platform == "win32" else ""
cmake = shutil.which("cmake") or str(tools_dir / ("cmake" + suffix))
if not pathlib.Path(cmake).is_file():
    raise SystemExit("Install CMake, or install requirements-build.txt in .venv-build first.")
build = root / "build-app"
configure = [cmake, "-S", str(root), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release", "-DFOG_BUILD_VIEWER=ON"]
if not (build / "CMakeCache.txt").exists() and sys.platform != "win32":
    ninja = shutil.which("ninja") or str(tools_dir / "ninja")
    if pathlib.Path(ninja).is_file():
        configure += ["-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=" + ninja]
subprocess.run(configure, check=True)
subprocess.run([cmake, "--build", str(build), "--config", "Release", "--target", "fog_viewer", "--parallel", "2"], check=True)
if sys.platform == "darwin":
    executable = build / "fog_viewer.app/Contents/MacOS/fog_viewer"
else:
    candidates = [build / ("fog_viewer" + suffix), build / "Release" / ("fog_viewer" + suffix)]
    executable = next((path for path in candidates if path.is_file()), candidates[0])
raise SystemExit(subprocess.call([str(executable), *sys.argv[1:]], cwd=root))
