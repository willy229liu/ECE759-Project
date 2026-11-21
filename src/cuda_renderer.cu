#include <cuda_runtime.h>
#include "render_backends.hpp"
#include "render_pixel.hpp"
#include <stdexcept>

namespace fog::detail {

// Baseline mapping. The backend owner supplies device allocation, launch,
// synchronization and transfers through Renderer::render.
__global__ void render_global_pixels(PreparedFrame frame, VolumeView volume, Vec3* output) {
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= frame.settings.width || y >= frame.settings.height) return;
    output[pixel_index(x, y, frame.settings.width)] = shade_pixel(frame, x, y, volume);
}

std::string cuda_unavailable_reason() {
    int device_count = 0;
    cudaError_t error = cudaGetDeviceCount(&device_count);

    if (error != cudaSuccess) {
        return cudaGetErrorString(error);
    }

    if (device_count == 0) {
        return "No Cuda-Capable devices found";
    }
    return {};
}

std::unique_ptr<Renderer> make_cuda_renderer(const BackendOptions&) {
    // Implement Renderer and kernel here. Pass PreparedFrame by value, and
    // pass a sampler and output buffer that point to device-accessible memory.
    throw std::logic_error(cuda_unavailable_reason());
}

} // namespace fog::detail
