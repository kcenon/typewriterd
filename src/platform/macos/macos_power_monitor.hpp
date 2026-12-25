#pragma once

#include "typewriter/platform/i_power_monitor.hpp"

#include <memory>

namespace typewriter::macos {

class MacOSPowerMonitor final : public IPowerMonitor {
public:
    MacOSPowerMonitor();
    ~MacOSPowerMonitor() override;

    MacOSPowerMonitor(const MacOSPowerMonitor&) = delete;
    MacOSPowerMonitor& operator=(const MacOSPowerMonitor&) = delete;

    void start(Callback on_will_sleep, Callback on_did_wake) override;
    void stop() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
