#pragma once

#include "typewriter/core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace typewriter {

[[nodiscard]] constexpr std::string_view default_toggle_hotkey() noexcept {
#ifdef _WIN32
    return "ctrl+opt+shift+m";
#else
    return "ctrl+opt+cmd+m";
#endif
}

struct DeviceAudioProfile {
    float volume = 0.80f;
    float room_resonance = 0.15f;
    bool low_cut_enabled = false;
    std::string pack_name;
    float pitch_semitones = 0.0f;
    float tone_tilt = 0.0f;
};

struct Config {
    float volume = 0.80f;
    std::string pack_name = "buckling";
    std::string packs_dir;
    bool enabled = true;
    bool key_up_enabled = true;
    float key_up_gain = 0.80f;
    bool auto_repeat_enabled = true;
    float auto_repeat_gain = 0.85f;
    float max_repeat_hz = 35.0f;
    float stereo_pan_strength = 0.50f;
    float velocity_dynamics = 0.25f;
    float room_resonance = 0.15f;
    float pitch_semitones = 0.0f;
    float tone_tilt = 0.0f;
    bool low_cut_enabled = false;
    bool media_boost_enabled = true;
    float media_boost_db = 12.0f;
    bool normalize_packs = true;
    bool mute_on_builtin_speaker = false;
    bool mute_on_mic_active = false;
    bool toggle_hotkey_enabled = true;
    std::string toggle_hotkey = std::string(default_toggle_hotkey());
    std::string next_pack_hotkey;
    bool remember_device_profiles = true;
    bool show_session_stats = true;
    MarginBellMode margin_bell_mode = MarginBellMode::Off;
    uint32_t margin_bell_column = 72;
    uint32_t idle_timeout_ms = 15000;
    uint32_t preferred_buffer_frames = 128;
    std::map<std::string, std::string> app_rules;
    std::map<std::string, DeviceAudioProfile> device_profiles;
    std::vector<std::string> favorite_packs;
};

void clamp_config(Config& cfg) noexcept;

// Resolves exact bundle ID match first, then longest prefix* wildcard match.
[[nodiscard]] bool evaluate_app_rule(const std::map<std::string, std::string>& rules,
                                     std::string_view bundle_id,
                                     std::string& out_value);

[[nodiscard]] std::filesystem::path default_config_path();
[[nodiscard]] std::filesystem::path default_packs_dir();

[[nodiscard]] bool load_config_file(const std::filesystem::path& path,
                                      Config& out,
                                      std::string& err);

[[nodiscard]] bool save_config_file(const std::filesystem::path& path,
                                      const Config& cfg,
                                      std::string& err);

}  // namespace typewriter
