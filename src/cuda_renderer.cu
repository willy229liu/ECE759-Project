#include <cuda_runtime.h>
#include "render_backends.hpp"
#include "render_pixel.hpp"
#include <stdexcept>
#include <cstddef>
#include <string>
#include <chrono>

namespace fog::detail {

// Baseline mapping. The backend owner supplies device allocation, launch,
// synchronization and transfers through Renderer::render.
__global__ void render_global_pixels(PreparedFrame frame, VolumeView volume, Vec3* output) {
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= frame.settings.width || y >= frame.settings.height) return;
    output[pixel_index(x, y, frame.settings.width)] = shade_pixel(frame, x, y, volume);
}

struct TextureVolumeView {
    cudaTextureObject_t texture;
    int size;

    // Fetch one voxel from the CUDA texture.
    __device__ float at(int x, int y, int z) const {
        return tex3D<float>(
            texture,
            static_cast<float>(x) + 0.5f,
            static_cast<float>(y) + 0.5f,
            static_cast<float>(z) + 0.5f
        );
    }

    // Use the same trilinear interpolation as global memory.
    __device__ float sample(Vec3 p) const {
        return sample_density(*this, size, p);
    }
};

__global__ void render_texture_pixels(
    PreparedFrame frame,
    TextureVolumeView volume,
    Vec3* output
) {
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;

    if (x >= frame.settings.width ||
        y >= frame.settings.height) {
        return;
    }

    output[pixel_index(x, y, frame.settings.width)] =
        shade_pixel(frame, x, y, volume);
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

class CudaEvent {
public:
    explicit CudaEvent(const char* operation) {
        check_cuda(cudaEventCreate(&event_), operation);
    }

    ~CudaEvent() {
        if (event_) {
            cudaEventDestroy(event_);
        }
    }

    CudaEvent(const CudaEvent&) = delete;
    CudaEvent& operator=(const CudaEvent&) = delete;

    cudaEvent_t get() const {
        return event_;
    }

private:
    cudaEvent_t event_ = nullptr;
};

class CudaRenderer : public Renderer {
public:
    explicit CudaRenderer(const BackendOptions& options)
        : options_(options) {}

    ~CudaRenderer() override {
        // Destroy the texture before freeing its underlying array.
        if (density_texture_) {
            cudaDestroyTextureObject(density_texture_);
            density_texture_ = 0;
        }

        // Free texture storage.
        if (density_array_) {
            cudaFreeArray(density_array_);
            density_array_ = nullptr;
        }

        // Free global-memory buffers.
        if (device_density_) {
            cudaFree(device_density_);
            device_density_ = nullptr;
        }

        if (device_output_) {
            cudaFree(device_output_);
            device_output_ = nullptr;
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

        const bool use_texture =
            options_.density_access == DensityAccess::texture;

        ensure_device_buffers(
                density_bytes,
                output_bytes,
                !use_texture
                );

        VolumeView host_volume = scene.volume.view();

        // Initialize texture resources before measuring upload time.
        if (use_texture) {
            ensure_texture_array(host_volume.size);
            ensure_texture_object();
        }

        // Start measuring only the actual density transfer.
        const auto upload_start = std::chrono::steady_clock::now();

        if (use_texture) {
            cudaMemcpy3DParms copy_params{};

            copy_params.srcPtr = make_cudaPitchedPtr(
                    const_cast<float*>(host_volume.data),
                    n * sizeof(float),  // Pitch in bytes
                    n,                  // Logical width in elements
                    n                   // Logical height in rows
                    );

            copy_params.dstArray = density_array_;
            copy_params.extent = make_cudaExtent(n, n, n);
            copy_params.kind = cudaMemcpyHostToDevice;

            check_cuda(
                    cudaMemcpy3D(&copy_params),
                    "cudaMemcpy3D density"
                    );
        } else {
            check_cuda(
                    cudaMemcpy(
                        device_density_,
                        host_volume.data,
                        density_bytes,
                        cudaMemcpyHostToDevice
                        ),
                    "cudaMemcpy density"
                    );
        }

        const auto upload_end = std::chrono::steady_clock::now();

        const double upload_ms =
            std::chrono::duration<double, std::milli>(
                    upload_end - upload_start
                    ).count();

        VolumeView device_volume{
            device_density_,
                host_volume.size
        };

        dim3 block(options_.block_x, options_.block_y);

        dim3 grid(
                (settings.width + options_.block_x - 1) / options_.block_x,
                (settings.height + options_.block_y - 1) / options_.block_y
                );

        // Create timing events.
        CudaEvent kernel_start("create kernel start event");
        CudaEvent kernel_stop("create kernel stop event");

        // Record the beginning of kernel execution.
        check_cuda(
                cudaEventRecord(kernel_start.get()),
                "record kernel start"
                );

        // Launch the kernel.
        if (options_.density_access == DensityAccess::texture) {
            TextureVolumeView texture_volume{
                density_texture_,
                    host_volume.size
            };

            render_texture_pixels<<<grid, block>>>(
                    frame,
                    texture_volume,
                    device_output_
                    );
        } else {
            render_global_pixels<<<grid, block>>>(
                    frame,
                    device_volume,
                    device_output_
                    );
        }

        check_cuda(
                cudaGetLastError(),
                use_texture
                ? "launch render_texture_pixels"
                : "launch render_global_pixels"
                );

        // Record the end of kernel execution.
        check_cuda(
                cudaEventRecord(kernel_stop.get()),
                "record kernel stop"
                );

        // Wait until the kernel has finished.
        check_cuda(
                cudaEventSynchronize(kernel_stop.get()),
                use_texture
                ? "synchronize render_texture_pixels"
                : "synchronize render_global_pixels"
                );

        // Retrieve elapsed kernel time in milliseconds.
        float kernel_ms = 0.0f;

        check_cuda(
                cudaEventElapsedTime(
                    &kernel_ms,
                    kernel_start.get(),
                    kernel_stop.get()
                    ),
                "calculate kernel time"
                );

        const auto download_start = std::chrono::steady_clock::now();

        check_cuda(
                cudaMemcpy(
                    image.pixels.data(),
                    device_output_,
                    output_bytes,
                    cudaMemcpyDeviceToHost
                    ),
                "cudaMemcpy output"
                );

        const auto download_end = std::chrono::steady_clock::now();

        const double download_ms =
            std::chrono::duration<double, std::milli>(
                    download_end - download_start
                    ).count();

        RenderStats stats;
        stats.cpu_threads = 0;
        stats.kernel_ms = kernel_ms;
        stats.render_ms = kernel_ms;
        stats.upload_ms = upload_ms;
        stats.download_ms = download_ms;


        return stats;
    }

private:
    void ensure_device_buffers(
        std::size_t density_bytes,
        std::size_t output_bytes,
        bool allocate_density
    ) {
        // Allocate or resize density buffer.
        if (allocate_density && density_bytes > density_capacity_bytes_) {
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

    void ensure_texture_array(int size) {
        // Reuse the existing array if its dimensions haven't changed.
        if (density_array_ && density_array_size_ == size) {
            return;
        }

        // Destroy the texture before freeing its underlying array.
        if (density_texture_) {
            check_cuda(
                    cudaDestroyTextureObject(density_texture_),
                    "cudaDestroyTextureObject density"
                    );

            density_texture_ = 0;
        }

        // Release the previous array if its dimensions changed.
        if (density_array_) {
            check_cuda(
                    cudaFreeArray(density_array_),
                    "cudaFreeArray density"
                    );

            density_array_ = nullptr;
        }

        // Each voxel contains one float.
        cudaChannelFormatDesc channel_desc =
            cudaCreateChannelDesc<float>();

        // Create a cubic CUDA array.
        cudaExtent extent = make_cudaExtent(size, size, size);

        check_cuda(
                cudaMalloc3DArray(
                    &density_array_,
                    &channel_desc,
                    extent,
                    0
                    ),
                "cudaMalloc3DArray density"
                );

        density_array_size_ = size;
    }

    void ensure_texture_object() {
        // Reuse the existing texture if it has already been created.
        if (density_texture_ != 0) {
            return;
        }

        // Tell CUDA that the texture uses our 3D array.
        cudaResourceDesc resource_desc{};
        resource_desc.resType = cudaResourceTypeArray;
        resource_desc.res.array.array = density_array_;

        // Configure how the texture reads density values.
        cudaTextureDesc texture_desc{};

        // Clamp coordinates at the volume boundaries.
        texture_desc.addressMode[0] = cudaAddressModeClamp;
        texture_desc.addressMode[1] = cudaAddressModeClamp;
        texture_desc.addressMode[2] = cudaAddressModeClamp;

        // Fetch individual voxels, not interpolated values.
        texture_desc.filterMode = cudaFilterModePoint;

        // Return the stored float values.
        texture_desc.readMode = cudaReadModeElementType;

        // Use unnormalized coordinates.
        texture_desc.normalizedCoords = 0;

        check_cuda(
                cudaCreateTextureObject(
                    &density_texture_,
                    &resource_desc,
                    &texture_desc,
                    nullptr
                    ),
                "cudaCreateTextureObject density"
                );
    }

    BackendOptions options_;

    cudaTextureObject_t density_texture_ = 0;

    float* device_density_ = nullptr;
    Vec3* device_output_ = nullptr;

    // Texture-memory storage.
    cudaArray_t density_array_ = nullptr;
    int density_array_size_ = 0;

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
