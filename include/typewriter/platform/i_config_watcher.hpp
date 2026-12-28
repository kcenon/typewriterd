#pragma once

#include <filesystem>
#include <functional>

namespace typewriter {

class IConfigWatcher {
public:
    using ChangeCallback = std::function<void()>;

    virtual ~IConfigWatcher() = default;

    virtual void start(const std::filesystem::path& config_path, ChangeCallback on_changed) = 0;
    virtual void stop() = 0;

    // Suppress reloads caused by the daemon's own config writes for a brief window.
    virtual void suppress_next_change() = 0;
};

}  // namespace typewriter
