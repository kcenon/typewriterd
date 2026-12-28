#include "typewriter/audio/pack_importer.hpp"
#include "typewriter/core/config.hpp"
#include "typewriter/core/json.hpp"
#include "typewriter/core/path_utils.hpp"
#include "typewriter/ipc/control_protocol.hpp"
#include "typewriter/platform/i_audio_decoder.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

void print_help() {
    std::cout << "typewriterctl " << TYPEWRITERD_VERSION << "\n"
              << "Usage: typewriterctl [--socket <path>] [--json] <command> [args...]\n\n"
              << "Commands:\n"
              << "  status               Show daemon state, audio device, permissions, and stats\n"
              << "  pause                Pause typewriter audio output\n"
              << "  resume               Resume typewriter audio output\n"
              << "  toggle               Toggle paused/active state\n"
              << "  volume <0-100>       Set master volume percentage\n"
              << "  pack <name>          Switch pack (use 'packs' to list all built-in and custom packs)\n"
              << "  packs                List available built-in and custom packs\n"
              << "  stats [--reset]      Show or reset in-memory session typing stats\n"
              << "  set <key> <value>    Update config field live (pitch_semitones, tone_tilt, favorite_packs, ...)\n"
              << "  import-pack <dir> [--name <pack>] [--packs-dir <dir>]\n"
              << "                       Import a Mechvibes v1/v2 or Bucklespring directory into sound packs\n"
              << "  reload               Reload config.json and active sound pack\n"
              << "  test [category]      Trigger synthetic sound (preview, normal, space, return, bell, ...)\n"
              << "  shutdown             Stop the running daemon cleanly\n";
}

void print_human_status(const typewriter::JsonValue& resp) {
    const auto str_field = [&](std::string_view k) -> std::string {
        if (const auto* v = resp.find(k); v && v->as_string()) return *v->as_string();
        return "-";
    };
    const auto bool_field = [&](const typewriter::JsonValue* obj, std::string_view k) -> bool {
        if (obj) {
            if (const auto* v = obj->find(k); v && v->as_bool()) return *v->as_bool();
        }
        return false;
    };
    const auto num_field = [&](const typewriter::JsonValue* obj, std::string_view k) -> double {
        if (obj) {
            if (const auto* v = obj->find(k); v && v->as_number()) return *v->as_number();
        }
        return 0.0;
    };

    const bool paused = bool_field(&resp, "paused");
    const bool enabled = bool_field(&resp, "enabled");
    const bool eff_muted = bool_field(&resp, "effective_muted");
    const std::string mute_reason = str_field("auto_mute_reason");
    const auto* audio = resp.find("audio_device");
    const auto* perms = resp.find("permissions");
    const auto* stats = resp.find("stats");

    std::string state_text = "active";
    if (!enabled) {
        state_text = "disabled";
    } else if (paused) {
        state_text = "paused";
    } else if (eff_muted && mute_reason != "none" && mute_reason != "-") {
        state_text = "auto-muted:" + mute_reason;
    }

    const std::string default_pack = str_field("pack");
    const std::string eff_pack = str_field("effective_pack");
    const bool boost_en = bool_field(&resp, "media_boost_enabled");
    const bool boost_active = bool_field(&resp, "media_boost_active");
    const int boost_db = static_cast<int>(num_field(&resp, "media_boost_db"));

    std::cout << "typewriterd " << str_field("version")
              << " [" << state_text << "]\n"
              << "  volume:       " << static_cast<int>(num_field(&resp, "volume")) << "%\n"
              << "  pack:         " << default_pack;
    if (eff_pack != "-" && eff_pack != default_pack) {
        std::cout << " (active: " << eff_pack << ")";
    }
    std::cout << "\n  audio:        "
              << (audio && audio->find("name") && audio->find("name")->as_string()
                      ? *audio->find("name")->as_string()
                      : "-")
              << " (" << static_cast<int>(num_field(audio, "sample_rate")) << " Hz, "
              << static_cast<int>(num_field(audio, "buffer_frames")) << " frames, "
              << (bool_field(&resp, "audio_running") ? "running" : "idle")
              << (bool_field(&resp, "builtin_speaker") ? ", speaker" : "")
              << (bool_field(audio, "hogged") ? ", hogged" : "") << ")\n"
              << "  context:      mic=" << (bool_field(&resp, "mic_active") ? "active" : "idle")
              << " media=" << (bool_field(&resp, "media_active") ? "playing" : "idle")
              << " app=" << str_field("active_app")
              << " auto_mute(speaker=" << (bool_field(&resp, "mute_on_builtin_speaker") ? "on" : "off")
              << ",mic=" << (bool_field(&resp, "mute_on_mic_active") ? "on" : "off") << ")\n"
              << "  realism:      velocity=" << num_field(&resp, "velocity_dynamics")
              << " room_resonance=" << num_field(&resp, "room_resonance")
              << " pitch=" << num_field(&resp, "pitch_semitones") << "st"
              << " tone=" << num_field(&resp, "tone_tilt")
              << " low_cut=" << (bool_field(&resp, "low_cut_enabled") ? "on" : "off")
              << " media_boost=" << (boost_en
                                         ? ("on(+" + std::to_string(boost_db) + "dB" +
                                            (boost_active ? ",ACTIVE" : "") + ")")
                                         : "off")
              << " profiles=" << (bool_field(&resp, "remember_device_profiles") ? "on" : "off")
              << " normalize=" << (bool_field(&resp, "normalize_packs") ? "on" : "off") << "\n";
    if (const auto* favs = resp.find("favorite_packs");
        favs && favs->as_array() && !favs->as_array()->empty()) {
        std::cout << "  favorites:   ";
        for (size_t i = 0; i < favs->as_array()->size(); ++i) {
            if (const auto* s = (*favs->as_array())[i].as_string()) {
                std::cout << (i == 0 ? " " : ", ") << *s;
            }
        }
        std::cout << '\n';
    }
    std::cout << "  hotkeys:      toggle=" << str_field("toggle_hotkey")
              << " next_pack=" << str_field("next_pack_hotkey") << "\n"
              << "  permissions:  CG=" << (bool_field(perms, "cg_listen_access") ? "granted" : "missing")
              << " HID=" << (bool_field(perms, "hid_listen_access") ? "granted" : "missing")
              << " SecureInput=" << (bool_field(&resp, "secure_input") ? "ACTIVE" : "inactive")
              << (bool_field(&resp, "elevated_window") ? " Elevated=BLOCKED" : "") << "\n"
              << "  stats:        events=" << static_cast<uint64_t>(num_field(stats, "events_received"))
              << " deduped=" << static_cast<uint64_t>(num_field(stats, "events_deduped"))
              << " triggers=" << static_cast<uint64_t>(num_field(stats, "triggers_emitted"))
              << " dropped=" << static_cast<uint64_t>(num_field(stats, "triggers_dropped"))
              << " stolen=" << static_cast<uint64_t>(num_field(stats, "voices_stolen"))
              << " timeouts=" << static_cast<uint64_t>(num_field(stats, "tap_timeouts")) << "\n";
}

int handle_import_pack(const std::vector<std::string_view>& pos, bool json_output) {
    if (pos.size() < 2) {
        std::cerr << "Usage: typewriterctl import-pack <source-dir> [--name <pack>] [--packs-dir <dir>]\n";
        return 2;
    }
    const std::filesystem::path src_dir = typewriter::path_from_utf8(pos[1]);
    std::string target_name;
    std::filesystem::path dest_packs_dir = typewriter::default_packs_dir();

    for (size_t i = 2; i < pos.size(); ++i) {
        if (pos[i] == "--name" && i + 1 < pos.size()) {
            target_name = std::string(pos[++i]);
        } else if (pos[i] == "--packs-dir" && i + 1 < pos.size()) {
            dest_packs_dir = typewriter::path_from_utf8(pos[++i]);
        } else {
            std::cerr << "Unknown option for import-pack: " << pos[i] << '\n';
            return 2;
        }
    }

    typewriter::ImportedPackSummary summary{};
    std::string err;
    const bool ok = typewriter::import_external_pack(
        src_dir,
        dest_packs_dir,
        target_name,
        [](const std::filesystem::path& p,
           double sr,
           typewriter::SampleBuffer& out,
           std::string& dec_err) {
            return typewriter::decode_platform_audio_file(p, sr, out, dec_err);
        },
        summary,
        err);

    if (json_output) {
        typewriter::JsonValue::Object out;
        out.emplace("ok", ok);
        if (ok) {
            out.emplace("pack", summary.pack_name);
            out.emplace("format", summary.format);
            out.emplace("samples_written", static_cast<uint64_t>(summary.samples_written));
            out.emplace("dest_dir", typewriter::path_to_utf8(dest_packs_dir / summary.pack_name));
        } else {
            out.emplace("error", err);
        }
        std::cout << typewriter::JsonValue(std::move(out)).dump(false) << '\n';
        return ok ? 0 : 1;
    }

    if (!ok) {
        std::cerr << "Import failed: " << err << '\n';
        return 1;
    }
    std::cout << "Imported pack '" << summary.pack_name << "' (" << summary.format
              << ", " << summary.samples_written << " samples) -> "
              << typewriter::path_to_utf8(dest_packs_dir / summary.pack_name) << '\n'
              << "Activate with: typewriterctl pack " << summary.pack_name << '\n';
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    std::vector<std::string> utf8_args;
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        utf8_args.reserve(static_cast<size_t>(wargc));
        for (int i = 0; i < wargc; ++i) {
            const int needed = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string s(needed > 1 ? static_cast<size_t>(needed - 1) : 0u, '\0');
            if (needed > 1) {
                WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, s.data(), needed, nullptr, nullptr);
            }
            utf8_args.push_back(std::move(s));
        }
        LocalFree(wargv);
    } else
#endif
    {
        utf8_args.reserve(static_cast<size_t>(argc));
        for (int i = 0; i < argc; ++i) {
            utf8_args.emplace_back(argv[i]);
        }
    }

    std::filesystem::path socket_path = typewriter::ipc::default_socket_path();
    bool json_output = false;
    std::vector<std::string_view> pos;

    for (size_t i = 1; i < utf8_args.size(); ++i) {
        const std::string_view arg(utf8_args[i]);
        if (pos.empty() && arg == "--version") {
            std::cout << "typewriterctl " << TYPEWRITERD_VERSION << '\n';
            return 0;
        }
        if (pos.empty() && (arg == "--help" || arg == "-h")) {
            print_help();
            return 0;
        }
        if (arg == "--json") {
            json_output = true;
            continue;
        }
        if (pos.empty() && arg == "--socket") {
            if (i + 1 >= utf8_args.size()) {
                std::cerr << "Error: --socket requires a path\n";
                return 2;
            }
            socket_path = typewriter::path_from_utf8(utf8_args[++i]);
            continue;
        }
        pos.push_back(arg);
    }

    if (pos.empty()) {
        print_help();
        return 2;
    }

    const std::string_view cmd = pos[0];
    if (cmd == "import-pack") {
        return handle_import_pack(pos, json_output);
    }

    typewriter::JsonValue::Object req;
    req.emplace("cmd", std::string(cmd == "packs" ? "status" : cmd));

    if (cmd == "volume") {
        if (pos.size() < 2) {
            std::cerr << "Usage: typewriterctl volume <0-100>\n";
            return 2;
        }
        try {
            const int vol = std::stoi(std::string(pos[1]));
            req.emplace("value", vol);
        } catch (...) {
            std::cerr << "Invalid volume value: " << pos[1] << '\n';
            return 2;
        }
    } else if (cmd == "pack") {
        if (pos.size() < 2) {
            std::cerr << "Usage: typewriterctl pack <name|builtin>\n";
            return 2;
        }
        req.emplace("name", std::string(pos[1]));
    } else if (cmd == "set") {
        if (pos.size() < 3) {
            std::cerr << "Usage: typewriterctl set <key> <value>\n";
            return 2;
        }
        req.emplace("key", std::string(pos[1]));
        req.emplace("value", std::string(pos[2]));
    } else if (cmd == "stats") {
        if (pos.size() >= 2 && pos[1] == "--reset") {
            req.emplace("reset", true);
        }
    } else if (cmd == "test") {
        req.emplace("category", pos.size() >= 2 ? std::string(pos[1]) : std::string("normal"));
    } else if (cmd != "status" && cmd != "packs" && cmd != "pause" &&
               cmd != "resume" && cmd != "toggle" && cmd != "reload" &&
               cmd != "shutdown") {
        std::cerr << "Unknown command: " << cmd << '\n';
        print_help();
        return 2;
    }

    typewriter::JsonValue resp;
    std::string err;
    if (!typewriter::ipc::ControlClient::send_request(
            socket_path, typewriter::JsonValue(std::move(req)), resp, err)) {
        std::cerr << "Error: " << err << '\n';
        return 1;
    }

    const bool ok = resp.find("ok") && resp.find("ok")->as_bool() && *resp.find("ok")->as_bool();
    if (json_output) {
        std::cout << resp.dump(false) << '\n';
        return ok ? 0 : 1;
    }

    if (!ok) {
        const auto* e = resp.find("error");
        std::cerr << "Command failed: "
                  << ((e && e->as_string()) ? *e->as_string() : "unknown error") << '\n';
        return 1;
    }

    if (cmd == "status") {
        print_human_status(resp);
    } else if (cmd == "stats") {
        const auto num_or_zero = [&](std::string_view k) -> double {
            const auto* v = resp.find(k);
            return (v && v->as_number()) ? *v->as_number() : 0.0;
        };
        std::cout << "session keystrokes: "
                  << static_cast<uint64_t>(num_or_zero("total_keystrokes")) << '\n'
                  << "current wpm (60s):  " << num_or_zero("current_wpm") << '\n'
                  << "peak wpm:           " << num_or_zero("peak_wpm") << '\n';
        if (const auto* pc = resp.find("pack_counts"); pc && pc->as_object() && !pc->as_object()->empty()) {
            std::cout << "pack usage:";
            for (const auto& [k, v] : *pc->as_object()) {
                if (v.as_number()) {
                    std::cout << ' ' << k << '=' << static_cast<uint64_t>(*v.as_number());
                }
            }
            std::cout << '\n';
        }
    } else if (cmd == "packs") {
        const auto* eff = resp.find("effective_pack");
        const std::string active = (eff && eff->as_string()) ? *eff->as_string() : "";
        if (const auto* arr_val = resp.find("available_packs"); arr_val && arr_val->as_array()) {
            for (const auto& item : *arr_val->as_array()) {
                if (const auto* name = item.as_string()) {
                    std::cout << (*name == active ? "* " : "  ") << *name << '\n';
                }
            }
        }
    } else if (const auto* msg = resp.find("message"); msg && msg->as_string()) {
        std::cout << *msg->as_string() << '\n';
    } else {
        std::cout << cmd << ": ok\n";
    }
    return 0;
}
