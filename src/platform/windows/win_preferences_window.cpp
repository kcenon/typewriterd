#include "platform/windows/win_preferences_window.hpp"

#include "platform/windows/win_keycode_map.hpp"
#include "platform/windows/win_l10n.hpp"
#include "platform/windows/win_login_item.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/core/hotkey.hpp"
#include "typewriter/core/path_utils.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace typewriter::win {
namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT_PTR kTimerStatsRefresh = 1;

enum ControlId : int {
    kIdTabControl = 100,

    // Tab 1: Audio & Device
    kIdPackCombo = 201,
    kIdPreviewBtn = 202,
    kIdVolumeSlider = 203,
    kIdPitchSlider = 204,
    kIdToneSlider = 205,
    kIdKeyUpCheck = 206,
    kIdKeyUpGainSlider = 207,
    kIdRepeatCheck = 208,
    kIdRepeatHzSlider = 209,
    kIdPanSlider = 210,
    kIdVelocitySlider = 211,
    kIdResonanceSlider = 212,
    kIdLowCutCheck = 213,
    kIdMediaBoostCheck = 214,
    kIdMediaBoostSlider = 215,
    kIdDeviceProfilesCheck = 216,
    kIdNormalizeCheck = 217,
    kIdBellCombo = 218,
    kIdMarginColEdit = 219,
    kIdIdleCombo = 220,

    // Tab 2: Smart Rules & Hotkeys
    kIdMuteSpeakerCheck = 301,
    kIdMuteMicCheck = 302,
    kIdRunningAppsCombo = 303,
    kIdAppIdEdit = 304,
    kIdRuleActionCombo = 305,
    kIdAddRuleBtn = 306,
    kIdRemoveRuleBtn = 307,
    kIdRulesList = 308,
    kIdHotkeyEnableCheck = 309,
    kIdToggleHotkeyEdit = 310,
    kIdRecordToggleBtn = 311,
    kIdClearToggleBtn = 312,
    kIdNextPackHotkeyEdit = 313,
    kIdRecordNextPackBtn = 314,
    kIdClearNextPackBtn = 315,

    // Tab 3: Session & Updates
    kIdShowStatsCheck = 401,
    kIdResetStatsBtn = 402,
    kIdLoginItemCheck = 403,

    // Bottom bar
    kIdOpenPacksBtn = 501,
    kIdImportPackBtn = 502,
    kIdCheckUpdatesBtn = 503,
    kIdReloadBtn = 504,
    kIdSaveBtn = 505,
};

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

std::wstring display_hotkey_w(const std::string& raw) {
    HotkeySpec spec{};
    if (!parse_hotkey(raw, spec) || !spec.valid()) {
        return L"None";
    }
    return utf8_to_wide(format_hotkey_platform_display(spec));
}

bool pick_folder_dialog(HWND owner, std::filesystem::path& out_dir) {
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dlg))) || !dlg) {
        return false;
    }
    DWORD options = 0;
    if (SUCCEEDED(dlg->GetOptions(&options))) {
        (void)dlg->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    }
    const std::wstring title = l10n_w("prefs.import_title");
    (void)dlg->SetTitle(title.c_str());

    if (FAILED(dlg->Show(owner))) {
        return false;
    }
    ComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(&item)) || !item) {
        return false;
    }
    PWSTR fs_path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &fs_path)) || !fs_path) {
        return false;
    }
    out_dir = std::filesystem::path(fs_path);
    CoTaskMemFree(fs_path);
    return !out_dir.empty();
}

}  // namespace

struct WindowsPreferencesWindow::Impl {
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    int dpi = 96;
    bool suppress_events = false;

    Config cfg{};
    PreferencesCallbacks callbacks{};
    std::vector<std::string> pack_ids;
    std::vector<std::pair<std::string, std::string>> running_apps;
    std::vector<std::string> rule_action_ids;
    std::vector<std::string> rule_keys;

    HWND tab_ctrl = nullptr;
    std::vector<HWND> tab0_ctrls;
    std::vector<HWND> tab1_ctrls;
    std::vector<HWND> tab2_ctrls;

    // Tab 1 controls
    HWND pack_combo = nullptr;
    HWND vol_slider = nullptr, vol_val = nullptr;
    HWND pitch_slider = nullptr, pitch_val = nullptr;
    HWND tone_slider = nullptr, tone_val = nullptr;
    HWND keyup_check = nullptr, keyup_slider = nullptr, keyup_val = nullptr;
    HWND repeat_check = nullptr, repeat_slider = nullptr, repeat_val = nullptr;
    HWND pan_slider = nullptr, pan_val = nullptr;
    HWND vel_slider = nullptr, vel_val = nullptr;
    HWND res_slider = nullptr, res_val = nullptr;
    HWND lowcut_check = nullptr;
    HWND mboost_check = nullptr, mboost_slider = nullptr, mboost_val = nullptr;
    HWND devprof_check = nullptr, active_dev_lbl = nullptr;
    HWND norm_check = nullptr;
    HWND bell_combo = nullptr, margin_edit = nullptr, idle_combo = nullptr;

    // Tab 2 controls
    HWND mute_spk_check = nullptr, mute_mic_check = nullptr;
    HWND runapps_combo = nullptr, appid_edit = nullptr, action_combo = nullptr;
    HWND rules_list = nullptr;
    HWND hk_check = nullptr;
    HWND toggle_hk_edit = nullptr, toggle_rec_btn = nullptr;
    HWND next_hk_edit = nullptr, next_rec_btn = nullptr;

    // Tab 3 controls
    HWND stats_total_val = nullptr, stats_wpm_val = nullptr;
    HWND stats_peak_val = nullptr, stats_packs_val = nullptr;
    HWND show_stats_check = nullptr, login_check = nullptr;

    // Thread-local keyboard hook for interactive hotkey recording (only active while recording).
    HHOOK record_hook = nullptr;
    int recording_target = 0;  // 0=none, 1=toggle, 2=next_pack
    static inline Impl* recording_impl = nullptr;

    int sc(int px) const noexcept { return MulDiv(px, dpi, 96); }

    HWND make_ctrl(const wchar_t* cls,
                   const std::wstring& text,
                   DWORD style,
                   DWORD ex_style,
                   int x, int y, int w, int h,
                   int id,
                   std::vector<HWND>* tab_bucket) {
        HWND c = CreateWindowExW(
            ex_style, cls, text.c_str(), style | WS_CHILD,
            sc(x), sc(y), sc(w), sc(h),
            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        if (c && font) {
            SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        }
        if (c && tab_bucket) {
            tab_bucket->push_back(c);
        }
        return c;
    }

    void show_active_tab(int idx) {
        auto set_vis = [](const std::vector<HWND>& list, bool vis) {
            const int sw = vis ? SW_SHOW : SW_HIDE;
            for (HWND c : list) {
                if (c) ShowWindow(c, sw);
            }
        };
        set_vis(tab0_ctrls, idx == 0);
        set_vis(tab1_ctrls, idx == 1);
        set_vis(tab2_ctrls, idx == 2);
        if (idx == 2) {
            refresh_stats_display();
        }
    }

    void update_value_labels() {
        if (vol_val && vol_slider) {
            const int v = static_cast<int>(SendMessageW(vol_slider, TBM_GETPOS, 0, 0));
            SetWindowTextW(vol_val, (std::to_wstring(v) + L"%").c_str());
        }
        if (pitch_val && pitch_slider) {
            const int half_steps = static_cast<int>(SendMessageW(pitch_slider, TBM_GETPOS, 0, 0));
            const double st = static_cast<double>(half_steps) * 0.5;
            wchar_t buf[32]{};
            if (std::abs(st) < 0.05) {
                wcscpy_s(buf, L"+0.0 st");
            } else {
                swprintf_s(buf, L"%+.1f st", st);
            }
            SetWindowTextW(pitch_val, buf);
        }
        if (tone_val && tone_slider) {
            const int t = static_cast<int>(SendMessageW(tone_slider, TBM_GETPOS, 0, 0));
            std::wstring s;
            if (std::abs(t) <= 2) {
                s = L"Neutral";
            } else if (t < 0) {
                s = L"Warm " + std::to_wstring(t) + L"%";
            } else {
                s = L"Bright +" + std::to_wstring(t) + L"%";
            }
            SetWindowTextW(tone_val, s.c_str());
        }
        if (keyup_val && keyup_slider) {
            const int v = static_cast<int>(SendMessageW(keyup_slider, TBM_GETPOS, 0, 0));
            SetWindowTextW(keyup_val, (std::to_wstring(v) + L"%").c_str());
        }
        if (repeat_val && repeat_slider) {
            const int v = static_cast<int>(SendMessageW(repeat_slider, TBM_GETPOS, 0, 0));
            SetWindowTextW(repeat_val, (std::to_wstring(v) + L" Hz").c_str());
        }
        if (pan_val && pan_slider) {
            const int v = static_cast<int>(SendMessageW(pan_slider, TBM_GETPOS, 0, 0));
            SetWindowTextW(pan_val, (std::to_wstring(v) + L"%").c_str());
        }
        if (vel_val && vel_slider) {
            const int v = static_cast<int>(SendMessageW(vel_slider, TBM_GETPOS, 0, 0));
            SetWindowTextW(vel_val, (std::to_wstring(v) + L"%").c_str());
        }
        if (res_val && res_slider) {
            const int v = static_cast<int>(SendMessageW(res_slider, TBM_GETPOS, 0, 0));
            SetWindowTextW(res_val, (std::to_wstring(v) + L"%").c_str());
        }
        if (mboost_val && mboost_slider) {
            const int v = static_cast<int>(SendMessageW(mboost_slider, TBM_GETPOS, 0, 0));
            SetWindowTextW(mboost_val, (L"+" + std::to_wstring(v) + L" dB").c_str());
        }
    }

    void rebuild_rules_listview() {
        if (!rules_list) {
            return;
        }
        ListView_DeleteAllItems(rules_list);
        rule_keys.clear();
        int row = 0;
        for (const auto& [app, action] : cfg.app_rules) {
            rule_keys.push_back(app);
            std::wstring app_w = utf8_to_wide(app);
            std::wstring act_w = utf8_to_wide(action);
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = row;
            item.iSubItem = 0;
            item.pszText = app_w.data();
            ListView_InsertItem(rules_list, &item);
            ListView_SetItemText(rules_list, row, 1, act_w.data());
            ++row;
        }
    }

    void refresh_stats_display() {
        if (!callbacks.get_stats || !stats_total_val) {
            return;
        }
        const auto st = callbacks.get_stats();
        SetWindowTextW(stats_total_val, std::to_wstring(st.total_keystrokes).c_str());
        wchar_t buf[64]{};
        swprintf_s(buf, L"%.1f WPM", st.current_wpm);
        SetWindowTextW(stats_wpm_val, buf);
        swprintf_s(buf, L"%.1f WPM", st.peak_wpm);
        SetWindowTextW(stats_peak_val, buf);

        std::wostringstream ss;
        bool first = true;
        for (const auto& [p, cnt] : st.pack_counts) {
            if (!first) ss << L"   ";
            ss << utf8_to_wide(p) << L": " << cnt;
            first = false;
        }
        const std::wstring packs_str = ss.str();
        SetWindowTextW(stats_packs_val, packs_str.empty() ? L"-" : packs_str.c_str());
    }

    void sync_from_ui(bool save_to_disk) {
        if (suppress_events) {
            return;
        }
        Config next = cfg;
        if (pack_combo) {
            const int sel = static_cast<int>(SendMessageW(pack_combo, CB_GETCURSEL, 0, 0));
            if (sel >= 0 && static_cast<size_t>(sel) < pack_ids.size()) {
                next.pack_name = pack_ids[static_cast<size_t>(sel)];
            }
        }
        if (vol_slider) {
            next.volume = static_cast<float>(SendMessageW(vol_slider, TBM_GETPOS, 0, 0)) / 100.0f;
        }
        if (pitch_slider) {
            next.pitch_semitones =
                static_cast<float>(SendMessageW(pitch_slider, TBM_GETPOS, 0, 0)) * 0.5f;
        }
        if (tone_slider) {
            next.tone_tilt =
                static_cast<float>(SendMessageW(tone_slider, TBM_GETPOS, 0, 0)) / 100.0f;
        }
        if (keyup_check) {
            next.key_up_enabled = (SendMessageW(keyup_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (keyup_slider) {
            next.key_up_gain =
                static_cast<float>(SendMessageW(keyup_slider, TBM_GETPOS, 0, 0)) / 100.0f;
        }
        if (repeat_check) {
            next.auto_repeat_enabled =
                (SendMessageW(repeat_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (repeat_slider) {
            next.max_repeat_hz = static_cast<float>(SendMessageW(repeat_slider, TBM_GETPOS, 0, 0));
        }
        if (pan_slider) {
            next.stereo_pan_strength =
                static_cast<float>(SendMessageW(pan_slider, TBM_GETPOS, 0, 0)) / 100.0f;
        }
        if (vel_slider) {
            next.velocity_dynamics =
                static_cast<float>(SendMessageW(vel_slider, TBM_GETPOS, 0, 0)) / 100.0f;
        }
        if (res_slider) {
            next.room_resonance =
                static_cast<float>(SendMessageW(res_slider, TBM_GETPOS, 0, 0)) / 100.0f;
        }
        if (lowcut_check) {
            next.low_cut_enabled = (SendMessageW(lowcut_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (mboost_check) {
            next.media_boost_enabled =
                (SendMessageW(mboost_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (mboost_slider) {
            next.media_boost_db =
                static_cast<float>(SendMessageW(mboost_slider, TBM_GETPOS, 0, 0));
        }
        if (devprof_check) {
            next.remember_device_profiles =
                (SendMessageW(devprof_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (norm_check) {
            next.normalize_packs = (SendMessageW(norm_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (bell_combo) {
            const int b = static_cast<int>(SendMessageW(bell_combo, CB_GETCURSEL, 0, 0));
            next.margin_bell_mode = (b == 1) ? MarginBellMode::OnReturn
                                    : (b == 2) ? MarginBellMode::AtColumn
                                               : MarginBellMode::Off;
        }
        if (margin_edit) {
            wchar_t col_buf[16]{};
            GetWindowTextW(margin_edit, col_buf, static_cast<int>(std::size(col_buf)));
            const int col_v = _wtoi(col_buf);
            if (col_v >= 1 && col_v <= 240) {
                next.margin_bell_column = static_cast<uint32_t>(col_v);
            }
        }
        if (idle_combo) {
            static constexpr uint32_t kIdleMs[] = {0u, 5000u, 15000u, 30000u, 60000u};
            const int idx = static_cast<int>(SendMessageW(idle_combo, CB_GETCURSEL, 0, 0));
            if (idx >= 0 && idx < 5) {
                next.idle_timeout_ms = kIdleMs[idx];
            }
        }
        if (mute_spk_check) {
            next.mute_on_builtin_speaker =
                (SendMessageW(mute_spk_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (mute_mic_check) {
            next.mute_on_mic_active =
                (SendMessageW(mute_mic_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (hk_check) {
            next.toggle_hotkey_enabled =
                (SendMessageW(hk_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        if (show_stats_check) {
            next.show_session_stats =
                (SendMessageW(show_stats_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }

        clamp_config(next);
        cfg = next;
        update_value_labels();
        if (callbacks.apply_config) {
            callbacks.apply_config(cfg, save_to_disk);
        }
    }

    void stop_hotkey_recording() {
        if (record_hook) {
            UnhookWindowsHookEx(record_hook);
            record_hook = nullptr;
        }
        if (recording_impl == this) {
            recording_impl = nullptr;
        }
        recording_target = 0;
        if (toggle_rec_btn) SetWindowTextW(toggle_rec_btn, l10n_w("prefs.record").c_str());
        if (next_rec_btn) SetWindowTextW(next_rec_btn, l10n_w("prefs.record").c_str());
        if (toggle_hk_edit) SetWindowTextW(toggle_hk_edit, display_hotkey_w(cfg.toggle_hotkey).c_str());
        if (next_hk_edit) SetWindowTextW(next_hk_edit, display_hotkey_w(cfg.next_pack_hotkey).c_str());
    }

    static LRESULT CALLBACK local_record_hook(int code, WPARAM wp, LPARAM lp) {
        if (code == HC_ACTION && recording_impl && recording_impl->recording_target != 0) {
            const bool is_keyup = (lp & (1LL << 31)) != 0;
            if (!is_keyup) {
                const uint32_t vk = static_cast<uint32_t>(wp);
                if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU ||
                    vk == VK_LWIN || vk == VK_RWIN) {
                    return 1;
                }
                const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
                const bool win = ((GetKeyState(VK_LWIN) & 0x8000) != 0) ||
                                 ((GetKeyState(VK_RWIN) & 0x8000) != 0);
                const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

                if (vk == VK_ESCAPE && !ctrl && !alt && !win) {
                    recording_impl->stop_hotkey_recording();
                    return 1;
                }

                const std::string key_tok = hotkey_key_from_vk(vk);
                HotkeySpec spec{ctrl, alt, win, shift, key_tok};
                if (!spec.valid()) {
                    MessageBeep(MB_ICONWARNING);
                    return 1;
                }
                const std::string formatted = format_hotkey(spec);
                if (recording_impl->recording_target == 1) {
                    recording_impl->cfg.toggle_hotkey = formatted;
                    recording_impl->cfg.toggle_hotkey_enabled = true;
                    if (recording_impl->hk_check) {
                        SendMessageW(recording_impl->hk_check, BM_SETCHECK, BST_CHECKED, 0);
                    }
                } else {
                    recording_impl->cfg.next_pack_hotkey = formatted;
                }
                Impl* self = recording_impl;
                self->stop_hotkey_recording();
                self->sync_from_ui(false);
                return 1;
            }
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }

    void start_hotkey_recording(int target) {
        if (recording_target == target) {
            stop_hotkey_recording();
            return;
        }
        stop_hotkey_recording();
        recording_target = target;
        if (target == 1) {
            if (toggle_rec_btn) SetWindowTextW(toggle_rec_btn, L"...");
            if (toggle_hk_edit) SetWindowTextW(toggle_hk_edit, l10n_w("prefs.press_keys").c_str());
        } else {
            if (next_rec_btn) SetWindowTextW(next_rec_btn, L"...");
            if (next_hk_edit) SetWindowTextW(next_hk_edit, l10n_w("prefs.press_keys").c_str());
        }
        recording_impl = this;
        // Thread-local hook only observes our own Preferences UI thread while recording.
        record_hook = SetWindowsHookExW(WH_KEYBOARD, &Impl::local_record_hook,
                                        nullptr, GetCurrentThreadId());
    }

    void handle_command(int id, int code) {
        if (suppress_events) {
            return;
        }
        switch (id) {
            case kIdPackCombo:
            case kIdBellCombo:
            case kIdIdleCombo:
                if (code == CBN_SELCHANGE) sync_from_ui(false);
                break;
            case kIdMarginColEdit:
                if (code == EN_CHANGE) sync_from_ui(false);
                break;
            case kIdKeyUpCheck:
            case kIdRepeatCheck:
            case kIdLowCutCheck:
            case kIdMediaBoostCheck:
            case kIdDeviceProfilesCheck:
            case kIdNormalizeCheck:
            case kIdMuteSpeakerCheck:
            case kIdMuteMicCheck:
            case kIdHotkeyEnableCheck:
            case kIdShowStatsCheck:
                if (code == BN_CLICKED) sync_from_ui(false);
                break;
            case kIdPreviewBtn:
                if (code == BN_CLICKED) {
                    sync_from_ui(false);
                    if (callbacks.preview_pack) callbacks.preview_pack();
                }
                break;
            case kIdRunningAppsCombo:
                if (code == CBN_SELCHANGE && runapps_combo && appid_edit) {
                    const int sel = static_cast<int>(SendMessageW(runapps_combo, CB_GETCURSEL, 0, 0));
                    if (sel > 0 && static_cast<size_t>(sel - 1) < running_apps.size()) {
                        SetWindowTextW(
                            appid_edit,
                            utf8_to_wide(running_apps[static_cast<size_t>(sel - 1)].second).c_str());
                    }
                }
                break;
            case kIdAddRuleBtn:
                if (code == BN_CLICKED && appid_edit && action_combo) {
                    wchar_t buf[256]{};
                    GetWindowTextW(appid_edit, buf, static_cast<int>(std::size(buf)));
                    std::string app = wide_to_utf8(buf);
                    const size_t s = app.find_first_not_of(" \t\r\n");
                    const size_t e = app.find_last_not_of(" \t\r\n");
                    if (s == std::string::npos) break;
                    app = app.substr(s, e - s + 1);
                    const int act_sel = static_cast<int>(SendMessageW(action_combo, CB_GETCURSEL, 0, 0));
                    if (act_sel < 0 || static_cast<size_t>(act_sel) >= rule_action_ids.size()) break;
                    cfg.app_rules[app] = rule_action_ids[static_cast<size_t>(act_sel)];
                    rebuild_rules_listview();
                    sync_from_ui(false);
                }
                break;
            case kIdRemoveRuleBtn:
                if (code == BN_CLICKED && rules_list) {
                    const int sel = ListView_GetNextItem(rules_list, -1, LVNI_SELECTED);
                    if (sel >= 0 && static_cast<size_t>(sel) < rule_keys.size()) {
                        cfg.app_rules.erase(rule_keys[static_cast<size_t>(sel)]);
                        rebuild_rules_listview();
                        sync_from_ui(false);
                    }
                }
                break;
            case kIdRecordToggleBtn:
                if (code == BN_CLICKED) start_hotkey_recording(1);
                break;
            case kIdClearToggleBtn:
                if (code == BN_CLICKED) {
                    stop_hotkey_recording();
                    cfg.toggle_hotkey_enabled = false;
                    if (hk_check) SendMessageW(hk_check, BM_SETCHECK, BST_UNCHECKED, 0);
                    sync_from_ui(false);
                }
                break;
            case kIdRecordNextPackBtn:
                if (code == BN_CLICKED) start_hotkey_recording(2);
                break;
            case kIdClearNextPackBtn:
                if (code == BN_CLICKED) {
                    stop_hotkey_recording();
                    cfg.next_pack_hotkey.clear();
                    if (next_hk_edit) SetWindowTextW(next_hk_edit, L"None");
                    sync_from_ui(false);
                }
                break;
            case kIdResetStatsBtn:
                if (code == BN_CLICKED) {
                    if (callbacks.reset_stats) callbacks.reset_stats();
                    refresh_stats_display();
                }
                break;
            case kIdLoginItemCheck:
                if (code == BN_CLICKED && login_check) {
                    const bool en = (SendMessageW(login_check, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    (void)set_login_item_enabled(en);
                }
                break;
            case kIdOpenPacksBtn:
                if (code == BN_CLICKED && callbacks.open_packs_folder) {
                    callbacks.open_packs_folder();
                }
                break;
            case kIdImportPackBtn:
                if (code == BN_CLICKED && callbacks.import_pack_dir) {
                    std::filesystem::path src_dir;
                    if (pick_folder_dialog(hwnd, src_dir)) {
                        std::string out_pack;
                        std::string err;
                        if (!callbacks.import_pack_dir(src_dir, out_pack, err)) {
                            MessageBoxW(hwnd, utf8_to_wide(err).c_str(),
                                        l10n_w("prefs.import_failed").c_str(),
                                        MB_OK | MB_ICONWARNING);
                        } else {
                            auto it = std::find(pack_ids.begin(), pack_ids.end(), out_pack);
                            int sel_idx = -1;
                            if (it == pack_ids.end()) {
                                pack_ids.push_back(out_pack);
                                rule_action_ids.push_back(out_pack);
                                const std::wstring wname = utf8_to_wide(out_pack);
                                if (pack_combo) {
                                    SendMessageW(pack_combo, CB_ADDSTRING, 0,
                                                 reinterpret_cast<LPARAM>(wname.c_str()));
                                }
                                if (action_combo) {
                                    SendMessageW(action_combo, CB_ADDSTRING, 0,
                                                 reinterpret_cast<LPARAM>(wname.c_str()));
                                }
                                sel_idx = static_cast<int>(pack_ids.size()) - 1;
                            } else {
                                sel_idx = static_cast<int>(it - pack_ids.begin());
                            }
                            if (pack_combo && sel_idx >= 0) {
                                SendMessageW(pack_combo, CB_SETCURSEL, sel_idx, 0);
                            }
                            sync_from_ui(true);
                            MessageBoxW(hwnd, utf8_to_wide(out_pack).c_str(),
                                        l10n_w("prefs.import_ok").c_str(),
                                        MB_OK | MB_ICONINFORMATION);
                        }
                    }
                }
                break;
            case kIdCheckUpdatesBtn:
                if (code == BN_CLICKED && callbacks.check_updates) {
                    callbacks.check_updates();
                }
                break;
            case kIdReloadBtn:
                if (code == BN_CLICKED && callbacks.reload_config) {
                    callbacks.reload_config();
                }
                break;
            case kIdSaveBtn:
                if (code == BN_CLICKED) {
                    sync_from_ui(true);
                }
                break;
            default:
                break;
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

        switch (msg) {
            case WM_COMMAND:
                self->handle_command(LOWORD(wp), HIWORD(wp));
                return 0;
            case WM_HSCROLL:
                self->update_value_labels();
                self->sync_from_ui(false);
                return 0;
            case WM_NOTIFY: {
                const auto* hdr = reinterpret_cast<const NMHDR*>(lp);
                if (hdr && hdr->idFrom == kIdTabControl && hdr->code == TCN_SELCHANGE) {
                    const int idx = TabCtrl_GetCurSel(self->tab_ctrl);
                    self->show_active_tab(idx);
                }
                return 0;
            }
            case WM_TIMER:
                if (wp == kTimerStatsRefresh && self->tab_ctrl &&
                    TabCtrl_GetCurSel(self->tab_ctrl) == 2) {
                    self->refresh_stats_display();
                }
                return 0;
            case WM_CLOSE:
                self->stop_hotkey_recording();
                KillTimer(wnd, kTimerStatsRefresh);
                DestroyWindow(wnd);
                return 0;
            case WM_DESTROY:
                self->stop_hotkey_recording();
                self->hwnd = nullptr;
                self->tab0_ctrls.clear();
                self->tab1_ctrls.clear();
                self->tab2_ctrls.clear();
                if (self->font) {
                    DeleteObject(self->font);
                    self->font = nullptr;
                }
                return 0;
            default:
                return DefWindowProcW(wnd, msg, wp, lp);
        }
    }

    void build_window(const PreferencesSnapshot& snap) {
        if (hwnd && IsWindow(hwnd)) {
            stop_hotkey_recording();
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }

        cfg = snap.cfg;
        pack_ids = snap.available_packs;
        running_apps = snap.running_apps;

        const HINSTANCE hinst = GetModuleHandleW(nullptr);
        constexpr wchar_t kClassName[] = L"TypewriterDaemonPrefsWnd";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Impl::wnd_proc;
        wc.hInstance = hinst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.hIcon = LoadIconW(hinst, MAKEINTRESOURCEW(101));
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);

        HDC screen_dc = GetDC(nullptr);
        dpi = screen_dc ? GetDeviceCaps(screen_dc, LOGPIXELSX) : 96;
        if (screen_dc) ReleaseDC(nullptr, screen_dc);

        const int win_w = sc(660);
        const int win_h = sc(680);
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int pos_x = work.left + ((work.right - work.left) - win_w) / 2;
        const int pos_y = work.top + ((work.bottom - work.top) - win_h) / 2;

        suppress_events = true;
        hwnd = CreateWindowExW(
            0, kClassName, l10n_w("prefs.title").c_str(),
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            pos_x, pos_y, win_w, win_h,
            nullptr, nullptr, hinst, this);
        if (!hwnd) {
            suppress_events = false;
            return;
        }

        dpi = static_cast<int>(GetDpiForWindow(hwnd));
        LOGFONTW lf{};
        if (SystemParametersInfoForDpi(
                SPI_GETICONTITLELOGFONT, sizeof(lf), &lf, 0, static_cast<UINT>(dpi))) {
            font = CreateFontIndirectW(&lf);
        }

        // Tab control
        tab_ctrl = make_ctrl(WC_TABCONTROLW, L"", WS_VISIBLE | WS_CLIPSIBLINGS, 0,
                             12, 10, 620, 575, kIdTabControl, nullptr);
        auto add_tab = [&](int idx, const char* lkey) {
            std::wstring label = l10n_w(lkey);
            TCITEMW ti{};
            ti.mask = TCIF_TEXT;
            ti.pszText = label.data();
            TabCtrl_InsertItem(tab_ctrl, idx, &ti);
        };
        add_tab(0, "tab.audio");
        add_tab(1, "tab.rules");
        add_tab(2, "tab.session");

        // --- Tab 1: Audio & Device ---
        auto add_slider_row = [&](const char* lkey, int y, int min_v, int max_v, int cur_v,
                                  int id, HWND& out_slider, HWND& out_val) {
            make_ctrl(L"STATIC", l10n_w(lkey), SS_RIGHT, 0, 24, y + 3, 210, 20, 0, &tab0_ctrls);
            out_slider = make_ctrl(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 0,
                                   242, y, 270, 24, id, &tab0_ctrls);
            SendMessageW(out_slider, TBM_SETRANGEMIN, FALSE, min_v);
            SendMessageW(out_slider, TBM_SETRANGEMAX, TRUE, max_v);
            SendMessageW(out_slider, TBM_SETPOS, TRUE, cur_v);
            out_val = make_ctrl(L"STATIC", L"", SS_LEFT, 0, 520, y + 3, 96, 20, 0, &tab0_ctrls);
        };

        int y = 46;
        make_ctrl(L"STATIC", l10n_w("prefs.pack"), SS_RIGHT, 0, 24, y + 3, 210, 20, 0, &tab0_ctrls);
        pack_combo = make_ctrl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0,
                               242, y, 260, 240, kIdPackCombo, &tab0_ctrls);
        int selected_pack_idx = 0;
        for (size_t i = 0; i < pack_ids.size(); ++i) {
            const std::wstring t = display_title_for_pack(pack_ids[i]);
            SendMessageW(pack_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.c_str()));
            if (pack_ids[i] == cfg.pack_name) {
                selected_pack_idx = static_cast<int>(i);
            }
        }
        SendMessageW(pack_combo, CB_SETCURSEL, selected_pack_idx, 0);
        make_ctrl(WC_BUTTONW, l10n_w("prefs.preview"), BS_PUSHBUTTON | WS_TABSTOP, 0,
                  510, y - 1, 102, 26, kIdPreviewBtn, &tab0_ctrls);

        y += 32;
        add_slider_row("prefs.volume", y, 0, 100, static_cast<int>(std::lround(cfg.volume * 100.0f)),
                       kIdVolumeSlider, vol_slider, vol_val);
        y += 28;
        add_slider_row("prefs.pitch", y, -12, 12,
                       static_cast<int>(std::lround(cfg.pitch_semitones * 2.0f)),
                       kIdPitchSlider, pitch_slider, pitch_val);
        y += 28;
        add_slider_row("prefs.tone", y, -100, 100,
                       static_cast<int>(std::lround(cfg.tone_tilt * 100.0f)),
                       kIdToneSlider, tone_slider, tone_val);
        y += 28;
        keyup_check = make_ctrl(WC_BUTTONW, l10n_w("prefs.keyup"), BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                242, y, 360, 22, kIdKeyUpCheck, &tab0_ctrls);
        SendMessageW(keyup_check, BM_SETCHECK, cfg.key_up_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 26;
        add_slider_row("prefs.keyup_gain", y, 0, 150,
                       static_cast<int>(std::lround(cfg.key_up_gain * 100.0f)),
                       kIdKeyUpGainSlider, keyup_slider, keyup_val);
        y += 28;
        repeat_check = make_ctrl(WC_BUTTONW, l10n_w("prefs.repeat"), BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                 242, y, 360, 22, kIdRepeatCheck, &tab0_ctrls);
        SendMessageW(repeat_check, BM_SETCHECK,
                     cfg.auto_repeat_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 26;
        add_slider_row("prefs.repeat_hz", y, 5, 80,
                       static_cast<int>(std::lround(cfg.max_repeat_hz)),
                       kIdRepeatHzSlider, repeat_slider, repeat_val);
        y += 28;
        add_slider_row("prefs.pan", y, 0, 100,
                       static_cast<int>(std::lround(cfg.stereo_pan_strength * 100.0f)),
                       kIdPanSlider, pan_slider, pan_val);
        y += 28;
        add_slider_row("prefs.velocity", y, 0, 100,
                       static_cast<int>(std::lround(cfg.velocity_dynamics * 100.0f)),
                       kIdVelocitySlider, vel_slider, vel_val);
        y += 28;
        add_slider_row("prefs.resonance", y, 0, 100,
                       static_cast<int>(std::lround(cfg.room_resonance * 100.0f)),
                       kIdResonanceSlider, res_slider, res_val);
        y += 28;
        lowcut_check = make_ctrl(WC_BUTTONW, l10n_w("prefs.low_cut"), BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                 242, y, 370, 22, kIdLowCutCheck, &tab0_ctrls);
        SendMessageW(lowcut_check, BM_SETCHECK, cfg.low_cut_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 24;
        mboost_check = make_ctrl(WC_BUTTONW, l10n_w("prefs.media_boost"),
                                 BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                 242, y, 370, 22, kIdMediaBoostCheck, &tab0_ctrls);
        SendMessageW(mboost_check, BM_SETCHECK,
                     cfg.media_boost_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 26;
        add_slider_row("prefs.media_boost_db", y, 0, 24,
                       static_cast<int>(std::lround(cfg.media_boost_db)),
                       kIdMediaBoostSlider, mboost_slider, mboost_val);
        y += 26;
        devprof_check = make_ctrl(WC_BUTTONW, l10n_w("prefs.device_profiles"),
                                  BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                  242, y, 370, 22, kIdDeviceProfilesCheck, &tab0_ctrls);
        SendMessageW(devprof_check, BM_SETCHECK,
                     cfg.remember_device_profiles ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 22;
        const std::wstring dev_text =
            l10n_w("prefs.active_device") + L" " +
            (snap.current_device_name.empty() ? L"-" : utf8_to_wide(snap.current_device_name));
        active_dev_lbl = make_ctrl(L"STATIC", dev_text, SS_LEFT, 0,
                                   242, y, 370, 18, 0, &tab0_ctrls);
        y += 22;
        norm_check = make_ctrl(WC_BUTTONW, l10n_w("prefs.normalize"), BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                               242, y, 370, 22, kIdNormalizeCheck, &tab0_ctrls);
        SendMessageW(norm_check, BM_SETCHECK, cfg.normalize_packs ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 26;
        make_ctrl(L"STATIC", l10n_w("prefs.bell"), SS_RIGHT, 0, 24, y + 3, 210, 20, 0, &tab0_ctrls);
        bell_combo = make_ctrl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0,
                               242, y, 150, 120, kIdBellCombo, &tab0_ctrls);
        SendMessageW(bell_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Off"));
        SendMessageW(bell_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"On Return"));
        SendMessageW(bell_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"At Column"));
        const int bell_idx = (cfg.margin_bell_mode == MarginBellMode::OnReturn) ? 1
                             : (cfg.margin_bell_mode == MarginBellMode::AtColumn) ? 2 : 0;
        SendMessageW(bell_combo, CB_SETCURSEL, bell_idx, 0);
        make_ctrl(L"STATIC", l10n_w("prefs.margin_col"), SS_RIGHT, 0,
                  400, y + 3, 72, 20, 0, &tab0_ctrls);
        margin_edit = make_ctrl(WC_EDITW, std::to_wstring(cfg.margin_bell_column),
                                ES_NUMBER | WS_BORDER | WS_TABSTOP, 0,
                                478, y, 56, 22, kIdMarginColEdit, &tab0_ctrls);
        y += 28;
        make_ctrl(L"STATIC", l10n_w("prefs.idle"), SS_RIGHT, 0, 24, y + 3, 210, 20, 0, &tab0_ctrls);
        idle_combo = make_ctrl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0,
                               242, y, 150, 140, kIdIdleCombo, &tab0_ctrls);
        const wchar_t* idle_labels[] = {L"Never (0s)", L"5 s", L"15 s", L"30 s", L"60 s"};
        for (const wchar_t* il : idle_labels) {
            SendMessageW(idle_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(il));
        }
        int idle_idx = 2;
        if (cfg.idle_timeout_ms == 0) idle_idx = 0;
        else if (cfg.idle_timeout_ms <= 5000) idle_idx = 1;
        else if (cfg.idle_timeout_ms <= 15000) idle_idx = 2;
        else if (cfg.idle_timeout_ms <= 30000) idle_idx = 3;
        else idle_idx = 4;
        SendMessageW(idle_combo, CB_SETCURSEL, idle_idx, 0);

        // --- Tab 2: Smart Rules & Hotkeys ---
        int y2 = 48;
        mute_spk_check = make_ctrl(WC_BUTTONW, l10n_w("menu.auto_mute_speaker"),
                                   BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                   28, y2, 560, 22, kIdMuteSpeakerCheck, &tab1_ctrls);
        SendMessageW(mute_spk_check, BM_SETCHECK,
                     cfg.mute_on_builtin_speaker ? BST_CHECKED : BST_UNCHECKED, 0);
        y2 += 26;
        mute_mic_check = make_ctrl(WC_BUTTONW, l10n_w("menu.auto_mute_mic"),
                                   BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                   28, y2, 560, 22, kIdMuteMicCheck, &tab1_ctrls);
        SendMessageW(mute_mic_check, BM_SETCHECK,
                     cfg.mute_on_mic_active ? BST_CHECKED : BST_UNCHECKED, 0);
        y2 += 34;

        make_ctrl(L"STATIC", l10n_w("prefs.app_rules_win"), SS_LEFT, 0,
                  28, y2, 560, 20, 0, &tab1_ctrls);
        y2 += 24;

        runapps_combo = make_ctrl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0,
                                  28, y2, 580, 220, kIdRunningAppsCombo, &tab1_ctrls);
        const std::wstring pick_hdr = l10n_w("prefs.running_apps");
        SendMessageW(runapps_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(pick_hdr.c_str()));
        for (const auto& [title, app_id] : running_apps) {
            const std::wstring item = utf8_to_wide(title);
            SendMessageW(runapps_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
        }
        SendMessageW(runapps_combo, CB_SETCURSEL, 0, 0);
        y2 += 30;

        make_ctrl(L"STATIC", l10n_w("prefs.bundle_id_win"), SS_LEFT, 0,
                  28, y2 + 3, 120, 20, 0, &tab1_ctrls);
        appid_edit = make_ctrl(WC_EDITW, utf8_to_wide(snap.active_app),
                               ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 0,
                               152, y2, 210, 24, kIdAppIdEdit, &tab1_ctrls);
        action_combo = make_ctrl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0,
                                 370, y2, 130, 200, kIdRuleActionCombo, &tab1_ctrls);
        rule_action_ids.clear();
        rule_action_ids.emplace_back("mute");
        const std::wstring mute_lbl = l10n_w("prefs.rule_mute");
        SendMessageW(action_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(mute_lbl.c_str()));
        for (const auto& p : pack_ids) {
            rule_action_ids.push_back(p);
            const std::wstring pt = display_title_for_pack(p);
            SendMessageW(action_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(pt.c_str()));
        }
        SendMessageW(action_combo, CB_SETCURSEL, 0, 0);
        make_ctrl(WC_BUTTONW, l10n_w("prefs.add_rule"), BS_PUSHBUTTON | WS_TABSTOP, 0,
                  508, y2 - 1, 100, 26, kIdAddRuleBtn, &tab1_ctrls);
        y2 += 32;

        rules_list = make_ctrl(WC_LISTVIEWW, L"",
                               LVS_REPORT | LVS_SINGLESEL | WS_BORDER | WS_TABSTOP, 0,
                               28, y2, 580, 150, kIdRulesList, &tab1_ctrls);
        ListView_SetExtendedListViewStyle(rules_list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        {
            std::wstring c0 = l10n_w("prefs.bundle_id_win");
            std::wstring c1 = l10n_w("prefs.rule_action");
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            col.cx = sc(370);
            col.pszText = c0.data();
            ListView_InsertColumn(rules_list, 0, &col);
            col.cx = sc(190);
            col.pszText = c1.data();
            ListView_InsertColumn(rules_list, 1, &col);
        }
        rebuild_rules_listview();
        y2 += 156;
        make_ctrl(WC_BUTTONW, l10n_w("prefs.remove_rule"), BS_PUSHBUTTON | WS_TABSTOP, 0,
                  478, y2, 130, 26, kIdRemoveRuleBtn, &tab1_ctrls);
        y2 += 38;

        make_ctrl(L"STATIC", l10n_w("prefs.hotkeys_title"), SS_LEFT, 0,
                  28, y2, 400, 20, 0, &tab1_ctrls);
        y2 += 24;
        hk_check = make_ctrl(WC_BUTTONW, l10n_w("prefs.hotkey"), BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                             28, y2, 400, 22, kIdHotkeyEnableCheck, &tab1_ctrls);
        SendMessageW(hk_check, BM_SETCHECK,
                     cfg.toggle_hotkey_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y2 += 28;

        make_ctrl(L"STATIC", l10n_w("prefs.toggle_hotkey"), SS_RIGHT, 0,
                  24, y2 + 3, 185, 20, 0, &tab1_ctrls);
        toggle_hk_edit = make_ctrl(WC_EDITW, display_hotkey_w(cfg.toggle_hotkey),
                                   ES_READONLY | WS_BORDER, 0,
                                   216, y2, 200, 24, kIdToggleHotkeyEdit, &tab1_ctrls);
        toggle_rec_btn = make_ctrl(WC_BUTTONW, l10n_w("prefs.record"), BS_PUSHBUTTON | WS_TABSTOP, 0,
                                   424, y2 - 1, 108, 26, kIdRecordToggleBtn, &tab1_ctrls);
        make_ctrl(WC_BUTTONW, l10n_w("prefs.clear"), BS_PUSHBUTTON | WS_TABSTOP, 0,
                  538, y2 - 1, 70, 26, kIdClearToggleBtn, &tab1_ctrls);
        y2 += 32;

        make_ctrl(L"STATIC", l10n_w("prefs.next_pack_hotkey"), SS_RIGHT, 0,
                  24, y2 + 3, 185, 20, 0, &tab1_ctrls);
        next_hk_edit = make_ctrl(WC_EDITW, display_hotkey_w(cfg.next_pack_hotkey),
                                 ES_READONLY | WS_BORDER, 0,
                                 216, y2, 200, 24, kIdNextPackHotkeyEdit, &tab1_ctrls);
        next_rec_btn = make_ctrl(WC_BUTTONW, l10n_w("prefs.record"), BS_PUSHBUTTON | WS_TABSTOP, 0,
                                 424, y2 - 1, 108, 26, kIdRecordNextPackBtn, &tab1_ctrls);
        make_ctrl(WC_BUTTONW, l10n_w("prefs.clear"), BS_PUSHBUTTON | WS_TABSTOP, 0,
                  538, y2 - 1, 70, 26, kIdClearNextPackBtn, &tab1_ctrls);

        // --- Tab 3: Session & Updates ---
        int y3 = 52;
        make_ctrl(L"STATIC", l10n_w("prefs.stats_title"), SS_LEFT, 0,
                  28, y3, 560, 22, 0, &tab2_ctrls);
        y3 += 32;
        make_ctrl(L"STATIC", l10n_w("prefs.stats_total"), SS_RIGHT, 0,
                  28, y3, 210, 22, 0, &tab2_ctrls);
        stats_total_val = make_ctrl(L"STATIC", L"0", SS_LEFT, 0,
                                    248, y3, 320, 22, 0, &tab2_ctrls);
        y3 += 28;
        make_ctrl(L"STATIC", l10n_w("prefs.stats_wpm"), SS_RIGHT, 0,
                  28, y3, 210, 22, 0, &tab2_ctrls);
        stats_wpm_val = make_ctrl(L"STATIC", L"0.0 WPM", SS_LEFT, 0,
                                  248, y3, 320, 22, 0, &tab2_ctrls);
        y3 += 28;
        make_ctrl(L"STATIC", l10n_w("prefs.stats_peak"), SS_RIGHT, 0,
                  28, y3, 210, 22, 0, &tab2_ctrls);
        stats_peak_val = make_ctrl(L"STATIC", L"0.0 WPM", SS_LEFT, 0,
                                   248, y3, 320, 22, 0, &tab2_ctrls);
        y3 += 28;
        make_ctrl(L"STATIC", l10n_w("prefs.stats_packs"), SS_RIGHT, 0,
                  28, y3, 210, 22, 0, &tab2_ctrls);
        stats_packs_val = make_ctrl(L"STATIC", L"-", SS_LEFT, 0,
                                    248, y3, 350, 44, 0, &tab2_ctrls);
        y3 += 56;
        show_stats_check = make_ctrl(WC_BUTTONW, l10n_w("prefs.show_stats_tray"),
                                     BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                     248, y3, 350, 22, kIdShowStatsCheck, &tab2_ctrls);
        SendMessageW(show_stats_check, BM_SETCHECK,
                     cfg.show_session_stats ? BST_CHECKED : BST_UNCHECKED, 0);
        y3 += 30;
        login_check = make_ctrl(WC_BUTTONW, l10n_w("menu.login"),
                                BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                                248, y3, 350, 22, kIdLoginItemCheck, &tab2_ctrls);
        SendMessageW(login_check, BM_SETCHECK,
                     is_login_item_enabled() ? BST_CHECKED : BST_UNCHECKED, 0);
        y3 += 36;
        make_ctrl(WC_BUTTONW, l10n_w("prefs.reset_stats"), BS_PUSHBUTTON | WS_TABSTOP, 0,
                  248, y3, 180, 28, kIdResetStatsBtn, &tab2_ctrls);

        // Bottom Action Bar (shared across all tabs)
        const int by = 598;
        make_ctrl(WC_BUTTONW, l10n_w("prefs.open_packs"), WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 0,
                  12, by, 128, 30, kIdOpenPacksBtn, nullptr);
        make_ctrl(WC_BUTTONW, l10n_w("prefs.import_pack"), WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 0,
                  146, by, 108, 30, kIdImportPackBtn, nullptr);
        make_ctrl(WC_BUTTONW, l10n_w("prefs.updates"), WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 0,
                  260, by, 134, 30, kIdCheckUpdatesBtn, nullptr);
        make_ctrl(WC_BUTTONW, l10n_w("prefs.reload"), WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 0,
                  400, by, 110, 30, kIdReloadBtn, nullptr);
        make_ctrl(WC_BUTTONW, l10n_w("prefs.save"), WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP, 0,
                  516, by, 116, 30, kIdSaveBtn, nullptr);

        update_value_labels();
        refresh_stats_display();
        show_active_tab(0);
        SetTimer(hwnd, kTimerStatsRefresh, 1000, nullptr);
        suppress_events = false;

        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        SetForegroundWindow(hwnd);
    }
};

WindowsPreferencesWindow::WindowsPreferencesWindow() : impl_(std::make_shared<Impl>()) {}

WindowsPreferencesWindow::~WindowsPreferencesWindow() {
    close();
}

void WindowsPreferencesWindow::show(const PreferencesSnapshot& snapshot,
                                    PreferencesCallbacks callbacks) {
    impl_->callbacks = std::move(callbacks);
    impl_->build_window(snapshot);
}

void WindowsPreferencesWindow::close() {
    if (impl_ && impl_->hwnd && IsWindow(impl_->hwnd)) {
        impl_->stop_hotkey_recording();
        DestroyWindow(impl_->hwnd);
        impl_->hwnd = nullptr;
    }
}

}  // namespace typewriter::win
