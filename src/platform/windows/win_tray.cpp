#include "platform/windows/win_tray.hpp"

#include "platform/windows/win_l10n.hpp"
#include "platform/windows/win_login_item.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/core/hotkey.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace typewriter::win {
namespace {

constexpr UINT kMsgTrayIcon = WM_APP + 100;
constexpr UINT kMsgTrayRefresh = WM_APP + 101;
constexpr UINT kTrayUid = 1;

constexpr UINT kCmdTogglePause = 1001;
constexpr UINT kCmdVolSlider = 1002;
constexpr UINT kCmdToggleFav = 1003;
constexpr UINT kCmdMuteSpeaker = 1004;
constexpr UINT kCmdMuteMic = 1005;
constexpr UINT kCmdToggleHotkey = 1006;
constexpr UINT kCmdToggleLowCut = 1007;
constexpr UINT kCmdToggleMediaBoost = 1008;
constexpr UINT kCmdMuteActiveApp = 1009;
constexpr UINT kCmdBindPackActiveApp = 1010;
constexpr UINT kCmdOpenPrefs = 1011;
constexpr UINT kCmdToggleLogin = 1012;
constexpr UINT kCmdReload = 1013;
constexpr UINT kCmdCheckUpdates = 1014;
constexpr UINT kCmdQuit = 1015;

constexpr UINT kCmdVolBase = 2000;   // 2000 + pct (0..100)
constexpr UINT kCmdTestBase = 2200;  // 2200..2203
constexpr UINT kCmdPackBase = 3000;  // 3000 + index

bool is_taskbar_light_theme() noexcept {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD val = 0;
    DWORD sz = sizeof(val);
    const LONG rc = RegQueryValueExW(key, L"SystemUsesLightTheme", nullptr, nullptr,
                                     reinterpret_cast<LPBYTE>(&val), &sz);
    RegCloseKey(key);
    return (rc == ERROR_SUCCESS && val != 0);
}

// Draws an anti-aliased-feel crisp 32x32 ARGB keycap + acoustic waves icon for the system tray.
HICON create_tray_keycap_icon(bool dimmed_with_slash) {
    constexpr int kSz = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = kSz;
    bi.bV5Height = -kSz;  // top-down DIB
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;

    void* bits = nullptr;
    HDC screen_dc = GetDC(nullptr);
    HBITMAP color_bmp = CreateDIBSection(
        screen_dc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen_dc);
    if (!color_bmp || !bits) {
        if (color_bmp) DeleteObject(color_bmp);
        return nullptr;
    }

    auto* px = static_cast<uint32_t*>(bits);
    std::memset(px, 0, sizeof(uint32_t) * kSz * kSz);

    const bool light_bar = is_taskbar_light_theme();
    const uint8_t base_rgb = light_bar ? 0x18u : 0xF2u;
    const uint8_t alpha = dimmed_with_slash ? 0x9Au : 0xFFu;
    const uint32_t stroke =
        (static_cast<uint32_t>(alpha) << 24) |
        (static_cast<uint32_t>(base_rgb) << 16) |
        (static_cast<uint32_t>(base_rgb) << 8) |
        static_cast<uint32_t>(base_rgb);

    auto plot = [&](int x, int y, uint32_t col) {
        if (x >= 0 && x < kSz && y >= 0 && y < kSz) {
            px[y * kSz + x] = col;
        }
    };
    auto rect_outline = [&](int x0, int y0, int x1, int y1, int thick, uint32_t col) {
        for (int t = 0; t < thick; ++t) {
            for (int x = x0 + t; x <= x1 - t; ++x) {
                plot(x, y0 + t, col);
                plot(x, y1 - t, col);
            }
            for (int y = y0 + t; y <= y1 - t; ++y) {
                plot(x0 + t, y, col);
                plot(x1 - t, y, col);
            }
        }
    };

    // Outer mechanical keycap silhouette + inner keytop cap
    rect_outline(3, 6, 27, 27, 2, stroke);
    rect_outline(7, 10, 23, 21, 2, stroke);

    // Acoustic wave arcs at upper-right
    for (int a = 15; a <= 78; a += 4) {
        const double rad = static_cast<double>(a) * 3.1415926535 / 180.0;
        const int x1 = static_cast<int>(std::lround(23.0 + 4.5 * std::cos(rad)));
        const int y1 = static_cast<int>(std::lround(10.0 - 4.5 * std::sin(rad)));
        plot(x1, y1, stroke);
        plot(x1 + 1, y1, stroke);

        const int x2 = static_cast<int>(std::lround(23.0 + 8.0 * std::cos(rad)));
        const int y2 = static_cast<int>(std::lround(10.0 - 8.0 * std::sin(rad)));
        plot(x2, y2, stroke);
    }

    if (dimmed_with_slash) {
        const uint32_t slash_col = 0xFFE05252u;
        for (int i = 4; i <= 27; ++i) {
            plot(i, 31 - i, slash_col);
            plot(i + 1, 31 - i, slash_col);
            plot(i, 30 - i, slash_col);
        }
    }

    HBITMAP mask_bmp = CreateBitmap(kSz, kSz, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = color_bmp;
    ii.hbmMask = mask_bmp;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color_bmp);
    if (mask_bmp) {
        DeleteObject(mask_bmp);
    }
    return icon;
}

std::wstring display_title_for_pack(const std::string& pack) {
    if (pack == "buckling") {
        return L"Buckling Spring (IBM Model M)";
    }
    for (const auto& desc : typewriter::builtin_dsp_packs()) {
        if (desc.id == pack) {
            return utf8_to_wide(desc.display_name);
        }
    }
    return utf8_to_wide(pack);
}

std::wstring state_label_for_snapshot(const StatusBarSnapshot& snap) {
    if (snap.secure_input || snap.auto_mute_reason == AutoMuteReason::SecureInput) {
        return l10n_w("state.secure_input");
    }
    if (snap.elevated_blocked || snap.auto_mute_reason == AutoMuteReason::ElevatedWindow) {
        return l10n_w("state.elevated_window");
    }
    if (!snap.enabled) {
        return l10n_w("state.disabled");
    }
    if (snap.paused) {
        return l10n_w("state.paused");
    }
    switch (snap.auto_mute_reason) {
        case AutoMuteReason::BuiltinSpeaker:
            return l10n_w("state.builtin_speaker");
        case AutoMuteReason::MicActive:
            return l10n_w("state.mic_active");
        case AutoMuteReason::AppRule:
            return l10n_w("state.app_rule");
        case AutoMuteReason::SecureInput:
            return l10n_w("state.secure_input");
        case AutoMuteReason::ElevatedWindow:
            return l10n_w("state.elevated_window");
        case AutoMuteReason::None:
            break;
    }
    return l10n_w("state.active");
}

struct VolumeFlyoutState {
    HWND wnd = nullptr;
    HWND slider = nullptr;
    HWND label = nullptr;
    HFONT font = nullptr;
    std::function<void(int)> on_change;
};

LRESULT CALLBACK volume_flyout_proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<VolumeFlyoutState*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_HSCROLL:
            if (st && st->slider) {
                const int pct = static_cast<int>(SendMessageW(st->slider, TBM_GETPOS, 0, 0));
                if (st->label) {
                    const std::wstring txt =
                        l10n_w("menu.volume") + L": " + std::to_wstring(pct) + L"%";
                    SetWindowTextW(st->label, txt.c_str());
                }
                if (st->on_change) {
                    st->on_change(pct);
                }
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                DestroyWindow(wnd);
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE || wp == VK_RETURN) {
                DestroyWindow(wnd);
                return 0;
            }
            break;
        case WM_NCDESTROY:
            if (st) {
                if (st->font) {
                    DeleteObject(st->font);
                }
                delete st;
                SetWindowLongPtrW(wnd, GWLP_USERDATA, 0);
            }
            return 0;
        default:
            break;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

void show_volume_flyout(int initial_pct, std::function<void(int)> on_change) {
    const HINSTANCE hinst = GetModuleHandleW(nullptr);
    constexpr wchar_t kFlyoutClass[] = L"TypewriterDaemonVolFlyout";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &volume_flyout_proc;
    wc.hInstance = hinst;
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kFlyoutClass;
    RegisterClassExW(&wc);

    POINT pt{};
    GetCursorPos(&pt);
    const int w = 260;
    const int h = 76;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int x = std::clamp<int>(pt.x - w / 2, work.left + 8, work.right - w - 8);
    const int y = std::clamp<int>(pt.y - h - 12, work.top + 8, work.bottom - h - 8);

    auto* st = new VolumeFlyoutState();
    st->on_change = std::move(on_change);

    HWND wnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kFlyoutClass,
        L"Volume",
        WS_POPUP | WS_BORDER | WS_VISIBLE,
        x, y, w, h,
        nullptr, nullptr, hinst, st);
    if (!wnd) {
        delete st;
        return;
    }
    st->wnd = wnd;

    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        st->font = CreateFontIndirectW(&ncm.lfMessageFont);
    }

    const std::wstring txt = l10n_w("menu.volume") + L": " + std::to_wstring(initial_pct) + L"%";
    st->label = CreateWindowExW(
        0, L"STATIC", txt.c_str(), WS_CHILD | WS_VISIBLE,
        12, 8, w - 24, 20, wnd, nullptr, hinst, nullptr);
    st->slider = CreateWindowExW(
        0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        10, 32, w - 20, 32, wnd, nullptr, hinst, nullptr);
    if (st->font && st->label) {
        SendMessageW(st->label, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
    }
    if (st->slider) {
        SendMessageW(st->slider, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
        SendMessageW(st->slider, TBM_SETPOS, TRUE, initial_pct);
    }
    SetForegroundWindow(wnd);
    SetFocus(st->slider ? st->slider : wnd);
}

}  // namespace

struct WindowsTrayController::Impl {
    StatusBarActions actions;
    HWND hwnd = nullptr;
    HICON icon_active = nullptr;
    HICON icon_muted = nullptr;
    UINT msg_taskbar_created = 0;
    bool icon_added = false;
    std::atomic<bool> active{false};
    std::vector<std::string> menu_packs;

    void destroy_icons() {
        if (icon_active) {
            DestroyIcon(icon_active);
            icon_active = nullptr;
        }
        if (icon_muted) {
            DestroyIcon(icon_muted);
            icon_muted = nullptr;
        }
    }

    void update_icon_and_tip() {
        if (!hwnd || !active.load(std::memory_order_acquire)) {
            return;
        }
        const StatusBarSnapshot snap =
            actions.get_snapshot ? actions.get_snapshot() : StatusBarSnapshot{};
        const bool muted_or_paused =
            !snap.enabled || snap.paused || snap.volume_pct == 0 ||
            snap.secure_input || snap.elevated_blocked ||
            snap.auto_mute_reason != AutoMuteReason::None;

        if (!icon_active) {
            icon_active = create_tray_keycap_icon(false);
        }
        if (!icon_muted) {
            icon_muted = create_tray_keycap_icon(true);
        }

        const std::wstring state_str = state_label_for_snapshot(snap);
        const std::string& pack_label =
            snap.effective_pack.empty() ? snap.active_pack : snap.effective_pack;
        std::wstring tip = L"TypewriterDaemon (" + state_str + L" - " +
                           utf8_to_wide(pack_label) + L", " +
                           std::to_wstring(snap.volume_pct) + L"%)";
        if (tip.size() >= 127) {
            tip.resize(126);
        }

        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd;
        nid.uID = kTrayUid;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = kMsgTrayIcon;
        nid.hIcon = muted_or_paused ? icon_muted : icon_active;
        wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);

        if (!icon_added) {
            icon_added = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
        } else {
            (void)Shell_NotifyIconW(NIM_MODIFY, &nid);
        }
    }

    void show_context_menu() {
        if (!hwnd || !active.load(std::memory_order_acquire)) {
            return;
        }
        const StatusBarSnapshot snap =
            actions.get_snapshot ? actions.get_snapshot() : StatusBarSnapshot{};

        HMENU menu = CreatePopupMenu();
        if (!menu) {
            return;
        }

        const std::wstring state_label = state_label_for_snapshot(snap);
        const std::wstring header =
            L"TypewriterDaemon " + utf8_to_wide(snap.version) + L" - " + state_label;
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, header.c_str());

        if (snap.audio_hogged) {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, l10n_w("menu.audio_hogged").c_str());
        } else if (snap.media_active && snap.media_boost_enabled && snap.media_boost_db > 0.05f) {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, l10n_w("menu.media_playing").c_str());
        }

        if (snap.show_session_stats && snap.session_stats.total_keystrokes > 0) {
            const std::wstring stats_row =
                l10n_w("menu.session_summary") + L": " +
                std::to_wstring(snap.session_stats.total_keystrokes) + L" keys | " +
                std::to_wstring(static_cast<int>(std::lround(snap.session_stats.current_wpm))) +
                L" WPM (peak " +
                std::to_wstring(static_cast<int>(std::lround(snap.session_stats.peak_wpm))) + L")";
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, stats_row.c_str());
        }

        std::wstring pause_label = snap.paused ? l10n_w("menu.resume") : l10n_w("menu.pause");
        if (snap.toggle_hotkey_enabled && !snap.toggle_hotkey.empty()) {
            HotkeySpec hk{};
            if (parse_hotkey(snap.toggle_hotkey, hk) && hk.valid()) {
                pause_label += L"\t" + utf8_to_wide(format_hotkey_platform_display(hk));
            }
        }
        AppendMenuW(menu, MF_STRING, kCmdTogglePause, pause_label.c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        // Volume submenu with continuous slider flyout + quick presets
        HMENU vol_menu = CreatePopupMenu();
        AppendMenuW(vol_menu, MF_STRING, kCmdVolSlider, l10n_w("menu.volume_slider").c_str());
        AppendMenuW(vol_menu, MF_SEPARATOR, 0, nullptr);
        for (int pct = 100; pct >= 10; pct -= 10) {
            const UINT flags =
                MF_STRING | ((std::abs(snap.volume_pct - pct) <= 4) ? MF_CHECKED : 0u);
            const std::wstring lbl = std::to_wstring(pct) + L"%";
            AppendMenuW(vol_menu, flags, kCmdVolBase + static_cast<UINT>(pct), lbl.c_str());
        }
        AppendMenuW(vol_menu, MF_STRING | (snap.volume_pct == 0 ? MF_CHECKED : 0u),
                    kCmdVolBase, l10n_w("menu.volume_mute").c_str());
        const std::wstring vol_root =
            l10n_w("menu.volume") + L" (" + std::to_wstring(snap.volume_pct) + L"%)";
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(vol_menu), vol_root.c_str());

        // Sound Pack categorized submenu
        menu_packs.clear();
        const std::string& shown_pack =
            snap.effective_pack.empty() ? snap.active_pack : snap.effective_pack;
        HMENU pack_menu = CreatePopupMenu();

        std::vector<std::string> all_packs = {"buckling"};
        for (const auto& desc : typewriter::builtin_dsp_packs()) {
            all_packs.emplace_back(desc.id);
        }
        for (const auto& p : snap.available_packs) {
            if (std::find(all_packs.begin(), all_packs.end(), p) == all_packs.end()) {
                all_packs.push_back(p);
            }
        }

        auto is_favorite = [&](const std::string& p) {
            return std::find(snap.favorite_packs.begin(), snap.favorite_packs.end(), p) !=
                   snap.favorite_packs.end();
        };
        auto add_pack_item = [&](const std::string& p) {
            const UINT cmd_id = kCmdPackBase + static_cast<UINT>(menu_packs.size());
            menu_packs.push_back(p);
            std::wstring title = display_title_for_pack(p);
            if (is_favorite(p)) {
                title = L"* " + title;
            }
            const UINT flags = MF_STRING | ((p == shown_pack) ? MF_CHECKED : 0u);
            AppendMenuW(pack_menu, flags, cmd_id, title.c_str());
        };

        std::vector<std::string> shown_favs;
        for (const auto& fav : snap.favorite_packs) {
            if (std::find(all_packs.begin(), all_packs.end(), fav) != all_packs.end()) {
                shown_favs.push_back(fav);
            }
        }
        if (!shown_favs.empty()) {
            AppendMenuW(pack_menu, MF_STRING | MF_GRAYED, 0, l10n_w("menu.favorites").c_str());
            for (const auto& fav : shown_favs) {
                add_pack_item(fav);
            }
            AppendMenuW(pack_menu, MF_SEPARATOR, 0, nullptr);
        }

        struct CategorySection {
            std::string_view cat;
            const char* lkey;
            bool include_buckling;
        };
        const CategorySection sections[] = {
            {"Buckling & Clicky", "menu.cat_buckling_clicky", true},
            {"Typewriter", "menu.cat_typewriter", false},
            {"Tactile", "menu.cat_tactile", false},
            {"Linear", "menu.cat_linear", false},
            {"Topre", "menu.cat_topre", false},
        };
        bool need_sep = false;
        for (const auto& sec : sections) {
            std::vector<std::string> items;
            if (sec.include_buckling) {
                items.emplace_back("buckling");
            }
            for (const auto& desc : typewriter::builtin_dsp_packs()) {
                if (desc.category == sec.cat) {
                    items.emplace_back(desc.id);
                }
            }
            if (items.empty()) {
                continue;
            }
            if (need_sep) {
                AppendMenuW(pack_menu, MF_SEPARATOR, 0, nullptr);
            }
            AppendMenuW(pack_menu, MF_STRING | MF_GRAYED, 0, l10n_w(sec.lkey).c_str());
            for (const auto& p : items) {
                add_pack_item(p);
            }
            need_sep = true;
        }

        std::vector<std::string> custom_packs;
        for (const auto& p : all_packs) {
            if (p == "buckling") continue;
            bool is_builtin = false;
            for (const auto& desc : typewriter::builtin_dsp_packs()) {
                if (desc.id == p) {
                    is_builtin = true;
                    break;
                }
            }
            if (!is_builtin) {
                custom_packs.push_back(p);
            }
        }
        if (!custom_packs.empty()) {
            if (need_sep) {
                AppendMenuW(pack_menu, MF_SEPARATOR, 0, nullptr);
            }
            AppendMenuW(pack_menu, MF_STRING | MF_GRAYED, 0, l10n_w("menu.cat_custom").c_str());
            for (const auto& p : custom_packs) {
                add_pack_item(p);
            }
        }

        AppendMenuW(pack_menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(pack_menu, MF_STRING, kCmdToggleFav,
                    is_favorite(shown_pack) ? l10n_w("menu.fav_remove").c_str()
                                            : l10n_w("menu.fav_add").c_str());
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(pack_menu),
                    l10n_w("menu.pack").c_str());

        // Smart Auto-Mute submenu
        HMENU smart_menu = CreatePopupMenu();
        AppendMenuW(smart_menu, MF_STRING | (snap.mute_on_builtin_speaker ? MF_CHECKED : 0u),
                    kCmdMuteSpeaker, l10n_w("menu.auto_mute_speaker").c_str());
        AppendMenuW(smart_menu, MF_STRING | (snap.mute_on_mic_active ? MF_CHECKED : 0u),
                    kCmdMuteMic, l10n_w("menu.auto_mute_mic").c_str());
        std::wstring hk_label = l10n_w("menu.auto_mute_hotkey_base");
        {
            HotkeySpec hk{};
            if (parse_hotkey(snap.toggle_hotkey, hk) && hk.valid()) {
                hk_label += L" (" + utf8_to_wide(format_hotkey_platform_display(hk)) + L")";
            }
        }
        AppendMenuW(smart_menu, MF_STRING | (snap.toggle_hotkey_enabled ? MF_CHECKED : 0u),
                    kCmdToggleHotkey, hk_label.c_str());
        AppendMenuW(smart_menu, MF_STRING | (snap.low_cut_enabled ? MF_CHECKED : 0u),
                    kCmdToggleLowCut, l10n_w("menu.low_cut").c_str());
        const std::wstring mb_label =
            l10n_w("menu.media_boost") + L" (+" +
            std::to_wstring(static_cast<int>(std::lround(snap.media_boost_db))) + L" dB)";
        AppendMenuW(smart_menu, MF_STRING | (snap.media_boost_enabled ? MF_CHECKED : 0u),
                    kCmdToggleMediaBoost, mb_label.c_str());

        if (!snap.device_name.empty()) {
            AppendMenuW(smart_menu, MF_STRING | MF_GRAYED, 0,
                        utf8_to_wide(snap.device_name).c_str());
        }
        if (!snap.active_app.empty()) {
            AppendMenuW(smart_menu, MF_SEPARATOR, 0, nullptr);
            const std::wstring app_info =
                l10n_w("menu.active_app") + L": " + utf8_to_wide(snap.active_app);
            AppendMenuW(smart_menu, MF_STRING | MF_GRAYED, 0, app_info.c_str());
            AppendMenuW(smart_menu,
                        MF_STRING | (snap.active_app_rule == "mute" ? MF_CHECKED : 0u),
                        kCmdMuteActiveApp, l10n_w("menu.app_mute_active").c_str());
            const bool bound =
                snap.active_app_has_exact_rule && snap.active_app_rule == shown_pack;
            AppendMenuW(smart_menu, MF_STRING | (bound ? MF_CHECKED : 0u),
                        kCmdBindPackActiveApp, l10n_w("menu.app_bind_pack").c_str());
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(smart_menu),
                    l10n_w("menu.auto_mute").c_str());

        // Test Sound submenu
        HMENU test_menu = CreatePopupMenu();
        AppendMenuW(test_menu, MF_STRING, kCmdTestBase + 0, l10n_w("menu.test_preview").c_str());
        AppendMenuW(test_menu, MF_STRING, kCmdTestBase + 1, l10n_w("menu.test_normal").c_str());
        AppendMenuW(test_menu, MF_STRING, kCmdTestBase + 2, l10n_w("menu.test_space").c_str());
        AppendMenuW(test_menu, MF_STRING, kCmdTestBase + 3, l10n_w("menu.test_return").c_str());
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(test_menu),
                    l10n_w("menu.test").c_str());

        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCmdOpenPrefs, l10n_w("menu.prefs").c_str());
        AppendMenuW(menu, MF_STRING | (is_login_item_enabled() ? MF_CHECKED : 0u),
                    kCmdToggleLogin, l10n_w("menu.login").c_str());
        AppendMenuW(menu, MF_STRING, kCmdReload, l10n_w("menu.reload").c_str());
        AppendMenuW(menu, MF_STRING, kCmdCheckUpdates, l10n_w("menu.updates").c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCmdQuit, l10n_w("menu.quit").c_str());

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(hwnd);
        const UINT cmd = static_cast<UINT>(TrackPopupMenuEx(
            menu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
            pt.x, pt.y, hwnd, nullptr));
        PostMessageW(hwnd, WM_NULL, 0, 0);
        DestroyMenu(menu);

        handle_command(cmd, snap.volume_pct);
    }

    void handle_command(UINT cmd, int cur_vol_pct) {
        if (cmd == 0) {
            return;
        }
        if (cmd == kCmdTogglePause && actions.toggle_pause) {
            actions.toggle_pause();
        } else if (cmd == kCmdVolSlider) {
            auto cb = actions.set_volume_pct;
            show_volume_flyout(cur_vol_pct, [cb](int pct) {
                if (cb) cb(pct);
            });
        } else if (cmd >= kCmdVolBase && cmd <= kCmdVolBase + 100u && actions.set_volume_pct) {
            actions.set_volume_pct(static_cast<int>(cmd - kCmdVolBase));
        } else if (cmd >= kCmdPackBase &&
                   (cmd - kCmdPackBase) < menu_packs.size() &&
                   actions.select_pack) {
            actions.select_pack(menu_packs[cmd - kCmdPackBase]);
        } else if (cmd == kCmdToggleFav && actions.toggle_favorite_current_pack) {
            actions.toggle_favorite_current_pack();
        } else if (cmd == kCmdMuteSpeaker && actions.toggle_mute_on_speaker) {
            actions.toggle_mute_on_speaker();
        } else if (cmd == kCmdMuteMic && actions.toggle_mute_on_mic) {
            actions.toggle_mute_on_mic();
        } else if (cmd == kCmdToggleHotkey && actions.toggle_hotkey) {
            actions.toggle_hotkey();
        } else if (cmd == kCmdToggleLowCut && actions.toggle_low_cut) {
            actions.toggle_low_cut();
        } else if (cmd == kCmdToggleMediaBoost && actions.toggle_media_boost) {
            actions.toggle_media_boost();
        } else if (cmd == kCmdMuteActiveApp && actions.toggle_mute_active_app) {
            actions.toggle_mute_active_app();
        } else if (cmd == kCmdBindPackActiveApp && actions.bind_pack_active_app) {
            actions.bind_pack_active_app();
        } else if (cmd >= kCmdTestBase && cmd < kCmdTestBase + 4u && actions.test_key) {
            static constexpr const char* kCats[] = {"preview", "normal", "space", "return"};
            actions.test_key(kCats[cmd - kCmdTestBase]);
        } else if (cmd == kCmdOpenPrefs && actions.open_preferences) {
            actions.open_preferences();
        } else if (cmd == kCmdToggleLogin) {
            (void)set_login_item_enabled(!is_login_item_enabled());
        } else if (cmd == kCmdReload && actions.reload_config) {
            actions.reload_config();
        } else if (cmd == kCmdCheckUpdates && actions.check_updates) {
            actions.check_updates();
        } else if (cmd == kCmdQuit && actions.quit_app) {
            actions.quit_app();
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<Impl*>(cs->lpCreateParams);
            SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            return TRUE;
        }
        if (!self) {
            return DefWindowProcW(wnd, msg, wp, lp);
        }

        if (self->msg_taskbar_created != 0 && msg == self->msg_taskbar_created) {
            self->icon_added = false;
            self->update_icon_and_tip();
            return 0;
        }

        switch (msg) {
            case WM_SETTINGCHANGE:
                self->destroy_icons();
                self->update_icon_and_tip();
                return 0;
            case kMsgTrayRefresh:
                self->update_icon_and_tip();
                return 0;
            case kMsgTrayIcon:
                if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU || lp == WM_LBUTTONUP) {
                    self->show_context_menu();
                } else if (lp == WM_LBUTTONDBLCLK) {
                    if (self->actions.open_preferences) {
                        self->actions.open_preferences();
                    }
                } else if (lp == WM_MBUTTONUP) {
                    if (self->actions.toggle_pause) {
                        self->actions.toggle_pause();
                    }
                }
                return 0;
            default:
                return DefWindowProcW(wnd, msg, wp, lp);
        }
    }
};

WindowsTrayController::WindowsTrayController() : impl_(std::make_shared<Impl>()) {}

WindowsTrayController::~WindowsTrayController() {
    stop();
}

void WindowsTrayController::start(StatusBarActions actions) {
    if (impl_->active.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    impl_->actions = std::move(actions);
    impl_->msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");

    const HINSTANCE hinst = GetModuleHandleW(nullptr);
    constexpr wchar_t kClassName[] = L"TypewriterDaemonTrayWnd";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &Impl::wnd_proc;
    wc.hInstance = hinst;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    impl_->hwnd = CreateWindowExW(
        0, kClassName, L"TypewriterDaemonTray", WS_OVERLAPPED,
        0, 0, 0, 0, nullptr, nullptr, hinst, impl_.get());
    impl_->update_icon_and_tip();
}

void WindowsTrayController::refresh() {
    if (!impl_ || !impl_->active.load(std::memory_order_acquire) || !impl_->hwnd) {
        return;
    }
    PostMessageW(impl_->hwnd, kMsgTrayRefresh, 0, 0);
}

void WindowsTrayController::stop() {
    if (!impl_ || !impl_->active.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (impl_->hwnd && impl_->icon_added) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = impl_->hwnd;
        nid.uID = kTrayUid;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        impl_->icon_added = false;
    }
    if (impl_->hwnd) {
        DestroyWindow(impl_->hwnd);
        impl_->hwnd = nullptr;
    }
    impl_->destroy_icons();
}

}  // namespace typewriter::win
