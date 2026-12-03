#pragma once
#include "fog/renderer.hpp"

namespace fog {

// Shared by all renderers. Owns only the display texture, never a rendering backend.
// Construct/destroy while a GLFW OpenGL context is current.
//
// The linear float image goes to the GPU as it is. Tone mapping and gamma (the same formula
// as display_rgb8) run in a small fragment shader while the image is drawn, so the CPU does
// no per-pixel work for the display.
class OpenGLPresenter {
public:
    OpenGLPresenter();
    ~OpenGLPresenter();
    OpenGLPresenter(const OpenGLPresenter&) = delete;
    OpenGLPresenter& operator=(const OpenGLPresenter&) = delete;
    void upload(const Image&, float exposure);
    unsigned int texture() const { return texture_; }
    // Turn the display shader on and off. Call them around the draw that uses texture().
    void begin_display() const;
    void end_display() const;
private:
    unsigned int texture_ = 0;
    unsigned int program_ = 0;
    int exposure_location_ = -1;
    int image_location_ = -1;
    int width_ = 0, height_ = 0;
    float exposure_ = 1;
};
} // namespace fog
