#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace typewriter::macos {

struct StatusBarSnapshot {
    std::string version;
    bool enabled = true;
    bool paused = false;
    int volume_pct = 80;
    std::string active_pack;
    std::vector<std::string> available_packs;
    bool cg_granted = false;
    bool hid_granted = false;
    bool secure_input = false;
};

struct StatusBarActions {
    std::function<StatusBarSnapshot()> get_snapshot;
    std::function<void()> toggle_pause;
    std::function<void(int)> set_volume_pct;
    std::function<void(const std::string&)> select_pack;
    std::function<void(const std::string&)> test_key;
    std::function<void()> reload_config;
    std::function<void()> quit_app;
};

class MacOSStatusBar {
public:
    MacOSStatusBar();
    ~MacOSStatusBar();

    MacOSStatusBar(const MacOSStatusBar&) = delete;
    MacOSStatusBar& operator=(const MacOSStatusBar&) = delete;

    void start(StatusBarActions actions);
    void refresh();
    void stop();

    struct Impl;

private:
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
