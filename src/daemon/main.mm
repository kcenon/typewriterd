#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#import <dispatch/dispatch.h>

#include "platform/macos/macos_audio_backend.hpp"
#include "platform/macos/macos_audio_decoder.hpp"
#include "platform/macos/macos_input_backend.hpp"
#include "platform/macos/macos_power_monitor.hpp"
#include "platform/macos/macos_status_bar.hpp"
#include "typewriter/audio/polyphonic_mixer.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/audio/wav_loader.hpp"
#include "typewriter/core/config.hpp"
#include "typewriter/core/json.hpp"
#include "typewriter/core/key_router.hpp"
#include "typewriter/core/spsc_ring_buffer.hpp"
#include "typewriter/ipc/control_protocol.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

namespace {

constexpr uint32_t kSyntheticBellId = 0xFFFFFFFFu;

class InstanceLock {
public:
    enum class Status { Acquired, AlreadyLocked, Error };

    ~InstanceLock() {
        release();
    }

    Status acquire(const std::filesystem::path& lock_path, std::string& err) {
        std::error_code ec;
        if (!lock_path.parent_path().empty()) {
            std::filesystem::create_directories(lock_path.parent_path(), ec);
            if (ec) {
                err = "failed creating lock directory: " + ec.message();
                return Status::Error;
            }
        }
        fd_ = ::open(lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (fd_ < 0) {
            err = std::string("failed opening lock file: ") + std::strerror(errno);
            return Status::Error;
        }
        if (::flock(fd_, LOCK_EX | LOCK_NB) != 0) {
            const int saved = errno;
            ::close(fd_);
            fd_ = -1;
            if (saved == EWOULDBLOCK || saved == EAGAIN) {
                return Status::AlreadyLocked;
            }
            err = std::string("flock failed: ") + std::strerror(saved);
            return Status::Error;
        }
        return Status::Acquired;
    }

    void release() noexcept {
        if (fd_ >= 0) {
            (void)::flock(fd_, LOCK_UN);
            ::close(fd_);
            fd_ = -1;
        }
    }

private:
    int fd_ = -1;
};

struct DebugEventRecord {
    typewriter::KeyCategory category;
    typewriter::KeyAction action;
    typewriter::InputSource source;
    float pan;
};

uint64_t steady_now_ns() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

const char* hid_access_to_string(IOHIDAccessType access) noexcept {
    switch (access) {
        case kIOHIDAccessTypeGranted:
            return "granted";
        case kIOHIDAccessTypeDenied:
            return "denied";
        case kIOHIDAccessTypeUnknown:
            return "unknown";
    }
    return "unknown";
}

void print_permissions() {
    const bool cg_listen = CGPreflightListenEventAccess();
    const IOHIDAccessType hid_listen = IOHIDCheckAccess(kIOHIDRequestTypeListenEvent);
    const bool secure_input = IsSecureEventInputEnabled();

    std::cout << "input_monitoring_cg=" << (cg_listen ? "granted" : "not_granted") << '\n'
              << "input_monitoring_hid=" << hid_access_to_string(hid_listen) << '\n'
              << "secure_event_input=" << (secure_input ? "active" : "inactive") << '\n';
}

std::filesystem::path bundled_packs_dir() {
    NSString* res_path = [[NSBundle mainBundle] resourcePath];
    if (!res_path || res_path.length == 0) {
        return {};
    }
    return std::filesystem::path(res_path.UTF8String) / "packs";
}

std::filesystem::path resolve_pack_dir(const std::filesystem::path& user_packs_root,
                                       const std::string& pack_name) {
    std::error_code ec;
    if (!user_packs_root.empty()) {
        const auto user_dir = user_packs_root / pack_name;
        if (std::filesystem::exists(user_dir / "pack.json", ec)) {
            return user_dir;
        }
    }
    const auto bundled_root = bundled_packs_dir();
    if (!bundled_root.empty()) {
        const auto bundled_dir = bundled_root / pack_name;
        if (std::filesystem::exists(bundled_dir / "pack.json", ec)) {
            return bundled_dir;
        }
    }
    return user_packs_root / pack_name;
}

std::unique_ptr<typewriter::SoundBank> load_bank_for_config(
    const typewriter::Config& cfg,
    std::string& err) {
    if (cfg.pack_name == "buckling-dsp") {
        return typewriter::synthesize_builtin_buckling_bank(typewriter::kCanonicalSampleRate);
    }
    if (cfg.pack_name == "typewriter" || cfg.pack_name == "typewriter-dsp") {
        return typewriter::synthesize_builtin_typewriter_bank(typewriter::kCanonicalSampleRate);
    }

    const std::filesystem::path packs_root =
        cfg.packs_dir.empty() ? typewriter::default_packs_dir()
                              : std::filesystem::path(cfg.packs_dir);

    if (cfg.pack_name.empty() || cfg.pack_name == "buckling" || cfg.pack_name == "builtin") {
        const std::filesystem::path buckling_dir = resolve_pack_dir(packs_root, "buckling");
        std::error_code ec;
        if (std::filesystem::exists(buckling_dir / "pack.json", ec)) {
            auto loaded = typewriter::load_sound_pack(
                buckling_dir,
                typewriter::kCanonicalSampleRate,
                [](const std::filesystem::path& p,
                   double sr,
                   typewriter::SampleBuffer& out,
                   std::string& dec_err) {
                    return typewriter::macos::decode_audio_file_macos(p, sr, out, dec_err);
                },
                err);
            if (loaded) {
                return loaded;
            }
            std::cerr << "Warning: failed loading buckling pack (" << err
                      << "); falling back to buckling-dsp\n";
            err.clear();
        }
        return typewriter::synthesize_builtin_buckling_bank(typewriter::kCanonicalSampleRate);
    }

    const std::filesystem::path pack_dir = resolve_pack_dir(packs_root, cfg.pack_name);
    return typewriter::load_sound_pack(
        pack_dir,
        typewriter::kCanonicalSampleRate,
        [](const std::filesystem::path& p,
           double sr,
           typewriter::SampleBuffer& out,
           std::string& dec_err) {
            return typewriter::macos::decode_audio_file_macos(p, sr, out, dec_err);
        },
        err);
}

int run_self_test_audio() {
    typewriter::Config cfg;
    typewriter::clamp_config(cfg);
    cfg.volume = 0.70f;
    cfg.idle_timeout_ms = 600;
    cfg.margin_bell_mode = typewriter::MarginBellMode::Off;

    std::string bank_err;
    auto bank = load_bank_for_config(cfg, bank_err);
    if (!bank) {
        bank = typewriter::synthesize_builtin_buckling_bank();
    }
    const auto* bank_ptr = bank.get();
    typewriter::PolyphonicMixer mixer(std::move(bank), cfg.volume);
    typewriter::KeyRouter router(cfg);

    typewriter::AudioRenderHooks hooks{};
    hooks.context = &mixer;
    hooks.render = [](void* ctx, float* out_l, float* out_r, uint32_t frames) noexcept {
        static_cast<typewriter::PolyphonicMixer*>(ctx)->render(out_l, out_r, frames);
    };
    hooks.silent_frames = [](void* ctx) noexcept -> uint64_t {
        return static_cast<typewriter::PolyphonicMixer*>(ctx)->silent_frames();
    };
    hooks.reset_silent_frames = [](void* ctx) noexcept {
        static_cast<typewriter::PolyphonicMixer*>(ctx)->reset_silent_frames();
    };
    hooks.on_sample_rate = [](void* ctx, double sr) noexcept {
        static_cast<typewriter::PolyphonicMixer*>(ctx)->set_output_sample_rate(sr);
    };

    typewriter::macos::MacOSAudioBackend audio;
    std::string err;
    if (!audio.initialize(hooks, cfg.preferred_buffer_frames, cfg.idle_timeout_ms, err)) {
        std::cerr << "Audio init failed: " << err << '\n';
        return 1;
    }

    const auto dev = audio.current_device();
    std::cout << "device=" << dev.name
              << " sample_rate=" << dev.sample_rate
              << " buffer_frames=" << dev.buffer_frames << '\n';

    uint64_t ts = 1'000'000'000ULL;
    auto run_cycle = [&](int cycle_num) -> bool {
        const uint64_t epoch_before = mixer.render_epoch();
        for (int i = 0; i < 10; ++i) {
            const auto cat = (i == 9) ? typewriter::KeyCategory::Return
                             : (i % 5 == 4) ? typewriter::KeyCategory::Space
                             : typewriter::KeyCategory::NormalKey;
            const typewriter::KeyEvent ev{
                static_cast<uint32_t>(cycle_num * 100 + i),
                cat,
                typewriter::KeyAction::Down,
                typewriter::InputSource::Synthetic,
                ts,
                static_cast<float>((i % 9) - 4) * 0.08f};
            std::array<typewriter::SoundTrigger, 4> trigs{};
            const size_t n = router.route(ev, *bank_ptr, trigs.data(), trigs.size());
            for (size_t k = 0; k < n; ++k) {
                (void)mixer.enqueue(trigs[k]);
            }
            audio.request_wake();
            ts += 35'000'000ULL;
            std::this_thread::sleep_for(std::chrono::milliseconds(35));
        }

        bool woke = false;
        for (int i = 0; i < 15; ++i) {
            if (audio.is_running() && mixer.render_epoch() > epoch_before + 5) {
                woke = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        bool auto_slept = false;
        for (int i = 0; i < 25; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!audio.is_running()) {
                auto_slept = true;
                break;
            }
        }

        std::cout << "cycle=" << cycle_num
                  << " woke=" << (woke ? "true" : "false")
                  << " auto_slept=" << (auto_slept ? "true" : "false")
                  << " epoch_delta=" << (mixer.render_epoch() - epoch_before)
                  << " voices_stolen=" << mixer.voices_stolen()
                  << " dropped=" << mixer.triggers_dropped() << '\n';
        return woke && auto_slept;
    };

    const bool c1 = run_cycle(1);
    const bool c2 = run_cycle(2);

    audio.shutdown();
    if (!c1 || !c2 || mixer.voices_stolen() != 0 || mixer.triggers_dropped() != 0) {
        std::cerr << "Audio self-test failed re-wake or auto-idle verification\n";
        return 1;
    }
    return 0;
}

typewriter::JsonValue make_error_response(const std::string& msg) {
    typewriter::JsonValue::Object obj;
    obj.emplace("ok", false);
    obj.emplace("error", msg);
    return typewriter::JsonValue(std::move(obj));
}

typewriter::JsonValue make_ok_message(const std::string& msg) {
    typewriter::JsonValue::Object obj;
    obj.emplace("ok", true);
    obj.emplace("message", msg);
    return typewriter::JsonValue(std::move(obj));
}

struct DaemonOptions {
    bool check_permissions = false;
    bool self_test_audio = false;
    bool debug_events = false;
    bool foreground = false;
    bool no_input = false;
    bool no_menubar = false;
    bool has_custom_config = false;
    std::filesystem::path config_path = typewriter::default_config_path();
    std::filesystem::path socket_path = typewriter::ipc::default_socket_path();
};

class DaemonRuntime {
public:
    explicit DaemonRuntime(DaemonOptions opts)
        : opts_(std::move(opts)),
          mixer_(nullptr, 0.80f),
          router_(cfg_) {}

    ~DaemonRuntime() {
        shutdown();
    }

    bool start(std::string& err) {
        if (opts_.has_custom_config || std::filesystem::exists(opts_.config_path)) {
            if (!typewriter::load_config_file(opts_.config_path, cfg_, err)) {
                return false;
            }
        } else {
            typewriter::clamp_config(cfg_);
        }

        auto bank = load_bank_for_config(cfg_, err);
        if (!bank) {
            std::cerr << "Warning: failed loading pack '" << cfg_.pack_name
                      << "' (" << err << "); falling back to buckling\n";
            cfg_.pack_name = "buckling";
            err.clear();
            bank = load_bank_for_config(cfg_, err);
            if (!bank) {
                return false;
            }
        }

        enabled_.store(cfg_.enabled, std::memory_order_release);
        mixer_.set_master_gain(cfg_.volume);
        router_.update_config(cfg_);
        router_.update_slot_counts(*bank);
        mixer_.swap_sound_bank(std::move(bank), false);

        typewriter::AudioRenderHooks hooks{};
        hooks.context = &mixer_;
        hooks.render = [](void* ctx, float* out_l, float* out_r, uint32_t frames) noexcept {
            static_cast<typewriter::PolyphonicMixer*>(ctx)->render(out_l, out_r, frames);
        };
        hooks.silent_frames = [](void* ctx) noexcept -> uint64_t {
            return static_cast<typewriter::PolyphonicMixer*>(ctx)->silent_frames();
        };
        hooks.reset_silent_frames = [](void* ctx) noexcept {
            static_cast<typewriter::PolyphonicMixer*>(ctx)->reset_silent_frames();
        };
        hooks.on_sample_rate = [](void* ctx, double sr) noexcept {
            static_cast<typewriter::PolyphonicMixer*>(ctx)->set_output_sample_rate(sr);
        };

        if (!audio_.initialize(hooks, cfg_.preferred_buffer_frames, cfg_.idle_timeout_ms, err)) {
            return false;
        }

        if (opts_.debug_events) {
            debug_stop_.store(false, std::memory_order_release);
            debug_thread_ = std::thread([this]() { debug_log_loop(); });
        }

        if (!opts_.no_input) {
            if (!CGPreflightListenEventAccess()) {
                (void)CGRequestListenEventAccess();
            }
            if (!input_.start([this](const typewriter::KeyEvent& ev) { on_key_event(ev); }, err)) {
                shutdown();
                return false;
            }
            input_started_ = true;
        }

        power_.start(
            [this]() {
                router_.request_reset();
                audio_.sleep_now();
            },
            [this]() {
                if (input_started_) {
                    input_.recover_after_wake();
                }
            });

        if (!ipc_.start(
                opts_.socket_path,
                [this](const typewriter::JsonValue& req) { return handle_ipc(req); },
                err)) {
            shutdown();
            return false;
        }

        return true;
    }

    void start_status_bar() {
        typewriter::macos::StatusBarActions actions{};
        actions.get_snapshot = [this]() { return build_status_bar_snapshot(); };
        actions.toggle_pause = [this]() {
            (void)toggle_pause();
        };
        actions.set_volume_pct = [this](int pct) {
            (void)set_volume_pct(pct);
        };
        actions.select_pack = [this](const std::string& name) {
            std::string err;
            (void)select_pack(name, err);
        };
        actions.test_key = [this](const std::string& cat) {
            std::string err;
            (void)trigger_test(cat, err);
        };
        actions.reload_config = [this]() {
            std::string err;
            (void)reload_all(err);
        };
        actions.quit_app = [this]() { request_shutdown(); };
        status_bar_.start(std::move(actions));
    }

    void request_shutdown() {
        if (shutdown_requested_.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            [NSApp stop:nil];
            NSEvent* wake_event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                                     location:NSMakePoint(0, 0)
                                                modifierFlags:0
                                                    timestamp:0
                                                 windowNumber:0
                                                      context:nil
                                                      subtype:0
                                                        data1:0
                                                        data2:0];
            [NSApp postEvent:wake_event atStart:YES];
        });
    }

    void shutdown() {
        status_bar_.stop();
        ipc_.stop();
        power_.stop();
        if (input_started_) {
            input_.stop();
            input_started_ = false;
        }
        audio_.shutdown();
        if (debug_thread_.joinable()) {
            debug_stop_.store(true, std::memory_order_release);
            debug_thread_.join();
        }
    }

private:
    typewriter::macos::StatusBarSnapshot build_status_bar_snapshot() {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const auto perms = input_.check_permissions();
        typewriter::macos::StatusBarSnapshot snap;
        snap.version = TYPEWRITERD_VERSION;
        snap.enabled = enabled_.load(std::memory_order_relaxed);
        snap.paused = paused_.load(std::memory_order_relaxed);
        snap.volume_pct = static_cast<int>(std::lround(cfg_.volume * 100.0f));
        snap.active_pack = cfg_.pack_name;
        snap.cg_granted = perms.cg_listen_access;
        snap.hid_granted = perms.hid_listen_access;
        snap.secure_input = input_started_ ? input_.is_secure_input_active()
                                           : perms.secure_input_active;

        const std::filesystem::path packs_root =
            cfg_.packs_dir.empty() ? typewriter::default_packs_dir()
                                  : std::filesystem::path(cfg_.packs_dir);
        auto scan_packs = [&](const std::filesystem::path& dir) {
            std::error_code ec;
            if (dir.empty() || !std::filesystem::exists(dir, ec)) {
                return;
            }
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                if (entry.is_directory(ec) &&
                    std::filesystem::exists(entry.path() / "pack.json", ec)) {
                    const std::string name = entry.path().filename().string();
                    if (std::find(snap.available_packs.begin(), snap.available_packs.end(), name) ==
                        snap.available_packs.end()) {
                        snap.available_packs.push_back(name);
                    }
                }
            }
        };
        scan_packs(packs_root);
        scan_packs(bundled_packs_dir());
        std::sort(snap.available_packs.begin(), snap.available_packs.end());
        return snap;
    }

    void set_paused_state(bool paused) {
        paused_.store(paused, std::memory_order_release);
        if (paused) {
            audio_.sleep_now();
        }
        status_bar_.refresh();
    }

    bool toggle_pause() {
        const bool now_paused = !paused_.load(std::memory_order_acquire);
        set_paused_state(now_paused);
        return now_paused;
    }

    int set_volume_pct(int raw_pct) {
        const int pct = std::clamp(raw_pct, 0, 100);
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cfg_.volume = static_cast<float>(pct) / 100.0f;
            mixer_.set_master_gain(cfg_.volume);
        }
        status_bar_.refresh();
        return pct;
    }

    bool select_pack(const std::string& name, std::string& err) {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            typewriter::Config next_cfg = cfg_;
            next_cfg.pack_name = name;
            auto next_bank = load_bank_for_config(next_cfg, err);
            if (!next_bank) {
                return false;
            }
            router_.update_slot_counts(*next_bank);
            mixer_.swap_sound_bank(std::move(next_bank), audio_.is_running());
            cfg_.pack_name = next_cfg.pack_name;
        }
        status_bar_.refresh();
        return true;
    }

    bool reload_all(std::string& err) {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            typewriter::Config next_cfg;
            if (opts_.has_custom_config || std::filesystem::exists(opts_.config_path)) {
                if (!typewriter::load_config_file(opts_.config_path, next_cfg, err)) {
                    return false;
                }
            } else {
                next_cfg = cfg_;
                typewriter::clamp_config(next_cfg);
            }

            auto next_bank = load_bank_for_config(next_cfg, err);
            if (!next_bank) {
                return false;
            }
            cfg_ = std::move(next_cfg);
            enabled_.store(cfg_.enabled, std::memory_order_release);
            mixer_.set_master_gain(cfg_.volume);
            audio_.set_idle_timeout_ms(cfg_.idle_timeout_ms);
            audio_.set_preferred_buffer_frames(cfg_.preferred_buffer_frames);
            router_.update_config(cfg_);
            router_.update_slot_counts(*next_bank);
            mixer_.swap_sound_bank(std::move(next_bank), audio_.is_running());
        }
        status_bar_.refresh();
        return true;
    }

    bool trigger_test(const std::string& cat_str, std::string& err) {
        typewriter::KeyEvent ev{};
        ev.action = typewriter::KeyAction::Down;
        ev.source = typewriter::InputSource::Synthetic;
        ev.timestamp_ns = steady_now_ns();
        ev.pan_hint = 0.0f;

        if (cat_str == "bell" || cat_str == "margin_bell") {
            ev.physical_id = kSyntheticBellId;
            ev.category = typewriter::KeyCategory::Return;
        } else {
            typewriter::KeyCategory cat = typewriter::KeyCategory::NormalKey;
            if (!typewriter::parse_key_category(cat_str, cat)) {
                err = "unknown key category: " + cat_str;
                return false;
            }
            ev.physical_id = 0x30000000u | static_cast<uint32_t>(cat);
            ev.category = cat;
        }

        if (input_started_) {
            input_.inject_synthetic(ev);
        } else {
            std::lock_guard<std::mutex> lock(synthetic_noinput_mutex_);
            on_key_event(ev);
        }
        return true;
    }
    void on_key_event(const typewriter::KeyEvent& ev) noexcept {
        events_received_.fetch_add(1, std::memory_order_relaxed);
        if (opts_.debug_events) {
            (void)debug_ring_.try_push(DebugEventRecord{
                ev.category, ev.action, ev.source, ev.pan_hint});
        }
        if (!enabled_.load(std::memory_order_relaxed) ||
            paused_.load(std::memory_order_relaxed)) {
            return;
        }

        if (ev.source == typewriter::InputSource::Synthetic &&
            ev.physical_id == kSyntheticBellId) {
            const typewriter::SoundTrigger bell{
                typewriter::kSlotMarginBell, 0, 0.85f, 1.0f, 0.12f};
            if (mixer_.enqueue(bell)) {
                triggers_emitted_.fetch_add(1, std::memory_order_relaxed);
                audio_.request_wake();
            }
            return;
        }

        std::array<typewriter::SoundTrigger, 4> trigs{};
        const size_t n = router_.route(ev, trigs.data(), trigs.size());
        for (size_t i = 0; i < n; ++i) {
            if (mixer_.enqueue(trigs[i])) {
                triggers_emitted_.fetch_add(1, std::memory_order_relaxed);
            }
        }
        if (n > 0) {
            audio_.request_wake();
        }
    }

    void debug_log_loop() {
        while (!debug_stop_.load(std::memory_order_acquire)) {
            DebugEventRecord rec{};
            bool printed = false;
            while (debug_ring_.try_pop(rec)) {
                std::cout << "[event] category=" << typewriter::to_string(rec.category)
                          << " action=" << typewriter::to_string(rec.action)
                          << " source=" << typewriter::to_string(rec.source)
                          << " pan=" << rec.pan << '\n';
                printed = true;
            }
            if (printed) {
                std::cout.flush();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
    }

    typewriter::JsonValue handle_ipc(const typewriter::JsonValue& req) {
        const auto* cmd_val = req.find("cmd");
        if (!cmd_val || !cmd_val->as_string()) {
            return make_error_response("missing string field 'cmd'");
        }
        const std::string& cmd = *cmd_val->as_string();

        if (cmd == "status") {
            std::lock_guard<std::mutex> lock(state_mutex_);
            const auto dev = audio_.current_device();
            const auto perms = input_.check_permissions();

            typewriter::JsonValue::Object dev_obj;
            dev_obj.emplace("name", dev.name);
            dev_obj.emplace("sample_rate", dev.sample_rate);
            dev_obj.emplace("buffer_frames", dev.buffer_frames);
            dev_obj.emplace("active", dev.active);

            typewriter::JsonValue::Object perm_obj;
            perm_obj.emplace("cg_listen_access", perms.cg_listen_access);
            perm_obj.emplace("hid_listen_access", perms.hid_listen_access);
            perm_obj.emplace("secure_input_active", perms.secure_input_active);

            typewriter::JsonValue::Object stats_obj;
            stats_obj.emplace("events_received", events_received_.load(std::memory_order_relaxed));
            stats_obj.emplace("events_deduped", router_.deduped_count());
            stats_obj.emplace("triggers_emitted", triggers_emitted_.load(std::memory_order_relaxed));
            stats_obj.emplace("triggers_dropped", mixer_.triggers_dropped());
            stats_obj.emplace("tap_timeouts", input_.tap_timeout_count());
            stats_obj.emplace("voices_stolen", mixer_.voices_stolen());

            typewriter::JsonValue::Object out;
            out.emplace("ok", true);
            out.emplace("version", std::string(TYPEWRITERD_VERSION));
            out.emplace("enabled", enabled_.load(std::memory_order_relaxed));
            out.emplace("paused", paused_.load(std::memory_order_relaxed));
            out.emplace("input_active", input_started_);
            out.emplace("volume", static_cast<int>(std::lround(cfg_.volume * 100.0f)));
            out.emplace("pack", cfg_.pack_name);
            out.emplace("audio_running", audio_.is_running());
            out.emplace("secure_input", input_started_ ? input_.is_secure_input_active()
                                                       : perms.secure_input_active);
            out.emplace("audio_device", typewriter::JsonValue(std::move(dev_obj)));
            out.emplace("permissions", typewriter::JsonValue(std::move(perm_obj)));
            out.emplace("stats", typewriter::JsonValue(std::move(stats_obj)));
            return typewriter::JsonValue(std::move(out));
        }

        if (cmd == "pause") {
            set_paused_state(true);
            return make_ok_message("paused");
        }

        if (cmd == "resume") {
            set_paused_state(false);
            return make_ok_message("resumed");
        }

        if (cmd == "toggle") {
            const bool now_paused = toggle_pause();
            return make_ok_message(now_paused ? "paused" : "resumed");
        }

        if (cmd == "volume") {
            const auto* val = req.find("value");
            if (!val || !val->as_number()) {
                return make_error_response("volume command requires numeric 'value' (0..100)");
            }
            const int pct = set_volume_pct(static_cast<int>(std::lround(*val->as_number())));
            return make_ok_message("volume=" + std::to_string(pct) + "%");
        }

        if (cmd == "pack") {
            const auto* name_val = req.find("name");
            if (!name_val || !name_val->as_string() || name_val->as_string()->empty()) {
                return make_error_response("pack command requires non-empty string 'name'");
            }
            std::string load_err;
            if (!select_pack(*name_val->as_string(), load_err)) {
                return make_error_response(load_err);
            }
            return make_ok_message("pack=" + *name_val->as_string());
        }

        if (cmd == "reload") {
            std::string reload_err;
            if (!reload_all(reload_err)) {
                return make_error_response(reload_err);
            }
            return make_ok_message("reloaded");
        }

        if (cmd == "test") {
            std::string cat_str = "normal";
            if (const auto* c = req.find("category"); c && c->as_string() && !c->as_string()->empty()) {
                cat_str = *c->as_string();
            }
            std::string test_err;
            if (!trigger_test(cat_str, test_err)) {
                return make_error_response(test_err);
            }
            return make_ok_message("triggered:" + cat_str);
        }

        if (cmd == "shutdown") {
            request_shutdown();
            return make_ok_message("shutting down");
        }

        return make_error_response("unknown command: " + cmd);
    }

    DaemonOptions opts_;
    std::mutex state_mutex_;
    std::mutex synthetic_noinput_mutex_;
    typewriter::Config cfg_{};
    typewriter::PolyphonicMixer mixer_;
    typewriter::KeyRouter router_;
    typewriter::macos::MacOSAudioBackend audio_;
    typewriter::macos::MacOSInputBackend input_;
    typewriter::macos::MacOSPowerMonitor power_;
    typewriter::macos::MacOSStatusBar status_bar_;
    typewriter::ipc::ControlServer ipc_;

    bool input_started_ = false;
    std::atomic<bool> enabled_{true};
    std::atomic<bool> paused_{false};
    std::atomic<bool> shutdown_requested_{false};

    std::atomic<uint64_t> events_received_{0};
    std::atomic<uint64_t> triggers_emitted_{0};

    typewriter::SpscRingBuffer<DebugEventRecord, 256> debug_ring_{};
    std::atomic<bool> debug_stop_{true};
    std::thread debug_thread_;
};

void print_help() {
    std::cout << "typewriterd " << TYPEWRITERD_VERSION << "\n"
              << "Usage: typewriterd [options]\n"
              << "  --check-permissions  Print macOS Input Monitoring and Secure Input status\n"
              << "  --self-test-audio    Run CoreAudio burst playback and auto-idle test\n"
              << "  --debug-events       Log key categories/actions (never characters)\n"
              << "  --config <path>      Use custom config.json path\n"
              << "  --socket <path>      Use custom control Unix socket path\n"
              << "  --foreground         Run in foreground (default behavior)\n"
              << "  --no-input           Run audio and IPC without opening global input taps\n"
              << "  --no-menubar         Run without the macOS menu bar status icon\n"
              << "  --version            Print version\n"
              << "  --help               Show help\n";
}

bool parse_args(int argc, char* argv[], DaemonOptions& opts) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--check-permissions") {
            opts.check_permissions = true;
        } else if (arg == "--self-test-audio") {
            opts.self_test_audio = true;
        } else if (arg == "--debug-events") {
            opts.debug_events = true;
        } else if (arg == "--foreground") {
            opts.foreground = true;
        } else if (arg == "--no-input") {
            opts.no_input = true;
        } else if (arg == "--no-menubar") {
            opts.no_menubar = true;
        } else if (arg == "--config") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --config requires a path\n";
                return false;
            }
            opts.config_path = argv[++i];
            opts.has_custom_config = true;
        } else if (arg == "--socket") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --socket requires a path\n";
                return false;
            }
            opts.socket_path = argv[++i];
        } else if (arg == "--version") {
            std::cout << "typewriterd " << TYPEWRITERD_VERSION << '\n';
            std::exit(0);
        } else if (arg == "--help" || arg == "-h") {
            print_help();
            std::exit(0);
        } else {
            std::cerr << "Unknown option: " << arg << '\n';
            print_help();
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char* argv[]) {
    @autoreleasepool {
        DaemonOptions opts;
        if (!parse_args(argc, argv, opts)) {
            return 2;
        }
        if (opts.check_permissions) {
            print_permissions();
            return 0;
        }
        if (opts.self_test_audio) {
            return run_self_test_audio();
        }

        InstanceLock instance_lock;
        if (!opts.no_input) {
            std::string lock_err;
            const auto lock_path = std::filesystem::path(opts.socket_path.string() + ".lock");
            const auto lock_status = instance_lock.acquire(lock_path, lock_err);
            if (lock_status == InstanceLock::Status::AlreadyLocked) {
                std::cerr << "typewriterd is already running\n";
                return 0;
            }
            if (lock_status == InstanceLock::Status::Error) {
                std::cerr << "typewriterd lock error: " << lock_err << '\n';
                return 1;
            }
        }

        [NSApplication sharedApplication];
        const bool show_menubar = !opts.no_menubar && !opts.no_input;
        [NSApp setActivationPolicy:(show_menubar
                                        ? NSApplicationActivationPolicyAccessory
                                        : NSApplicationActivationPolicyProhibited)];

        DaemonRuntime runtime(opts);
        std::string err;
        if (!runtime.start(err)) {
            std::cerr << "typewriterd failed to start: " << err << '\n';
            return 1;
        }

        if (show_menubar) {
            runtime.start_status_bar();
        }

        std::signal(SIGINT, SIG_IGN);
        std::signal(SIGTERM, SIG_IGN);

        DaemonRuntime* runtime_ptr = &runtime;
        dispatch_source_t sigint_src = dispatch_source_create(
            DISPATCH_SOURCE_TYPE_SIGNAL, SIGINT, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(sigint_src, ^{
            runtime_ptr->request_shutdown();
        });
        dispatch_resume(sigint_src);

        dispatch_source_t sigterm_src = dispatch_source_create(
            DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(sigterm_src, ^{
            runtime_ptr->request_shutdown();
        });
        dispatch_resume(sigterm_src);

        [NSApp run];

        dispatch_source_cancel(sigint_src);
        dispatch_source_cancel(sigterm_src);
        runtime.shutdown();
        return 0;
    }
}
