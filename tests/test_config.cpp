#include "test_framework.hpp"
#include "typewriter/core/config.hpp"
#include "typewriter/core/json.hpp"
#include "typewriter/core/path_utils.hpp"

#include <cmath>
#include <filesystem>

TEST_CASE("JsonValue parse and dump round-trip") {
    const std::string raw =
        R"({"flag":true,"empty":null,"num":42.5,"text":"hello\n\"world\"\u0041","arr":[1,"two",false]})";
    typewriter::JsonValue val;
    std::string err;
    REQUIRE(typewriter::JsonValue::parse(raw, val, err));
    REQUIRE(val.is_object());
    REQUIRE(*val.find("flag")->as_bool() == true);
    REQUIRE(val.find("empty")->is_null());
    REQUIRE(std::abs(*val.find("num")->as_number() - 42.5) < 1e-9);
    REQUIRE(*val.find("text")->as_string() == "hello\n\"world\"A");
    REQUIRE(val.find("arr")->as_array()->size() == 3);

    typewriter::JsonValue reparsed;
    REQUIRE(typewriter::JsonValue::parse(val.dump(true), reparsed, err));
    REQUIRE(*reparsed.find("text")->as_string() == "hello\n\"world\"A");

    typewriter::JsonValue bad;
    REQUIRE(!typewriter::JsonValue::parse("{bad", bad, err));
}

TEST_CASE("Config save load and clamping") {
    const std::filesystem::path cfg_path =
        std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_config.json";
    std::error_code ec;
    std::filesystem::remove(cfg_path, ec);

    typewriter::Config defaults;
    REQUIRE(defaults.pack_name == "buckling");
    REQUIRE(std::abs(defaults.key_up_gain - 0.80f) < 1e-6f);
    REQUIRE(std::abs(defaults.pitch_semitones - 0.0f) < 1e-6f);
    REQUIRE(std::abs(defaults.tone_tilt - 0.0f) < 1e-6f);
    REQUIRE(defaults.favorite_packs.empty());
    REQUIRE(defaults.media_boost_enabled == true);
    REQUIRE(std::abs(defaults.media_boost_db - 12.0f) < 1e-6f);
    REQUIRE(defaults.margin_bell_mode == typewriter::MarginBellMode::Off);

    typewriter::Config cfg;
    cfg.volume = 3.5f;  // should clamp to 1.0
    cfg.pack_name = "vintage";
    cfg.velocity_dynamics = 2.0f;  // clamps to 1.0
    cfg.room_resonance = -0.5f;    // clamps to 0.0
    cfg.pitch_semitones = 12.0f;   // clamps to 6.0
    cfg.tone_tilt = -2.0f;         // clamps to -1.0
    cfg.favorite_packs = {"buckling", "", "topre-pbt", "buckling", "eg-oreo"};
    cfg.normalize_packs = false;
    cfg.media_boost_enabled = false;
    cfg.media_boost_db = 40.0f;    // clamps to 24.0
    cfg.mute_on_builtin_speaker = true;
    cfg.mute_on_mic_active = true;
    cfg.toggle_hotkey_enabled = false;
    cfg.toggle_hotkey = "Ctrl + Shift + K";
    cfg.next_pack_hotkey = "Opt+Cmd+N";
    cfg.low_cut_enabled = true;
    cfg.remember_device_profiles = false;
    cfg.show_session_stats = false;
    cfg.device_profiles["BuiltinSpeakerUID"] =
        typewriter::DeviceAudioProfile{2.0f, -1.0f, true, "silent-tactile", -12.0f, 3.0f};
    cfg.app_rules["us.zoom.xos"] = "mute";
    cfg.app_rules["com.apple.*"] = "topre";
    cfg.app_rules["com.apple.Terminal"] = "buckling";
    cfg.margin_bell_mode = typewriter::MarginBellMode::OnReturn;
    cfg.margin_bell_column = 1000;  // should clamp to 240
    cfg.idle_timeout_ms = 2500;

    std::string err;
    REQUIRE(typewriter::save_config_file(cfg_path, cfg, err));

    typewriter::Config loaded;
    REQUIRE(typewriter::load_config_file(cfg_path, loaded, err));
    REQUIRE(std::abs(loaded.volume - 1.0f) < 1e-6f);
    REQUIRE(loaded.pack_name == "vintage");
    REQUIRE(std::abs(loaded.velocity_dynamics - 1.0f) < 1e-6f);
    REQUIRE(std::abs(loaded.room_resonance - 0.0f) < 1e-6f);
    REQUIRE(std::abs(loaded.pitch_semitones - 6.0f) < 1e-6f);
    REQUIRE(std::abs(loaded.tone_tilt - (-1.0f)) < 1e-6f);
    REQUIRE(loaded.favorite_packs.size() == 3u);
    REQUIRE(loaded.favorite_packs[0] == "buckling");
    REQUIRE(loaded.favorite_packs[1] == "topre-pbt");
    REQUIRE(loaded.favorite_packs[2] == "eg-oreo");
    loaded.pitch_semitones = -15.0f;
    loaded.tone_tilt = 3.0f;
    typewriter::clamp_config(loaded);
    REQUIRE(std::abs(loaded.pitch_semitones - (-6.0f)) < 1e-6f);
    REQUIRE(std::abs(loaded.tone_tilt - 1.0f) < 1e-6f);
    REQUIRE(loaded.normalize_packs == false);
    REQUIRE(loaded.media_boost_enabled == false);
    REQUIRE(std::abs(loaded.media_boost_db - 24.0f) < 1e-6f);
    loaded.media_boost_db = -5.0f;
    typewriter::clamp_config(loaded);
    REQUIRE(std::abs(loaded.media_boost_db - 0.0f) < 1e-6f);
    REQUIRE(loaded.mute_on_builtin_speaker == true);
    REQUIRE(loaded.mute_on_mic_active == true);
    REQUIRE(loaded.toggle_hotkey_enabled == false);
    REQUIRE(loaded.toggle_hotkey == "ctrl+shift+k");
    REQUIRE(loaded.next_pack_hotkey == "opt+cmd+n");
    REQUIRE(loaded.low_cut_enabled == true);
    REQUIRE(loaded.remember_device_profiles == false);
    REQUIRE(loaded.show_session_stats == false);
    REQUIRE(loaded.device_profiles.count("BuiltinSpeakerUID") == 1);
    REQUIRE(std::abs(loaded.device_profiles["BuiltinSpeakerUID"].volume - 1.0f) < 1e-6f);
    REQUIRE(std::abs(loaded.device_profiles["BuiltinSpeakerUID"].room_resonance - 0.0f) < 1e-6f);
    REQUIRE(loaded.device_profiles["BuiltinSpeakerUID"].low_cut_enabled == true);
    REQUIRE(loaded.device_profiles["BuiltinSpeakerUID"].pack_name == "silent-tactile");
    REQUIRE(std::abs(loaded.device_profiles["BuiltinSpeakerUID"].pitch_semitones - (-6.0f)) < 1e-6f);
    REQUIRE(std::abs(loaded.device_profiles["BuiltinSpeakerUID"].tone_tilt - 1.0f) < 1e-6f);
    REQUIRE(loaded.margin_bell_mode == typewriter::MarginBellMode::OnReturn);
    REQUIRE(loaded.margin_bell_column == 240u);
    REQUIRE(loaded.idle_timeout_ms == 2500u);

    std::string match;
    REQUIRE(typewriter::evaluate_app_rule(loaded.app_rules, "us.zoom.xos", match));
    REQUIRE(match == "mute");
    REQUIRE(typewriter::evaluate_app_rule(loaded.app_rules, "com.apple.Terminal", match));
    REQUIRE(match == "buckling");
    REQUIRE(typewriter::evaluate_app_rule(loaded.app_rules, "com.apple.Notes", match));
    REQUIRE(match == "topre");
    REQUIRE(!typewriter::evaluate_app_rule(loaded.app_rules, "org.mozilla.firefox", match));

    // Case-insensitive match fallback for Windows executable names
    loaded.app_rules["Code.exe"] = "topre";
    loaded.app_rules["WindowsTerm*"] = "buckling";
    REQUIRE(typewriter::evaluate_app_rule(loaded.app_rules, "code.exe", match));
    REQUIRE(match == "topre");
    REQUIRE(typewriter::evaluate_app_rule(loaded.app_rules, "windowsterminal.exe", match));
    REQUIRE(match == "buckling");

    std::filesystem::remove(cfg_path, ec);
}

TEST_CASE("Config handles UTF-8 non-ASCII paths safely across code pages") {
    const std::filesystem::path unicode_dir =
        typewriter::path_from_utf8(TYPEWRITERD_TEST_BUILD_DIR) /
        typewriter::path_from_utf8("\uD55C\uAE00_cfg_test");
    const std::filesystem::path cfg_path = unicode_dir / "config.json";
    std::error_code ec;
    std::filesystem::remove_all(unicode_dir, ec);

    typewriter::Config cfg;
    cfg.packs_dir = typewriter::path_to_utf8(unicode_dir / typewriter::path_from_utf8("\uD329"));
    cfg.pack_name = "topre";

    std::string err;
    REQUIRE(typewriter::save_config_file(cfg_path, cfg, err));
    typewriter::Config loaded;
    REQUIRE(typewriter::load_config_file(cfg_path, loaded, err));
    REQUIRE(loaded.pack_name == "topre");
    REQUIRE(loaded.packs_dir == cfg.packs_dir);

    std::filesystem::remove_all(unicode_dir, ec);
}
