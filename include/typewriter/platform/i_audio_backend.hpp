#pragma once

#include "typewriter/core/types.hpp"

#include <cstdint>
#include <string>

namespace typewriter {

struct AudioRenderHooks {
    void* context = nullptr;
    void (*render)(void* context, float* out_l, float* out_r, uint32_t frames) noexcept = nullptr;
    uint64_t (*silent_frames)(void* context) noexcept = nullptr;
    void (*reset_silent_frames)(void* context) noexcept = nullptr;
    void (*on_sample_rate)(void* context, double sample_rate) noexcept = nullptr;
    void (*on_device_changed)(void* context, const AudioDeviceInfo& info) = nullptr;
};

class IAudioBackend {
public:
    virtual ~IAudioBackend() = default;

    [[nodiscard]] virtual bool initialize(const AudioRenderHooks& hooks,
                                          uint32_t preferred_buffer_frames,
                                          uint32_t idle_timeout_ms,
                                          std::string& err) = 0;

    // Non-blocking wake signal safe to call from high-priority input callback.
    virtual void request_wake() noexcept = 0;
    virtual void sleep_now() = 0;
    virtual void shutdown() = 0;

    [[nodiscard]] virtual bool is_running() const noexcept = 0;
    [[nodiscard]] virtual AudioDeviceInfo current_device() const = 0;

    virtual void set_idle_timeout_ms(uint32_t idle_timeout_ms) noexcept = 0;
    virtual void set_preferred_buffer_frames(uint32_t frames) noexcept = 0;
};

}  // namespace typewriter
