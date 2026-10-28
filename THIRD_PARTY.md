# Desktop dependencies

CMake downloads the following official source archives for desktop builds. Their versions and SHA-256 hashes are fixed in `CMakeLists.txt`. Upstream license files remain in the downloaded source trees under the build directory.

| Library | Version | Purpose | License |
| --- | --- | --- | --- |
| [GLFW](https://github.com/glfw/glfw/tree/3.4) | 3.4 | Cross-platform window, input, and OpenGL context | zlib/libpng |
| [Dear ImGui](https://github.com/ocornut/imgui/tree/v1.91.9b) | 1.91.9b | Shared controls and performance display | MIT |

The desktop integration uses Dear ImGui's GLFW and OpenGL2 backends. It requires a working OpenGL desktop driver. The CPU ray marcher is independent of these libraries. Set `FOG_BUILD_VIEWER=OFF` for a headless build without downloads.

Optional Python build-tool versions are in `requirements-build.txt`. Python helper scripts use only the standard library.
