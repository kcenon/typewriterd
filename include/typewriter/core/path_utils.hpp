#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace typewriter {

// Converts a UTF-8 byte string into a std::filesystem::path without ANSI code-page loss on Windows.
[[nodiscard]] std::filesystem::path path_from_utf8(std::string_view utf8);

// Converts a std::filesystem::path into a UTF-8 byte string safely across platforms.
[[nodiscard]] std::string path_to_utf8(const std::filesystem::path& p);

}  // namespace typewriter
