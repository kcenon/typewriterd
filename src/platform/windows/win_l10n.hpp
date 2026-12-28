#pragma once

#include <string>
#include <string_view>

namespace typewriter::win {

[[nodiscard]] std::wstring utf8_to_wide(std::string_view utf8);
[[nodiscard]] std::string wide_to_utf8(std::wstring_view wide);

[[nodiscard]] bool is_korean_locale();
[[nodiscard]] std::wstring l10n_w(const char* key);

}  // namespace typewriter::win
