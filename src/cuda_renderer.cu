#include <cuda_runtime.h>
#include "render_backends.hpp"
#include "render_pixel.hpp"
#include <stdexcept>
#include <cstddef>
#include <string>
#include <chrono>
#include <cstdint>
#include <vector>

namespace fog::detail {

// Baseline mapping. The backend owner supplies device allocation, launch,
// synchronization and transfers through Renderer::render.
// Volume is VolumeView (float grid) or VolumeViewU8 (8-bit grid).
template<class Volume>
__global__ void render_global_pixels(PreparedFrame frame, Volume volume, Vec3* output) {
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

// Same texture view, but the texture holds 8-bit values.
// The byte is turned into a float right after the fetch.
struct TextureVolumeViewU8 {
    cudaTextureObject_t texture;
    int size;
    float scale;

    __device__ float at(int x, int y, int z) const {
        const unsigned char q = tex3D<unsigned char>(
            texture,
            static_cast<float>(x) + 0.5f,
            static_cast<float>(y) + 0.5f,
            static_cast<float>(z) + 0.5f
        );
        return static_cast<float>(q) * scale;
    }

    __device__ float sample(Vec3 p) const {
        return sample_density(*this, size, p);
    }
};

// Volume is TextureVolumeView or TextureVolumeViewU8.
template<class Volume>
__global__ void render_texture_pixels(
    PreparedFrame frame,
    Volume volume,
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
        if (density_texture_) {
            cudaDestroyTextureObject(density_texture_);
            density_texture_ = 0;
        }

        if (density_array_) {
            cudaFreeArray(density_array_);
            density_array_ = nullptr;
        }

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

        const std::size_t n =
            static_cast<std::size_t>(scene.volume.size());

        const bool use_u8 =
            options_.density_format == DensityFormat::u8;

        // One voxel is 4 bytes as float, 1 byte as 8-bit.
        std::size_t voxel_bytes = sizeof(float);
        if (use_u8) {
            voxel_bytes = sizeof(std::uint8_t);
        }

        const std::size_t density_bytes =
            n * n * n * voxel_bytes;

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

        if (use_texture) {
            ensure_texture_array(host_volume.size, use_u8);
            ensure_texture_object();
        }

        const uint64_t current_generation = scene.volume.generation();
        const bool need_upload =
            !density_uploaded_ || current_generation != uploaded_generation_;

        // 8-bit format: convert the float grid on the host first.
        // Timed on its own, so upload_ms stays the transfer time only.
        double convert_ms = 0.0;
        if (use_u8 && need_upload) {
            const auto convert_start = std::chrono::steady_clock::now();
            u8_scale_ = quantize_u8(host_volume, host_u8_);
            const auto convert_end = std::chrono::steady_clock::now();
            convert_ms = std::chrono::duration<double, std::milli>(convert_end - convert_start).count();
        }

        // The bytes to copy: the float grid, or the 8-bit copy.
        const void* upload_source = host_volume.data;
        if (use_u8) {
            upload_source = host_u8_.data();
        }

        // Start measuring only the actual density transfer.
        const auto upload_start = std::chrono::steady_clock::now();

        if (need_upload) {
            if (use_texture) {
                cudaMemcpy3DParms copy_params{};

                copy_params.srcPtr = make_cudaPitchedPtr(
                        const_cast<void*>(upload_source),
                        n * voxel_bytes,    // Pitch in bytes
                        n,                  // Logical width in elements
                        n                   // Logical height in rows
                        );

                copy_params.dstArray = density_array_;
                copy_params.extent = make_cudaExtent(n, n, n);
                copy_params.kind = cudaMemcpyHostToDevice;

                check_cuda(cudaMemcpy3D(&copy_params), "cudaMemcpy3D density");
            } else {
                check_cuda(
                        cudaMemcpy(device_density_, upload_source, density_bytes, cudaMemcpyHostToDevice),
                        "cudaMemcpy density"
                        );
            }
            uploaded_generation_ = current_generation;
            density_uploaded_ = true;
        }

        const auto upload_end = std::chrono::steady_clock::now();

        const double upload_ms = std::chrono::duration<double, std::milli>(upload_end - upload_start).count();


        dim3 block(options_.block_x, options_.block_y);

        dim3 grid(
                (settings.width + options_.block_x - 1) / options_.block_x,
                (settings.height + options_.block_y - 1) / options_.block_y
                );

        CudaEvent kernel_start("create kernel start event");
        CudaEvent kernel_stop("create kernel stop event");

        check_cuda(
                cudaEventRecord(kernel_start.get()),
                "record kernel start"
                );

        if (use_texture && use_u8) {
            TextureVolumeViewU8 texture_volume{
                density_texture_,
                host_volume.size,
                u8_scale_
            };
            render_texture_pixels<<<grid, block>>>(frame, texture_volume, device_output_);
        } else if (use_texture) {
            TextureVolumeView texture_volume{
                density_texture_,
                host_volume.size
            };
            render_texture_pixels<<<grid, block>>>(frame, texture_volume, device_output_);
        } else if (use_u8) {
            VolumeViewU8 device_volume{
                static_cast<const std::uint8_t*>(device_density_),
                host_volume.size,
                u8_scale_
            };
            render_global_pixels<<<grid, block>>>(frame, device_volume, device_output_);
        } else {
            VolumeView device_volume{
                static_cast<const float*>(device_density_),
                host_volume.size
            };
            render_global_pixels<<<grid, block>>>(frame, device_volume, device_output_);
        }

        check_cuda(
                cudaGetLastError(),
                use_texture
                ? "launch render_texture_pixels"
                : "launch render_global_pixels"
                );

        check_cuda(
                cudaEventRecord(kernel_stop.get()),
                "record kernel stop"
                );

        check_cuda(
                cudaEventSynchronize(kernel_stop.get()),
                use_texture
                ? "synchronize render_texture_pixels"
                : "synchronize render_global_pixels"
                );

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
        if (use_u8) {
            stats.convert_ms = convert_ms;
        }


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
                    &device_density_,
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

    void ensure_texture_array(int size, bool use_u8) {
        // Reuse the existing array if its dimensions haven't changed.
        if (density_array_ && density_array_size_ == size) {
            return;
        }

        if (density_texture_) {
            check_cuda(
                    cudaDestroyTextureObject(density_texture_),
                    "cudaDestroyTextureObject density"
                    );

            density_texture_ = 0;
        }

        if (density_array_) {
            check_cuda(
                    cudaFreeArray(density_array_),
                    "cudaFreeArray density"
                    );

            density_array_ = nullptr;
        }

        cudaChannelFormatDesc channel_desc = cudaCreateChannelDesc<float>();
        if (use_u8) {
            channel_desc = cudaCreateChannelDesc<unsigned char>();
        }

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

        cudaResourceDesc resource_desc{};
        resource_desc.resType = cudaResourceTypeArray;
        resource_desc.res.array.array = density_array_;

        cudaTextureDesc texture_desc{};

        texture_desc.addressMode[0] = cudaAddressModeClamp;
        texture_desc.addressMode[1] = cudaAddressModeClamp;
        texture_desc.addressMode[2] = cudaAddressModeClamp;

        texture_desc.filterMode = cudaFilterModePoint;

        texture_desc.readMode = cudaReadModeElementType;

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

    uint64_t uploaded_generation_ = 0;
    bool density_uploaded_ = false;

    cudaTextureObject_t density_texture_ = 0;

    // Float grid or 8-bit grid, depending on options_.density_format.
    void* device_density_ = nullptr;

    // 8-bit copy on the host and the scale that turns a byte back into a density.
    std::vector<std::uint8_t> host_u8_;
    float u8_scale_ = 0.0f;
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
