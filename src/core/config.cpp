#include "typewriter/core/config.hpp"

#include "typewriter/core/hotkey.hpp"
#include "typewriter/core/json.hpp"
#include "typewriter/core/path_utils.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace typewriter {
namespace {

bool ascii_iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool ascii_istarts_with(std::string_view text, std::string_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    return ascii_iequals(text.substr(0, prefix.size()), prefix);
}

#ifdef _WIN32
std::filesystem::path windows_roaming_config_root() {
    wchar_t* appdata_env = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&appdata_env, &len, L"APPDATA") == 0 && appdata_env != nullptr) {
        std::filesystem::path p(appdata_env);
        std::free(appdata_env);
        if (!p.empty()) {
            return p / "typewriterd";
        }
    }
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &known)) && known) {
        std::filesystem::path p(known);
        CoTaskMemFree(known);
        if (!p.empty()) {
            return p / "typewriterd";
        }
    }
    wchar_t* profile_env = nullptr;
    if (_wdupenv_s(&profile_env, &len, L"USERPROFILE") == 0 && profile_env != nullptr) {
        std::filesystem::path p(profile_env);
        std::free(profile_env);
        if (!p.empty()) {
            return p / "AppData" / "Roaming" / "typewriterd";
        }
    }
    return std::filesystem::temp_directory_path() / "typewriterd";
}
#else
std::filesystem::path home_dir() {
    if (const char* home = std::getenv("HOME"); home && *home) {
        return path_from_utf8(home);
    }
    return std::filesystem::temp_directory_path();
}
#endif

}  // namespace

void clamp_config(Config& cfg) noexcept {
    cfg.volume = std::clamp(cfg.volume, 0.0f, 1.0f);
    cfg.key_up_gain = std::clamp(cfg.key_up_gain, 0.0f, 1.5f);
    cfg.auto_repeat_gain = std::clamp(cfg.auto_repeat_gain, 0.0f, 1.5f);
    cfg.max_repeat_hz = std::clamp(cfg.max_repeat_hz, 1.0f, 100.0f);
    cfg.stereo_pan_strength = std::clamp(cfg.stereo_pan_strength, 0.0f, 1.0f);
    cfg.velocity_dynamics = std::clamp(cfg.velocity_dynamics, 0.0f, 1.0f);
    cfg.room_resonance = std::clamp(cfg.room_resonance, 0.0f, 1.0f);
    cfg.pitch_semitones = std::clamp(cfg.pitch_semitones, -6.0f, 6.0f);
    cfg.tone_tilt = std::clamp(cfg.tone_tilt, -1.0f, 1.0f);
    cfg.media_boost_db = std::clamp(cfg.media_boost_db, 0.0f, 24.0f);
    cfg.margin_bell_column = std::clamp(cfg.margin_bell_column, 1u, 240u);
    cfg.idle_timeout_ms = std::clamp(cfg.idle_timeout_ms, 0u, 300000u);
    cfg.preferred_buffer_frames = std::clamp(cfg.preferred_buffer_frames, 32u, 2048u);
    if (cfg.pack_name.empty()) {
        cfg.pack_name = "buckling";
    }
    if (cfg.packs_dir.empty()) {
        cfg.packs_dir = path_to_utf8(default_packs_dir());
    }

    HotkeySpec parsed_toggle{};
    if (!parse_hotkey(cfg.toggle_hotkey, parsed_toggle) || parsed_toggle.empty()) {
        cfg.toggle_hotkey =
            cfg.toggle_hotkey_enabled ? std::string(default_toggle_hotkey()) : std::string();
    } else {
        cfg.toggle_hotkey = format_hotkey(parsed_toggle);
    }

    HotkeySpec parsed_next{};
    if (!parse_hotkey(cfg.next_pack_hotkey, parsed_next) || parsed_next.empty()) {
        cfg.next_pack_hotkey.clear();
    } else {
        cfg.next_pack_hotkey = format_hotkey(parsed_next);
    }

    for (auto it = cfg.device_profiles.begin(); it != cfg.device_profiles.end();) {
        if (it->first.empty()) {
            it = cfg.device_profiles.erase(it);
        } else {
            it->second.volume = std::clamp(it->second.volume, 0.0f, 1.0f);
            it->second.room_resonance = std::clamp(it->second.room_resonance, 0.0f, 1.0f);
            it->second.pitch_semitones = std::clamp(it->second.pitch_semitones, -6.0f, 6.0f);
            it->second.tone_tilt = std::clamp(it->second.tone_tilt, -1.0f, 1.0f);
            ++it;
        }
    }

    std::vector<std::string> dedup_favs;
    dedup_favs.reserve(cfg.favorite_packs.size());
    for (const auto& fav : cfg.favorite_packs) {
        if (!fav.empty() &&
            std::find(dedup_favs.begin(), dedup_favs.end(), fav) == dedup_favs.end()) {
            dedup_favs.push_back(fav);
        }
    }
    cfg.favorite_packs = std::move(dedup_favs);
}

bool evaluate_app_rule(const std::map<std::string, std::string>& rules,
                       std::string_view bundle_id,
                       std::string& out_value) {
    out_value.clear();
    if (bundle_id.empty() || rules.empty()) {
        return false;
    }

    const std::string exact_key(bundle_id);
    if (const auto it = rules.find(exact_key); it != rules.end() && !it->second.empty()) {
        out_value = it->second;
        return true;
    }

    for (const auto& [pattern, value] : rules) {
        if (!pattern.empty() && !value.empty() && pattern.back() != '*' &&
            ascii_iequals(pattern, bundle_id)) {
            out_value = value;
            return true;
        }
    }

    size_t best_prefix_len = 0;
    const std::string* best_val = nullptr;
    for (const auto& [pattern, value] : rules) {
        if (pattern.empty() || value.empty() || pattern.back() != '*') {
            continue;
        }
        const std::string_view prefix(pattern.data(), pattern.size() - 1);
        if (prefix.empty()) {
            continue;
        }
        if (bundle_id.starts_with(prefix) && prefix.size() > best_prefix_len) {
            best_prefix_len = prefix.size();
            best_val = &value;
        }
    }

    if (!best_val) {
        for (const auto& [pattern, value] : rules) {
            if (pattern.empty() || value.empty() || pattern.back() != '*') {
                continue;
            }
            const std::string_view prefix(pattern.data(), pattern.size() - 1);
            if (prefix.empty()) {
                continue;
            }
            if (ascii_istarts_with(bundle_id, prefix) && prefix.size() > best_prefix_len) {
                best_prefix_len = prefix.size();
                best_val = &value;
            }
        }
    }

    if (best_val) {
        out_value = *best_val;
        return true;
    }
    return false;
}

std::filesystem::path default_config_path() {
#ifdef _WIN32
    return windows_roaming_config_root() / "config.json";
#else
    return home_dir() / ".config" / "typewriterd" / "config.json";
#endif
}

std::filesystem::path default_packs_dir() {
#ifdef _WIN32
    return windows_roaming_config_root() / "packs";
#else
    return home_dir() / ".config" / "typewriterd" / "packs";
#endif
}

bool load_config_file(const std::filesystem::path& path,
                      Config& out,
                      std::string& err) {
    out = Config{};
    out.packs_dir = path_to_utf8(default_packs_dir());

    std::ifstream in;
#ifdef _WIN32
    for (int attempt = 0; attempt < 3; ++attempt) {
        in.open(path);
        if (in.is_open()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
#else
    in.open(path);
#endif
    if (!in.is_open()) {
        err = "cannot open config file: " + path_to_utf8(path);
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();

    JsonValue root;
    if (!JsonValue::parse(ss.str(), root, err)) {
        return false;
    }
    if (!root.is_object()) {
        err = "config root must be a JSON object";
        return false;
    }

    auto read_num = [&](std::string_view key, auto& target) {
        if (const auto* v = root.find(key); v && v->as_number()) {
            using TargetT = std::decay_t<decltype(target)>;
            target = static_cast<TargetT>(*v->as_number());
        }
    };
    auto read_bool = [&](std::string_view key, bool& target) {
        if (const auto* v = root.find(key); v && v->as_bool()) {
            target = *v->as_bool();
        }
    };
    auto read_str = [&](std::string_view key, std::string& target) {
        if (const auto* v = root.find(key); v && v->as_string()) {
            target = *v->as_string();
        }
    };

    read_num("volume", out.volume);
    read_str("pack_name", out.pack_name);
    read_str("packs_dir", out.packs_dir);
    read_bool("enabled", out.enabled);
    read_bool("key_up_enabled", out.key_up_enabled);
    read_num("key_up_gain", out.key_up_gain);
    read_bool("auto_repeat_enabled", out.auto_repeat_enabled);
    read_num("auto_repeat_gain", out.auto_repeat_gain);
    read_num("max_repeat_hz", out.max_repeat_hz);
    read_num("stereo_pan_strength", out.stereo_pan_strength);
    read_num("velocity_dynamics", out.velocity_dynamics);
    read_num("room_resonance", out.room_resonance);
    read_num("pitch_semitones", out.pitch_semitones);
    read_num("tone_tilt", out.tone_tilt);
    read_bool("low_cut_enabled", out.low_cut_enabled);
    read_bool("media_boost_enabled", out.media_boost_enabled);
    read_num("media_boost_db", out.media_boost_db);
    read_bool("normalize_packs", out.normalize_packs);
    read_bool("mute_on_builtin_speaker", out.mute_on_builtin_speaker);
    read_bool("mute_on_mic_active", out.mute_on_mic_active);
    read_bool("toggle_hotkey_enabled", out.toggle_hotkey_enabled);
    read_str("toggle_hotkey", out.toggle_hotkey);
    read_str("next_pack_hotkey", out.next_pack_hotkey);
    read_bool("remember_device_profiles", out.remember_device_profiles);
    read_bool("show_session_stats", out.show_session_stats);
    read_num("margin_bell_column", out.margin_bell_column);
    read_num("idle_timeout_ms", out.idle_timeout_ms);
    read_num("preferred_buffer_frames", out.preferred_buffer_frames);

    if (const auto* rules_val = root.find("app_rules"); rules_val && rules_val->as_object()) {
        for (const auto& [k, v] : *rules_val->as_object()) {
            if (!k.empty() && v.as_string() && !v.as_string()->empty()) {
                out.app_rules[k] = *v.as_string();
            }
        }
    }

    if (const auto* profs_val = root.find("device_profiles"); profs_val && profs_val->as_object()) {
        for (const auto& [uid, v] : *profs_val->as_object()) {
            const auto* po = v.as_object();
            if (uid.empty() || !po) {
                continue;
            }
            DeviceAudioProfile prof{};
            if (const auto it = po->find("volume"); it != po->end() && it->second.as_number()) {
                prof.volume = static_cast<float>(*it->second.as_number());
            }
            if (const auto it = po->find("room_resonance"); it != po->end() && it->second.as_number()) {
                prof.room_resonance = static_cast<float>(*it->second.as_number());
            }
            if (const auto it = po->find("low_cut_enabled"); it != po->end() && it->second.as_bool()) {
                prof.low_cut_enabled = *it->second.as_bool();
            }
            if (const auto it = po->find("pack_name"); it != po->end() && it->second.as_string()) {
                prof.pack_name = *it->second.as_string();
            }
            if (const auto it = po->find("pitch_semitones"); it != po->end() && it->second.as_number()) {
                prof.pitch_semitones = static_cast<float>(*it->second.as_number());
            }
            if (const auto it = po->find("tone_tilt"); it != po->end() && it->second.as_number()) {
                prof.tone_tilt = static_cast<float>(*it->second.as_number());
            }
            out.device_profiles[uid] = prof;
        }
    }

    if (const auto* favs_val = root.find("favorite_packs"); favs_val && favs_val->as_array()) {
        for (const auto& item : *favs_val->as_array()) {
            if (item.as_string() && !item.as_string()->empty()) {
                out.favorite_packs.push_back(*item.as_string());
            }
        }
    }

    if (const auto* v = root.find("margin_bell_mode"); v && v->as_string()) {
        MarginBellMode mode = out.margin_bell_mode;
        if (!parse_margin_bell_mode(*v->as_string(), mode)) {
            err = "invalid margin_bell_mode: " + *v->as_string();
            return false;
        }
        out.margin_bell_mode = mode;
    }

    clamp_config(out);
    return true;
}

bool save_config_file(const std::filesystem::path& path,
                      const Config& cfg,
                      std::string& err) {
    Config normalized = cfg;
    clamp_config(normalized);

    std::error_code ec;
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            err = "failed to create config directory: " + ec.message();
            return false;
        }
    }

    JsonValue::Object obj;
    obj.emplace("volume", static_cast<double>(normalized.volume));
    obj.emplace("pack_name", normalized.pack_name);
    obj.emplace("packs_dir", normalized.packs_dir);
    obj.emplace("enabled", normalized.enabled);
    obj.emplace("key_up_enabled", normalized.key_up_enabled);
    obj.emplace("key_up_gain", static_cast<double>(normalized.key_up_gain));
    obj.emplace("auto_repeat_enabled", normalized.auto_repeat_enabled);
    obj.emplace("auto_repeat_gain", static_cast<double>(normalized.auto_repeat_gain));
    obj.emplace("max_repeat_hz", static_cast<double>(normalized.max_repeat_hz));
    obj.emplace("stereo_pan_strength", static_cast<double>(normalized.stereo_pan_strength));
    obj.emplace("velocity_dynamics", static_cast<double>(normalized.velocity_dynamics));
    obj.emplace("room_resonance", static_cast<double>(normalized.room_resonance));
    obj.emplace("pitch_semitones", static_cast<double>(normalized.pitch_semitones));
    obj.emplace("tone_tilt", static_cast<double>(normalized.tone_tilt));
    obj.emplace("low_cut_enabled", normalized.low_cut_enabled);
    obj.emplace("media_boost_enabled", normalized.media_boost_enabled);
    obj.emplace("media_boost_db", static_cast<double>(normalized.media_boost_db));
    obj.emplace("normalize_packs", normalized.normalize_packs);
    obj.emplace("mute_on_builtin_speaker", normalized.mute_on_builtin_speaker);
    obj.emplace("mute_on_mic_active", normalized.mute_on_mic_active);
    obj.emplace("toggle_hotkey_enabled", normalized.toggle_hotkey_enabled);
    obj.emplace("toggle_hotkey", normalized.toggle_hotkey);
    obj.emplace("next_pack_hotkey", normalized.next_pack_hotkey);
    obj.emplace("remember_device_profiles", normalized.remember_device_profiles);
    obj.emplace("show_session_stats", normalized.show_session_stats);
    obj.emplace("margin_bell_mode", std::string(to_string(normalized.margin_bell_mode)));
    obj.emplace("margin_bell_column", normalized.margin_bell_column);
    obj.emplace("idle_timeout_ms", normalized.idle_timeout_ms);
    obj.emplace("preferred_buffer_frames", normalized.preferred_buffer_frames);

    JsonValue::Object rules_obj;
    for (const auto& [k, v] : normalized.app_rules) {
        if (!k.empty() && !v.empty()) {
            rules_obj.emplace(k, v);
        }
    }
    obj.emplace("app_rules", JsonValue(std::move(rules_obj)));

    JsonValue::Object profs_obj;
    for (const auto& [uid, prof] : normalized.device_profiles) {
        if (uid.empty()) {
            continue;
        }
        JsonValue::Object p_obj;
        p_obj.emplace("volume", static_cast<double>(prof.volume));
        p_obj.emplace("room_resonance", static_cast<double>(prof.room_resonance));
        p_obj.emplace("low_cut_enabled", prof.low_cut_enabled);
        if (!prof.pack_name.empty()) {
            p_obj.emplace("pack_name", prof.pack_name);
        }
        p_obj.emplace("pitch_semitones", static_cast<double>(prof.pitch_semitones));
        p_obj.emplace("tone_tilt", static_cast<double>(prof.tone_tilt));
        profs_obj.emplace(uid, JsonValue(std::move(p_obj)));
    }
    obj.emplace("device_profiles", JsonValue(std::move(profs_obj)));

    JsonValue::Array favs_arr;
    for (const auto& fav : normalized.favorite_packs) {
        if (!fav.empty()) {
            favs_arr.emplace_back(fav);
        }
    }
    obj.emplace("favorite_packs", JsonValue(std::move(favs_arr)));

    std::filesystem::path tmp_path = path;
    tmp_path += ".tmp";
    {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            err = "cannot write config file: " + path_to_utf8(path);
            return false;
        }
        out << JsonValue(std::move(obj)).dump(true) << '\n';
        out.flush();
        if (!out.good()) {
            err = "failed writing config file: " + path_to_utf8(path);
            out.close();
            std::filesystem::remove(tmp_path, ec);
            return false;
        }
    }

#ifdef _WIN32
    if (!MoveFileExW(tmp_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(tmp_path, ec);
        err = "failed replacing config file: " + path_to_utf8(path);
        return false;
    }
#else
    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        err = "failed replacing config file: " + path_to_utf8(path);
        return false;
    }
#endif
    return true;
}

}  // namespace typewriter
