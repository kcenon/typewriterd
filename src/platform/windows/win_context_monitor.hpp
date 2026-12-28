#pragma once

#include "typewriter/platform/i_context_monitor.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace typewriter::win {

// Enumerates visible top-level GUI applications as {DisplayTitle, ExeOrAppId}.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> enumerate_running_windows_apps();

class WindowsContextMonitor final : public IContextMonitor {
public:
    WindowsContextMonitor();
    ~WindowsContextMonitor() override;

    WindowsContextMonitor(const WindowsContextMonitor&) = delete;
    WindowsContextMonitor& operator=(const WindowsContextMonitor&) = delete;

    void start(AppChangedCallback on_app_changed,
               MicChangedCallback on_mic_changed,
               MediaChangedCallback on_media_changed = {},
               ElevatedChangedCallback on_elevated_changed = {}) override;
    void stop() override;

    [[nodiscard]] std::string active_app_id() const override;
    [[nodiscard]] bool is_mic_active() const noexcept override;
    [[nodiscard]] bool is_media_active() const noexcept override;
    [[nodiscard]] bool is_elevated_window_blocked() const noexcept override;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::win
