#pragma once
#include "fog/renderer.hpp"

namespace fog {

// Shared by all renderers. Owns only the display texture, never a rendering backend.
// Construct/destroy while a GLFW OpenGL context is current.
class OpenGLPresenter {
public:
    OpenGLPresenter();
    ~OpenGLPresenter();
    OpenGLPresenter(const OpenGLPresenter&) = delete;
    OpenGLPresenter& operator=(const OpenGLPresenter&) = delete;
    void upload(const Image&, float exposure);
    unsigned int texture() const { return texture_; }
    const std::vector<unsigned char>& rgb8() const { return rgb_; }
private:
    unsigned int texture_ = 0;
    int width_ = 0, height_ = 0;
    std::vector<unsigned char> rgb_;
};
} // namespace fog
