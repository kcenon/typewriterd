#include "platform/windows/win_power_monitor.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <powrprof.h>

#include <atomic>

namespace typewriter::win {

struct WindowsPowerMonitor::Impl {
    Callback on_will_sleep;
    Callback on_did_wake;
    HPOWERNOTIFY suspend_handle = nullptr;
    std::atomic<bool> active{false};

    static ULONG CALLBACK suspend_resume_callback(PVOID context, ULONG type, PVOID) {
        auto* self = static_cast<Impl*>(context);
        if (!self || !self->active.load(std::memory_order_acquire)) {
            return ERROR_SUCCESS;
        }
        if (type == PBT_APMSUSPEND) {
            if (self->on_will_sleep) {
                self->on_will_sleep();
            }
        } else if (type == PBT_APMRESUMEAUTOMATIC || type == PBT_APMRESUMESUSPEND) {
            if (self->on_did_wake) {
                self->on_did_wake();
            }
        }
        return ERROR_SUCCESS;
    }
};

WindowsPowerMonitor::WindowsPowerMonitor() : impl_(std::make_unique<Impl>()) {}

WindowsPowerMonitor::~WindowsPowerMonitor() {
    stop();
}

void WindowsPowerMonitor::start(Callback on_will_sleep, Callback on_did_wake) {
    stop();
    impl_->on_will_sleep = std::move(on_will_sleep);
    impl_->on_did_wake = std::move(on_did_wake);
    impl_->active.store(true, std::memory_order_release);

    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS params{};
    params.Callback = &Impl::suspend_resume_callback;
    params.Context = impl_.get();
    (void)PowerRegisterSuspendResumeNotification(
        DEVICE_NOTIFY_CALLBACK, &params, &impl_->suspend_handle);
}

void WindowsPowerMonitor::stop() {
    if (!impl_) {
        return;
    }
    impl_->active.store(false, std::memory_order_release);
    if (impl_->suspend_handle) {
        (void)PowerUnregisterSuspendResumeNotification(impl_->suspend_handle);
        impl_->suspend_handle = nullptr;
    }
}

}  // namespace typewriter::win
