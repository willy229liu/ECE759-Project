#include <cuda_runtime.h>
#include "render_backends.hpp"
#include "render_pixel.hpp"
#include <stdexcept>
#include <cstddef>
#include <string>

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

void check_cuda(cudaError_t error, const char* operation) {
    if (error != cudaSuccess) {
        throw std::runtime_error(
            std::string(operation) + ": " + cudaGetErrorString(error)
        );
    }
}

class CudaRenderer : public Renderer {
public:
    explicit CudaRenderer(const BackendOptions& options)
        : options_(options) {}

    ~CudaRenderer() override {
        if (device_density_) {
            cudaFree(device_density_);
        }

        if (device_output_) {
            cudaFree(device_output_);
        }
    }

    const char* name() const override {
        return "cuda";
    }

    RenderStats render(
        const Scene& scene,
        const RenderSettings& settings,
        Image& image
    ) override {
        PreparedFrame frame = prepare_frame(scene, settings, image);

        // density buffer size.
        const std::size_t n =
            static_cast<std::size_t>(scene.volume.size());

        const std::size_t density_bytes =
            n * n * n * sizeof(float);

        // output buffer size.
        const std::size_t width =
            static_cast<std::size_t>(settings.width);

        const std::size_t height =
            static_cast<std::size_t>(settings.height);

        const std::size_t output_bytes =
            width * height * sizeof(Vec3);

        ensure_device_buffers(density_bytes, output_bytes);

        VolumeView host_volume = scene.volume.view();

        check_cuda(cudaMemcpy(device_density_, host_volume.data, density_bytes, cudaMemcpyHostToDevice), "cudaMemcpy density");

        VolumeView device_volume{
            device_density_,
                host_volume.size
        };

        dim3 block(options_.block_x, options_.block_y);

        dim3 grid(
                (settings.width + options_.block_x - 1) / options_.block_x,
                (settings.height + options_.block_y - 1) / options_.block_y
                );

        render_global_pixels<<<grid, block>>>(
                frame,
                device_volume,
                device_output_
                );

        check_cuda(cudaGetLastError(), "launch render_global_pixels");

        check_cuda(cudaDeviceSynchronize(), "synchronize render_global_pixels");

        throw std::logic_error(
            "CUDA rendering is not implemented yet"
        );
    }

private:
    void ensure_device_buffers(
        std::size_t density_bytes,
        std::size_t output_bytes
    ) {
        // Allocate or resize density buffer.
        if (density_bytes > density_capacity_bytes_) {
            if (device_density_) {
                check_cuda(cudaFree(device_density_), "cudaFree density");
                device_density_ = nullptr;
            }

            check_cuda(
                cudaMalloc(
                    reinterpret_cast<void**>(&device_density_),
                    density_bytes
                ),
                "cudaMalloc density"
            );

            density_capacity_bytes_ = density_bytes;
        }

        // Allocate or resize output buffer.
        if (output_bytes > output_capacity_bytes_) {
            if (device_output_) {
                check_cuda(cudaFree(device_output_), "cudaFree output");
                device_output_ = nullptr;
            }

            check_cuda(
                cudaMalloc(
                    reinterpret_cast<void**>(&device_output_),
                    output_bytes
                ),
                "cudaMalloc output"
            );

            output_capacity_bytes_ = output_bytes;
        }
    }

    BackendOptions options_;

    float* device_density_ = nullptr;
    Vec3* device_output_ = nullptr;

    std::size_t density_capacity_bytes_ = 0;
    std::size_t output_capacity_bytes_ = 0;
};

std::unique_ptr<Renderer> make_cuda_renderer(const BackendOptions& options) {
    // Implement Renderer and kernel here. Pass PreparedFrame by value, and
    // pass a sampler and output buffer that point to device-accessible memory.

    // throw std::logic_error(cuda_unavailable_reason());
    return std::make_unique<CudaRenderer>(options);
}

} // namespace fog::detail
