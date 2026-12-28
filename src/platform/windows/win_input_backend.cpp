#include "platform/windows/win_input_backend.hpp"

#include "platform/windows/win_keycode_map.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wtsapi32.h>

#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <condition_variable>
#include <cwctype>
#include <mutex>
#include <thread>
#include <vector>

namespace typewriter::win {
namespace {

constexpr UINT kMsgSynthetic = WM_APP + 10;
constexpr UINT kMsgRecover = WM_APP + 11;
constexpr UINT kMsgUpdateHotkeys = WM_APP + 12;
constexpr UINT kMsgStopLoop = WM_APP + 13;

constexpr UINT_PTR kTimerSecurePoll = 1;
constexpr int kHotkeyIdToggle = 1;
constexpr int kHotkeyIdNextPack = 2;

uint64_t now_ns() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

UINT hotkey_modifiers_from_spec(const HotkeySpec& spec) noexcept {
    UINT mods = MOD_NOREPEAT;
    if (spec.ctrl) mods |= MOD_CONTROL;
    if (spec.opt) mods |= MOD_ALT;
    if (spec.cmd) mods |= MOD_WIN;
    if (spec.shift) mods |= MOD_SHIFT;
    return mods;
}

}  // namespace

bool query_secure_desktop_active() noexcept {
    HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desk) {
        const DWORD gle = GetLastError();
        // ACCESS_DENIED occurs when the active input desktop is Winlogon / UAC Secure Desktop.
        return gle == ERROR_ACCESS_DENIED;
    }
    wchar_t name[128]{};
    DWORD needed = 0;
    const BOOL ok = GetUserObjectInformationW(
        desk, UOI_NAME, name, sizeof(name), &needed);
    CloseDesktop(desk);
    if (!ok) {
        return false;
    }
    return _wcsicmp(name, L"Default") != 0;
}

struct WindowsInputBackend::Impl {
    KeyCallback callback;
    std::thread thread;

    std::mutex start_mutex;
    std::condition_variable start_cv;
    bool ready = false;
    bool start_ok = false;
    std::string start_err;

    std::atomic<HWND> hwnd{nullptr};
    std::atomic<bool> running{false};
    std::atomic<bool> secure_input_active{false};
    std::atomic<bool> session_locked{false};

    // Tracks held physical keys so RAWKEYBOARD make repeats map cleanly to KeyAction::Repeat.
    std::bitset<1024> held_low_keys{};
    struct HighKeyEntry {
        uint32_t id = 0;
        bool valid = false;
    };
    std::array<HighKeyEntry, 32> held_high_keys{};

    std::mutex synthetic_mutex;
    std::vector<KeyEvent> synthetic_queue;

    std::mutex hotkey_mutex;
    HotkeyCallback toggle_callback;
    HotkeyCallback next_pack_callback;
    PermissionsChangedCallback permissions_callback;
    bool toggle_enabled_cfg = true;
    HotkeySpec toggle_spec_cfg{true, true, false, true, "m"};
    HotkeySpec next_pack_spec_cfg{};
    uint32_t active_toggle_vk = 0;
    uint32_t active_next_vk = 0;
    bool toggle_registered = false;
    bool next_registered = false;

    void clear_held_keys() noexcept {
        held_low_keys.reset();
        held_high_keys.fill(HighKeyEntry{});
    }

    bool mark_key_state(uint32_t physical_id, bool is_down) noexcept {
        if (physical_id < held_low_keys.size()) {
            const bool was_down = held_low_keys.test(physical_id);
            held_low_keys.set(physical_id, is_down);
            return was_down;
        }
        for (auto& e : held_high_keys) {
            if (e.valid && e.id == physical_id) {
                if (!is_down) {
                    e.valid = false;
                }
                return true;
            }
        }
        if (is_down) {
            for (auto& e : held_high_keys) {
                if (!e.valid) {
                    e.id = physical_id;
                    e.valid = true;
                    break;
                }
            }
        }
        return false;
    }

    void emit(const KeyEvent& ev) {
        if (callback) {
            callback(ev);
        }
    }

    void apply_registered_hotkeys(HWND wnd) {
        if (!wnd) {
            return;
        }
        if (toggle_registered) {
            UnregisterHotKey(wnd, kHotkeyIdToggle);
            toggle_registered = false;
            active_toggle_vk = 0;
        }
        if (next_registered) {
            UnregisterHotKey(wnd, kHotkeyIdNextPack);
            next_registered = false;
            active_next_vk = 0;
        }

        bool t_en = false;
        HotkeySpec t_spec{};
        HotkeySpec n_spec{};
        {
            std::lock_guard<std::mutex> lock(hotkey_mutex);
            t_en = toggle_enabled_cfg;
            t_spec = toggle_spec_cfg;
            n_spec = next_pack_spec_cfg;
        }

        if (t_en && t_spec.valid()) {
            uint32_t vk = 0;
            if (vk_from_hotkey_key(t_spec.key, vk)) {
                if (RegisterHotKey(wnd, kHotkeyIdToggle, hotkey_modifiers_from_spec(t_spec), vk)) {
                    toggle_registered = true;
                    active_toggle_vk = vk;
                }
            }
        }
        if (n_spec.valid()) {
            uint32_t vk = 0;
            if (vk_from_hotkey_key(n_spec.key, vk)) {
                if (RegisterHotKey(wnd, kHotkeyIdNextPack, hotkey_modifiers_from_spec(n_spec), vk)) {
                    next_registered = true;
                    active_next_vk = vk;
                }
            }
        }
    }

    bool matches_registered_hotkey(uint16_t vkey) const noexcept {
        if (vkey == 0) {
            return false;
        }
        auto check_one = [&](bool registered, uint32_t target_vk, const HotkeySpec& spec) -> bool {
            if (!registered || target_vk != vkey) {
                return false;
            }
            const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            const bool win = ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
                             ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);
            const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
            return ctrl == spec.ctrl && alt == spec.opt && win == spec.cmd && shift == spec.shift;
        };
        if (toggle_registered && check_one(true, active_toggle_vk, toggle_spec_cfg)) {
            return true;
        }
        if (next_registered && check_one(true, active_next_vk, next_pack_spec_cfg)) {
            return true;
        }
        return false;
    }

    void handle_raw_input(LPARAM lparam) {
        UINT size = 0;
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam),
                            RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 ||
            size == 0 || size > 4096) {
            return;
        }
        alignas(8) std::array<uint8_t, 512> stack_buf{};
        std::vector<uint8_t> heap_buf;
        uint8_t* ptr = stack_buf.data();
        if (size > stack_buf.size()) {
            heap_buf.resize(size);
            ptr = heap_buf.data();
        }
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam),
                            RID_INPUT, ptr, &size, sizeof(RAWINPUTHEADER)) != size) {
            return;
        }

        const auto* ri = reinterpret_cast<const RAWINPUT*>(ptr);
        if (ri->header.dwType != RIM_TYPEKEYBOARD) {
            return;
        }
        const RAWKEYBOARD& kb = ri->data.keyboard;
        const bool is_up = (kb.Flags & RI_KEY_BREAK) != 0;

        uint32_t phys_id = 0;
        KeyCategory cat = KeyCategory::NormalKey;
        float pan = 0.0f;
        if (!map_raw_keyboard_event(kb.MakeCode, kb.Flags, kb.VKey, phys_id, cat, pan)) {
            return;
        }

        const bool was_down = mark_key_state(phys_id, !is_up);
        if (!is_up && !was_down) {
            std::lock_guard<std::mutex> lock(hotkey_mutex);
            if (matches_registered_hotkey(kb.VKey)) {
                return;
            }
        }

        KeyAction action = KeyAction::Down;
        if (is_up) {
            action = KeyAction::Up;
        } else if (was_down) {
            action = KeyAction::Repeat;
        }

        emit(KeyEvent{phys_id, cat, action, InputSource::RawInput, now_ns(), pan});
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
            case WM_INPUT:
                self->handle_raw_input(lp);
                return 0;

            case WM_HOTKEY: {
                HotkeyCallback cb;
                {
                    std::lock_guard<std::mutex> lock(self->hotkey_mutex);
                    if (wp == kHotkeyIdToggle) {
                        cb = self->toggle_callback;
                    } else if (wp == kHotkeyIdNextPack) {
                        cb = self->next_pack_callback;
                    }
                }
                if (cb) {
                    cb();
                }
                return 0;
            }

            case WM_WTSSESSION_CHANGE:
                if (wp == WTS_SESSION_LOCK) {
                    self->session_locked.store(true, std::memory_order_release);
                    self->secure_input_active.store(true, std::memory_order_release);
                    self->clear_held_keys();
                } else if (wp == WTS_SESSION_UNLOCK) {
                    self->session_locked.store(false, std::memory_order_release);
                    self->secure_input_active.store(
                        query_secure_desktop_active(), std::memory_order_release);
                    self->clear_held_keys();
                }
                return 0;

            case WM_TIMER:
                if (wp == kTimerSecurePoll) {
                    const bool sec = self->session_locked.load(std::memory_order_acquire) ||
                                     query_secure_desktop_active();
                    const bool prev =
                        self->secure_input_active.exchange(sec, std::memory_order_acq_rel);
                    if (!prev && sec) {
                        self->clear_held_keys();
                    }
                }
                return 0;

            case kMsgSynthetic: {
                std::vector<KeyEvent> batch;
                {
                    std::lock_guard<std::mutex> lock(self->synthetic_mutex);
                    batch.swap(self->synthetic_queue);
                }
                for (const auto& ev : batch) {
                    self->emit(ev);
                }
                return 0;
            }

            case kMsgRecover:
                self->clear_held_keys();
                self->apply_registered_hotkeys(wnd);
                return 0;

            case kMsgUpdateHotkeys:
                self->apply_registered_hotkeys(wnd);
                return 0;

            case kMsgStopLoop:
                PostQuitMessage(0);
                return 0;

            default:
                return DefWindowProcW(wnd, msg, wp, lp);
        }
    }

    void run_thread() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

        const HINSTANCE hinst = GetModuleHandleW(nullptr);
        constexpr wchar_t kClassName[] = L"TypewriterDaemonRawInputWnd";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Impl::wnd_proc;
        wc.hInstance = hinst;
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);

        HWND wnd = CreateWindowExW(
            0, kClassName, L"TypewriterDaemonInput", 0,
            0, 0, 0, 0, HWND_MESSAGE, nullptr, hinst, this);
        if (!wnd) {
            std::lock_guard<std::mutex> lock(start_mutex);
            start_ok = false;
            start_err = "CreateWindowExW(HWND_MESSAGE) failed (" +
                        std::to_string(GetLastError()) + ")";
            ready = true;
            start_cv.notify_one();
            return;
        }

        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01;  // Generic Desktop Controls
        rid.usUsage = 0x06;      // Keyboard
        rid.dwFlags = RIDEV_INPUTSINK;
        rid.hwndTarget = wnd;
        if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
            const DWORD gle = GetLastError();
            DestroyWindow(wnd);
            std::lock_guard<std::mutex> lock(start_mutex);
            start_ok = false;
            start_err = "RegisterRawInputDevices failed (" + std::to_string(gle) + ")";
            ready = true;
            start_cv.notify_one();
            return;
        }

        const bool wts_ok = (WTSRegisterSessionNotification(wnd, NOTIFY_FOR_THIS_SESSION) != FALSE);
        SetTimer(wnd, kTimerSecurePoll, 500, nullptr);
        secure_input_active.store(query_secure_desktop_active(), std::memory_order_release);
        apply_registered_hotkeys(wnd);
        hwnd.store(wnd, std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock(start_mutex);
            start_ok = true;
            ready = true;
            running.store(true, std::memory_order_release);
            start_cv.notify_one();
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        running.store(false, std::memory_order_release);
        hwnd.store(nullptr, std::memory_order_release);
        KillTimer(wnd, kTimerSecurePoll);
        if (toggle_registered) {
            UnregisterHotKey(wnd, kHotkeyIdToggle);
            toggle_registered = false;
        }
        if (next_registered) {
            UnregisterHotKey(wnd, kHotkeyIdNextPack);
            next_registered = false;
        }
        if (wts_ok) {
            WTSUnRegisterSessionNotification(wnd);
        }

        RAWINPUTDEVICE unreg{};
        unreg.usUsagePage = 0x01;
        unreg.usUsage = 0x06;
        unreg.dwFlags = RIDEV_REMOVE;
        unreg.hwndTarget = nullptr;
        RegisterRawInputDevices(&unreg, 1, sizeof(unreg));

        DestroyWindow(wnd);
        clear_held_keys();
    }
};

WindowsInputBackend::WindowsInputBackend() : impl_(std::make_unique<Impl>()) {}

WindowsInputBackend::~WindowsInputBackend() {
    stop();
}

bool WindowsInputBackend::start(KeyCallback callback, std::string& err) {
    if (impl_->running.load(std::memory_order_acquire)) {
        return true;
    }
    impl_->callback = std::move(callback);
    {
        std::lock_guard<std::mutex> lock(impl_->start_mutex);
        impl_->ready = false;
        impl_->start_ok = false;
        impl_->start_err.clear();
    }
    Impl* raw = impl_.get();
    impl_->thread = std::thread([raw]() { raw->run_thread(); });

    std::unique_lock<std::mutex> lock(impl_->start_mutex);
    impl_->start_cv.wait(lock, [raw]() { return raw->ready; });
    if (!impl_->start_ok) {
        err = impl_->start_err;
        lock.unlock();
        if (impl_->thread.joinable()) {
            impl_->thread.join();
        }
        return false;
    }
    return true;
}

void WindowsInputBackend::stop() {
    if (!impl_) {
        return;
    }
    HWND wnd = impl_->hwnd.load(std::memory_order_acquire);
    if (wnd) {
        PostMessageW(wnd, kMsgStopLoop, 0, 0);
    }
    if (impl_->thread.joinable()) {
        impl_->thread.join();
    }
    impl_->running.store(false, std::memory_order_release);
}

void WindowsInputBackend::inject_synthetic(const KeyEvent& ev) {
    if (!impl_ || !impl_->running.load(std::memory_order_acquire)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->synthetic_mutex);
        impl_->synthetic_queue.push_back(ev);
    }
    HWND wnd = impl_->hwnd.load(std::memory_order_acquire);
    if (wnd) {
        PostMessageW(wnd, kMsgSynthetic, 0, 0);
    }
}

void WindowsInputBackend::recover_after_wake() {
    if (!impl_ || !impl_->running.load(std::memory_order_acquire)) {
        return;
    }
    HWND wnd = impl_->hwnd.load(std::memory_order_acquire);
    if (wnd) {
        PostMessageW(wnd, kMsgRecover, 0, 0);
    }
}

void WindowsInputBackend::set_toggle_hotkey_enabled(bool enabled) noexcept {
    if (!impl_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->toggle_enabled_cfg = enabled;
    }
    HWND wnd = impl_->hwnd.load(std::memory_order_acquire);
    if (wnd) {
        PostMessageW(wnd, kMsgUpdateHotkeys, 0, 0);
    }
}

void WindowsInputBackend::set_toggle_hotkey_spec(bool enabled, const HotkeySpec& spec) noexcept {
    if (!impl_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->toggle_enabled_cfg = enabled;
        impl_->toggle_spec_cfg = spec;
    }
    HWND wnd = impl_->hwnd.load(std::memory_order_acquire);
    if (wnd) {
        PostMessageW(wnd, kMsgUpdateHotkeys, 0, 0);
    }
}

void WindowsInputBackend::set_toggle_hotkey_callback(HotkeyCallback cb) {
    if (impl_) {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->toggle_callback = std::move(cb);
    }
}

void WindowsInputBackend::set_next_pack_hotkey_spec(const HotkeySpec& spec) noexcept {
    if (!impl_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->next_pack_spec_cfg = spec;
    }
    HWND wnd = impl_->hwnd.load(std::memory_order_acquire);
    if (wnd) {
        PostMessageW(wnd, kMsgUpdateHotkeys, 0, 0);
    }
}

void WindowsInputBackend::set_next_pack_hotkey_callback(HotkeyCallback cb) {
    if (impl_) {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->next_pack_callback = std::move(cb);
    }
}

void WindowsInputBackend::set_permissions_changed_callback(PermissionsChangedCallback cb) {
    if (impl_) {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->permissions_callback = std::move(cb);
    }
}

PermissionStatus WindowsInputBackend::check_permissions() const {
    PermissionStatus st;
    st.cg_listen_access = true;
    st.hid_listen_access = true;
    st.secure_input_active = is_secure_input_active();
    return st;
}

bool WindowsInputBackend::is_secure_input_active() const noexcept {
    if (impl_ && impl_->running.load(std::memory_order_acquire)) {
        return impl_->secure_input_active.load(std::memory_order_acquire);
    }
    return query_secure_desktop_active();
}

uint64_t WindowsInputBackend::tap_timeout_count() const noexcept {
    return 0;
}

}  // namespace typewriter::win
