#include "platform/windows/win_l10n.hpp"

#include "typewriter/core/l10n_table.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace typewriter::win {

std::wstring utf8_to_wide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string wide_to_utf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

bool is_korean_locale() {
    static const bool cached = []() -> bool {
        const LANGID ui_lang = GetUserDefaultUILanguage();
        if (PRIMARYLANGID(ui_lang) == LANG_KOREAN) {
            return true;
        }
        wchar_t locale_name[LOCALE_NAME_MAX_LENGTH]{};
        if (GetUserDefaultLocaleName(locale_name, LOCALE_NAME_MAX_LENGTH) > 0) {
            return (locale_name[0] == L'k' || locale_name[0] == L'K') &&
                   (locale_name[1] == L'o' || locale_name[1] == L'O');
        }
        return false;
    }();
    return cached;
}

std::wstring l10n_w(const char* key) {
    return utf8_to_wide(typewriter::lookup_l10n_utf8(key, is_korean_locale()));
}

}  // namespace typewriter::win
