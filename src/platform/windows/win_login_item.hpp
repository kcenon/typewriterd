#pragma once

#include <filesystem>
#include <string>

namespace typewriter::win {

[[nodiscard]] std::filesystem::path current_executable_path();

[[nodiscard]] bool is_login_item_enabled(
    const std::wstring& reg_subkey_override = L"");

[[nodiscard]] bool set_login_item_enabled(
    bool enabled,
    const std::filesystem::path& exe_path = {},
    const std::wstring& reg_subkey_override = L"");

}  // namespace typewriter::win
