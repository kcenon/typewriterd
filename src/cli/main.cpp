#include "typewriter/core/json.hpp"
#include "typewriter/ipc/control_protocol.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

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
              << "  pack <name>          Switch pack (buckling, buckling-dsp, typewriter, or custom)\n"
              << "  reload               Reload config.json and active sound pack\n"
              << "  test [category]      Trigger synthetic sound (normal, space, return, bell, ...)\n"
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
    const auto* audio = resp.find("audio_device");
    const auto* perms = resp.find("permissions");
    const auto* stats = resp.find("stats");

    std::cout << "typewriterd " << str_field("version")
              << " [" << (!enabled ? "disabled" : (paused ? "paused" : "active")) << "]\n"
              << "  volume:       " << static_cast<int>(num_field(&resp, "volume")) << "%\n"
              << "  pack:         " << str_field("pack") << "\n"
              << "  audio:        "
              << (audio && audio->find("name") && audio->find("name")->as_string()
                      ? *audio->find("name")->as_string()
                      : "-")
              << " (" << static_cast<int>(num_field(audio, "sample_rate")) << " Hz, "
              << static_cast<int>(num_field(audio, "buffer_frames")) << " frames, "
              << (bool_field(&resp, "audio_running") ? "running" : "idle") << ")\n"
              << "  permissions:  CG=" << (bool_field(perms, "cg_listen_access") ? "granted" : "missing")
              << " HID=" << (bool_field(perms, "hid_listen_access") ? "granted" : "missing")
              << " SecureInput=" << (bool_field(&resp, "secure_input") ? "ACTIVE" : "inactive") << "\n"
              << "  stats:        events=" << static_cast<uint64_t>(num_field(stats, "events_received"))
              << " deduped=" << static_cast<uint64_t>(num_field(stats, "events_deduped"))
              << " triggers=" << static_cast<uint64_t>(num_field(stats, "triggers_emitted"))
              << " dropped=" << static_cast<uint64_t>(num_field(stats, "triggers_dropped"))
              << " stolen=" << static_cast<uint64_t>(num_field(stats, "voices_stolen"))
              << " timeouts=" << static_cast<uint64_t>(num_field(stats, "tap_timeouts")) << "\n";
}

}  // namespace

int main(int argc, char* argv[]) {
    std::filesystem::path socket_path = typewriter::ipc::default_socket_path();
    bool json_output = false;
    std::vector<std::string_view> pos;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--version") {
            std::cout << "typewriterctl " << TYPEWRITERD_VERSION << '\n';
            return 0;
        }
        if (arg == "--help" || arg == "-h") {
            print_help();
            return 0;
        }
        if (arg == "--json") {
            json_output = true;
            continue;
        }
        if (arg == "--socket") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --socket requires a path\n";
                return 2;
            }
            socket_path = argv[++i];
            continue;
        }
        pos.push_back(arg);
    }

    if (pos.empty()) {
        print_help();
        return 2;
    }

    const std::string_view cmd = pos[0];
    typewriter::JsonValue::Object req;
    req.emplace("cmd", std::string(cmd));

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
    } else if (cmd == "test") {
        req.emplace("category", pos.size() >= 2 ? std::string(pos[1]) : std::string("normal"));
    } else if (cmd != "status" && cmd != "pause" && cmd != "resume" &&
               cmd != "toggle" && cmd != "reload" && cmd != "shutdown") {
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
    } else if (const auto* msg = resp.find("message"); msg && msg->as_string()) {
        std::cout << *msg->as_string() << '\n';
    } else {
        std::cout << cmd << ": ok\n";
    }
    return 0;
}
