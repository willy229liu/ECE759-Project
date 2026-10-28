#pragma once
#include <string>

namespace fog {
inline std::string compiler_version() {
#ifdef _MSC_VER
    return "MSVC " + std::to_string(_MSC_FULL_VER);
#else
    return __VERSION__;
#endif
}
} // namespace fog
