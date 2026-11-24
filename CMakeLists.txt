cmake_minimum_required(VERSION 3.24)
project(fog_renderer VERSION 0.2.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Do not let the compiler merge a*b+c into one FMA instruction. Where FMA is on by default
# (for example GCC on Euler, which targets x86-64-v3), the merge depends on inlining, so the
# serial and OpenMP images could differ in the last bits. With this flag they match exactly.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-ffp-contract=off>")
endif()

add_library(fog_core src/volume.cpp src/render_scene.cpp src/render_backends.cpp
                     src/cpu_renderer.cpp src/image.cpp)
option(FOG_ENABLE_OPENMP "Build the optional OpenMP backend hook" OFF)
option(FOG_ENABLE_CUDA "Build the optional CUDA backend hook" OFF)
if(FOG_ENABLE_OPENMP)
  find_package(OpenMP REQUIRED COMPONENTS CXX)
  target_sources(fog_core PRIVATE src/openmp_renderer.cpp)
  target_compile_definitions(fog_core PRIVATE FOG_ENABLE_OPENMP)
  target_link_libraries(fog_core PRIVATE OpenMP::OpenMP_CXX)
endif()
if(FOG_ENABLE_CUDA)
  enable_language(CUDA)
  find_package(CUDAToolkit REQUIRED)
  target_sources(fog_core PRIVATE src/cuda_renderer.cu)
  target_compile_definitions(fog_core PRIVATE FOG_ENABLE_CUDA)
  set_target_properties(fog_core PROPERTIES CUDA_STANDARD 17 CUDA_STANDARD_REQUIRED ON
                                            CUDA_EXTENSIONS OFF)
  target_link_libraries(fog_core PRIVATE CUDA::cudart)
endif()
target_include_directories(fog_core PUBLIC include)
if(MSVC)
  target_compile_options(fog_core PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive->")
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(fog_core PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>")
endif()
add_executable(fog_render src/main.cpp)
target_link_libraries(fog_render PRIVATE fog_core)
add_executable(render_api examples/render_api.cpp)
target_link_libraries(render_api PRIVATE fog_core)

option(FOG_BUILD_VIEWER "Build the shared interactive OpenGL viewer" ON)
if(FOG_BUILD_VIEWER)
  include(FetchContent)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(glfw
    URL https://codeload.github.com/glfw/glfw/tar.gz/refs/tags/3.4
    URL_HASH SHA256=c038d34200234d071fae9345bc455e4a8f2f544ab60150765d7704e08f3dac01
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_Declare(imgui
    URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.91.9b
    URL_HASH SHA256=8e1bbc76c71d74fef2fb85db7e7ca8eba13d6a86623c54992b60162db554ffdb
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(glfw imgui)
  find_package(OpenGL REQUIRED)
  add_library(fog_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl2.cpp)
  target_include_directories(fog_imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
  target_link_libraries(fog_imgui PUBLIC glfw OpenGL::GL)
  add_executable(fog_viewer src/viewer.cpp src/opengl_presenter.cpp)
  target_link_libraries(fog_viewer PRIVATE fog_core fog_imgui)
  target_compile_definitions(fog_viewer PRIVATE NOMINMAX GL_SILENCE_DEPRECATION)
  if(MSVC)
    target_compile_options(fog_viewer PRIVATE /W4 /permissive-)
  else()
    target_compile_options(fog_viewer PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endif()

include(CTest)
if(BUILD_TESTING)
  if(FOG_BUILD_VIEWER)
    add_test(NAME viewer_help COMMAND fog_viewer --help)
  endif()
  add_executable(test_core tests/test_core.cpp)
  target_link_libraries(test_core PRIVATE fog_core)
  add_test(NAME core COMMAND test_core)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME cli COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.py $<TARGET_FILE:fog_render>)
  endif()
endif()
