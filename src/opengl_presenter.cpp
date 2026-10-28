#include "opengl_presenter.hpp"
#include <GLFW/glfw3.h>
#include <stdexcept>

namespace fog {
OpenGLPresenter::OpenGLPresenter() {
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    constexpr GLint clamp_to_edge = 0x812f; // Also works with Windows' OpenGL 1.1 headers.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp_to_edge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp_to_edge);
}
OpenGLPresenter::~OpenGLPresenter() { glDeleteTextures(1, &texture_); }
void OpenGLPresenter::upload(const Image& image, float exposure) {
    rgb_ = display_rgb8(image, exposure);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (width_ != image.width || height_ != image.height) {
        width_ = image.width; height_ = image.height;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width_, height_, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb_.data());
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width_, height_, GL_RGB, GL_UNSIGNED_BYTE, rgb_.data());
    }
    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("OpenGL image upload failed.");
}
} // namespace fog
