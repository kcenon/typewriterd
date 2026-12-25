#pragma once

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <utility>

namespace typewriter::macos {

template <typename T>
class CFRef {
public:
    CFRef() = default;
    explicit CFRef(T ref, bool retain = false) noexcept : ref_(ref) {
        if (ref_ && retain) {
            CFRetain(ref_);
        }
    }
    ~CFRef() { reset(); }

    CFRef(const CFRef&) = delete;
    CFRef& operator=(const CFRef&) = delete;

    CFRef(CFRef&& other) noexcept : ref_(std::exchange(other.ref_, nullptr)) {}
    CFRef& operator=(CFRef&& other) noexcept {
        if (this != &other) {
            reset(std::exchange(other.ref_, nullptr));
        }
        return *this;
    }

    void reset(T next = nullptr, bool retain = false) noexcept {
        if (ref_) {
            CFRelease(ref_);
        }
        ref_ = next;
        if (ref_ && retain) {
            CFRetain(ref_);
        }
    }

    [[nodiscard]] T get() const noexcept { return ref_; }
    [[nodiscard]] T* out_ptr() noexcept {
        reset();
        return &ref_;
    }
    [[nodiscard]] explicit operator bool() const noexcept { return ref_ != nullptr; }

private:
    T ref_ = nullptr;
};

class AudioUnitHandle {
public:
    AudioUnitHandle() = default;
    ~AudioUnitHandle() { reset(); }

    AudioUnitHandle(const AudioUnitHandle&) = delete;
    AudioUnitHandle& operator=(const AudioUnitHandle&) = delete;

    AudioUnitHandle(AudioUnitHandle&& other) noexcept
        : unit_(std::exchange(other.unit_, nullptr)) {}
    AudioUnitHandle& operator=(AudioUnitHandle&& other) noexcept {
        if (this != &other) {
            reset(std::exchange(other.unit_, nullptr));
        }
        return *this;
    }

    void reset(AudioUnit next = nullptr) noexcept {
        if (unit_) {
            AudioUnitUninitialize(unit_);
            AudioComponentInstanceDispose(unit_);
        }
        unit_ = next;
    }

    [[nodiscard]] AudioUnit get() const noexcept { return unit_; }
    [[nodiscard]] AudioUnit* out_ptr() noexcept {
        reset();
        return &unit_;
    }
    [[nodiscard]] explicit operator bool() const noexcept { return unit_ != nullptr; }

private:
    AudioUnit unit_ = nullptr;
};

}  // namespace typewriter::macos
