#pragma once

#include <functional>
#include <string>

namespace typewriter {

class IContextMonitor {
public:
    using AppChangedCallback = std::function<void(const std::string& app_id)>;
    using MicChangedCallback = std::function<void(bool mic_active)>;
    using MediaChangedCallback = std::function<void(bool media_active)>;
    using ElevatedChangedCallback = std::function<void(bool elevated_blocked)>;

    virtual ~IContextMonitor() = default;

    virtual void start(AppChangedCallback on_app_changed,
                       MicChangedCallback on_mic_changed,
                       MediaChangedCallback on_media_changed = {},
                       ElevatedChangedCallback on_elevated_changed = {}) = 0;
    virtual void stop() = 0;

    [[nodiscard]] virtual std::string active_app_id() const = 0;
    [[nodiscard]] virtual bool is_mic_active() const noexcept = 0;
    [[nodiscard]] virtual bool is_media_active() const noexcept = 0;
    [[nodiscard]] virtual bool is_elevated_window_blocked() const noexcept { return false; }
};

}  // namespace typewriter
