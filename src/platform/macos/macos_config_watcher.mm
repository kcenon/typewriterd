#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

#include "platform/macos/macos_config_watcher.hpp"

#include <atomic>
#include <chrono>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace typewriter::macos {

struct MacOSConfigWatcher::Impl {
    std::filesystem::path target_path;
    ChangeCallback callback;
    dispatch_queue_t queue = nil;
    dispatch_source_t vnode_source = nil;
    int dir_fd = -1;

    std::atomic<bool> active{false};
    std::atomic<uint64_t> generation{0};
    std::atomic<int64_t> suppress_until_ms{0};

    timespec last_mtime{};
    off_t last_size = -1;
    bool had_stat = false;

    static int64_t now_ms() noexcept {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    void capture_stat() noexcept {
        struct stat st{};
        if (::stat(target_path.c_str(), &st) == 0) {
            last_mtime = st.st_mtimespec;
            last_size = st.st_size;
            had_stat = true;
        } else {
            had_stat = false;
        }
    }

    void handle_fs_event(const std::weak_ptr<Impl>& weak) {
        if (!active.load(std::memory_order_acquire)) {
            return;
        }
        const uint64_t gen = generation.fetch_add(1, std::memory_order_acq_rel) + 1;
        dispatch_after(
            dispatch_time(DISPATCH_TIME_NOW, 250 * NSEC_PER_MSEC),
            queue,
            ^{
                auto locked = weak.lock();
                if (!locked ||
                    !locked->active.load(std::memory_order_acquire) ||
                    locked->generation.load(std::memory_order_acquire) != gen) {
                    return;
                }
                struct stat st{};
                if (::stat(locked->target_path.c_str(), &st) != 0) {
                    locked->had_stat = false;
                    return;
                }
                const bool changed = !locked->had_stat ||
                                     st.st_mtimespec.tv_sec != locked->last_mtime.tv_sec ||
                                     st.st_mtimespec.tv_nsec != locked->last_mtime.tv_nsec ||
                                     st.st_size != locked->last_size;
                if (!changed) {
                    return;
                }
                locked->last_mtime = st.st_mtimespec;
                locked->last_size = st.st_size;
                locked->had_stat = true;

                if (now_ms() < locked->suppress_until_ms.load(std::memory_order_acquire)) {
                    return;
                }
                if (locked->callback) {
                    locked->callback();
                }
            });
    }
};

MacOSConfigWatcher::MacOSConfigWatcher() : impl_(std::make_shared<Impl>()) {}

MacOSConfigWatcher::~MacOSConfigWatcher() {
    stop();
}

void MacOSConfigWatcher::start(const std::filesystem::path& config_path,
                               ChangeCallback on_changed) {
    auto impl = impl_;
    if (impl->active.load(std::memory_order_acquire)) {
        return;
    }

    const std::filesystem::path parent =
        config_path.parent_path().empty() ? std::filesystem::path(".") : config_path.parent_path();
    std::error_code ec;
    std::filesystem::create_directories(parent, ec);

    const int fd = ::open(parent.c_str(), O_EVTONLY | O_CLOEXEC);
    if (fd < 0) {
        return;
    }

    impl->target_path = config_path;
    impl->callback = std::move(on_changed);
    impl->dir_fd = fd;
    impl->capture_stat();
    impl->queue = dispatch_queue_create("com.kcenon.typewriterd.cfgwatch", DISPATCH_QUEUE_SERIAL);
    impl->active.store(true, std::memory_order_release);

    impl->vnode_source = dispatch_source_create(
        DISPATCH_SOURCE_TYPE_VNODE,
        static_cast<uintptr_t>(fd),
        DISPATCH_VNODE_WRITE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_ATTRIB | DISPATCH_VNODE_EXTEND,
        impl->queue);

    std::weak_ptr<Impl> weak = impl;
    dispatch_source_set_event_handler(impl->vnode_source, ^{
        if (auto locked = weak.lock()) {
            locked->handle_fs_event(weak);
        }
    });
    dispatch_source_set_cancel_handler(impl->vnode_source, ^{
        if (fd >= 0) {
            ::close(fd);
        }
    });
    dispatch_resume(impl->vnode_source);
}

void MacOSConfigWatcher::stop() {
    auto impl = impl_;
    if (!impl->active.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    impl->generation.fetch_add(1, std::memory_order_acq_rel);
    if (impl->queue) {
        dispatch_sync(impl->queue, ^{
            if (impl->vnode_source) {
                dispatch_source_cancel(impl->vnode_source);
                impl->vnode_source = nil;
                impl->dir_fd = -1;
            }
        });
        impl->queue = nil;
    }
}

void MacOSConfigWatcher::suppress_next_change() {
    if (!impl_) {
        return;
    }
    impl_->suppress_until_ms.store(Impl::now_ms() + 1000, std::memory_order_release);
    if (impl_->queue) {
        std::weak_ptr<Impl> weak = impl_;
        dispatch_async(impl_->queue, ^{
            if (auto locked = weak.lock()) {
                locked->capture_stat();
            }
        });
    }
}

}  // namespace typewriter::macos
