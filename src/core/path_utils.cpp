#include "typewriter/core/path_utils.hpp"

#include <string>

namespace typewriter {

std::filesystem::path path_from_utf8(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const std::u8string u8(
        reinterpret_cast<const char8_t*>(utf8.data()),
        reinterpret_cast<const char8_t*>(utf8.data() + utf8.size()));
    return std::filesystem::path(u8);
}

std::string path_to_utf8(const std::filesystem::path& p) {
    if (p.empty()) {
        return {};
    }
    const std::u8string u8 = p.u8string();
    return std::string(
        reinterpret_cast<const char*>(u8.data()),
        reinterpret_cast<const char*>(u8.data() + u8.size()));
}

}  // namespace typewriter
