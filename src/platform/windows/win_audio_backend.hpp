#pragma once

#include "typewriter/platform/i_audio_backend.hpp"

#include <memory>

namespace typewriter::win {

class WindowsAudioBackend final : public IAudioBackend {
public:
    WindowsAudioBackend();
    ~WindowsAudioBackend() override;

    WindowsAudioBackend(const WindowsAudioBackend&) = delete;
    WindowsAudioBackend& operator=(const WindowsAudioBackend&) = delete;

    [[nodiscard]] bool initialize(const AudioRenderHooks& hooks,
                                  uint32_t preferred_buffer_frames,
                                  uint32_t idle_timeout_ms,
                                  std::string& err) override;

    void request_wake() noexcept override;
    void sleep_now() override;
    void shutdown() override;

    [[nodiscard]] bool is_running() const noexcept override;
    [[nodiscard]] AudioDeviceInfo current_device() const override;

    void set_idle_timeout_ms(uint32_t idle_timeout_ms) noexcept override;
    void set_preferred_buffer_frames(uint32_t frames) noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace typewriter::win
