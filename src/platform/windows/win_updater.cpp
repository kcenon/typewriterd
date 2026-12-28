#include "platform/windows/win_updater.hpp"

#include "platform/windows/win_l10n.hpp"
#include "typewriter/core/json.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>

#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace typewriter::win {
namespace {

std::tuple<int, int, int> parse_semver(const std::string& tag) {
    std::string s = tag;
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) {
        s.erase(s.begin());
    }
    int maj = 0;
    int min = 0;
    int pat = 0;
    char dot = 0;
    std::istringstream ss(s);
    if (ss >> maj) {
        if (ss >> dot >> min) {
            (void)(ss >> dot >> pat);
        }
    }
    return {maj, min, pat};
}

struct WinHttpHandle {
    HINTERNET h = nullptr;
    ~WinHttpHandle() {
        if (h) {
            WinHttpCloseHandle(h);
        }
    }
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET handle) : h(handle) {}
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
};

}  // namespace

void check_for_updates_windows_async(const std::string& current_version) {
    std::thread([ver = current_version]() {
        std::string tag_name;
        std::string html_url = "https://github.com/kcenon/typewriterd/releases";

        const std::wstring ua = utf8_to_wide("typewriterd/" + ver);
        WinHttpHandle session(WinHttpOpen(
            ua.c_str(),
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));

        if (session.h) {
            WinHttpSetTimeouts(session.h, 6000, 6000, 6000, 8000);
            WinHttpHandle connect(WinHttpConnect(
                session.h, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
            if (connect.h) {
                WinHttpHandle req(WinHttpOpenRequest(
                    connect.h,
                    L"GET",
                    L"/repos/kcenon/typewriterd/releases/latest",
                    nullptr,
                    WINHTTP_NO_REFERER,
                    WINHTTP_DEFAULT_ACCEPT_TYPES,
                    WINHTTP_FLAG_SECURE));
                if (req.h) {
                    const wchar_t* hdrs = L"Accept: application/vnd.github+json\r\n";
                    if (WinHttpSendRequest(req.h, hdrs, static_cast<DWORD>(-1),
                                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                        WinHttpReceiveResponse(req.h, nullptr)) {
                        DWORD status_code = 0;
                        DWORD status_sz = sizeof(status_code);
                        if (WinHttpQueryHeaders(
                                req.h,
                                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX,
                                &status_code,
                                &status_sz,
                                WINHTTP_NO_HEADER_INDEX) &&
                            status_code == 200) {
                            std::string body;
                            DWORD avail = 0;
                            while (WinHttpQueryDataAvailable(req.h, &avail) && avail > 0 &&
                                   body.size() < 262144) {
                                std::vector<char> chunk(avail);
                                DWORD nread = 0;
                                if (!WinHttpReadData(req.h, chunk.data(), avail, &nread) || nread == 0) {
                                    break;
                                }
                                body.append(chunk.data(), nread);
                            }
                            JsonValue parsed;
                            std::string err;
                            if (JsonValue::parse(body, parsed, err) && parsed.is_object()) {
                                if (const auto* t = parsed.find("tag_name"); t && t->as_string()) {
                                    tag_name = *t->as_string();
                                }
                                if (const auto* u = parsed.find("html_url"); u && u->as_string()) {
                                    html_url = *u->as_string();
                                }
                            }
                        }
                    }
                }
            }
        }

        const std::wstring title = l10n_w("update.title");
        if (tag_name.empty()) {
            MessageBoxW(nullptr, l10n_w("update.failed").c_str(), title.c_str(),
                        MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
            return;
        }

        if (parse_semver(tag_name) > parse_semver(ver)) {
            const std::wstring msg =
                l10n_w("update.available") + L": " + utf8_to_wide(tag_name) +
                L" (current v" + utf8_to_wide(ver) + L")\n\n" + l10n_w("update.open") + L"?";
            const int res = MessageBoxW(
                nullptr, msg.c_str(), title.c_str(),
                MB_YESNO | MB_ICONINFORMATION | MB_SETFOREGROUND);
            if (res == IDYES) {
                const std::wstring url_w = utf8_to_wide(html_url);
                ShellExecuteW(nullptr, L"open", url_w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        } else {
            const std::wstring msg =
                l10n_w("update.up_to_date") + L" (v" + utf8_to_wide(ver) +
                L", latest " + utf8_to_wide(tag_name) + L")";
            MessageBoxW(nullptr, msg.c_str(), title.c_str(),
                        MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        }
    }).detach();
}

}  // namespace typewriter::win
