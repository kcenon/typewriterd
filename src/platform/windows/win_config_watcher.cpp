#include "platform/windows/win_config_watcher.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

namespace typewriter::win {

struct WindowsConfigWatcher::Impl {
    std::filesystem::path target_path;
    ChangeCallback callback;

    HANDLE dir_handle = INVALID_HANDLE_VALUE;
    HANDLE stop_event = nullptr;
    HANDLE io_event = nullptr;
    std::thread watch_thread;

    std::atomic<bool> active{false};
    std::atomic<int64_t> suppress_until_ms{0};

    FILETIME last_write_time{};
    uint64_t last_size = 0;
    bool had_stat = false;

    static int64_t now_ms() noexcept {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    bool read_file_meta(FILETIME& out_wt, uint64_t& out_size) const noexcept {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(target_path.c_str(), GetFileExInfoStandard, &data)) {
            return false;
        }
        out_wt = data.ftLastWriteTime;
        out_size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) |
                   static_cast<uint64_t>(data.nFileSizeLow);
        return true;
    }

    void capture_stat() noexcept {
        had_stat = read_file_meta(last_write_time, last_size);
    }

    void check_and_fire() {
        FILETIME wt{};
        uint64_t sz = 0;
        if (!read_file_meta(wt, sz)) {
            had_stat = false;
            return;
        }
        const bool changed = !had_stat ||
                             wt.dwLowDateTime != last_write_time.dwLowDateTime ||
                             wt.dwHighDateTime != last_write_time.dwHighDateTime ||
                             sz != last_size;
        if (!changed) {
            return;
        }
        last_write_time = wt;
        last_size = sz;
        had_stat = true;

        if (now_ms() < suppress_until_ms.load(std::memory_order_acquire)) {
            return;
        }
        if (callback && active.load(std::memory_order_acquire)) {
            callback();
        }
    }

    void run_thread() {
        std::vector<uint8_t> buf(8192);
        bool pending_debounce = false;
        int64_t debounce_deadline = 0;

        while (active.load(std::memory_order_acquire)) {
            ResetEvent(io_event);
            OVERLAPPED ov{};
            ov.hEvent = io_event;
            DWORD bytes_returned = 0;
            const BOOL issued = ReadDirectoryChangesW(
                dir_handle,
                buf.data(),
                static_cast<DWORD>(buf.size()),
                FALSE,
                FILE_NOTIFY_CHANGE_LAST_WRITE |
                    FILE_NOTIFY_CHANGE_FILE_NAME |
                    FILE_NOTIFY_CHANGE_SIZE,
                &bytes_returned,
                &ov,
                nullptr);
            if (!issued) {
                if (WaitForSingleObject(stop_event, 200) == WAIT_OBJECT_0) {
                    break;
                }
                continue;
            }

            while (active.load(std::memory_order_acquire)) {
                DWORD wait_ms = INFINITE;
                if (pending_debounce) {
                    const int64_t rem = debounce_deadline - now_ms();
                    wait_ms = (rem <= 0) ? 0u : static_cast<DWORD>(rem);
                }

                HANDLE waits[2] = {stop_event, io_event};
                const DWORD w = WaitForMultipleObjects(2, waits, FALSE, wait_ms);
                if (w == WAIT_OBJECT_0) {
                    CancelIoEx(dir_handle, &ov);
                    return;
                }
                if (w == WAIT_TIMEOUT) {
                    pending_debounce = false;
                    check_and_fire();
                    continue;
                }
                if (w == WAIT_OBJECT_0 + 1) {
                    DWORD transferred = 0;
                    if (GetOverlappedResult(dir_handle, &ov, &transferred, FALSE)) {
                        pending_debounce = true;
                        debounce_deadline = now_ms() + 250;
                    }
                    break;
                }
                CancelIoEx(dir_handle, &ov);
                break;
            }
        }
    }
};

WindowsConfigWatcher::WindowsConfigWatcher() : impl_(std::make_shared<Impl>()) {}

WindowsConfigWatcher::~WindowsConfigWatcher() {
    stop();
}

void WindowsConfigWatcher::start(const std::filesystem::path& config_path,
                                 ChangeCallback on_changed) {
    if (impl_->active.load(std::memory_order_acquire)) {
        return;
    }

    const std::filesystem::path parent =
        config_path.parent_path().empty() ? std::filesystem::path(".") : config_path.parent_path();
    std::error_code ec;
    std::filesystem::create_directories(parent, ec);

    HANDLE hdir = CreateFileW(
        parent.c_str(),
        FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
        nullptr);
    if (hdir == INVALID_HANDLE_VALUE) {
        return;
    }

    HANDLE stop_ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE io_ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop_ev || !io_ev) {
        if (stop_ev) CloseHandle(stop_ev);
        if (io_ev) CloseHandle(io_ev);
        CloseHandle(hdir);
        return;
    }

    impl_->target_path = config_path;
    impl_->callback = std::move(on_changed);
    impl_->dir_handle = hdir;
    impl_->stop_event = stop_ev;
    impl_->io_event = io_ev;
    impl_->capture_stat();
    impl_->active.store(true, std::memory_order_release);

    auto impl = impl_;
    impl_->watch_thread = std::thread([impl]() { impl->run_thread(); });
}

void WindowsConfigWatcher::stop() {
    if (!impl_->active.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (impl_->stop_event) {
        SetEvent(impl_->stop_event);
    }
    if (impl_->watch_thread.joinable()) {
        impl_->watch_thread.join();
    }
    if (impl_->dir_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(impl_->dir_handle);
        impl_->dir_handle = INVALID_HANDLE_VALUE;
    }
    if (impl_->stop_event) {
        CloseHandle(impl_->stop_event);
        impl_->stop_event = nullptr;
    }
    if (impl_->io_event) {
        CloseHandle(impl_->io_event);
        impl_->io_event = nullptr;
    }
}

void WindowsConfigWatcher::suppress_next_change() {
    if (!impl_) {
        return;
    }
    impl_->suppress_until_ms.store(Impl::now_ms() + 1000, std::memory_order_release);
    impl_->capture_stat();
}

}  // namespace typewriter::win
