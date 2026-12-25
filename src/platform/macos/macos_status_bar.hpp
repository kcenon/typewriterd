#pragma once

#include "typewriter/core/session_stats.hpp"
#include "typewriter/core/types.hpp"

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
    std::string effective_pack;
    std::vector<std::string> available_packs;
    std::vector<std::string> favorite_packs;
    std::string active_app_rule;
    bool active_app_has_exact_rule = false;
    bool cg_granted = false;
    bool hid_granted = false;
    bool secure_input = false;
    AutoMuteReason auto_mute_reason = AutoMuteReason::None;
    std::string active_app;
    std::string device_name;
    bool mute_on_builtin_speaker = false;
    bool mute_on_mic_active = false;
    bool toggle_hotkey_enabled = true;
    std::string toggle_hotkey = "ctrl+opt+cmd+m";
    bool low_cut_enabled = false;
    bool media_active = false;
    bool media_boost_enabled = true;
    float media_boost_db = 12.0f;
    bool audio_hogged = false;
    bool show_session_stats = true;
    SessionStatsSnapshot session_stats{};
    bool is_builtin_speaker = false;
    bool mic_active = false;
};

struct StatusBarActions {
    std::function<StatusBarSnapshot()> get_snapshot;
    std::function<void()> toggle_pause;
    std::function<void(int)> set_volume_pct;
    std::function<void(const std::string&)> select_pack;
    std::function<void()> toggle_favorite_current_pack;
    std::function<void()> toggle_mute_active_app;
    std::function<void()> bind_pack_active_app;
    std::function<void(const std::string&)> test_key;
    std::function<void()> toggle_mute_on_speaker;
    std::function<void()> toggle_mute_on_mic;
    std::function<void()> toggle_hotkey;
    std::function<void()> toggle_low_cut;
    std::function<void()> toggle_media_boost;
    std::function<void()> open_preferences;
    std::function<void()> reload_config;
    std::function<void()> check_updates;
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
