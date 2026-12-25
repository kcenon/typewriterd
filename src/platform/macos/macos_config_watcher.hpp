#pragma once

#include <filesystem>
#include <functional>
#include <memory>

namespace typewriter::macos {

class MacOSConfigWatcher {
public:
    using ChangeCallback = std::function<void()>;

    MacOSConfigWatcher();
    ~MacOSConfigWatcher();

    MacOSConfigWatcher(const MacOSConfigWatcher&) = delete;
    MacOSConfigWatcher& operator=(const MacOSConfigWatcher&) = delete;

    void start(const std::filesystem::path& config_path, ChangeCallback on_changed);
    void stop();

    // Suppress reloads caused by the daemon's own config writes for a brief window.
    void suppress_next_change();

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
