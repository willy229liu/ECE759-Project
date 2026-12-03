#include "opengl_presenter.hpp"
#include <GLFW/glfw3.h>
#include <stdexcept>
#include <string>

namespace fog {
namespace {

// Shader functions are not in the OpenGL 1.1 headers that Windows ships, so they are loaded
// at run time with glfwGetProcAddress. The calling convention must match the OpenGL driver.
#if defined(_WIN32)
#define FOG_GL_CALL __stdcall
#else
#define FOG_GL_CALL
#endif

// OpenGL 2.0 constants that may be missing from old headers.
constexpr GLenum fragment_shader = 0x8B30;  // GL_FRAGMENT_SHADER
constexpr GLenum compile_status = 0x8B81;   // GL_COMPILE_STATUS
constexpr GLenum link_status = 0x8B82;      // GL_LINK_STATUS
constexpr GLint rgb32f = 0x8815;            // GL_RGB32F (ARB_texture_float)
constexpr GLint clamp_to_edge = 0x812f;     // GL_CLAMP_TO_EDGE

struct ShaderFunctions {
    GLuint (FOG_GL_CALL *create_shader)(GLenum);
    void (FOG_GL_CALL *shader_source)(GLuint, GLsizei, const char* const*, const GLint*);
    void (FOG_GL_CALL *compile_shader)(GLuint);
    void (FOG_GL_CALL *get_shader_iv)(GLuint, GLenum, GLint*);
    void (FOG_GL_CALL *get_shader_info_log)(GLuint, GLsizei, GLsizei*, char*);
    void (FOG_GL_CALL *delete_shader)(GLuint);
    GLuint (FOG_GL_CALL *create_program)();
    void (FOG_GL_CALL *attach_shader)(GLuint, GLuint);
    void (FOG_GL_CALL *link_program)(GLuint);
    void (FOG_GL_CALL *get_program_iv)(GLuint, GLenum, GLint*);
    void (FOG_GL_CALL *get_program_info_log)(GLuint, GLsizei, GLsizei*, char*);
    void (FOG_GL_CALL *delete_program)(GLuint);
    void (FOG_GL_CALL *use_program)(GLuint);
    GLint (FOG_GL_CALL *get_uniform_location)(GLuint, const char*);
    void (FOG_GL_CALL *uniform_1f)(GLint, GLfloat);
    void (FOG_GL_CALL *uniform_1i)(GLint, GLint);
};
ShaderFunctions gl;

template<class Function>
void load(Function& function, const char* name) {
    function = reinterpret_cast<Function>(glfwGetProcAddress(name));
    if (!function) throw std::runtime_error(std::string("OpenGL 2.0 function missing: ") + name);
}

void load_shader_functions() {
    load(gl.create_shader, "glCreateShader");
    load(gl.shader_source, "glShaderSource");
    load(gl.compile_shader, "glCompileShader");
    load(gl.get_shader_iv, "glGetShaderiv");
    load(gl.get_shader_info_log, "glGetShaderInfoLog");
    load(gl.delete_shader, "glDeleteShader");
    load(gl.create_program, "glCreateProgram");
    load(gl.attach_shader, "glAttachShader");
    load(gl.link_program, "glLinkProgram");
    load(gl.get_program_iv, "glGetProgramiv");
    load(gl.get_program_info_log, "glGetProgramInfoLog");
    load(gl.delete_program, "glDeleteProgram");
    load(gl.use_program, "glUseProgram");
    load(gl.get_uniform_location, "glGetUniformLocation");
    load(gl.uniform_1f, "glUniform1f");
    load(gl.uniform_1i, "glUniform1i");
}

// Same formula as display_channel in image.cpp: tone map with exposure, then gamma 2.2.
// Only a fragment shader: ImGui's fixed-function vertex path still supplies gl_TexCoord[0].
const char* const display_shader = R"(#version 120
uniform sampler2D image;
uniform float exposure;
void main() {
    vec3 radiance = max(texture2D(image, gl_TexCoord[0].st).rgb, 0.0);
    vec3 mapped = 1.0 - exp(-radiance * exposure);
    gl_FragColor = vec4(pow(mapped, vec3(1.0 / 2.2)), 1.0);
}
)";

GLuint build_display_program() {
    const GLuint shader = gl.create_shader(fragment_shader);
    gl.shader_source(shader, 1, &display_shader, nullptr);
    gl.compile_shader(shader);
    GLint ok = 0;
    gl.get_shader_iv(shader, compile_status, &ok);
    if (!ok) {
        char log[1024] = {};
        gl.get_shader_info_log(shader, sizeof(log), nullptr, log);
        gl.delete_shader(shader);
        throw std::runtime_error(std::string("Display shader did not compile: ") + log);
    }
    const GLuint program = gl.create_program();
    gl.attach_shader(program, shader);
    gl.link_program(program);
    gl.delete_shader(shader); // the program keeps it alive
    gl.get_program_iv(program, link_status, &ok);
    if (!ok) {
        char log[1024] = {};
        gl.get_program_info_log(program, sizeof(log), nullptr, log);
        gl.delete_program(program);
        throw std::runtime_error(std::string("Display shader did not link: ") + log);
    }
    return program;
}
} // namespace

OpenGLPresenter::OpenGLPresenter() {
    load_shader_functions();
    program_ = build_display_program();
    exposure_location_ = gl.get_uniform_location(program_, "exposure");
    image_location_ = gl.get_uniform_location(program_, "image");
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp_to_edge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp_to_edge);
}

OpenGLPresenter::~OpenGLPresenter() {
    glDeleteTextures(1, &texture_);
    gl.delete_program(program_);
}

void OpenGLPresenter::upload(const Image& image, float exposure) {
    if (image.width <= 0 || image.height <= 0 ||
        image.pixels.size() != static_cast<std::size_t>(image.width)*image.height)
        throw std::invalid_argument("Invalid image shape.");
    exposure_ = exposure;
    // Vec3 is three packed floats, so the pixel array is already RGB float data.
    static_assert(sizeof(Vec3) == 3*sizeof(float), "Vec3 must be three packed floats");
    glBindTexture(GL_TEXTURE_2D, texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (width_ != image.width || height_ != image.height) {
        width_ = image.width; height_ = image.height;
        glTexImage2D(GL_TEXTURE_2D, 0, rgb32f, width_, height_, 0, GL_RGB, GL_FLOAT, image.pixels.data());
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width_, height_, GL_RGB, GL_FLOAT, image.pixels.data());
    }
    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("OpenGL image upload failed.");
}

void OpenGLPresenter::begin_display() const {
    gl.use_program(program_);
    gl.uniform_1i(image_location_, 0); // texture unit 0, where ImGui binds the image
    gl.uniform_1f(exposure_location_, exposure_);
}

void OpenGLPresenter::end_display() const {
    gl.use_program(0);
}
} // namespace fog
