#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <CoreFoundation/CoreFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <IOKit/hid/IOHIDLib.h>
#import <IOKit/hid/IOHIDUsageTables.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#import <IOKit/hidsystem/IOLLEvent.h>

#include "platform/macos/cf_raii.hpp"
#include "platform/macos/macos_input_backend.hpp"
#include "platform/macos/macos_keycode_map.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <pthread.h>
#include <thread>
#include <vector>

namespace typewriter::macos {
namespace {

uint64_t now_ns() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

CFDictionaryRef create_hid_match_dict(uint32_t usage_page, uint32_t usage, bool include_usage) {
    CFMutableDictionaryRef dict = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!dict) {
        return nullptr;
    }
    const int up_val = static_cast<int>(usage_page);
    CFRef<CFNumberRef> up_num(CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &up_val));
    if (up_num) {
        CFDictionarySetValue(dict, CFSTR(kIOHIDDeviceUsagePageKey), up_num.get());
    }
    if (include_usage) {
        const int u_val = static_cast<int>(usage);
        CFRef<CFNumberRef> u_num(CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &u_val));
        if (u_num) {
            CFDictionarySetValue(dict, CFSTR(kIOHIDDeviceUsageKey), u_num.get());
        }
    }
    return dict;
}

uint64_t modifier_device_mask(uint16_t vk) noexcept {
    switch (vk) {
        case kVK_Shift: return NX_DEVICELSHIFTKEYMASK;
        case kVK_RightShift: return NX_DEVICERSHIFTKEYMASK;
        case kVK_Command: return NX_DEVICELCMDKEYMASK;
        case kVK_RightCommand: return NX_DEVICERCMDKEYMASK;
        case kVK_Option: return NX_DEVICELALTKEYMASK;
        case kVK_RightOption: return NX_DEVICERALTKEYMASK;
        case kVK_Control: return NX_DEVICELCTLKEYMASK;
        case kVK_RightControl: return NX_DEVICERCTLKEYMASK;
        case kVK_CapsLock: return kCGEventFlagMaskAlphaShift;
        case kVK_Function: return kCGEventFlagMaskSecondaryFn;
        default: return 0ULL;
    }
}

uint64_t modifier_generic_mask(uint16_t vk) noexcept {
    switch (vk) {
        case kVK_Shift:
        case kVK_RightShift:
            return kCGEventFlagMaskShift;
        case kVK_Command:
        case kVK_RightCommand:
            return kCGEventFlagMaskCommand;
        case kVK_Option:
        case kVK_RightOption:
            return kCGEventFlagMaskAlternate;
        case kVK_Control:
        case kVK_RightControl:
            return kCGEventFlagMaskControl;
        case kVK_CapsLock:
            return kCGEventFlagMaskAlphaShift;
        case kVK_Function:
            return kCGEventFlagMaskSecondaryFn;
        default:
            return 0ULL;
    }
}

uint64_t pack_hotkey_bits(bool enabled, const HotkeySpec& spec) noexcept {
    uint16_t vk = 0;
    if (!enabled || !spec.valid() || !vk_from_hotkey_key(spec.key, vk)) {
        return 0ULL;
    }
    const uint64_t mods = (spec.ctrl ? 1ULL : 0ULL) |
                          (spec.opt ? 2ULL : 0ULL) |
                          (spec.cmd ? 4ULL : 0ULL) |
                          (spec.shift ? 8ULL : 0ULL);
    return (1ULL << 48) | (static_cast<uint64_t>(vk) << 16) | mods;
}

bool match_packed_hotkey(uint64_t packed, uint16_t vk, CGEventFlags flags) noexcept {
    if ((packed & (1ULL << 48)) == 0) {
        return false;
    }
    const uint16_t target_vk = static_cast<uint16_t>((packed >> 16) & 0xFFFFu);
    if (vk != target_vk) {
        return false;
    }
    const uint64_t target_mods = packed & 0xFULL;
    const uint64_t actual_mods =
        ((flags & kCGEventFlagMaskControl) ? 1ULL : 0ULL) |
        ((flags & kCGEventFlagMaskAlternate) ? 2ULL : 0ULL) |
        ((flags & kCGEventFlagMaskCommand) ? 4ULL : 0ULL) |
        ((flags & kCGEventFlagMaskShift) ? 8ULL : 0ULL);
    return actual_mods == target_mods;
}

}  // namespace

struct MacOSInputBackend::Impl {
    KeyCallback callback;
    std::thread thread;

    std::mutex start_mutex;
    std::condition_variable start_cv;
    bool ready = false;
    bool start_ok = false;
    std::string start_err;

    CFRef<CFRunLoopRef> run_loop;
    CFRef<CFMachPortRef> event_tap;
    CFRef<CFRunLoopSourceRef> tap_source;
    CFRef<IOHIDManagerRef> hid_manager;
    CFRef<CFRunLoopTimerRef> secure_timer;
    CFRef<CFRunLoopSourceRef> synthetic_source;
    CFRef<CFRunLoopSourceRef> recover_source;

    std::mutex synthetic_mutex;
    std::vector<KeyEvent> synthetic_queue;

    uint64_t last_flags = 0;

    struct HidKeyState {
        uint32_t physical_id = 0;
        bool pressed = false;
        bool valid = false;
    };
    std::array<HidKeyState, 32> hid_states{};
    size_t hid_state_cursor = 0;

    std::mutex hotkey_mutex;
    HotkeyCallback hotkey_callback;
    HotkeyCallback next_pack_callback;
    PermissionsChangedCallback permissions_callback;
    bool toggle_enabled_cfg = true;
    HotkeySpec toggle_spec_cfg{true, true, true, false, "m"};
    std::atomic<uint64_t> toggle_hotkey_packed_{
        (1ULL << 48) | (static_cast<uint64_t>(kVK_ANSI_M) << 16) | 7ULL};
    std::atomic<uint64_t> next_pack_hotkey_packed_{0ULL};

    bool last_cg_granted = false;
    bool last_hid_granted = false;
    uint32_t poll_ticks = 0;

    std::atomic<bool> running{false};
    std::atomic<bool> secure_input_active{false};
    std::atomic<uint64_t> tap_timeouts{0};

    void trigger_hotkey(bool is_next_pack) {
        HotkeyCallback cb;
        {
            std::lock_guard<std::mutex> lock(hotkey_mutex);
            cb = is_next_pack ? next_pack_callback : hotkey_callback;
        }
        if (cb) {
            dispatch_async(dispatch_get_main_queue(), ^{
                cb();
            });
        }
    }

    void notify_permissions_changed(bool cg_ok, bool hid_ok, bool sec_ok) {
        PermissionsChangedCallback cb;
        {
            std::lock_guard<std::mutex> lock(hotkey_mutex);
            cb = permissions_callback;
        }
        if (cb) {
            PermissionStatus st{cg_ok, hid_ok, sec_ok};
            dispatch_async(dispatch_get_main_queue(), ^{
                cb(st);
            });
        }
    }

    void emit(const KeyEvent& ev) {
        if (callback) {
            callback(ev);
        }
    }

    bool update_hid_state(uint32_t physical_id, bool pressed) noexcept {
        for (auto& entry : hid_states) {
            if (entry.valid && entry.physical_id == physical_id) {
                if (entry.pressed == pressed) {
                    return false;
                }
                entry.pressed = pressed;
                return true;
            }
        }
        if (!pressed) {
            return false;
        }
        hid_states[hid_state_cursor] = HidKeyState{physical_id, true, true};
        hid_state_cursor = (hid_state_cursor + 1) % hid_states.size();
        return true;
    }

    void handle_flags_changed(CGEventRef event, uint64_t ts) {
        const uint16_t vk = static_cast<uint16_t>(
            CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode));
        const uint64_t flags = static_cast<uint64_t>(CGEventGetFlags(event));
        const KeyCategory cat = category_from_vk(vk);

        if (vk == kVK_CapsLock) {
            const bool changed = ((flags ^ last_flags) & kCGEventFlagMaskAlphaShift) != 0;
            last_flags = flags;
            if (changed) {
                emit(KeyEvent{
                    physical_id_from_vk(vk),
                    cat,
                    KeyAction::Down,
                    InputSource::CGEventTap,
                    ts,
                    pan_from_vk(vk)});
            }
            return;
        }

        const uint64_t dev_mask = modifier_device_mask(vk);
        const uint64_t gen_mask = modifier_generic_mask(vk);
        uint64_t effective_mask = dev_mask;
        if (effective_mask != 0 &&
            ((flags ^ last_flags) & effective_mask) == 0 &&
            ((flags ^ last_flags) & gen_mask) != 0) {
            effective_mask = gen_mask;
        }
        if (effective_mask == 0) {
            effective_mask = gen_mask;
        }

        const uint64_t prev_bits = last_flags & effective_mask;
        const uint64_t curr_bits = flags & effective_mask;
        last_flags = flags;

        if (curr_bits == prev_bits) {
            return;
        }
        const KeyAction action = (curr_bits != 0) ? KeyAction::Down : KeyAction::Up;
        emit(KeyEvent{
            physical_id_from_vk(vk),
            cat,
            action,
            InputSource::CGEventTap,
            ts,
            pan_from_vk(vk)});
    }

    void handle_sysdefined(CGEventRef event, uint64_t ts) {
        @autoreleasepool {
            NSEvent* ns_event = [NSEvent eventWithCGEvent:event];
            if (!ns_event ||
                ns_event.type != NSEventTypeSystemDefined ||
                ns_event.subtype != NX_SUBTYPE_AUX_CONTROL_BUTTONS) {
                return;
            }
            const uint64_t data1 = static_cast<uint64_t>(ns_event.data1);
            const uint32_t key_code = static_cast<uint32_t>((data1 & 0xFFFF0000ULL) >> 16);
            const uint32_t key_flags = static_cast<uint32_t>(data1 & 0x0000FFFFULL);
            const uint32_t key_state = (key_flags & 0xFF00u) >> 8;
            const bool is_repeat = (key_flags & 0x0001u) != 0;

            KeyAction action = KeyAction::Down;
            if (key_state == 0x0Au) {
                action = is_repeat ? KeyAction::Repeat : KeyAction::Down;
            } else if (key_state == 0x0Bu) {
                action = KeyAction::Up;
            } else {
                return;
            }

            emit(KeyEvent{
                physical_id_from_nx(key_code),
                category_from_nx_keytype(key_code),
                action,
                InputSource::CGEventTap,
                ts,
                0.25f});
        }
    }

    static CGEventRef cg_tap_callback(CGEventTapProxy /*proxy*/,
                                      CGEventType type,
                                      CGEventRef event,
                                      void* user_info) {
        auto* self = static_cast<Impl*>(user_info);
        if (!self) {
            return event;
        }

        if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
            self->tap_timeouts.fetch_add(1, std::memory_order_relaxed);
            if (self->event_tap) {
                CGEventTapEnable(self->event_tap.get(), true);
            }
            return event;
        }

        const uint64_t ts = now_ns();
        if (type == kCGEventKeyDown) {
            const uint16_t vk = static_cast<uint16_t>(
                CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode));
            const bool is_repeat =
                CGEventGetIntegerValueField(event, kCGKeyboardEventAutorepeat) != 0;
            const CGEventFlags flags = CGEventGetFlags(event);
            if (!is_repeat) {
                if (match_packed_hotkey(
                        self->toggle_hotkey_packed_.load(std::memory_order_relaxed), vk, flags)) {
                    self->trigger_hotkey(false);
                    return event;
                }
                if (match_packed_hotkey(
                        self->next_pack_hotkey_packed_.load(std::memory_order_relaxed), vk, flags)) {
                    self->trigger_hotkey(true);
                    return event;
                }
            }
            self->emit(KeyEvent{
                physical_id_from_vk(vk),
                category_from_vk(vk),
                is_repeat ? KeyAction::Repeat : KeyAction::Down,
                InputSource::CGEventTap,
                ts,
                pan_from_vk(vk)});
        } else if (type == kCGEventKeyUp) {
            const uint16_t vk = static_cast<uint16_t>(
                CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode));
            self->emit(KeyEvent{
                physical_id_from_vk(vk),
                category_from_vk(vk),
                KeyAction::Up,
                InputSource::CGEventTap,
                ts,
                pan_from_vk(vk)});
        } else if (type == kCGEventFlagsChanged) {
            self->handle_flags_changed(event, ts);
        } else if (type == static_cast<CGEventType>(NX_SYSDEFINED)) {
            self->handle_sysdefined(event, ts);
        }
        return event;
    }

    static void hid_value_callback(void* context,
                                   IOReturn /*result*/,
                                   void* /*sender*/,
                                   IOHIDValueRef value) {
        auto* self = static_cast<Impl*>(context);
        if (!self || !value) {
            return;
        }
        IOHIDElementRef elem = IOHIDValueGetElement(value);
        if (!elem) {
            return;
        }
        const uint32_t usage_page = IOHIDElementGetUsagePage(elem);
        const uint32_t usage = IOHIDElementGetUsage(elem);
        uint32_t phys_id = 0;
        KeyCategory cat = KeyCategory::NormalKey;
        float pan = 0.0f;
        if (!map_hid_usage(usage_page, usage, phys_id, cat, pan)) {
            return;
        }

        const bool pressed = IOHIDValueGetIntegerValue(value) != 0;
        if (!self->update_hid_state(phys_id, pressed)) {
            return;
        }
        self->emit(KeyEvent{
            phys_id,
            cat,
            pressed ? KeyAction::Down : KeyAction::Up,
            InputSource::IOHIDManager,
            now_ns(),
            pan});
    }

    void detach_taps() {
        last_flags = 0;
        hid_states.fill(HidKeyState{});
        if (hid_manager) {
            if (run_loop) {
                IOHIDManagerUnscheduleFromRunLoop(
                    hid_manager.get(), run_loop.get(), kCFRunLoopCommonModes);
            }
            (void)IOHIDManagerClose(hid_manager.get(), kIOHIDOptionsTypeNone);
            hid_manager.reset();
        }
        if (tap_source) {
            if (run_loop) {
                CFRunLoopRemoveSource(run_loop.get(), tap_source.get(), kCFRunLoopCommonModes);
            }
            tap_source.reset();
        }
        if (event_tap) {
            CGEventTapEnable(event_tap.get(), false);
            CFMachPortInvalidate(event_tap.get());
            event_tap.reset();
        }
    }

    void attach_taps() {
        if (!run_loop) {
            return;
        }
        const CGEventMask mask =
            CGEventMaskBit(kCGEventKeyDown) |
            CGEventMaskBit(kCGEventKeyUp) |
            CGEventMaskBit(kCGEventFlagsChanged) |
            (1ULL << NX_SYSDEFINED);

        event_tap.reset(CGEventTapCreate(kCGSessionEventTap,
                                         kCGHeadInsertEventTap,
                                         kCGEventTapOptionListenOnly,
                                         mask,
                                         &Impl::cg_tap_callback,
                                         this));
        if (event_tap) {
            tap_source.reset(CFMachPortCreateRunLoopSource(kCFAllocatorDefault, event_tap.get(), 0));
            if (tap_source) {
                CFRunLoopAddSource(run_loop.get(), tap_source.get(), kCFRunLoopCommonModes);
            }
            CGEventTapEnable(event_tap.get(), true);
        }

        // Supplementary IOHIDManager on the exact same CFRunLoop (never seize devices)
        hid_manager.reset(IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone));
        if (hid_manager) {
            CFMutableArrayRef matches = CFArrayCreateMutable(
                kCFAllocatorDefault, 4, &kCFTypeArrayCallBacks);
            if (matches) {
                CFRef<CFDictionaryRef> d1(create_hid_match_dict(
                    kHIDPage_GenericDesktop, kHIDUsage_GD_Keyboard, true));
                CFRef<CFDictionaryRef> d2(create_hid_match_dict(
                    kHIDPage_GenericDesktop, kHIDUsage_GD_Keypad, true));
                CFRef<CFDictionaryRef> d3(create_hid_match_dict(
                    kHIDPage_Consumer, kHIDUsage_Csmr_ConsumerControl, true));
                CFRef<CFDictionaryRef> d4(create_hid_match_dict(0xFFu, 0u, false));
                if (d1) CFArrayAppendValue(matches, d1.get());
                if (d2) CFArrayAppendValue(matches, d2.get());
                if (d3) CFArrayAppendValue(matches, d3.get());
                if (d4) CFArrayAppendValue(matches, d4.get());

                IOHIDManagerSetDeviceMatchingMultiple(hid_manager.get(), matches);
                CFRelease(matches);
            }
            IOHIDManagerRegisterInputValueCallback(
                hid_manager.get(), &Impl::hid_value_callback, this);
            IOHIDManagerScheduleWithRunLoop(
                hid_manager.get(), run_loop.get(), kCFRunLoopCommonModes);
            (void)IOHIDManagerOpen(hid_manager.get(), kIOHIDOptionsTypeNone);
        }
    }

    static void secure_timer_callback(CFRunLoopTimerRef /*timer*/, void* info) {
        auto* self = static_cast<Impl*>(info);
        if (!self) {
            return;
        }
        const bool active = IsSecureEventInputEnabled();
        const bool prev = self->secure_input_active.exchange(active, std::memory_order_relaxed);
        if (!prev && active) {
            self->last_flags = 0;
            self->hid_states.fill(HidKeyState{});
        }

        // Poll Input Monitoring grants every 2.0s (4 * 0.5s) for zero-restart recovery.
        ++self->poll_ticks;
        if ((self->poll_ticks % 4u) == 0u) {
            const bool cur_cg = CGPreflightListenEventAccess();
            const bool cur_hid =
                (IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) == kIOHIDAccessTypeGranted);
            const bool gained_access =
                (cur_cg && !self->event_tap) ||
                (!self->last_cg_granted && cur_cg) ||
                (!self->last_hid_granted && cur_hid);
            const bool lost_cg = self->last_cg_granted && !cur_cg;

            if (gained_access) {
                self->detach_taps();
                self->attach_taps();
            } else if (lost_cg) {
                self->detach_taps();
            }

            if (cur_cg != self->last_cg_granted || cur_hid != self->last_hid_granted) {
                self->last_cg_granted = cur_cg;
                self->last_hid_granted = cur_hid;
                self->notify_permissions_changed(cur_cg, cur_hid, active);
            }
        }
    }

    static void synthetic_source_callback(void* info) {
        auto* self = static_cast<Impl*>(info);
        if (!self) {
            return;
        }
        std::vector<KeyEvent> batch;
        {
            std::lock_guard<std::mutex> lock(self->synthetic_mutex);
            batch.swap(self->synthetic_queue);
        }
        for (const auto& ev : batch) {
            self->emit(ev);
        }
    }

    static void recover_source_callback(void* info) {
        auto* self = static_cast<Impl*>(info);
        if (!self) {
            return;
        }
        self->last_flags = 0;
        self->hid_states.fill(HidKeyState{});
        if (self->event_tap) {
            CGEventTapEnable(self->event_tap.get(), true);
        } else if (CGPreflightListenEventAccess()) {
            self->detach_taps();
            self->attach_taps();
        }
    }

    void run_loop_thread() {
        pthread_setname_np("com.kcenon.typewriterd.input");
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);

        run_loop.reset(CFRunLoopGetCurrent(), true);
        secure_input_active.store(IsSecureEventInputEnabled(), std::memory_order_relaxed);
        last_cg_granted = CGPreflightListenEventAccess();
        last_hid_granted =
            (IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) == kIOHIDAccessTypeGranted);

        attach_taps();

        CFRunLoopTimerContext timer_ctx{};
        timer_ctx.info = this;
        secure_timer.reset(CFRunLoopTimerCreate(
            kCFAllocatorDefault,
            CFAbsoluteTimeGetCurrent() + 0.5,
            0.5,
            0,
            0,
            &Impl::secure_timer_callback,
            &timer_ctx));
        if (secure_timer) {
            CFRunLoopAddTimer(run_loop.get(), secure_timer.get(), kCFRunLoopCommonModes);
        }

        CFRunLoopSourceContext src_ctx{};
        src_ctx.info = this;
        src_ctx.perform = &Impl::synthetic_source_callback;
        synthetic_source.reset(CFRunLoopSourceCreate(kCFAllocatorDefault, 0, &src_ctx));
        if (synthetic_source) {
            CFRunLoopAddSource(run_loop.get(), synthetic_source.get(), kCFRunLoopCommonModes);
        }

        CFRunLoopSourceContext rec_ctx{};
        rec_ctx.info = this;
        rec_ctx.perform = &Impl::recover_source_callback;
        recover_source.reset(CFRunLoopSourceCreate(kCFAllocatorDefault, 0, &rec_ctx));
        if (recover_source) {
            CFRunLoopAddSource(run_loop.get(), recover_source.get(), kCFRunLoopCommonModes);
        }

        {
            std::lock_guard<std::mutex> lock(start_mutex);
            start_ok = true;
            ready = true;
            running.store(true, std::memory_order_release);
            start_cv.notify_one();
        }

        CFRunLoopRun();

        running.store(false, std::memory_order_release);
        if (recover_source) {
            CFRunLoopRemoveSource(run_loop.get(), recover_source.get(), kCFRunLoopCommonModes);
            recover_source.reset();
        }
        if (synthetic_source) {
            CFRunLoopRemoveSource(run_loop.get(), synthetic_source.get(), kCFRunLoopCommonModes);
            synthetic_source.reset();
        }
        if (secure_timer) {
            CFRunLoopTimerInvalidate(secure_timer.get());
            secure_timer.reset();
        }
        detach_taps();
        run_loop.reset();
    }
};

MacOSInputBackend::MacOSInputBackend() : impl_(std::make_unique<Impl>()) {}

MacOSInputBackend::~MacOSInputBackend() {
    stop();
}

bool MacOSInputBackend::start(KeyCallback callback, std::string& err) {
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
    impl_->thread = std::thread([raw]() { raw->run_loop_thread(); });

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

void MacOSInputBackend::stop() {
    if (!impl_) {
        return;
    }
    if (impl_->run_loop) {
        CFRunLoopStop(impl_->run_loop.get());
    }
    if (impl_->thread.joinable()) {
        impl_->thread.join();
    }
    impl_->running.store(false, std::memory_order_release);
}

void MacOSInputBackend::inject_synthetic(const KeyEvent& ev) {
    if (!impl_ || !impl_->running.load(std::memory_order_acquire)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->synthetic_mutex);
        impl_->synthetic_queue.push_back(ev);
    }
    if (impl_->synthetic_source && impl_->run_loop) {
        CFRunLoopSourceSignal(impl_->synthetic_source.get());
        CFRunLoopWakeUp(impl_->run_loop.get());
    }
}

void MacOSInputBackend::recover_after_wake() {
    if (!impl_ || !impl_->running.load(std::memory_order_acquire)) {
        return;
    }
    if (impl_->recover_source && impl_->run_loop) {
        CFRunLoopSourceSignal(impl_->recover_source.get());
        CFRunLoopWakeUp(impl_->run_loop.get());
    }
}

PermissionStatus MacOSInputBackend::check_permissions() const {
    PermissionStatus st;
    st.cg_listen_access = CGPreflightListenEventAccess();
    st.hid_listen_access = (IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) == kIOHIDAccessTypeGranted);
    st.secure_input_active = IsSecureEventInputEnabled();
    return st;
}

bool MacOSInputBackend::is_secure_input_active() const noexcept {
    if (impl_ && impl_->running.load(std::memory_order_acquire)) {
        return impl_->secure_input_active.load(std::memory_order_relaxed);
    }
    return IsSecureEventInputEnabled();
}

uint64_t MacOSInputBackend::tap_timeout_count() const noexcept {
    return impl_ ? impl_->tap_timeouts.load(std::memory_order_relaxed) : 0;
}

void MacOSInputBackend::set_toggle_hotkey_enabled(bool enabled) noexcept {
    if (!impl_) {
        return;
    }
    uint64_t packed = 0;
    {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->toggle_enabled_cfg = enabled;
        packed = pack_hotkey_bits(enabled, impl_->toggle_spec_cfg);
    }
    impl_->toggle_hotkey_packed_.store(packed, std::memory_order_relaxed);
}

void MacOSInputBackend::set_toggle_hotkey_spec(bool enabled, const HotkeySpec& spec) noexcept {
    if (!impl_) {
        return;
    }
    uint64_t packed = 0;
    {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->toggle_enabled_cfg = enabled;
        impl_->toggle_spec_cfg = spec;
        packed = pack_hotkey_bits(enabled, spec);
    }
    impl_->toggle_hotkey_packed_.store(packed, std::memory_order_relaxed);
}

void MacOSInputBackend::set_toggle_hotkey_callback(HotkeyCallback cb) {
    if (impl_) {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->hotkey_callback = std::move(cb);
    }
}

void MacOSInputBackend::set_next_pack_hotkey_spec(const HotkeySpec& spec) noexcept {
    if (!impl_) {
        return;
    }
    const uint64_t packed = pack_hotkey_bits(spec.valid(), spec);
    impl_->next_pack_hotkey_packed_.store(packed, std::memory_order_relaxed);
}

void MacOSInputBackend::set_next_pack_hotkey_callback(HotkeyCallback cb) {
    if (impl_) {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->next_pack_callback = std::move(cb);
    }
}

void MacOSInputBackend::set_permissions_changed_callback(PermissionsChangedCallback cb) {
    if (impl_) {
        std::lock_guard<std::mutex> lock(impl_->hotkey_mutex);
        impl_->permissions_callback = std::move(cb);
    }
}

}  // namespace typewriter::macos
