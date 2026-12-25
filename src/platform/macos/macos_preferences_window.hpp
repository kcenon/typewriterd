#pragma once

#include "typewriter/core/config.hpp"
#include "typewriter/core/session_stats.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace typewriter::macos {

struct PreferencesSnapshot {
    std::string version;
    Config cfg{};
    std::vector<std::string> available_packs;
    std::string active_app;
    std::string current_device_name;
    std::string current_device_uid;
    std::vector<std::pair<std::string, std::string>> running_apps;
    SessionStatsSnapshot stats{};
};

struct PreferencesCallbacks {
    std::function<void(const Config& next_cfg, bool save_to_disk)> apply_config;
    std::function<void()> open_packs_folder;
    std::function<void()> preview_pack;
    std::function<bool(const std::filesystem::path& src_dir,
                       std::string& out_pack,
                       std::string& err)> import_pack_dir;
    std::function<void()> check_updates;
    std::function<void()> reload_config;
    std::function<SessionStatsSnapshot()> get_stats;
    std::function<void()> reset_stats;
};

class MacOSPreferencesWindow {
public:
    MacOSPreferencesWindow();
    ~MacOSPreferencesWindow();

    MacOSPreferencesWindow(const MacOSPreferencesWindow&) = delete;
    MacOSPreferencesWindow& operator=(const MacOSPreferencesWindow&) = delete;

    void show(const PreferencesSnapshot& snapshot, PreferencesCallbacks callbacks);
    void close();

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

void check_for_updates_async(const std::string& current_version);

}  // namespace typewriter::macos
