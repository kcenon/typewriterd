#include "platform/windows/win_context_monitor.hpp"

#include "platform/windows/win_l10n.hpp"
#include "typewriter/core/path_utils.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <appmodel.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <atomic>
#include <chrono>
#include <cwctype>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace typewriter::win {
namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT kMsgStopMonitor = WM_APP + 20;
constexpr UINT_PTR kTimerContextPoll = 1;

DWORD query_process_integrity_level(HANDLE proc) noexcept {
    if (!proc) {
        return SECURITY_MANDATORY_MEDIUM_RID;
    }
    HANDLE token = nullptr;
    if (!OpenProcessToken(proc, TOKEN_QUERY, &token)) {
        // Opening a Higher-IL process token fails with ERROR_ACCESS_DENIED from Medium IL.
        return (GetLastError() == ERROR_ACCESS_DENIED)
                   ? SECURITY_MANDATORY_HIGH_RID
                   : SECURITY_MANDATORY_MEDIUM_RID;
    }
    DWORD needed = 0;
    GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &needed);
    if (needed == 0) {
        CloseHandle(token);
        return SECURITY_MANDATORY_MEDIUM_RID;
    }
    std::vector<uint8_t> buf(needed);
    DWORD level = SECURITY_MANDATORY_MEDIUM_RID;
    if (GetTokenInformation(token, TokenIntegrityLevel, buf.data(), needed, &needed)) {
        auto* tml = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf.data());
        if (tml && tml->Label.Sid) {
            const PUCHAR sub_cnt = GetSidSubAuthorityCount(tml->Label.Sid);
            if (sub_cnt && *sub_cnt > 0) {
                level = *GetSidSubAuthority(tml->Label.Sid, static_cast<DWORD>(*sub_cnt - 1));
            }
        }
    }
    CloseHandle(token);
    return level;
}

bool query_self_ui_access() noexcept {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    DWORD ui_access = 0;
    DWORD sz = sizeof(ui_access);
    const BOOL ok = GetTokenInformation(token, TokenUIAccess, &ui_access, sz, &sz);
    CloseHandle(token);
    return ok && ui_access != 0;
}

std::string query_exe_basename(DWORD pid) {
    if (pid == 0) {
        return {};
    }
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) {
        return {};
    }
    wchar_t path_buf[1024]{};
    DWORD path_len = static_cast<DWORD>(std::size(path_buf));
    std::string out;
    if (QueryFullProcessImageNameW(proc, 0, path_buf, &path_len) && path_len > 0) {
        const std::filesystem::path p(std::wstring_view(path_buf, path_len));
        out = path_to_utf8(p.filename());
    }
    CloseHandle(proc);
    return out;
}

std::string query_uwp_aumid(DWORD pid) {
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) {
        return {};
    }
    UINT32 len = 0;
    const LONG rc = GetApplicationUserModelId(proc, &len, nullptr);
    std::string out;
    if (rc == ERROR_INSUFFICIENT_BUFFER && len > 1 && len < 512) {
        std::wstring buf(len, L'\0');
        if (GetApplicationUserModelId(proc, &len, buf.data()) == ERROR_SUCCESS) {
            while (!buf.empty() && buf.back() == L'\0') {
                buf.pop_back();
            }
            out = wide_to_utf8(buf);
        }
    }
    CloseHandle(proc);
    return out;
}

struct ChildPidSearch {
    DWORD host_pid = 0;
    DWORD child_pid = 0;
};

BOOL CALLBACK find_uwp_child_proc(HWND child, LPARAM lp) {
    auto* ctx = reinterpret_cast<ChildPidSearch*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(child, &pid);
    if (pid != 0 && pid != ctx->host_pid) {
        ctx->child_pid = pid;
        return FALSE;
    }
    return TRUE;
}

void resolve_window_app_info(HWND hwnd,
                             DWORD self_il,
                             bool self_ui_access,
                             std::string& out_app_id,
                             bool& out_elevated_blocked) {
    out_app_id.clear();
    out_elevated_blocked = false;
    if (!hwnd || !IsWindow(hwnd)) {
        return;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) {
        return;
    }

    std::string exe = query_exe_basename(pid);
    DWORD effective_pid = pid;

    // Unwrap UWP ApplicationFrameHost.exe to inspect the hosted modern app process.
    if (_stricmp(exe.c_str(), "ApplicationFrameHost.exe") == 0) {
        ChildPidSearch search{pid, 0};
        EnumChildWindows(hwnd, &find_uwp_child_proc, reinterpret_cast<LPARAM>(&search));
        if (search.child_pid != 0) {
            effective_pid = search.child_pid;
            std::string child_exe = query_exe_basename(effective_pid);
            if (!child_exe.empty()) {
                exe = std::move(child_exe);
            } else {
                std::string aumid = query_uwp_aumid(effective_pid);
                if (!aumid.empty()) {
                    exe = std::move(aumid);
                }
            }
        }
    }

    out_app_id = std::move(exe);

    if (!self_ui_access && effective_pid != GetCurrentProcessId()) {
        HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, effective_pid);
        if (!proc) {
            out_elevated_blocked = (GetLastError() == ERROR_ACCESS_DENIED);
        } else {
            const DWORD fg_il = query_process_integrity_level(proc);
            out_elevated_blocked = (fg_il > self_il);
            CloseHandle(proc);
        }
    }
}

bool query_any_mic_active(IMMDeviceEnumerator* enumerator) {
    if (!enumerator) {
        return false;
    }
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection)) ||
        !collection) {
        return false;
    }
    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) {
        return false;
    }
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(collection->Item(i, &dev)) || !dev) {
            continue;
        }
        ComPtr<IAudioSessionManager2> mgr;
        if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                 reinterpret_cast<void**>(mgr.GetAddressOf()))) || !mgr) {
            continue;
        }
        ComPtr<IAudioSessionEnumerator> sessions;
        if (FAILED(mgr->GetSessionEnumerator(&sessions)) || !sessions) {
            continue;
        }
        int scount = 0;
        if (FAILED(sessions->GetCount(&scount))) {
            continue;
        }
        for (int s = 0; s < scount; ++s) {
            ComPtr<IAudioSessionControl> ctrl;
            if (FAILED(sessions->GetSession(s, &ctrl)) || !ctrl) {
                continue;
            }
            AudioSessionState state = AudioSessionStateInactive;
            if (SUCCEEDED(ctrl->GetState(&state)) && state == AudioSessionStateActive) {
                return true;
            }
        }
    }
    return false;
}

bool query_other_media_playing(IMMDeviceEnumerator* enumerator, DWORD self_pid) {
    if (!enumerator) {
        return false;
    }
    const ERole roles[] = {eConsole, eMultimedia};
    for (ERole role : roles) {
        ComPtr<IMMDevice> dev;
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, role, &dev)) || !dev) {
            continue;
        }
        ComPtr<IAudioSessionManager2> mgr;
        if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                 reinterpret_cast<void**>(mgr.GetAddressOf()))) || !mgr) {
            continue;
        }
        ComPtr<IAudioSessionEnumerator> sessions;
        if (FAILED(mgr->GetSessionEnumerator(&sessions)) || !sessions) {
            continue;
        }
        int scount = 0;
        if (FAILED(sessions->GetCount(&scount))) {
            continue;
        }
        for (int s = 0; s < scount; ++s) {
            ComPtr<IAudioSessionControl> ctrl;
            if (FAILED(sessions->GetSession(s, &ctrl)) || !ctrl) {
                continue;
            }
            AudioSessionState state = AudioSessionStateInactive;
            if (FAILED(ctrl->GetState(&state)) || state != AudioSessionStateActive) {
                continue;
            }
            ComPtr<IAudioSessionControl2> ctrl2;
            if (SUCCEEDED(ctrl.As(&ctrl2)) && ctrl2) {
                if (ctrl2->IsSystemSoundsSession() == S_OK) {
                    continue;
                }
                DWORD spid = 0;
                if (SUCCEEDED(ctrl2->GetProcessId(&spid)) && spid == self_pid) {
                    continue;
                }
            }
            // Verify actual audio output peak so idle browser/chat sessions never false-trigger.
            ComPtr<IAudioMeterInformation> meter;
            if (SUCCEEDED(ctrl.As(&meter)) && meter) {
                float peak = 0.0f;
                if (SUCCEEDED(meter->GetPeakValue(&peak)) && peak > 0.0005f) {
                    return true;
                }
            }
        }
    }
    return false;
}

}  // namespace

std::vector<std::pair<std::string, std::string>> enumerate_running_windows_apps() {
    struct EnumCtx {
        std::vector<std::pair<std::string, std::string>> apps;
        std::set<std::string> seen_ids;
        DWORD self_pid = GetCurrentProcessId();
    } ctx;

    EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<EnumCtx*>(lp);
            if (!IsWindowVisible(hwnd)) {
                return TRUE;
            }
            const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            if ((ex & WS_EX_TOOLWINDOW) != 0) {
                return TRUE;
            }
            wchar_t title_w[256]{};
            if (GetWindowTextW(hwnd, title_w, static_cast<int>(std::size(title_w))) <= 0) {
                return TRUE;
            }
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid == 0 || pid == c->self_pid) {
                return TRUE;
            }
            std::string app_id;
            bool dummy_elev = false;
            resolve_window_app_info(hwnd, SECURITY_MANDATORY_MEDIUM_RID, true, app_id, dummy_elev);
            if (app_id.empty()) {
                return TRUE;
            }
            std::string lower_id = app_id;
            for (char& ch : lower_id) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            if (c->seen_ids.insert(lower_id).second) {
                std::string label = wide_to_utf8(title_w);
                if (label.size() > 36) {
                    label.resize(33);
                    label += "...";
                }
                c->apps.emplace_back(label + " (" + app_id + ")", app_id);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.apps;
}

struct WindowsContextMonitor::Impl {
    AppChangedCallback on_app_changed;
    MicChangedCallback on_mic_changed;
    MediaChangedCallback on_media_changed;
    ElevatedChangedCallback on_elevated_changed;

    mutable std::mutex app_mutex;
    std::string app_id;
    std::atomic<bool> mic_active{false};
    std::atomic<bool> media_active{false};
    std::atomic<bool> elevated_blocked{false};
    std::atomic<bool> active{false};
    std::atomic<HWND> hwnd{nullptr};

    DWORD self_pid = GetCurrentProcessId();
    DWORD self_il = SECURITY_MANDATORY_MEDIUM_RID;
    bool self_ui_access = false;

    std::chrono::steady_clock::time_point last_media_signal{};
    bool had_media_signal = false;

    std::thread thread;

    static inline std::atomic<Impl*> active_hook_impl{nullptr};

    void check_foreground(bool notify) {
        std::string next_app;
        bool next_elev = false;
        resolve_window_app_info(
            GetForegroundWindow(), self_il, self_ui_access, next_app, next_elev);

        bool app_changed = false;
        {
            std::lock_guard<std::mutex> lock(app_mutex);
            if (app_id != next_app) {
                app_id = next_app;
                app_changed = true;
            }
        }
        if (notify && app_changed && on_app_changed && active.load(std::memory_order_acquire)) {
            on_app_changed(next_app);
        }

        const bool prev_elev = elevated_blocked.exchange(next_elev, std::memory_order_acq_rel);
        if (notify && prev_elev != next_elev && on_elevated_changed &&
            active.load(std::memory_order_acquire)) {
            on_elevated_changed(next_elev);
        }
    }

    void check_audio_sessions(IMMDeviceEnumerator* enumerator, bool notify) {
        const bool next_mic = query_any_mic_active(enumerator);
        const bool prev_mic = mic_active.exchange(next_mic, std::memory_order_acq_rel);
        if (notify && prev_mic != next_mic && on_mic_changed &&
            active.load(std::memory_order_acquire)) {
            on_mic_changed(next_mic);
        }

        const bool playing_now = query_other_media_playing(enumerator, self_pid);
        const auto now = std::chrono::steady_clock::now();
        bool next_media = media_active.load(std::memory_order_acquire);
        if (playing_now) {
            last_media_signal = now;
            had_media_signal = true;
            next_media = true;
        } else if (next_media) {
            if (!had_media_signal ||
                (now - last_media_signal) >= std::chrono::milliseconds(1200)) {
                next_media = false;
            }
        }

        const bool prev_media = media_active.exchange(next_media, std::memory_order_acq_rel);
        if (notify && prev_media != next_media && on_media_changed &&
            active.load(std::memory_order_acquire)) {
            on_media_changed(next_media);
        }
    }

    static void CALLBACK winevent_proc(HWINEVENTHOOK,
                                       DWORD event,
                                       HWND,
                                       LONG,
                                       LONG,
                                       DWORD,
                                       DWORD) {
        if (event != EVENT_SYSTEM_FOREGROUND) {
            return;
        }
        Impl* self = active_hook_impl.load(std::memory_order_acquire);
        if (self && self->active.load(std::memory_order_acquire)) {
            self->check_foreground(true);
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
        if (msg == kMsgStopMonitor) {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(wnd, msg, wp, lp);
    }

    void run_thread() {
        const HRESULT hr_com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool com_ok = (hr_com == S_OK || hr_com == S_FALSE);

        ComPtr<IMMDeviceEnumerator> enumerator;
        (void)CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(enumerator.GetAddressOf()));

        const HINSTANCE hinst = GetModuleHandleW(nullptr);
        constexpr wchar_t kClassName[] = L"TypewriterDaemonContextWnd";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Impl::wnd_proc;
        wc.hInstance = hinst;
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);

        HWND wnd = CreateWindowExW(
            0, kClassName, L"TypewriterDaemonContext", 0,
            0, 0, 0, 0, HWND_MESSAGE, nullptr, hinst, this);
        hwnd.store(wnd, std::memory_order_release);

        active_hook_impl.store(this, std::memory_order_release);
        HWINEVENTHOOK hook = SetWinEventHook(
            EVENT_SYSTEM_FOREGROUND,
            EVENT_SYSTEM_FOREGROUND,
            nullptr,
            &Impl::winevent_proc,
            0,
            0,
            WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

        check_foreground(false);
        check_audio_sessions(enumerator.Get(), false);

        if (wnd) {
            SetTimer(wnd, kTimerContextPoll, 600, nullptr);
        }

        MSG msg{};
        while (active.load(std::memory_order_acquire) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_TIMER && msg.wParam == kTimerContextPoll) {
                check_foreground(true);
                check_audio_sessions(enumerator.Get(), true);
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        if (hook) {
            UnhookWinEvent(hook);
        }
        active_hook_impl.store(nullptr, std::memory_order_release);
        if (wnd) {
            KillTimer(wnd, kTimerContextPoll);
            DestroyWindow(wnd);
        }
        hwnd.store(nullptr, std::memory_order_release);
        enumerator.Reset();
        if (com_ok) {
            CoUninitialize();
        }
    }
};

WindowsContextMonitor::WindowsContextMonitor() : impl_(std::make_shared<Impl>()) {
    impl_->self_il = query_process_integrity_level(GetCurrentProcess());
    impl_->self_ui_access = query_self_ui_access();
}

WindowsContextMonitor::~WindowsContextMonitor() {
    stop();
}

void WindowsContextMonitor::start(AppChangedCallback on_app_changed,
                                  MicChangedCallback on_mic_changed,
                                  MediaChangedCallback on_media_changed,
                                  ElevatedChangedCallback on_elevated_changed) {
    if (impl_->active.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    impl_->on_app_changed = std::move(on_app_changed);
    impl_->on_mic_changed = std::move(on_mic_changed);
    impl_->on_media_changed = std::move(on_media_changed);
    impl_->on_elevated_changed = std::move(on_elevated_changed);
    impl_->check_foreground(false);

    auto impl = impl_;
    impl_->thread = std::thread([impl]() { impl->run_thread(); });
}

void WindowsContextMonitor::stop() {
    if (!impl_->active.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    HWND wnd = impl_->hwnd.load(std::memory_order_acquire);
    if (wnd) {
        PostMessageW(wnd, kMsgStopMonitor, 0, 0);
    }
    if (impl_->thread.joinable()) {
        impl_->thread.join();
    }
}

std::string WindowsContextMonitor::active_app_id() const {
    std::lock_guard<std::mutex> lock(impl_->app_mutex);
    return impl_->app_id;
}

bool WindowsContextMonitor::is_mic_active() const noexcept {
    return impl_->mic_active.load(std::memory_order_acquire);
}

bool WindowsContextMonitor::is_media_active() const noexcept {
    return impl_->media_active.load(std::memory_order_acquire);
}

bool WindowsContextMonitor::is_elevated_window_blocked() const noexcept {
    return impl_->elevated_blocked.load(std::memory_order_acquire);
}

}  // namespace typewriter::win
