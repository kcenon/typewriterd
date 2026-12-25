#pragma once

#include "typewriter/core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

namespace typewriter {

struct Config {
    float volume = 0.80f;
    std::string pack_name = "builtin";
    std::string packs_dir;
    bool enabled = true;
    bool key_up_enabled = true;
    float key_up_gain = 0.35f;
    bool auto_repeat_enabled = true;
    float auto_repeat_gain = 0.85f;
    float max_repeat_hz = 35.0f;
    float stereo_pan_strength = 0.50f;
    MarginBellMode margin_bell_mode = MarginBellMode::AtColumn;
    uint32_t margin_bell_column = 72;
    uint32_t idle_timeout_ms = 5000;
    uint32_t preferred_buffer_frames = 128;
};

void clamp_config(Config& cfg) noexcept;

[[nodiscard]] std::filesystem::path default_config_path();
[[nodiscard]] std::filesystem::path default_packs_dir();

[[nodiscard]] bool load_config_file(const std::filesystem::path& path,
                                      Config& out,
                                      std::string& err);

[[nodiscard]] bool save_config_file(const std::filesystem::path& path,
                                      const Config& cfg,
                                      std::string& err);

}  // namespace typewriter
