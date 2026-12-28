#include "platform/windows/win_login_item.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <vector>

namespace typewriter::win {
namespace {

constexpr wchar_t kDefaultRunSubkey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"TypewriterDaemon";

const wchar_t* resolve_subkey(const std::wstring& override_key) noexcept {
    return override_key.empty() ? kDefaultRunSubkey : override_key.c_str();
}

}  // namespace

std::filesystem::path current_executable_path() {
    std::vector<wchar_t> buf(1024, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0 || len >= buf.size()) {
        return {};
    }
    return std::filesystem::path(std::wstring_view(buf.data(), len));
}

bool is_login_item_enabled(const std::wstring& reg_subkey_override) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, resolve_subkey(reg_subkey_override),
                      0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD cb = 0;
    const LONG rc = RegQueryValueExW(key, kRunValueName, nullptr, &type, nullptr, &cb);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > sizeof(wchar_t);
}

bool set_login_item_enabled(bool enabled,
                            const std::filesystem::path& exe_path,
                            const std::wstring& reg_subkey_override) {
    HKEY key = nullptr;
    const LONG open_rc = RegCreateKeyExW(
        HKEY_CURRENT_USER,
        resolve_subkey(reg_subkey_override),
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE,
        nullptr,
        &key,
        nullptr);
    if (open_rc != ERROR_SUCCESS || !key) {
        return false;
    }

    LONG rc = ERROR_SUCCESS;
    if (enabled) {
        const std::filesystem::path target = exe_path.empty() ? current_executable_path() : exe_path;
        if (target.empty()) {
            RegCloseKey(key);
            return false;
        }
        const std::wstring quoted = L"\"" + target.wstring() + L"\"";
        rc = RegSetValueExW(
            key,
            kRunValueName,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(quoted.c_str()),
            static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(key, kRunValueName);
        if (rc == ERROR_FILE_NOT_FOUND) {
            rc = ERROR_SUCCESS;
        }
    }
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

}  // namespace typewriter::win
