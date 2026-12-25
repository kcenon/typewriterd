#pragma once

#include <functional>
#include <memory>
#include <string>

namespace typewriter::macos {

class MacOSContextMonitor {
public:
    using AppChangedCallback = std::function<void(const std::string& bundle_id)>;
    using MicChangedCallback = std::function<void(bool mic_active)>;

    MacOSContextMonitor();
    ~MacOSContextMonitor();

    MacOSContextMonitor(const MacOSContextMonitor&) = delete;
    MacOSContextMonitor& operator=(const MacOSContextMonitor&) = delete;

    void start(AppChangedCallback on_app_changed, MicChangedCallback on_mic_changed);
    void stop();

    [[nodiscard]] std::string active_bundle_id() const;
    [[nodiscard]] bool is_mic_active() const noexcept;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
