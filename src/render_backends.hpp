#pragma once

#include "fog/renderer.hpp"

namespace fog::detail {

std::unique_ptr<Renderer> make_cpu_renderer();
std::unique_ptr<Renderer> make_openmp_renderer(const BackendOptions&);
std::unique_ptr<Renderer> make_cuda_renderer(const BackendOptions&);
std::string openmp_unavailable_reason();
std::string cuda_unavailable_reason();

} // namespace fog::detail
