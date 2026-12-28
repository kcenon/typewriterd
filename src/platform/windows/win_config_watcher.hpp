#pragma once

#include "typewriter/platform/i_config_watcher.hpp"

#include <filesystem>
#include <memory>

namespace typewriter::win {

class WindowsConfigWatcher final : public IConfigWatcher {
public:
    WindowsConfigWatcher();
    ~WindowsConfigWatcher() override;

    WindowsConfigWatcher(const WindowsConfigWatcher&) = delete;
    WindowsConfigWatcher& operator=(const WindowsConfigWatcher&) = delete;

    void start(const std::filesystem::path& config_path, ChangeCallback on_changed) override;
    void stop() override;
    void suppress_next_change() override;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::win
