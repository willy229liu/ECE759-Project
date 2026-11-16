#include "render_backends.hpp"
#include "render_pixel.hpp"
#include <omp.h>
#include <stdexcept>

namespace fog::detail {

std::string openmp_unavailable_reason() {
    return "OpenMP rendering is not implemented yet";
}

std::unique_ptr<Renderer> make_openmp_renderer(const BackendOptions&) {
    // Implement Renderer here. Use prepare_frame, then shade_pixel and
    // pixel_index in a parallel loop. Return the actual size of the render team.
    throw std::logic_error(openmp_unavailable_reason());
}

} // namespace fog::detail
