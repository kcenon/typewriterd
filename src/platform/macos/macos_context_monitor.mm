#import <AppKit/AppKit.h>
#import <CoreAudio/CoreAudio.h>
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

#include "platform/macos/macos_context_monitor.hpp"

#include <atomic>
#include <mutex>
#include <unistd.h>
#include <utility>
#include <vector>

namespace typewriter::macos {
namespace {

constexpr AudioObjectPropertySelector kSelProcessObjectList = 0x70727323u;       // 'prs#'
constexpr AudioObjectPropertySelector kSelProcessPID = 0x70706964u;              // 'ppid'
constexpr AudioObjectPropertySelector kSelProcessIsRunningOutput = 0x7069726Fu;  // 'piro'

bool device_has_input_streams(AudioObjectID dev) noexcept {
    UInt32 size = 0;
    const AudioObjectPropertyAddress addr{
        kAudioDevicePropertyStreams,
        kAudioDevicePropertyScopeInput,
        kAudioObjectPropertyElementMain,
    };
    const OSStatus st = AudioObjectGetPropertyDataSize(dev, &addr, 0, nullptr, &size);
    return (st == noErr && size > 0);
}

bool device_is_running_somewhere(AudioObjectID dev) noexcept {
    UInt32 running = 0;
    UInt32 size = sizeof(running);
    const AudioObjectPropertyAddress addr{
        kAudioDevicePropertyDeviceIsRunningSomewhere,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    const OSStatus st = AudioObjectGetPropertyData(dev, &addr, 0, nullptr, &size, &running);
    return (st == noErr && running != 0);
}

std::vector<AudioObjectID> enumerate_input_devices() {
    UInt32 size = 0;
    const AudioObjectPropertyAddress addr{
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &addr, 0, nullptr, &size) != noErr ||
        size == 0) {
        return {};
    }
    const size_t count = size / sizeof(AudioObjectID);
    std::vector<AudioObjectID> all(count, kAudioObjectUnknown);
    if (AudioObjectGetPropertyData(
            kAudioObjectSystemObject, &addr, 0, nullptr, &size, all.data()) != noErr) {
        return {};
    }
    std::vector<AudioObjectID> inputs;
    inputs.reserve(count);
    for (AudioObjectID dev : all) {
        if (dev != kAudioObjectUnknown && device_has_input_streams(dev)) {
            inputs.push_back(dev);
        }
    }
    return inputs;
}

bool has_process_object_list() noexcept {
    const AudioObjectPropertyAddress addr{
        kSelProcessObjectList,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    return AudioObjectHasProperty(kAudioObjectSystemObject, &addr);
}

pid_t query_process_pid(AudioObjectID proc) noexcept {
    pid_t pid = -1;
    UInt32 size = sizeof(pid);
    const AudioObjectPropertyAddress addr{
        kSelProcessPID,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    return (AudioObjectGetPropertyData(proc, &addr, 0, nullptr, &size, &pid) == noErr) ? pid : -1;
}

bool process_is_running_output(AudioObjectID proc) noexcept {
    UInt32 running = 0;
    UInt32 size = sizeof(running);
    const AudioObjectPropertyAddress addr{
        kSelProcessIsRunningOutput,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    const OSStatus st = AudioObjectGetPropertyData(proc, &addr, 0, nullptr, &size, &running);
    return (st == noErr && running != 0);
}

std::vector<AudioObjectID> enumerate_other_audio_processes(pid_t self_pid) {
    UInt32 size = 0;
    const AudioObjectPropertyAddress addr{
        kSelProcessObjectList,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &addr, 0, nullptr, &size) != noErr ||
        size == 0) {
        return {};
    }
    const size_t count = size / sizeof(AudioObjectID);
    std::vector<AudioObjectID> all(count, kAudioObjectUnknown);
    if (AudioObjectGetPropertyData(
            kAudioObjectSystemObject, &addr, 0, nullptr, &size, all.data()) != noErr) {
        return {};
    }
    std::vector<AudioObjectID> others;
    others.reserve(count);
    for (AudioObjectID proc : all) {
        if (proc == kAudioObjectUnknown) {
            continue;
        }
        const pid_t pid = query_process_pid(proc);
        if (pid > 0 && pid == self_pid) {
            continue;
        }
        others.push_back(proc);
    }
    return others;
}

}  // namespace

struct MacOSContextMonitor::Impl {
    std::weak_ptr<Impl> self_weak;
    AppChangedCallback on_app_changed;
    MicChangedCallback on_mic_changed;
    MediaChangedCallback on_media_changed;

    mutable std::mutex bundle_mutex;
    std::string bundle_id;
    std::atomic<bool> mic_active{false};
    std::atomic<bool> media_active{false};
    std::atomic<bool> active{false};
    pid_t self_pid = ::getpid();
    bool has_proc_api = false;
    uint64_t media_debounce_gen = 0;

    id workspace_observer = nil;
    dispatch_queue_t hal_queue = nil;
    std::vector<AudioObjectID> watched_inputs;
    std::vector<AudioObjectID> watched_audio_procs;
    AudioObjectPropertyListenerBlock devices_changed_block = nil;
    AudioObjectPropertyListenerBlock mic_running_block = nil;
    AudioObjectPropertyListenerBlock procs_changed_block = nil;
    AudioObjectPropertyListenerBlock proc_output_block = nil;

    void detach_input_listeners() {
        if (mic_running_block) {
            const AudioObjectPropertyAddress run_addr{
                kAudioDevicePropertyDeviceIsRunningSomewhere,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            for (AudioObjectID dev : watched_inputs) {
                (void)AudioObjectRemovePropertyListenerBlock(
                    dev, &run_addr, hal_queue, mic_running_block);
            }
        }
        watched_inputs.clear();
    }

    void refresh_input_listeners_and_state(bool notify) {
        if (!hal_queue || !active.load(std::memory_order_acquire)) {
            return;
        }
        detach_input_listeners();
        watched_inputs = enumerate_input_devices();
        if (mic_running_block) {
            const AudioObjectPropertyAddress run_addr{
                kAudioDevicePropertyDeviceIsRunningSomewhere,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            for (AudioObjectID dev : watched_inputs) {
                (void)AudioObjectAddPropertyListenerBlock(
                    dev, &run_addr, hal_queue, mic_running_block);
            }
        }
        evaluate_mic_state(notify);
    }

    void evaluate_mic_state(bool notify) {
        bool any_running = false;
        for (AudioObjectID dev : watched_inputs) {
            if (device_is_running_somewhere(dev)) {
                any_running = true;
                break;
            }
        }
        const bool prev = mic_active.exchange(any_running, std::memory_order_acq_rel);
        if (notify && prev != any_running && on_mic_changed &&
            active.load(std::memory_order_acquire)) {
            on_mic_changed(any_running);
        }
    }

    void detach_media_listeners() {
        if (proc_output_block) {
            const AudioObjectPropertyAddress run_addr{
                kSelProcessIsRunningOutput,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            for (AudioObjectID proc : watched_audio_procs) {
                (void)AudioObjectRemovePropertyListenerBlock(
                    proc, &run_addr, hal_queue, proc_output_block);
            }
        }
        watched_audio_procs.clear();
    }

    void refresh_media_listeners_and_state(bool notify) {
        if (!hal_queue || !has_proc_api || !active.load(std::memory_order_acquire)) {
            return;
        }
        detach_media_listeners();
        watched_audio_procs = enumerate_other_audio_processes(self_pid);
        if (proc_output_block) {
            const AudioObjectPropertyAddress run_addr{
                kSelProcessIsRunningOutput,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            for (AudioObjectID proc : watched_audio_procs) {
                (void)AudioObjectAddPropertyListenerBlock(
                    proc, &run_addr, hal_queue, proc_output_block);
            }
        }
        evaluate_media_state(notify);
    }

    bool any_other_process_running_output() const noexcept {
        for (AudioObjectID proc : watched_audio_procs) {
            if (process_is_running_output(proc)) {
                return true;
            }
        }
        return false;
    }

    void evaluate_media_state(bool notify) {
        const bool any_running = has_proc_api && any_other_process_running_output();
        if (any_running) {
            ++media_debounce_gen;
            const bool prev = media_active.exchange(true, std::memory_order_acq_rel);
            if (notify && !prev && on_media_changed &&
                active.load(std::memory_order_acquire)) {
                on_media_changed(true);
            }
            return;
        }

        const bool currently = media_active.load(std::memory_order_acquire);
        if (!notify || !currently) {
            media_active.store(false, std::memory_order_release);
            return;
        }

        const uint64_t gen = ++media_debounce_gen;
        std::weak_ptr<Impl> weak = self_weak;
        dispatch_after(
            dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(1200) * NSEC_PER_MSEC),
            hal_queue,
            ^{
                if (auto locked = weak.lock()) {
                    if (!locked->active.load(std::memory_order_acquire) ||
                        locked->media_debounce_gen != gen) {
                        return;
                    }
                    if (locked->any_other_process_running_output()) {
                        return;
                    }
                    const bool prev =
                        locked->media_active.exchange(false, std::memory_order_acq_rel);
                    if (prev && locked->on_media_changed &&
                        locked->active.load(std::memory_order_acquire)) {
                        locked->on_media_changed(false);
                    }
                }
            });
    }

    void handle_app_activation(NSRunningApplication* app) {
        std::string next_id;
        if (app && app.bundleIdentifier) {
            next_id = app.bundleIdentifier.UTF8String;
        }
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(bundle_mutex);
            if (bundle_id != next_id) {
                bundle_id = next_id;
                changed = true;
            }
        }
        if (changed && on_app_changed && active.load(std::memory_order_acquire)) {
            on_app_changed(next_id);
        }
    }
};

MacOSContextMonitor::MacOSContextMonitor() : impl_(std::make_shared<Impl>()) {
    impl_->self_weak = impl_;
}

MacOSContextMonitor::~MacOSContextMonitor() {
    stop();
}

void MacOSContextMonitor::start(AppChangedCallback on_app_changed,
                                MicChangedCallback on_mic_changed,
                                MediaChangedCallback on_media_changed,
                                ElevatedChangedCallback on_elevated_changed) {
    (void)on_elevated_changed;
    auto impl = impl_;
    if (impl->active.load(std::memory_order_acquire)) {
        return;
    }
    impl->on_app_changed = std::move(on_app_changed);
    impl->on_mic_changed = std::move(on_mic_changed);
    impl->on_media_changed = std::move(on_media_changed);
    impl->active.store(true, std::memory_order_release);

    impl->hal_queue = dispatch_queue_create("com.kcenon.typewriterd.ctxhal", DISPATCH_QUEUE_SERIAL);
    std::weak_ptr<Impl> weak = impl;

    impl->mic_running_block = ^(UInt32 /*n*/, const AudioObjectPropertyAddress* /*addrs*/) {
        if (auto locked = weak.lock()) {
            locked->evaluate_mic_state(true);
        }
    };
    impl->devices_changed_block = ^(UInt32 /*n*/, const AudioObjectPropertyAddress* /*addrs*/) {
        if (auto locked = weak.lock()) {
            locked->refresh_input_listeners_and_state(true);
        }
    };

    const AudioObjectPropertyAddress dev_list_addr{
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    (void)AudioObjectAddPropertyListenerBlock(
        kAudioObjectSystemObject, &dev_list_addr, impl->hal_queue, impl->devices_changed_block);

    impl->has_proc_api = has_process_object_list();
    if (impl->has_proc_api) {
        impl->proc_output_block = ^(UInt32 /*n*/, const AudioObjectPropertyAddress* /*addrs*/) {
            if (auto locked = weak.lock()) {
                locked->evaluate_media_state(true);
            }
        };
        impl->procs_changed_block = ^(UInt32 /*n*/, const AudioObjectPropertyAddress* /*addrs*/) {
            if (auto locked = weak.lock()) {
                locked->refresh_media_listeners_and_state(true);
            }
        };
        const AudioObjectPropertyAddress proc_list_addr{
            kSelProcessObjectList,
            kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain,
        };
        (void)AudioObjectAddPropertyListenerBlock(
            kAudioObjectSystemObject, &proc_list_addr, impl->hal_queue, impl->procs_changed_block);
    }

    dispatch_sync(impl->hal_queue, ^{
        impl->refresh_input_listeners_and_state(false);
        impl->refresh_media_listeners_and_state(false);
    });

    auto setup_ws = ^{
        if (!impl->active.load(std::memory_order_acquire)) {
            return;
        }
        NSWorkspace* ws = [NSWorkspace sharedWorkspace];
        impl->handle_app_activation(ws.frontmostApplication);
        impl->workspace_observer = [ws.notificationCenter
            addObserverForName:NSWorkspaceDidActivateApplicationNotification
                        object:nil
                         queue:[NSOperationQueue mainQueue]
                    usingBlock:^(NSNotification* note) {
                        if (auto locked = weak.lock()) {
                            NSRunningApplication* app =
                                note.userInfo[NSWorkspaceApplicationKey];
                            locked->handle_app_activation(app);
                        }
                    }];
    };

    if ([NSThread isMainThread]) {
        setup_ws();
    } else {
        dispatch_sync(dispatch_get_main_queue(), setup_ws);
    }
}

void MacOSContextMonitor::stop() {
    auto impl = impl_;
    if (!impl->active.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    auto remove_ws = ^{
        if (impl->workspace_observer) {
            [[[NSWorkspace sharedWorkspace] notificationCenter]
                removeObserver:impl->workspace_observer];
            impl->workspace_observer = nil;
        }
    };
    if ([NSThread isMainThread]) {
        remove_ws();
    } else {
        dispatch_sync(dispatch_get_main_queue(), remove_ws);
    }

    if (impl->hal_queue) {
        if (impl->devices_changed_block) {
            const AudioObjectPropertyAddress dev_list_addr{
                kAudioHardwarePropertyDevices,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            (void)AudioObjectRemovePropertyListenerBlock(
                kAudioObjectSystemObject,
                &dev_list_addr,
                impl->hal_queue,
                impl->devices_changed_block);
            impl->devices_changed_block = nil;
        }
        if (impl->procs_changed_block) {
            const AudioObjectPropertyAddress proc_list_addr{
                kSelProcessObjectList,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            (void)AudioObjectRemovePropertyListenerBlock(
                kAudioObjectSystemObject,
                &proc_list_addr,
                impl->hal_queue,
                impl->procs_changed_block);
            impl->procs_changed_block = nil;
        }
        dispatch_sync(impl->hal_queue, ^{
            ++impl->media_debounce_gen;
            impl->detach_input_listeners();
            impl->detach_media_listeners();
        });
        impl->mic_running_block = nil;
        impl->proc_output_block = nil;
        impl->hal_queue = nil;
    }
}

std::string MacOSContextMonitor::active_bundle_id() const {
    std::lock_guard<std::mutex> lock(impl_->bundle_mutex);
    return impl_->bundle_id;
}

bool MacOSContextMonitor::is_mic_active() const noexcept {
    return impl_->mic_active.load(std::memory_order_acquire);
}

bool MacOSContextMonitor::is_media_active() const noexcept {
    return impl_->media_active.load(std::memory_order_acquire);
}

}  // namespace typewriter::macos
