#include "platform/windows/win_audio_backend.hpp"
#include "platform/windows/win_config_watcher.hpp"
#include "platform/windows/win_context_monitor.hpp"
#include "platform/windows/win_input_backend.hpp"
#include "platform/windows/win_l10n.hpp"
#include "platform/windows/win_login_item.hpp"
#include "platform/windows/win_power_monitor.hpp"
#include "platform/windows/win_preferences_window.hpp"
#include "platform/windows/win_tray.hpp"
#include "platform/windows/win_updater.hpp"
#include "typewriter/core/path_utils.hpp"
#include "typewriter/daemon/daemon_runtime.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr UINT kMsgRunMainTasks = WM_APP + 1;
constexpr UINT kMsgStopEventLoop = WM_APP + 2;

std::atomic<typewriter::DaemonRuntime*> g_runtime{nullptr};

void attach_parent_console_if_unredirected() {
    // Preserve redirected pipes (e.g. PowerShell capture / CTest / CI) without clobbering stdout.
    const HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    const bool already_redirected =
        (h_out != nullptr && h_out != INVALID_HANDLE_VALUE &&
         GetFileType(h_out) != FILE_TYPE_UNKNOWN);
    if (already_redirected) {
        SetConsoleOutputCP(CP_UTF8);
        return;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
        SetConsoleOutputCP(CP_UTF8);
    }
}

uint64_t fnv1a_64(std::string_view text) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : text) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

class InstanceLock {
public:
    enum class Status { Acquired, AlreadyLocked, Error };

    ~InstanceLock() {
        release();
    }

    Status acquire(const std::filesystem::path& socket_path, std::string& err) {
        std::string key = typewriter::path_to_utf8(socket_path.lexically_normal());
        std::ostringstream ss;
        ss << "Local\\TypewriterDaemon_" << std::hex << std::setfill('0') << std::setw(16)
           << fnv1a_64(key);
        const std::wstring name = typewriter::win::utf8_to_wide(ss.str());
        mutex_ = CreateMutexW(nullptr, FALSE, name.c_str());
        if (!mutex_) {
            err = "CreateMutexW failed (" + std::to_string(GetLastError()) + ")";
            return Status::Error;
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(mutex_);
            mutex_ = nullptr;
            return Status::AlreadyLocked;
        }
        return Status::Acquired;
    }

    void release() noexcept {
        if (mutex_) {
            CloseHandle(mutex_);
            mutex_ = nullptr;
        }
    }

private:
    HANDLE mutex_ = nullptr;
};

std::filesystem::path bundled_packs_dir() {
    const auto exe = typewriter::win::current_executable_path();
    if (exe.empty()) {
        return {};
    }
    return exe.parent_path() / "packs";
}

void print_permissions() {
    const bool secure_desktop = typewriter::win::query_secure_desktop_active();
    std::cout << "input_monitoring_raw_input=granted\n"
              << "secure_event_input=" << (secure_desktop ? "active" : "inactive") << '\n';
}

void print_help() {
    std::cout << "typewriterd " << TYPEWRITERD_VERSION << "\n"
              << "Usage: typewriterd [options]\n"
              << "  --check-permissions  Print Windows RawInput and Secure Desktop status\n"
              << "  --self-test-audio    Run WASAPI burst playback and auto-idle test\n"
              << "  --debug-events       Log key categories/actions (never characters)\n"
              << "  --config <path>      Use custom config.json path\n"
              << "  --socket <path>      Use custom control IPC endpoint path\n"
              << "  --foreground         Run in foreground with console output attached\n"
              << "  --no-input           Run audio and IPC without opening global input listeners\n"
              << "  --no-menubar         Run without the Windows system tray icon\n"
              << "  --version            Print version\n"
              << "  --help               Show help\n";
}

bool parse_args(const std::vector<std::string>& args, typewriter::DaemonOptions& opts) {
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (arg == "--check-permissions") {
            opts.check_permissions = true;
        } else if (arg == "--self-test-audio") {
            opts.self_test_audio = true;
        } else if (arg == "--debug-events") {
            opts.debug_events = true;
        } else if (arg == "--foreground") {
            opts.foreground = true;
        } else if (arg == "--no-input") {
            opts.no_input = true;
        } else if (arg == "--no-menubar") {
            opts.no_menubar = true;
        } else if (arg == "--config") {
            if (i + 1 >= args.size()) {
                std::cerr << "Error: --config requires a path\n";
                return false;
            }
            opts.config_path = typewriter::path_from_utf8(args[++i]);
            opts.has_custom_config = true;
        } else if (arg == "--socket") {
            if (i + 1 >= args.size()) {
                std::cerr << "Error: --socket requires a path\n";
                return false;
            }
            opts.socket_path = typewriter::path_from_utf8(args[++i]);
        } else if (arg == "--version") {
            attach_parent_console_if_unredirected();
            std::cout << "typewriterd " << TYPEWRITERD_VERSION << '\n';
            std::exit(0);
        } else if (arg == "--help" || arg == "-h") {
            attach_parent_console_if_unredirected();
            print_help();
            std::exit(0);
        } else {
            attach_parent_console_if_unredirected();
            std::cerr << "Unknown option: " << arg << '\n';
            print_help();
            return false;
        }
    }
    return true;
}

class MainLoopDispatcher {
public:
    bool create() {
        const HINSTANCE hinst = GetModuleHandleW(nullptr);
        constexpr wchar_t kClassName[] = L"TypewriterDaemonMainDispatchWnd";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &MainLoopDispatcher::wnd_proc;
        wc.hInstance = hinst;
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);

        hwnd_ = CreateWindowExW(
            0, kClassName, L"TypewriterDaemonMain", 0,
            0, 0, 0, 0, HWND_MESSAGE, nullptr, hinst, this);
        return hwnd_ != nullptr;
    }

    void destroy() {
        if (hwnd_) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
    }

    void post(std::function<void()> fn) {
        if (!hwnd_ || !fn) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.push_back(std::move(fn));
        }
        PostMessageW(hwnd_, kMsgRunMainTasks, 0, 0);
    }

    void post_delayed(uint32_t delay_ms, std::function<void()> fn) {
        if (!hwnd_ || !fn) {
            return;
        }
        if (delay_ms == 0) {
            post(std::move(fn));
            return;
        }
        post([this, delay_ms, f = std::move(fn)]() mutable {
            if (!hwnd_) return;
            const UINT_PTR tid = next_timer_id_++;
            delayed_tasks_[tid] = std::move(f);
            SetTimer(hwnd_, tid, delay_ms, nullptr);
        });
    }

    void stop() {
        if (hwnd_) {
            PostMessageW(hwnd_, kMsgStopEventLoop, 0, 0);
        }
    }

private:
    void drain_tasks() {
        std::vector<std::function<void()>> batch;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            batch.swap(queue_);
        }
        for (auto& fn : batch) {
            if (fn) {
                fn();
            }
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<MainLoopDispatcher*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<MainLoopDispatcher*>(cs->lpCreateParams);
            SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            return TRUE;
        }
        if (!self) {
            return DefWindowProcW(wnd, msg, wp, lp);
        }
        if (msg == kMsgRunMainTasks) {
            self->drain_tasks();
            return 0;
        }
        if (msg == WM_TIMER) {
            const UINT_PTR tid = static_cast<UINT_PTR>(wp);
            KillTimer(wnd, tid);
            std::function<void()> fn;
            if (auto it = self->delayed_tasks_.find(tid); it != self->delayed_tasks_.end()) {
                fn = std::move(it->second);
                self->delayed_tasks_.erase(it);
            }
            if (fn) {
                fn();
            }
            return 0;
        }
        if (msg == kMsgStopEventLoop) {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(wnd, msg, wp, lp);
    }

    HWND hwnd_ = nullptr;
    std::mutex mutex_;
    std::vector<std::function<void()>> queue_;
    std::map<UINT_PTR, std::function<void()>> delayed_tasks_;
    UINT_PTR next_timer_id_ = 100;
};

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT ||
        ctrl_type == CTRL_CLOSE_EVENT || ctrl_type == CTRL_SHUTDOWN_EVENT) {
        if (auto* rt = g_runtime.load(std::memory_order_acquire)) {
            rt->request_shutdown();
            return TRUE;
        }
    }
    return FALSE;
}

std::vector<std::string> collect_utf8_args(int argc, char* argv[]) {
    std::vector<std::string> out;
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        out.reserve(static_cast<size_t>(wargc));
        for (int i = 0; i < wargc; ++i) {
            out.push_back(typewriter::win::wide_to_utf8(wargv[i]));
        }
        LocalFree(wargv);
        return out;
    }
    out.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        out.emplace_back(argv[i]);
    }
    return out;
}

}  // namespace

int main(int argc, char* argv[]) {
    const std::vector<std::string> args = collect_utf8_args(argc, argv);

    typewriter::DaemonOptions opts;
    if (!parse_args(args, opts)) {
        return 2;
    }

    if (opts.check_permissions || opts.self_test_audio || opts.foreground || opts.debug_events) {
        attach_parent_console_if_unredirected();
    }

    if (opts.check_permissions) {
        print_permissions();
        return 0;
    }

    if (opts.self_test_audio) {
        typewriter::win::WindowsAudioBackend audio;
        return typewriter::run_self_test_audio(audio, bundled_packs_dir());
    }

    InstanceLock instance_lock;
    if (!opts.no_input) {
        std::string lock_err;
        const auto lock_status = instance_lock.acquire(opts.socket_path, lock_err);
        if (lock_status == InstanceLock::Status::AlreadyLocked) {
            std::cerr << "typewriterd is already running\n";
            return 0;
        }
        if (lock_status == InstanceLock::Status::Error) {
            std::cerr << "typewriterd lock error: " << lock_err << '\n';
            return 1;
        }
    }

    const HRESULT hr_com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool com_ok = (hr_com == S_OK || hr_com == S_FALSE);

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    MainLoopDispatcher dispatcher;
    if (!dispatcher.create()) {
        std::cerr << "typewriterd failed creating main dispatch window\n";
        if (com_ok) CoUninitialize();
        return 1;
    }

    typewriter::win::WindowsAudioBackend audio;
    typewriter::win::WindowsInputBackend input;
    typewriter::win::WindowsContextMonitor context;
    typewriter::win::WindowsConfigWatcher config_watcher;
    typewriter::win::WindowsPowerMonitor power;
    typewriter::win::WindowsTrayController tray;
    typewriter::win::WindowsPreferencesWindow prefs_window;

    typewriter::DaemonBackends backends{};
    backends.audio = &audio;
    backends.input = &input;
    backends.context = &context;
    backends.config_watcher = &config_watcher;
    backends.power = &power;
    backends.tray = &tray;
    backends.preferences = &prefs_window;

    typewriter::DaemonPlatformHooks hooks{};
    hooks.version = TYPEWRITERD_VERSION;
    hooks.post_main = [&dispatcher](std::function<void()> fn) { dispatcher.post(std::move(fn)); };
    hooks.post_delayed = [&dispatcher](uint32_t delay_ms, std::function<void()> fn) {
        dispatcher.post_delayed(delay_ms, std::move(fn));
    };
    hooks.request_loop_stop = [&dispatcher]() { dispatcher.stop(); };
    hooks.bundled_packs_dir = []() { return bundled_packs_dir(); };
    hooks.enumerate_running_apps = []() {
        return typewriter::win::enumerate_running_windows_apps();
    };
    hooks.open_folder = [](const std::filesystem::path& dir) {
        ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
    hooks.check_updates = [](const std::string& ver) {
        typewriter::win::check_for_updates_windows_async(ver);
    };

    typewriter::DaemonRuntime runtime(opts, backends, std::move(hooks));
    g_runtime.store(&runtime, std::memory_order_release);
    SetConsoleCtrlHandler(&console_ctrl_handler, TRUE);

    std::string err;
    if (!runtime.start(err)) {
        attach_parent_console_if_unredirected();
        std::cerr << "typewriterd failed to start: " << err << '\n';
        g_runtime.store(nullptr, std::memory_order_release);
        dispatcher.destroy();
        if (com_ok) CoUninitialize();
        return 1;
    }

    const bool show_tray = !opts.no_menubar && !opts.no_input;
    if (show_tray) {
        runtime.start_status_bar();
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    SetConsoleCtrlHandler(&console_ctrl_handler, FALSE);
    g_runtime.store(nullptr, std::memory_order_release);
    runtime.shutdown();
    dispatcher.destroy();
    if (com_ok) {
        CoUninitialize();
    }
    return 0;
}
