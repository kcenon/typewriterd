#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>
#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

#include "platform/macos/cf_raii.hpp"
#include "platform/macos/macos_audio_backend.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <mutex>
#include <poll.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace typewriter::macos {
namespace {

constexpr uint32_t kMaxScratchFrames = 4096;

std::string cfstring_to_utf8(CFStringRef str) {
    if (!str) {
        return {};
    }
    const char* fast = CFStringGetCStringPtr(str, kCFStringEncodingUTF8);
    if (fast) {
        return std::string(fast);
    }
    const CFIndex len = CFStringGetLength(str);
    const CFIndex max_bytes = CFStringGetMaximumSizeForEncoding(len, kCFStringEncodingUTF8) + 1;
    std::string out(static_cast<size_t>(max_bytes), '\0');
    if (CFStringGetCString(str, out.data(), max_bytes, kCFStringEncodingUTF8)) {
        out.resize(std::strlen(out.c_str()));
        return out;
    }
    return {};
}

AudioObjectID query_default_output_device() noexcept {
    AudioObjectID dev = kAudioObjectUnknown;
    UInt32 size = sizeof(dev);
    const AudioObjectPropertyAddress addr{
        kAudioHardwarePropertyDefaultOutputDevice,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    const OSStatus st = AudioObjectGetPropertyData(
        kAudioObjectSystemObject, &addr, 0, nullptr, &size, &dev);
    return (st == noErr) ? dev : kAudioObjectUnknown;
}

double query_device_sample_rate(AudioObjectID dev) noexcept {
    if (dev == kAudioObjectUnknown) {
        return 48000.0;
    }
    Float64 sr = 48000.0;
    UInt32 size = sizeof(sr);
    const AudioObjectPropertyAddress addr{
        kAudioDevicePropertyNominalSampleRate,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyData(dev, &addr, 0, nullptr, &size, &sr) == noErr && sr > 0.0) {
        return static_cast<double>(sr);
    }
    return 48000.0;
}

std::string query_device_name(AudioObjectID dev) {
    if (dev == kAudioObjectUnknown) {
        return "None";
    }
    CFRef<CFStringRef> name_ref;
    UInt32 size = sizeof(CFStringRef);
    const AudioObjectPropertyAddress addr{
        kAudioObjectPropertyName,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyData(dev, &addr, 0, nullptr, &size, name_ref.out_ptr()) == noErr &&
        name_ref) {
        std::string s = cfstring_to_utf8(name_ref.get());
        if (!s.empty()) {
            return s;
        }
    }
    return "Default Output";
}

std::string query_device_uid(AudioObjectID dev, const std::string& fallback_name) {
    if (dev == kAudioObjectUnknown) {
        return fallback_name;
    }
    CFRef<CFStringRef> uid_ref;
    UInt32 size = sizeof(CFStringRef);
    const AudioObjectPropertyAddress addr{
        kAudioDevicePropertyDeviceUID,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyData(dev, &addr, 0, nullptr, &size, uid_ref.out_ptr()) == noErr &&
        uid_ref) {
        std::string s = cfstring_to_utf8(uid_ref.get());
        if (!s.empty()) {
            return s;
        }
    }
    return fallback_name;
}

uint32_t query_device_buffer_frames(AudioObjectID dev) noexcept {
    if (dev == kAudioObjectUnknown) {
        return 0;
    }
    UInt32 frames = 0;
    UInt32 size = sizeof(frames);
    const AudioObjectPropertyAddress addr{
        kAudioDevicePropertyBufferFrameSize,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyData(dev, &addr, 0, nullptr, &size, &frames) == noErr) {
        return static_cast<uint32_t>(frames);
    }
    return 0;
}

bool query_is_builtin_speaker(AudioObjectID dev) {
    if (dev == kAudioObjectUnknown) {
        return false;
    }
    UInt32 transport = 0;
    UInt32 tsize = sizeof(transport);
    const AudioObjectPropertyAddress taddr{
        kAudioDevicePropertyTransportType,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyData(dev, &taddr, 0, nullptr, &tsize, &transport) != noErr ||
        transport != kAudioDeviceTransportTypeBuiltIn) {
        return false;
    }

    constexpr UInt32 kDataSourceInternalSpeaker = 0x6973706Bu;  // "ispk"
    constexpr UInt32 kDataSourceHeadphones = 0x6864706Eu;       // "hdpn"
    UInt32 source = 0;
    UInt32 ssize = sizeof(source);
    const AudioObjectPropertyAddress saddr{
        kAudioDevicePropertyDataSource,
        kAudioDevicePropertyScopeOutput,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyData(dev, &saddr, 0, nullptr, &ssize, &source) == noErr) {
        if (source == kDataSourceHeadphones) {
            return false;
        }
        return source == kDataSourceInternalSpeaker;
    }

    const std::string name = query_device_name(dev);
    std::string lower;
    lower.reserve(name.size());
    for (char c : name) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower.find("headphone") != std::string::npos) {
        return false;
    }
    return lower.find("speaker") != std::string::npos ||
           lower.find("built-in") != std::string::npos;
}

void try_apply_preferred_buffer_frames(AudioObjectID dev, uint32_t preferred) noexcept {
    if (dev == kAudioObjectUnknown || preferred == 0) {
        return;
    }
    AudioValueRange range{32.0, 4096.0};
    UInt32 range_size = sizeof(range);
    const AudioObjectPropertyAddress range_addr{
        kAudioDevicePropertyBufferFrameSizeRange,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    if (AudioObjectGetPropertyData(dev, &range_addr, 0, nullptr, &range_size, &range) == noErr) {
        const UInt32 min_f = static_cast<UInt32>(std::max(16.0, range.mMinimum));
        const UInt32 max_f = static_cast<UInt32>(std::max(range.mMinimum, range.mMaximum));
        preferred = std::clamp(preferred, min_f, max_f);
    }
    UInt32 req = preferred;
    const AudioObjectPropertyAddress addr{
        kAudioDevicePropertyBufferFrameSize,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    (void)AudioObjectSetPropertyData(dev, &addr, 0, nullptr, sizeof(req), &req);
}

void set_nonblocking_cloexec(int fd) noexcept {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        (void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
    const int fd_flags = ::fcntl(fd, F_GETFD, 0);
    if (fd_flags >= 0) {
        (void)::fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC);
    }
}

}  // namespace

struct MacOSAudioBackend::Impl {
    AudioRenderHooks hooks{};
    AudioUnitHandle unit;
    std::vector<float> scratch_l;
    std::vector<float> scratch_r;

    int wake_pipe[2]{-1, -1};
    std::thread lifecycle_thread;
    dispatch_queue_t hal_queue = nullptr;

    AudioObjectID watched_device = kAudioObjectUnknown;
    AudioObjectPropertyListenerBlock default_dev_block = nil;
    AudioObjectPropertyListenerBlock device_rate_block = nil;
    AudioObjectPropertyListenerBlock device_alive_block = nil;
    AudioObjectPropertyListenerBlock device_source_block = nil;

    std::atomic<bool> initialized{false};
    std::atomic<bool> running{false};
    std::atomic<bool> wake_requested{false};
    std::atomic<bool> sleep_requested{false};
    std::atomic<bool> reconfig_requested{false};
    std::atomic<bool> stop_thread{false};

    std::atomic<uint32_t> idle_timeout_ms{15000};
    std::atomic<uint32_t> preferred_buffer_frames{128};
    std::atomic<double> active_sample_rate{48000.0};
    std::chrono::steady_clock::time_point last_wake_time_{};

    mutable std::mutex info_mutex;
    AudioDeviceInfo device_info{};

    // Pure C render callback: NO Obj-C, NO ARC, NO allocations, NO locks.
    static OSStatus render_callback(void* inRefCon,
                                    AudioUnitRenderActionFlags* ioActionFlags,
                                    const AudioTimeStamp* /*inTimeStamp*/,
                                    UInt32 /*inBusNumber*/,
                                    UInt32 inNumberFrames,
                                    AudioBufferList* ioData) noexcept {
        auto* self = static_cast<Impl*>(inRefCon);
        if (!self || !ioData || ioData->mNumberBuffers == 0 || inNumberFrames == 0) {
            return noErr;
        }
        if (!self->hooks.render) {
            for (UInt32 b = 0; b < ioData->mNumberBuffers; ++b) {
                if (ioData->mBuffers[b].mData) {
                    std::memset(ioData->mBuffers[b].mData, 0, ioData->mBuffers[b].mDataByteSize);
                }
            }
            if (ioActionFlags) {
                *ioActionFlags |= kAudioUnitRenderAction_OutputIsSilence;
            }
            return noErr;
        }

        if (ioData->mNumberBuffers >= 2 &&
            ioData->mBuffers[0].mData &&
            ioData->mBuffers[1].mData) {
            auto* out_l = static_cast<float*>(ioData->mBuffers[0].mData);
            auto* out_r = static_cast<float*>(ioData->mBuffers[1].mData);
            self->hooks.render(self->hooks.context, out_l, out_r, inNumberFrames);
            return noErr;
        }

        // Mono or interleaved fallback
        if (inNumberFrames <= self->scratch_l.size() && ioData->mBuffers[0].mData) {
            self->hooks.render(self->hooks.context,
                               self->scratch_l.data(),
                               self->scratch_r.data(),
                               inNumberFrames);
            auto* dst = static_cast<float*>(ioData->mBuffers[0].mData);
            const UInt32 ch = ioData->mBuffers[0].mNumberChannels;
            if (ch == 1) {
                for (UInt32 i = 0; i < inNumberFrames; ++i) {
                    dst[i] = 0.5f * (self->scratch_l[i] + self->scratch_r[i]);
                }
            } else if (ch >= 2) {
                for (UInt32 i = 0; i < inNumberFrames; ++i) {
                    dst[i * ch] = self->scratch_l[i];
                    dst[i * ch + 1] = self->scratch_r[i];
                    for (UInt32 c = 2; c < ch; ++c) {
                        dst[i * ch + c] = 0.0f;
                    }
                }
            }
        }
        return noErr;
    }

    void signal_pipe() noexcept {
        if (wake_pipe[1] >= 0) {
            const char byte = 1;
            const ssize_t r = ::write(wake_pipe[1], &byte, 1);
            (void)r;
        }
    }

    void drain_pipe() noexcept {
        if (wake_pipe[0] < 0) {
            return;
        }
        char buf[64];
        while (::read(wake_pipe[0], buf, sizeof(buf)) > 0) {
        }
    }

    void detach_device_listeners() {
        if (watched_device == kAudioObjectUnknown) {
            return;
        }
        if (device_rate_block) {
            const AudioObjectPropertyAddress rate_addr{
                kAudioDevicePropertyNominalSampleRate,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            (void)AudioObjectRemovePropertyListenerBlock(
                watched_device, &rate_addr, hal_queue, device_rate_block);
            device_rate_block = nil;
        }
        if (device_alive_block) {
            const AudioObjectPropertyAddress alive_addr{
                kAudioDevicePropertyDeviceIsAlive,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            (void)AudioObjectRemovePropertyListenerBlock(
                watched_device, &alive_addr, hal_queue, device_alive_block);
            device_alive_block = nil;
        }
        if (device_source_block) {
            const AudioObjectPropertyAddress src_addr{
                kAudioDevicePropertyDataSource,
                kAudioDevicePropertyScopeOutput,
                kAudioObjectPropertyElementMain,
            };
            (void)AudioObjectRemovePropertyListenerBlock(
                watched_device, &src_addr, hal_queue, device_source_block);
            device_source_block = nil;
        }
        watched_device = kAudioObjectUnknown;
    }

    void attach_device_listeners(AudioObjectID dev) {
        detach_device_listeners();
        if (dev == kAudioObjectUnknown || !hal_queue) {
            return;
        }
        watched_device = dev;

        Impl* raw = this;
        device_rate_block = ^(UInt32 /*inNumberAddresses*/,
                              const AudioObjectPropertyAddress* /*inAddresses*/) {
            raw->reconfig_requested.store(true, std::memory_order_release);
            raw->signal_pipe();
        };
        device_alive_block = ^(UInt32 /*inNumberAddresses*/,
                               const AudioObjectPropertyAddress* /*inAddresses*/) {
            raw->reconfig_requested.store(true, std::memory_order_release);
            raw->signal_pipe();
        };
        device_source_block = ^(UInt32 /*inNumberAddresses*/,
                                const AudioObjectPropertyAddress* /*inAddresses*/) {
            raw->reconfig_requested.store(true, std::memory_order_release);
            raw->signal_pipe();
        };

        const AudioObjectPropertyAddress rate_addr{
            kAudioDevicePropertyNominalSampleRate,
            kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain,
        };
        (void)AudioObjectAddPropertyListenerBlock(
            dev, &rate_addr, hal_queue, device_rate_block);

        const AudioObjectPropertyAddress alive_addr{
            kAudioDevicePropertyDeviceIsAlive,
            kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain,
        };
        (void)AudioObjectAddPropertyListenerBlock(
            dev, &alive_addr, hal_queue, device_alive_block);

        const AudioObjectPropertyAddress src_addr{
            kAudioDevicePropertyDataSource,
            kAudioDevicePropertyScopeOutput,
            kAudioObjectPropertyElementMain,
        };
        (void)AudioObjectAddPropertyListenerBlock(
            dev, &src_addr, hal_queue, device_source_block);
    }

    bool configure_audio_unit(std::string& err) {
        const AudioObjectID dev = query_default_output_device();
        try_apply_preferred_buffer_frames(
            dev, preferred_buffer_frames.load(std::memory_order_relaxed));

        const double sr = query_device_sample_rate(dev);
        const std::string dev_name = query_device_name(dev);
        const std::string dev_uid = query_device_uid(dev, dev_name);
        const uint32_t buf_frames = query_device_buffer_frames(dev);
        const bool is_speaker = query_is_builtin_speaker(dev);

        AudioComponentDescription desc{};
        desc.componentType = kAudioUnitType_Output;
        desc.componentSubType = kAudioUnitSubType_DefaultOutput;
        desc.componentManufacturer = kAudioUnitManufacturer_Apple;

        AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
        if (!comp) {
            err = "CoreAudio DefaultOutput component not found";
            return false;
        }

        AudioUnitHandle next_unit;
        OSStatus st = AudioComponentInstanceNew(comp, next_unit.out_ptr());
        if (st != noErr || !next_unit) {
            err = "AudioComponentInstanceNew failed with status " + std::to_string(st);
            return false;
        }

        UInt32 max_frames = kMaxScratchFrames;
        (void)AudioUnitSetProperty(next_unit.get(),
                                   kAudioUnitProperty_MaximumFramesPerSlice,
                                   kAudioUnitScope_Global,
                                   0,
                                   &max_frames,
                                   sizeof(max_frames));

        AudioStreamBasicDescription asbd{};
        asbd.mSampleRate = sr;
        asbd.mFormatID = kAudioFormatLinearPCM;
        asbd.mFormatFlags = kAudioFormatFlagIsFloat |
                            kAudioFormatFlagIsPacked |
                            kAudioFormatFlagIsNonInterleaved;
        asbd.mFramesPerPacket = 1;
        asbd.mChannelsPerFrame = 2;
        asbd.mBitsPerChannel = 32;
        asbd.mBytesPerFrame = sizeof(float);
        asbd.mBytesPerPacket = sizeof(float);

        st = AudioUnitSetProperty(next_unit.get(),
                                  kAudioUnitProperty_StreamFormat,
                                  kAudioUnitScope_Input,
                                  0,
                                  &asbd,
                                  sizeof(asbd));
        if (st != noErr) {
            err = "AudioUnitSetProperty(StreamFormat) failed with status " + std::to_string(st);
            return false;
        }

        AURenderCallbackStruct cb{};
        cb.inputProc = &Impl::render_callback;
        cb.inputProcRefCon = this;
        st = AudioUnitSetProperty(next_unit.get(),
                                  kAudioUnitProperty_SetRenderCallback,
                                  kAudioUnitScope_Input,
                                  0,
                                  &cb,
                                  sizeof(cb));
        if (st != noErr) {
            err = "AudioUnitSetProperty(SetRenderCallback) failed with status " + std::to_string(st);
            return false;
        }

        st = AudioUnitInitialize(next_unit.get());
        if (st != noErr) {
            err = "AudioUnitInitialize failed with status " + std::to_string(st);
            return false;
        }

        unit.reset();
        unit = std::move(next_unit);

        active_sample_rate.store(sr, std::memory_order_release);
        if (hooks.on_sample_rate) {
            hooks.on_sample_rate(hooks.context, sr);
        }

        AudioDeviceInfo dev_snapshot{};
        {
            std::lock_guard<std::mutex> lock(info_mutex);
            device_info.name = dev_name;
            device_info.uid = dev_uid;
            device_info.sample_rate = sr;
            device_info.buffer_frames = buf_frames;
            device_info.active = running.load(std::memory_order_relaxed);
            device_info.is_builtin_speaker = is_speaker;
            dev_snapshot = device_info;
        }

        if (hooks.on_device_changed) {
            hooks.on_device_changed(hooks.context, dev_snapshot);
        }

        if (hal_queue) {
            Impl* raw = this;
            dispatch_async(hal_queue, ^{
                raw->attach_device_listeners(dev);
            });
        }
        return true;
    }

    void start_unit() {
        if (!unit || running.load(std::memory_order_relaxed)) {
            return;
        }
        if (hooks.reset_silent_frames) {
            hooks.reset_silent_frames(hooks.context);
        }
        const OSStatus st = AudioOutputUnitStart(unit.get());
        if (st == noErr) {
            last_wake_time_ = std::chrono::steady_clock::now();
            running.store(true, std::memory_order_release);
            std::lock_guard<std::mutex> lock(info_mutex);
            device_info.active = true;
        } else {
            std::cerr << "AudioOutputUnitStart failed with status " << st << '\n';
        }
    }

    void stop_unit() {
        if (!unit || !running.load(std::memory_order_relaxed)) {
            return;
        }
        (void)AudioOutputUnitStop(unit.get());
        running.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(info_mutex);
        device_info.active = false;
    }

    void reconfigure_unit() {
        const bool was_running = running.load(std::memory_order_relaxed);
        stop_unit();
        std::string err;
        if (configure_audio_unit(err) && was_running) {
            start_unit();
        }
    }

    void lifecycle_loop() {
        while (!stop_thread.load(std::memory_order_acquire)) {
            drain_pipe();

            if (reconfig_requested.exchange(false, std::memory_order_acq_rel)) {
                reconfigure_unit();
            }

            if (sleep_requested.exchange(false, std::memory_order_acq_rel)) {
                wake_requested.store(false, std::memory_order_release);
                stop_unit();
            }

            bool woke_this_pass = false;
            if (wake_requested.exchange(false, std::memory_order_acq_rel)) {
                last_wake_time_ = std::chrono::steady_clock::now();
                woke_this_pass = true;
                if (!running.load(std::memory_order_relaxed)) {
                    start_unit();
                }
            }

            if (!woke_this_pass && running.load(std::memory_order_relaxed)) {
                const uint32_t idle_ms = idle_timeout_ms.load(std::memory_order_relaxed);
                const auto elapsed = std::chrono::steady_clock::now() - last_wake_time_;
                if (idle_ms > 0 && hooks.silent_frames &&
                    elapsed >= std::chrono::milliseconds(idle_ms)) {
                    const double sr = active_sample_rate.load(std::memory_order_relaxed);
                    const uint64_t threshold_frames = static_cast<uint64_t>(
                        (sr * static_cast<double>(idle_ms)) / 1000.0);
                    const uint64_t silent = hooks.silent_frames(hooks.context);
                    if (silent >= threshold_frames &&
                        !wake_requested.load(std::memory_order_acquire)) {
                        running.store(false, std::memory_order_release);
                        if (wake_requested.load(std::memory_order_acquire)) {
                            running.store(true, std::memory_order_release);
                        } else {
                            (void)AudioOutputUnitStop(unit.get());
                            {
                                std::lock_guard<std::mutex> lock(info_mutex);
                                device_info.active = false;
                            }
                            if (wake_requested.exchange(false, std::memory_order_acq_rel)) {
                                start_unit();
                            }
                        }
                    }
                }
            }

            struct pollfd pfd{};
            pfd.fd = wake_pipe[0];
            pfd.events = POLLIN;
            const int timeout_ms = running.load(std::memory_order_relaxed) ? 200 : 1000;
            (void)::poll(&pfd, 1, timeout_ms);
        }

        stop_unit();
    }
};

MacOSAudioBackend::MacOSAudioBackend() : impl_(std::make_unique<Impl>()) {
    impl_->scratch_l.assign(kMaxScratchFrames, 0.0f);
    impl_->scratch_r.assign(kMaxScratchFrames, 0.0f);
}

MacOSAudioBackend::~MacOSAudioBackend() {
    shutdown();
}

bool MacOSAudioBackend::initialize(const AudioRenderHooks& hooks,
                                   uint32_t preferred_buffer_frames,
                                   uint32_t idle_timeout_ms,
                                   std::string& err) {
    if (impl_->initialized.load(std::memory_order_acquire)) {
        return true;
    }
    impl_->hooks = hooks;
    impl_->preferred_buffer_frames.store(preferred_buffer_frames, std::memory_order_relaxed);
    impl_->idle_timeout_ms.store(idle_timeout_ms, std::memory_order_relaxed);

    if (::pipe(impl_->wake_pipe) != 0) {
        err = std::string("pipe() failed: ") + std::strerror(errno);
        return false;
    }
    set_nonblocking_cloexec(impl_->wake_pipe[0]);
    set_nonblocking_cloexec(impl_->wake_pipe[1]);

    impl_->hal_queue = dispatch_queue_create("com.kcenon.typewriterd.hal", DISPATCH_QUEUE_SERIAL);

    if (!impl_->configure_audio_unit(err)) {
        shutdown();
        return false;
    }

    Impl* raw = impl_.get();
    impl_->default_dev_block = ^(UInt32 /*inNumberAddresses*/,
                                 const AudioObjectPropertyAddress* /*inAddresses*/) {
        raw->reconfig_requested.store(true, std::memory_order_release);
        raw->signal_pipe();
    };
    const AudioObjectPropertyAddress default_dev_addr{
        kAudioHardwarePropertyDefaultOutputDevice,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
    (void)AudioObjectAddPropertyListenerBlock(
        kAudioObjectSystemObject,
        &default_dev_addr,
        impl_->hal_queue,
        impl_->default_dev_block);

    impl_->stop_thread.store(false, std::memory_order_release);
    impl_->lifecycle_thread = std::thread([raw]() { raw->lifecycle_loop(); });
    impl_->initialized.store(true, std::memory_order_release);
    return true;
}

void MacOSAudioBackend::request_wake() noexcept {
    if (!impl_) {
        return;
    }
    impl_->wake_requested.store(true, std::memory_order_release);
    if (!impl_->running.load(std::memory_order_acquire)) {
        impl_->signal_pipe();
    }
}

void MacOSAudioBackend::sleep_now() {
    if (!impl_ || !impl_->initialized.load(std::memory_order_acquire)) {
        return;
    }
    impl_->sleep_requested.store(true, std::memory_order_release);
    impl_->signal_pipe();
}

void MacOSAudioBackend::shutdown() {
    if (!impl_) {
        return;
    }

    if (impl_->hal_queue) {
        if (impl_->default_dev_block) {
            const AudioObjectPropertyAddress default_dev_addr{
                kAudioHardwarePropertyDefaultOutputDevice,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
            };
            (void)AudioObjectRemovePropertyListenerBlock(
                kAudioObjectSystemObject,
                &default_dev_addr,
                impl_->hal_queue,
                impl_->default_dev_block);
            impl_->default_dev_block = nil;
        }
        Impl* raw = impl_.get();
        dispatch_sync(impl_->hal_queue, ^{
            raw->detach_device_listeners();
        });
    }

    impl_->stop_thread.store(true, std::memory_order_release);
    impl_->signal_pipe();
    if (impl_->lifecycle_thread.joinable()) {
        impl_->lifecycle_thread.join();
    }

    impl_->unit.reset();
    impl_->hal_queue = nil;

    for (int& fd : impl_->wake_pipe) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
    impl_->initialized.store(false, std::memory_order_release);
    impl_->running.store(false, std::memory_order_release);
}

bool MacOSAudioBackend::is_running() const noexcept {
    return impl_ && impl_->running.load(std::memory_order_acquire);
}

AudioDeviceInfo MacOSAudioBackend::current_device() const {
    if (!impl_) {
        return {};
    }
    std::lock_guard<std::mutex> lock(impl_->info_mutex);
    AudioDeviceInfo copy = impl_->device_info;
    copy.active = impl_->running.load(std::memory_order_relaxed);
    return copy;
}

void MacOSAudioBackend::set_idle_timeout_ms(uint32_t idle_timeout_ms) noexcept {
    if (impl_) {
        impl_->idle_timeout_ms.store(idle_timeout_ms, std::memory_order_relaxed);
    }
}

void MacOSAudioBackend::set_preferred_buffer_frames(uint32_t frames) noexcept {
    if (impl_) {
        impl_->preferred_buffer_frames.store(frames, std::memory_order_relaxed);
        impl_->reconfig_requested.store(true, std::memory_order_release);
        impl_->signal_pipe();
    }
}

}  // namespace typewriter::macos
