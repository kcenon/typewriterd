#pragma once

#include "typewriter/platform/i_config_watcher.hpp"

#include <filesystem>
#include <memory>

namespace typewriter::macos {

class MacOSConfigWatcher final : public IConfigWatcher {
public:
    MacOSConfigWatcher();
    ~MacOSConfigWatcher() override;

    MacOSConfigWatcher(const MacOSConfigWatcher&) = delete;
    MacOSConfigWatcher& operator=(const MacOSConfigWatcher&) = delete;

    void start(const std::filesystem::path& config_path, ChangeCallback on_changed) override;
    void stop() override;

    void suppress_next_change() override;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
