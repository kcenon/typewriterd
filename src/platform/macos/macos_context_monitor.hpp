#pragma once

#include "typewriter/platform/i_context_monitor.hpp"

#include <memory>
#include <string>

namespace typewriter::macos {

class MacOSContextMonitor final : public IContextMonitor {
public:
    MacOSContextMonitor();
    ~MacOSContextMonitor() override;

    MacOSContextMonitor(const MacOSContextMonitor&) = delete;
    MacOSContextMonitor& operator=(const MacOSContextMonitor&) = delete;

    void start(AppChangedCallback on_app_changed,
               MicChangedCallback on_mic_changed,
               MediaChangedCallback on_media_changed = {},
               ElevatedChangedCallback on_elevated_changed = {}) override;
    void stop() override;

    [[nodiscard]] std::string active_bundle_id() const;
    [[nodiscard]] std::string active_app_id() const override { return active_bundle_id(); }
    [[nodiscard]] bool is_mic_active() const noexcept override;
    [[nodiscard]] bool is_media_active() const noexcept override;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
