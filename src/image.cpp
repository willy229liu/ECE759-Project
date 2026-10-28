#include "fog/renderer.hpp"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fog {
namespace {
std::ofstream open_image(const Image& image, const std::string& path) {
    if (image.width <= 0 || image.height <= 0 ||
        image.pixels.size() != static_cast<std::size_t>(image.width)*image.height)
        throw std::invalid_argument("Invalid image shape.");
    for (Vec3 c : image.pixels)
        if (!finite(c)) throw std::runtime_error("Image contains non-finite radiance.");
    const auto parent = std::filesystem::path(path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent);
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    return out;
}
unsigned char display_channel(float v, float exposure) {
    const float mapped = 1 - std::exp(-std::max(0.0f, v)*exposure);
    return static_cast<unsigned char>(std::lround(255*std::pow(mapped, 1.0f/2.2f)));
}
} // namespace

void write_ppm(const Image& image, const std::string& path, float exposure) {
    const auto rgb = display_rgb8(image, exposure);
    auto out = open_image(image, path);
    out << "P6\n" << image.width << " " << image.height << "\n255\n";
    out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
}

std::vector<unsigned char> display_rgb8(const Image& image, float exposure) {
    if (!std::isfinite(exposure) || exposure <= 0 || exposure > 100)
        throw std::invalid_argument("Exposure must be in (0, 100].");
    if (image.width <= 0 || image.height <= 0 ||
        image.pixels.size() != static_cast<std::size_t>(image.width)*image.height)
        throw std::invalid_argument("Invalid image shape.");
    std::vector<unsigned char> rgb;
    rgb.reserve(image.pixels.size()*3);
    for (Vec3 c : image.pixels) {
        if (!finite(c)) throw std::runtime_error("Image contains non-finite radiance.");
        rgb.push_back(display_channel(c.x, exposure));
        rgb.push_back(display_channel(c.y, exposure));
        rgb.push_back(display_channel(c.z, exposure));
    }
    return rgb;
}

void write_png(const Image& image, const std::string& path, float exposure) {
    const auto rgb = display_rgb8(image, exposure);
    auto out = open_image(image, path);
    using Bytes = std::vector<unsigned char>;
    auto be32 = [](Bytes& bytes, std::uint32_t value) {
        for (int shift : {24, 16, 8, 0}) bytes.push_back(static_cast<unsigned char>(value >> shift));
    };
    auto chunk = [&](const char* kind, const Bytes& data) {
        Bytes bytes;
        be32(bytes, static_cast<std::uint32_t>(data.size()));
        for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<unsigned char>(kind[i]));
        bytes.insert(bytes.end(), data.begin(), data.end());
        std::uint32_t crc = 0xffffffffu;
        for (std::size_t i = 4; i < bytes.size(); ++i) {
            crc ^= bytes[i];
            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
        }
        be32(bytes, crc ^ 0xffffffffu);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    const unsigned char signature[] = {137,80,78,71,13,10,26,10};
    out.write(reinterpret_cast<const char*>(signature), 8);
    Bytes header;
    be32(header, static_cast<std::uint32_t>(image.width));
    be32(header, static_cast<std::uint32_t>(image.height));
    header.insert(header.end(), {8,2,0,0,0});
    chunk("IHDR", header);
    Bytes raw;
    const std::size_t stride = static_cast<std::size_t>(image.width)*3;
    raw.reserve(rgb.size()+image.height);
    for (int y = 0; y < image.height; ++y) {
        raw.push_back(0); // PNG filter: none
        const auto offset = static_cast<std::size_t>(y)*stride;
        raw.insert(raw.end(), rgb.begin()+offset, rgb.begin()+offset+stride);
    }
    // Zlib stream with stored DEFLATE blocks. No platform-specific compression library.
    Bytes compressed{0x78, 0x01};
    for (std::size_t offset = 0; offset < raw.size();) {
        const auto n = static_cast<std::uint16_t>(std::min<std::size_t>(65535, raw.size()-offset));
        compressed.push_back(offset+n == raw.size() ? 1 : 0);
        for (std::uint16_t word : {n, static_cast<std::uint16_t>(~n)}) {
            compressed.push_back(static_cast<unsigned char>(word));
            compressed.push_back(static_cast<unsigned char>(word >> 8));
        }
        compressed.insert(compressed.end(), raw.begin()+offset, raw.begin()+offset+n);
        offset += n;
    }
    std::uint32_t a = 1, b = 0;
    for (unsigned char c : raw) { a = (a+c)%65521; b = (b+a)%65521; }
    be32(compressed, (b << 16) | a);
    chunk("IDAT", compressed);
    chunk("IEND", {});
}

void write_pfm(const Image& image, const std::string& path) {
    static_assert(sizeof(float) == 4, "PFM requires 32-bit float.");
    auto out = open_image(image, path);
    out << "PF\n" << image.width << " " << image.height << "\n-1.0\n";
    // PFM rows are bottom-to-top; negative scale specifies little endian.
    for (int y = image.height-1; y >= 0; --y) {
        for (int x = 0; x < image.width; ++x) {
            const Vec3 c = image.pixels[static_cast<std::size_t>(y)*image.width+x];
            for (float value : {c.x, c.y, c.z}) {
                std::uint32_t bits;
                std::memcpy(&bits, &value, 4);
                const unsigned char bytes[] = {static_cast<unsigned char>(bits), static_cast<unsigned char>(bits >> 8),
                    static_cast<unsigned char>(bits >> 16), static_cast<unsigned char>(bits >> 24)};
                out.write(reinterpret_cast<const char*>(bytes), 4);
            }
        }
    }
}

} // namespace fog
