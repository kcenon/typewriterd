#pragma once

#include "typewriter/platform/i_power_monitor.hpp"

#include <memory>

namespace typewriter::win {

class WindowsPowerMonitor final : public IPowerMonitor {
public:
    WindowsPowerMonitor();
    ~WindowsPowerMonitor() override;

    WindowsPowerMonitor(const WindowsPowerMonitor&) = delete;
    WindowsPowerMonitor& operator=(const WindowsPowerMonitor&) = delete;

    void start(Callback on_will_sleep, Callback on_did_wake) override;
    void stop() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace typewriter::win
