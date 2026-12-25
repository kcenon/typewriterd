#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#import <dispatch/dispatch.h>

#include "platform/macos/macos_audio_backend.hpp"
#include "platform/macos/macos_audio_decoder.hpp"
#include "platform/macos/macos_config_watcher.hpp"
#include "platform/macos/macos_context_monitor.hpp"
#include "platform/macos/macos_input_backend.hpp"
#include "platform/macos/macos_power_monitor.hpp"
#include "platform/macos/macos_preferences_window.hpp"
#include "platform/macos/macos_status_bar.hpp"
#include "typewriter/audio/pack_importer.hpp"
#include "typewriter/audio/polyphonic_mixer.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/audio/wav_loader.hpp"
#include "typewriter/core/config.hpp"
#include "typewriter/core/hotkey.hpp"
#include "typewriter/core/json.hpp"
#include "typewriter/core/key_router.hpp"
#include "typewriter/core/session_stats.hpp"
#include "typewriter/core/spsc_ring_buffer.hpp"
#include "typewriter/ipc/control_protocol.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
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
    const std::string& requested_pack,
    std::string& err) {
    const std::string& pack = requested_pack.empty() ? cfg.pack_name : requested_pack;
    if (auto builtin = typewriter::synthesize_builtin_pack_by_name(
            pack, typewriter::kCanonicalSampleRate)) {
        return builtin;
    }

    const std::filesystem::path packs_root =
        cfg.packs_dir.empty() ? typewriter::default_packs_dir()
                              : std::filesystem::path(cfg.packs_dir);

    auto decoder = [](const std::filesystem::path& p,
                      double sr,
                      typewriter::SampleBuffer& out,
                      std::string& dec_err) {
        return typewriter::macos::decode_audio_file_macos(p, sr, out, dec_err);
    };

    if (pack.empty() || pack == "buckling" || pack == "builtin") {
        const std::filesystem::path buckling_dir = resolve_pack_dir(packs_root, "buckling");
        std::error_code ec;
        if (std::filesystem::exists(buckling_dir / "pack.json", ec)) {
            auto loaded = typewriter::load_sound_pack(
                buckling_dir,
                typewriter::kCanonicalSampleRate,
                decoder,
                err,
                cfg.normalize_packs);
            if (loaded) {
                return loaded;
            }
            std::cerr << "Warning: failed loading buckling pack (" << err
                      << "); falling back to buckling-dsp\n";
            err.clear();
        }
        return typewriter::synthesize_builtin_buckling_bank(typewriter::kCanonicalSampleRate);
    }

    const std::filesystem::path pack_dir = resolve_pack_dir(packs_root, pack);
    return typewriter::load_sound_pack(
        pack_dir,
        typewriter::kCanonicalSampleRate,
        decoder,
        err,
        cfg.normalize_packs);
}

std::unique_ptr<typewriter::SoundBank> load_bank_for_config(
    const typewriter::Config& cfg,
    std::string& err) {
    return load_bank_for_config(cfg, cfg.pack_name, err);
}

bool parse_json_bool(const typewriter::JsonValue* val, bool& out) noexcept {
    if (!val) {
        return false;
    }
    if (const auto* b = val->as_bool()) {
        out = *b;
        return true;
    }
    if (const auto* s = val->as_string()) {
        std::string low;
        low.reserve(s->size());
        for (char c : *s) {
            low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (low == "true" || low == "on" || low == "1" || low == "yes") {
            out = true;
            return true;
        }
        if (low == "false" || low == "off" || low == "0" || low == "no") {
            out = false;
            return true;
        }
    }
    return false;
}

bool parse_json_double(const typewriter::JsonValue* val, double& out) noexcept {
    if (!val) {
        return false;
    }
    if (const auto* d = val->as_number()) {
        out = *d;
        return std::isfinite(out);
    }
    if (const auto* s = val->as_string()) {
        try {
            size_t idx = 0;
            out = std::stod(*s, &idx);
            return idx == s->size() && std::isfinite(out);
        } catch (...) {
            return false;
        }
    }
    return false;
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
        set_effective_pack_locked(cfg_.pack_name);
        mixer_.set_master_gain(cfg_.volume);
        mixer_.set_room_resonance(cfg_.room_resonance);
        mixer_.set_tone_tilt(cfg_.tone_tilt);
        mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
        router_.update_config(cfg_);
        router_.update_slot_counts(*bank);
        mixer_.swap_sound_bank(std::move(bank), false);

        typewriter::AudioRenderHooks hooks{};
        hooks.context = this;
        hooks.render = [](void* ctx, float* out_l, float* out_r, uint32_t frames) noexcept {
            static_cast<DaemonRuntime*>(ctx)->mixer_.render(out_l, out_r, frames);
        };
        hooks.silent_frames = [](void* ctx) noexcept -> uint64_t {
            return static_cast<DaemonRuntime*>(ctx)->mixer_.silent_frames();
        };
        hooks.reset_silent_frames = [](void* ctx) noexcept {
            static_cast<DaemonRuntime*>(ctx)->mixer_.reset_silent_frames();
        };
        hooks.on_sample_rate = [](void* ctx, double sr) noexcept {
            static_cast<DaemonRuntime*>(ctx)->mixer_.set_output_sample_rate(sr);
        };
        hooks.on_device_changed = [](void* ctx, const typewriter::AudioDeviceInfo& info) {
            auto* self = static_cast<DaemonRuntime*>(ctx);
            if (!self || self->shutdown_requested_.load(std::memory_order_acquire)) {
                return;
            }
            const std::string name = info.name;
            const std::string uid = info.uid;
            const bool is_spk = info.is_builtin_speaker;
            const bool hogged = info.hogged;
            dispatch_async(dispatch_get_main_queue(), ^{
                self->handle_device_changed(name, uid, is_spk, hogged);
            });
        };

        if (!audio_.initialize(hooks, cfg_.preferred_buffer_frames, cfg_.idle_timeout_ms, err)) {
            return false;
        }
        {
            const auto dev = audio_.current_device();
            std::lock_guard<std::mutex> lock(state_mutex_);
            current_device_name_ = dev.name;
            current_device_uid_ = dev.uid;
            audio_is_builtin_speaker_ = dev.is_builtin_speaker;
            audio_hogged_ = dev.hogged;
            if (cfg_.remember_device_profiles && !current_device_uid_.empty()) {
                if (const auto it = cfg_.device_profiles.find(current_device_uid_);
                    it != cfg_.device_profiles.end()) {
                    cfg_.volume = it->second.volume;
                    cfg_.room_resonance = it->second.room_resonance;
                    cfg_.low_cut_enabled = it->second.low_cut_enabled;
                    cfg_.pitch_semitones = it->second.pitch_semitones;
                    cfg_.tone_tilt = it->second.tone_tilt;
                    if (!it->second.pack_name.empty() &&
                        it->second.pack_name != cfg_.pack_name) {
                        std::string dev_pack_err;
                        if (auto dev_bank = load_bank_for_config(
                                cfg_, it->second.pack_name, dev_pack_err)) {
                            cfg_.pack_name = it->second.pack_name;
                            router_.update_slot_counts(*dev_bank);
                            mixer_.swap_sound_bank(std::move(dev_bank), false);
                            set_effective_pack_locked(cfg_.pack_name);
                        }
                    }
                    mixer_.set_master_gain(cfg_.volume);
                    mixer_.set_room_resonance(cfg_.room_resonance);
                    mixer_.set_tone_tilt(cfg_.tone_tilt);
                    mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
                    router_.update_config(cfg_);
                } else {
                    cfg_.device_profiles[current_device_uid_] = typewriter::DeviceAudioProfile{
                        cfg_.volume,
                        cfg_.room_resonance,
                        cfg_.low_cut_enabled,
                        cfg_.pack_name,
                        cfg_.pitch_semitones,
                        cfg_.tone_tilt};
                }
            }
        }

        if (opts_.debug_events) {
            debug_stop_.store(false, std::memory_order_release);
            debug_thread_ = std::thread([this]() { debug_log_loop(); });
        }

        if (!opts_.no_input) {
            if (!CGPreflightListenEventAccess()) {
                (void)CGRequestListenEventAccess();
            }
            apply_hotkeys_locked();
            input_.set_toggle_hotkey_callback([this]() {
                if (!shutdown_requested_.load(std::memory_order_acquire)) {
                    (void)toggle_pause();
                }
            });
            input_.set_next_pack_hotkey_callback([this]() {
                if (!shutdown_requested_.load(std::memory_order_acquire)) {
                    cycle_next_pack();
                }
            });
            input_.set_permissions_changed_callback([this](const typewriter::PermissionStatus&) {
                if (!shutdown_requested_.load(std::memory_order_acquire)) {
                    status_bar_.refresh();
                }
            });
            if (!input_.start([this](const typewriter::KeyEvent& ev) { on_key_event(ev); }, err)) {
                shutdown();
                return false;
            }
            input_started_ = true;

            context_.start(
                [this](const std::string& bundle_id) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        handle_app_changed(bundle_id);
                    });
                },
                [this](bool mic_active) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        handle_mic_changed(mic_active);
                    });
                },
                [this](bool media_active) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        handle_media_changed(media_active);
                    });
                });
            active_app_ = context_.active_bundle_id();
            mic_active_ = context_.is_mic_active();
            media_active_ = context_.is_media_active();
        }

        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            update_mixer_media_boost_locked();
            recompute_context_and_mute_locked();
        }

        config_watcher_.start(opts_.config_path, [this]() {
            dispatch_async(dispatch_get_main_queue(), ^{
                if (!shutdown_requested_.load(std::memory_order_acquire)) {
                    std::string reload_err;
                    (void)reload_all(reload_err);
                }
            });
        });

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
        actions.toggle_pause = [this]() { (void)toggle_pause(); };
        actions.set_volume_pct = [this](int pct) { (void)set_volume_pct(pct); };
        actions.select_pack = [this](const std::string& name) {
            std::string err;
            (void)select_pack(name, err);
        };
        actions.toggle_favorite_current_pack = [this]() {
            toggle_favorite_current_pack();
        };
        actions.toggle_mute_active_app = [this]() {
            toggle_mute_active_app();
        };
        actions.bind_pack_active_app = [this]() {
            bind_pack_active_app();
        };
        actions.test_key = [this](const std::string& cat) {
            std::string err;
            (void)trigger_test(cat, err);
        };
        actions.toggle_mute_on_speaker = [this]() {
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                cfg_.mute_on_builtin_speaker = !cfg_.mute_on_builtin_speaker;
                persist_config_locked();
                recompute_context_and_mute_locked();
            }
            status_bar_.refresh();
        };
        actions.toggle_mute_on_mic = [this]() {
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                cfg_.mute_on_mic_active = !cfg_.mute_on_mic_active;
                persist_config_locked();
                recompute_context_and_mute_locked();
            }
            status_bar_.refresh();
        };
        actions.toggle_hotkey = [this]() {
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                cfg_.toggle_hotkey_enabled = !cfg_.toggle_hotkey_enabled;
                apply_hotkeys_locked();
                persist_config_locked();
            }
            status_bar_.refresh();
        };
        actions.toggle_low_cut = [this]() {
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                cfg_.low_cut_enabled = !cfg_.low_cut_enabled;
                mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
                sync_current_device_profile_locked();
                persist_config_locked();
            }
            status_bar_.refresh();
        };
        actions.toggle_media_boost = [this]() {
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                cfg_.media_boost_enabled = !cfg_.media_boost_enabled;
                update_mixer_media_boost_locked();
                persist_config_locked();
            }
            status_bar_.refresh();
        };
        actions.open_preferences = [this]() { open_preferences_window(); };
        actions.reload_config = [this]() {
            std::string err;
            (void)reload_all(err);
        };
        actions.check_updates = []() {
            typewriter::macos::check_for_updates_async(TYPEWRITERD_VERSION);
        };
        actions.quit_app = [this]() { request_shutdown(); };
        status_bar_.start(std::move(actions));
    }

    void request_shutdown() {
        alive_flag_->store(false, std::memory_order_release);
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
        alive_flag_->store(false, std::memory_order_release);
        prefs_window_.close();
        config_watcher_.stop();
        context_.stop();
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
    void set_effective_pack_locked(const std::string& pack) {
        effective_pack_ = pack;
        active_pack_id_.store(session_stats_.register_pack_name(pack), std::memory_order_relaxed);
    }

    void sync_current_device_profile_locked() {
        if (cfg_.remember_device_profiles && !current_device_uid_.empty()) {
            cfg_.device_profiles[current_device_uid_] = typewriter::DeviceAudioProfile{
                cfg_.volume,
                cfg_.room_resonance,
                cfg_.low_cut_enabled,
                cfg_.pack_name,
                cfg_.pitch_semitones,
                cfg_.tone_tilt};
        }
    }

    void apply_hotkeys_locked() {
        typewriter::HotkeySpec t_spec{};
        if (typewriter::parse_hotkey(cfg_.toggle_hotkey, t_spec)) {
            input_.set_toggle_hotkey_spec(cfg_.toggle_hotkey_enabled, t_spec);
        } else {
            input_.set_toggle_hotkey_enabled(cfg_.toggle_hotkey_enabled);
        }
        typewriter::HotkeySpec n_spec{};
        if (!typewriter::parse_hotkey(cfg_.next_pack_hotkey, n_spec)) {
            n_spec = typewriter::HotkeySpec{};
        }
        input_.set_next_pack_hotkey_spec(n_spec);
    }

    void persist_config_locked() {
        config_watcher_.suppress_next_change();
        std::string save_err;
        (void)typewriter::save_config_file(opts_.config_path, cfg_, save_err);
    }

    void recompute_context_and_mute_locked() {
        std::string matched_val;
        const bool has_rule =
            typewriter::evaluate_app_rule(cfg_.app_rules, active_app_, matched_val);

        const bool sec = input_started_ && input_.is_secure_input_active();
        const bool spk = cfg_.mute_on_builtin_speaker && audio_is_builtin_speaker_;
        const bool mic = cfg_.mute_on_mic_active && mic_active_;
        const bool rule_mute = has_rule && (matched_val == "mute");

        typewriter::AutoMuteReason reason = typewriter::AutoMuteReason::None;
        if (sec) {
            reason = typewriter::AutoMuteReason::SecureInput;
        } else if (spk) {
            reason = typewriter::AutoMuteReason::BuiltinSpeaker;
        } else if (mic) {
            reason = typewriter::AutoMuteReason::MicActive;
        } else if (rule_mute) {
            reason = typewriter::AutoMuteReason::AppRule;
        }

        const bool manual = paused_.load(std::memory_order_acquire);
        const bool muted = !cfg_.enabled || manual || reason != typewriter::AutoMuteReason::None;
        auto_mute_reason_.store(reason, std::memory_order_release);
        effective_muted_.store(muted, std::memory_order_release);
        if (muted && audio_.is_running()) {
            audio_.sleep_now();
        }

        const std::string target_pack =
            (has_rule && !rule_mute) ? matched_val : cfg_.pack_name;
        if (target_pack != effective_pack_) {
            std::string pack_err;
            auto next_bank = load_bank_for_config(cfg_, target_pack, pack_err);
            if (next_bank) {
                router_.update_slot_counts(*next_bank);
                mixer_.swap_sound_bank(std::move(next_bank), audio_.is_running());
                set_effective_pack_locked(target_pack);
            }
        }
    }

    void handle_device_changed(const std::string& dev_name,
                               const std::string& dev_uid,
                               bool is_builtin_speaker,
                               bool hogged) {
        if (shutdown_requested_.load(std::memory_order_acquire)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (cfg_.remember_device_profiles &&
                !current_device_uid_.empty() &&
                current_device_uid_ != dev_uid) {
                sync_current_device_profile_locked();
            }
            current_device_name_ = dev_name;
            current_device_uid_ = dev_uid;
            audio_is_builtin_speaker_ = is_builtin_speaker;
            audio_hogged_ = hogged;

            if (cfg_.remember_device_profiles && !dev_uid.empty()) {
                if (const auto it = cfg_.device_profiles.find(dev_uid);
                    it != cfg_.device_profiles.end()) {
                    cfg_.volume = it->second.volume;
                    cfg_.room_resonance = it->second.room_resonance;
                    cfg_.low_cut_enabled = it->second.low_cut_enabled;
                    cfg_.pitch_semitones = it->second.pitch_semitones;
                    cfg_.tone_tilt = it->second.tone_tilt;
                    if (!it->second.pack_name.empty() &&
                        it->second.pack_name != cfg_.pack_name) {
                        std::string dev_pack_err;
                        if (load_bank_for_config(cfg_, it->second.pack_name, dev_pack_err)) {
                            cfg_.pack_name = it->second.pack_name;
                        }
                    }
                    mixer_.set_master_gain(cfg_.volume);
                    mixer_.set_room_resonance(cfg_.room_resonance);
                    mixer_.set_tone_tilt(cfg_.tone_tilt);
                    mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
                    router_.update_config(cfg_);
                } else {
                    sync_current_device_profile_locked();
                }
            }
            recompute_context_and_mute_locked();
        }
        status_bar_.refresh();
    }

    void toggle_favorite_current_pack() {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            const std::string target = effective_pack_.empty() ? cfg_.pack_name : effective_pack_;
            if (target.empty()) {
                return;
            }
            auto it = std::find(cfg_.favorite_packs.begin(), cfg_.favorite_packs.end(), target);
            if (it != cfg_.favorite_packs.end()) {
                cfg_.favorite_packs.erase(it);
            } else {
                cfg_.favorite_packs.push_back(target);
            }
            persist_config_locked();
        }
        status_bar_.refresh();
    }

    void toggle_mute_active_app() {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (active_app_.empty()) {
                return;
            }
            const auto it = cfg_.app_rules.find(active_app_);
            if (it != cfg_.app_rules.end() && it->second == "mute") {
                cfg_.app_rules.erase(it);
            } else {
                cfg_.app_rules[active_app_] = "mute";
            }
            recompute_context_and_mute_locked();
            persist_config_locked();
        }
        status_bar_.refresh();
    }

    void bind_pack_active_app() {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (active_app_.empty()) {
                return;
            }
            const std::string target = effective_pack_.empty() ? cfg_.pack_name : effective_pack_;
            const auto it = cfg_.app_rules.find(active_app_);
            if (it != cfg_.app_rules.end() && it->second == target) {
                cfg_.app_rules.erase(it);
            } else {
                cfg_.app_rules[active_app_] = target;
            }
            recompute_context_and_mute_locked();
            persist_config_locked();
        }
        status_bar_.refresh();
    }

    void cycle_next_pack() {
        std::string next_name;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            const auto packs = collect_available_packs_locked();
            std::vector<std::string> cycle;
            for (const auto& fav : cfg_.favorite_packs) {
                if (std::find(packs.begin(), packs.end(), fav) != packs.end()) {
                    cycle.push_back(fav);
                }
            }
            if (cycle.size() < 2) {
                cycle = packs;
            }
            if (cycle.size() <= 1) {
                return;
            }
            size_t idx = 0;
            for (size_t i = 0; i < cycle.size(); ++i) {
                if (cycle[i] == cfg_.pack_name) {
                    idx = (i + 1) % cycle.size();
                    break;
                }
            }
            next_name = cycle[idx];
        }
        if (!next_name.empty()) {
            std::string err;
            (void)select_pack(next_name, err);
        }
    }

    void handle_app_changed(const std::string& bundle_id) {
        if (shutdown_requested_.load(std::memory_order_acquire)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            active_app_ = bundle_id;
            recompute_context_and_mute_locked();
        }
        status_bar_.refresh();
    }

    void handle_mic_changed(bool mic_active) {
        if (shutdown_requested_.load(std::memory_order_acquire)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            mic_active_ = mic_active;
            recompute_context_and_mute_locked();
        }
        status_bar_.refresh();
    }

    void update_mixer_media_boost_locked() {
        const bool boost_now =
            media_active_ && cfg_.media_boost_enabled && (cfg_.media_boost_db > 0.05f);
        if (boost_now) {
            const float mult = std::pow(10.0f, cfg_.media_boost_db / 20.0f);
            const float presence = std::clamp(cfg_.media_boost_db / 22.0f, 0.0f, 0.70f);
            mixer_.set_media_boost_gain(mult);
            mixer_.set_presence_boost(presence);
        } else {
            mixer_.set_media_boost_gain(1.0f);
            mixer_.set_presence_boost(0.0f);
        }
    }

    void handle_media_changed(bool media_active) {
        if (shutdown_requested_.load(std::memory_order_acquire)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            media_active_ = media_active;
            update_mixer_media_boost_locked();
        }
        status_bar_.refresh();
    }

    std::vector<std::string> collect_available_packs_locked() const {
        std::vector<std::string> packs = {"buckling"};
        for (const auto& desc : typewriter::builtin_dsp_packs()) {
            packs.emplace_back(desc.id);
        }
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
                    if (std::find(packs.begin(), packs.end(), name) == packs.end()) {
                        packs.push_back(name);
                    }
                }
            }
        };
        scan_packs(packs_root);
        scan_packs(bundled_packs_dir());
        return packs;
    }

    void open_preferences_window() {
        typewriter::macos::PreferencesSnapshot snap;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            snap.version = TYPEWRITERD_VERSION;
            snap.cfg = cfg_;
            snap.available_packs = collect_available_packs_locked();
            snap.active_app = active_app_;
            snap.current_device_name = current_device_name_;
            snap.current_device_uid = current_device_uid_;
            snap.stats = session_stats_.snapshot(steady_now_ns());
        }

        for (NSRunningApplication* app in [[NSWorkspace sharedWorkspace] runningApplications]) {
            if (app.activationPolicy != NSApplicationActivationPolicyRegular ||
                !app.bundleIdentifier ||
                app.bundleIdentifier.length == 0) {
                continue;
            }
            const std::string bid(app.bundleIdentifier.UTF8String);
            const std::string name = app.localizedName ? std::string(app.localizedName.UTF8String) : bid;
            snap.running_apps.emplace_back(name, bid);
        }
        std::sort(snap.running_apps.begin(), snap.running_apps.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });

        typewriter::macos::PreferencesCallbacks cbs;
        cbs.apply_config = [this](const typewriter::Config& next, bool save_disk) {
            std::string err;
            (void)apply_updated_config(next, save_disk, err);
        };
        cbs.preview_pack = [this]() {
            std::string err;
            (void)trigger_test("preview", err);
        };
        cbs.import_pack_dir = [this](const std::filesystem::path& src_dir,
                                     std::string& out_pack,
                                     std::string& err) -> bool {
            std::filesystem::path dest_packs;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                dest_packs = cfg_.packs_dir.empty() ? typewriter::default_packs_dir()
                                                    : std::filesystem::path(cfg_.packs_dir);
            }
            typewriter::ImportedPackSummary sum{};
            auto decoder = [](const std::filesystem::path& p,
                              double sr,
                              typewriter::SampleBuffer& out,
                              std::string& dec_err) {
                return typewriter::macos::decode_audio_file_macos(p, sr, out, dec_err);
            };
            if (!typewriter::import_external_pack(src_dir, dest_packs, "", decoder, sum, err)) {
                return false;
            }
            out_pack = sum.pack_name;
            return select_pack(out_pack, err);
        };
        cbs.open_packs_folder = [this]() {
            std::filesystem::path packs_dir;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                packs_dir = cfg_.packs_dir.empty() ? typewriter::default_packs_dir()
                                                 : std::filesystem::path(cfg_.packs_dir);
            }
            std::error_code ec;
            std::filesystem::create_directories(packs_dir, ec);
            NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:packs_dir.c_str()]];
            if (url) {
                [[NSWorkspace sharedWorkspace] openURL:url];
            }
        };
        cbs.check_updates = []() {
            typewriter::macos::check_for_updates_async(TYPEWRITERD_VERSION);
        };
        cbs.reload_config = [this]() {
            std::string err;
            (void)reload_all(err);
        };
        cbs.get_stats = [this]() {
            return session_stats_.snapshot(steady_now_ns());
        };
        cbs.reset_stats = [this]() {
            session_stats_.reset();
            status_bar_.refresh();
        };
        prefs_window_.show(snap, std::move(cbs));
    }

    bool apply_updated_config(typewriter::Config next_cfg, bool save_disk, std::string& err) {
        typewriter::clamp_config(next_cfg);
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            const bool need_bank_reload =
                (next_cfg.pack_name != cfg_.pack_name) ||
                (next_cfg.packs_dir != cfg_.packs_dir) ||
                (next_cfg.normalize_packs != cfg_.normalize_packs);
            if (need_bank_reload) {
                auto next_bank = load_bank_for_config(next_cfg, next_cfg.pack_name, err);
                if (!next_bank) {
                    return false;
                }
                router_.update_slot_counts(*next_bank);
                mixer_.swap_sound_bank(std::move(next_bank), audio_.is_running());
                set_effective_pack_locked(next_cfg.pack_name);
            }
            cfg_ = std::move(next_cfg);
            enabled_.store(cfg_.enabled, std::memory_order_release);
            mixer_.set_master_gain(cfg_.volume);
            mixer_.set_room_resonance(cfg_.room_resonance);
            mixer_.set_tone_tilt(cfg_.tone_tilt);
            mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
            update_mixer_media_boost_locked();
            sync_current_device_profile_locked();
            audio_.set_idle_timeout_ms(cfg_.idle_timeout_ms);
            audio_.set_preferred_buffer_frames(cfg_.preferred_buffer_frames);
            apply_hotkeys_locked();
            router_.update_config(cfg_);
            recompute_context_and_mute_locked();
            if (save_disk) {
                persist_config_locked();
            }
        }
        status_bar_.refresh();
        return true;
    }

    typewriter::macos::StatusBarSnapshot build_status_bar_snapshot() {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const auto perms = input_.check_permissions();
        typewriter::macos::StatusBarSnapshot snap;
        snap.version = TYPEWRITERD_VERSION;
        snap.enabled = enabled_.load(std::memory_order_relaxed);
        snap.paused = paused_.load(std::memory_order_relaxed);
        snap.volume_pct = static_cast<int>(std::lround(cfg_.volume * 100.0f));
        snap.active_pack = cfg_.pack_name;
        snap.effective_pack = effective_pack_;
        snap.available_packs = collect_available_packs_locked();
        snap.favorite_packs = cfg_.favorite_packs;
        if (!active_app_.empty()) {
            std::string matched;
            if (typewriter::evaluate_app_rule(cfg_.app_rules, active_app_, matched)) {
                snap.active_app_rule = matched;
            }
            snap.active_app_has_exact_rule =
                (cfg_.app_rules.find(active_app_) != cfg_.app_rules.end());
        }
        snap.cg_granted = perms.cg_listen_access;
        snap.hid_granted = perms.hid_listen_access;
        snap.secure_input = input_started_ ? input_.is_secure_input_active()
                                           : perms.secure_input_active;
        snap.auto_mute_reason = auto_mute_reason_.load(std::memory_order_relaxed);
        snap.active_app = active_app_;
        snap.device_name = current_device_name_;
        snap.mute_on_builtin_speaker = cfg_.mute_on_builtin_speaker;
        snap.mute_on_mic_active = cfg_.mute_on_mic_active;
        snap.toggle_hotkey_enabled = cfg_.toggle_hotkey_enabled;
        snap.toggle_hotkey = cfg_.toggle_hotkey;
        snap.low_cut_enabled = cfg_.low_cut_enabled;
        snap.media_active = media_active_;
        snap.media_boost_enabled = cfg_.media_boost_enabled;
        snap.media_boost_db = cfg_.media_boost_db;
        snap.audio_hogged = audio_hogged_;
        snap.show_session_stats = cfg_.show_session_stats;
        if (cfg_.show_session_stats) {
            snap.session_stats = session_stats_.snapshot(steady_now_ns());
        }
        snap.is_builtin_speaker = audio_is_builtin_speaker_;
        snap.mic_active = mic_active_;
        return snap;
    }

    void set_paused_state(bool paused) {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            paused_.store(paused, std::memory_order_release);
            recompute_context_and_mute_locked();
        }
        status_bar_.refresh();
    }

    bool toggle_pause() {
        bool now_paused = false;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            now_paused = !paused_.load(std::memory_order_acquire);
            paused_.store(now_paused, std::memory_order_release);
            recompute_context_and_mute_locked();
        }
        status_bar_.refresh();
        return now_paused;
    }

    int set_volume_pct(int raw_pct) {
        const int pct = std::clamp(raw_pct, 0, 100);
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cfg_.volume = static_cast<float>(pct) / 100.0f;
            mixer_.set_master_gain(cfg_.volume);
            sync_current_device_profile_locked();
        }
        status_bar_.refresh();
        return pct;
    }

    bool select_pack(const std::string& name, std::string& err) {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            typewriter::Config next_cfg = cfg_;
            next_cfg.pack_name = name;
            auto next_bank = load_bank_for_config(next_cfg, next_cfg.pack_name, err);
            if (!next_bank) {
                return false;
            }
            router_.update_slot_counts(*next_bank);
            mixer_.swap_sound_bank(std::move(next_bank), audio_.is_running());
            cfg_.pack_name = next_cfg.pack_name;
            set_effective_pack_locked(cfg_.pack_name);
            sync_current_device_profile_locked();
            recompute_context_and_mute_locked();
            persist_config_locked();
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

            auto next_bank = load_bank_for_config(next_cfg, next_cfg.pack_name, err);
            if (!next_bank) {
                return false;
            }
            cfg_ = std::move(next_cfg);
            set_effective_pack_locked(cfg_.pack_name);
            enabled_.store(cfg_.enabled, std::memory_order_release);
            mixer_.set_master_gain(cfg_.volume);
            mixer_.set_room_resonance(cfg_.room_resonance);
            mixer_.set_tone_tilt(cfg_.tone_tilt);
            mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
            update_mixer_media_boost_locked();
            sync_current_device_profile_locked();
            audio_.set_idle_timeout_ms(cfg_.idle_timeout_ms);
            audio_.set_preferred_buffer_frames(cfg_.preferred_buffer_frames);
            apply_hotkeys_locked();
            router_.update_config(cfg_);
            router_.update_slot_counts(*next_bank);
            mixer_.swap_sound_bank(std::move(next_bank), audio_.is_running());
            recompute_context_and_mute_locked();
        }
        status_bar_.refresh();
        return true;
    }

    bool trigger_test(const std::string& cat_str, std::string& err) {
        if (cat_str == "preview" || cat_str == "rhythm") {
            struct PreviewStep {
                int delay_ms;
                typewriter::KeyCategory cat;
                float pan;
                uint32_t id;
            };
            static constexpr PreviewStep kSteps[] = {
                {0, typewriter::KeyCategory::NormalKey, -0.35f, 0x31000001u},
                {95, typewriter::KeyCategory::NormalKey, -0.12f, 0x31000002u},
                {185, typewriter::KeyCategory::NormalKey, 0.15f, 0x31000003u},
                {280, typewriter::KeyCategory::NormalKey, 0.32f, 0x31000004u},
                {385, typewriter::KeyCategory::Space, 0.0f, 0x31000005u},
                {525, typewriter::KeyCategory::Return, 0.25f, 0x31000006u},
            };
            auto alive = alive_flag_;
            for (const auto& st : kSteps) {
                const dispatch_time_t when = dispatch_time(
                    DISPATCH_TIME_NOW, static_cast<int64_t>(st.delay_ms) * NSEC_PER_MSEC);
                dispatch_after(when, dispatch_get_main_queue(), ^{
                    if (!alive->load(std::memory_order_acquire) ||
                        shutdown_requested_.load(std::memory_order_acquire)) {
                        return;
                    }
                    typewriter::KeyEvent step_ev{};
                    step_ev.physical_id = st.id;
                    step_ev.category = st.cat;
                    step_ev.action = typewriter::KeyAction::Down;
                    step_ev.source = typewriter::InputSource::Synthetic;
                    step_ev.timestamp_ns = steady_now_ns();
                    step_ev.pan_hint = st.pan;
                    if (input_started_) {
                        input_.inject_synthetic(step_ev);
                    } else {
                        std::lock_guard<std::mutex> lock(synthetic_noinput_mutex_);
                        on_key_event(step_ev);
                    }
                });
            }
            return true;
        }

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
        if (effective_muted_.load(std::memory_order_relaxed) ||
            (input_started_ && input_.is_secure_input_active())) {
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

        if (ev.action == typewriter::KeyAction::Down &&
            ev.source != typewriter::InputSource::Synthetic) {
            session_stats_.record_keydown_lockfree(
                ev.timestamp_ns, active_pack_id_.load(std::memory_order_relaxed));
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

    bool handle_set_ipc_locked(const std::string& key,
                               const typewriter::JsonValue* val,
                               std::string& err) {
        typewriter::Config next_cfg = cfg_;
        bool bval = false;
        double dval = 0.0;

        if (key == "mute_on_builtin_speaker") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.mute_on_builtin_speaker = bval;
        } else if (key == "mute_on_mic_active") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.mute_on_mic_active = bval;
        } else if (key == "toggle_hotkey_enabled") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.toggle_hotkey_enabled = bval;
        } else if (key == "low_cut_enabled") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.low_cut_enabled = bval;
        } else if (key == "media_boost_enabled") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.media_boost_enabled = bval;
        } else if (key == "media_boost_db") {
            if (!parse_json_double(val, dval)) { err = "expected numeric 0.0..24.0"; return false; }
            next_cfg.media_boost_db = static_cast<float>(dval);
        } else if (key == "remember_device_profiles") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.remember_device_profiles = bval;
        } else if (key == "show_session_stats") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.show_session_stats = bval;
        } else if (key == "toggle_hotkey") {
            const auto* s = val ? val->as_string() : nullptr;
            typewriter::HotkeySpec spec{};
            if (!s || !typewriter::parse_hotkey(*s, spec)) {
                err = "invalid hotkey format (e.g. ctrl+opt+cmd+m)";
                return false;
            }
            next_cfg.toggle_hotkey = spec.empty() ? std::string() : typewriter::format_hotkey(spec);
            next_cfg.toggle_hotkey_enabled = !next_cfg.toggle_hotkey.empty();
        } else if (key == "next_pack_hotkey") {
            const auto* s = val ? val->as_string() : nullptr;
            typewriter::HotkeySpec spec{};
            if (!s || !typewriter::parse_hotkey(*s, spec)) {
                err = "invalid hotkey format (e.g. ctrl+opt+cmd+p or none)";
                return false;
            }
            next_cfg.next_pack_hotkey = spec.empty() ? std::string() : typewriter::format_hotkey(spec);
        } else if (key == "key_up_enabled") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.key_up_enabled = bval;
        } else if (key == "auto_repeat_enabled") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.auto_repeat_enabled = bval;
        } else if (key == "normalize_packs") {
            if (!parse_json_bool(val, bval)) { err = "expected boolean/on/off"; return false; }
            next_cfg.normalize_packs = bval;
        } else if (key == "velocity_dynamics") {
            if (!parse_json_double(val, dval)) { err = "expected numeric 0.0..1.0"; return false; }
            next_cfg.velocity_dynamics = static_cast<float>(dval);
        } else if (key == "room_resonance") {
            if (!parse_json_double(val, dval)) { err = "expected numeric 0.0..1.0"; return false; }
            next_cfg.room_resonance = static_cast<float>(dval);
        } else if (key == "pitch_semitones") {
            if (!parse_json_double(val, dval)) { err = "expected numeric -6.0..6.0"; return false; }
            next_cfg.pitch_semitones = static_cast<float>(dval);
        } else if (key == "tone_tilt") {
            if (!parse_json_double(val, dval)) { err = "expected numeric -1.0..1.0"; return false; }
            next_cfg.tone_tilt = static_cast<float>(dval);
        } else if (key == "favorite_packs") {
            const auto* s = val ? val->as_string() : nullptr;
            if (!s) { err = "expected comma-separated pack names or 'none'"; return false; }
            next_cfg.favorite_packs.clear();
            if (*s != "none" && *s != "clear") {
                std::istringstream ss(*s);
                std::string tok;
                while (std::getline(ss, tok, ',')) {
                    const size_t start = tok.find_first_not_of(" \t");
                    const size_t end = tok.find_last_not_of(" \t");
                    if (start != std::string::npos) {
                        next_cfg.favorite_packs.push_back(tok.substr(start, end - start + 1));
                    }
                }
            }
        } else if (key == "stereo_pan_strength") {
            if (!parse_json_double(val, dval)) { err = "expected numeric 0.0..1.0"; return false; }
            next_cfg.stereo_pan_strength = static_cast<float>(dval);
        } else if (key == "key_up_gain") {
            if (!parse_json_double(val, dval)) { err = "expected numeric 0.0..1.5"; return false; }
            next_cfg.key_up_gain = static_cast<float>(dval);
        } else if (key == "max_repeat_hz") {
            if (!parse_json_double(val, dval)) { err = "expected numeric 1..100"; return false; }
            next_cfg.max_repeat_hz = static_cast<float>(dval);
        } else if (key == "margin_bell_mode") {
            const auto* s = val ? val->as_string() : nullptr;
            typewriter::MarginBellMode mode = next_cfg.margin_bell_mode;
            if (!s || !typewriter::parse_margin_bell_mode(*s, mode)) {
                err = "expected off, on_return, or at_column";
                return false;
            }
            next_cfg.margin_bell_mode = mode;
        } else if (key == "margin_bell_column") {
            if (!parse_json_double(val, dval)) { err = "expected numeric 1..240"; return false; }
            next_cfg.margin_bell_column = static_cast<uint32_t>(std::lround(dval));
        } else if (key == "idle_timeout_ms") {
            if (!parse_json_double(val, dval)) { err = "expected numeric 0..300000"; return false; }
            next_cfg.idle_timeout_ms = static_cast<uint32_t>(std::lround(dval));
        } else if (key == "app_rule") {
            const auto* s = val ? val->as_string() : nullptr;
            const size_t eq = s ? s->find('=') : std::string::npos;
            if (!s || eq == std::string::npos || eq == 0) {
                err = "expected app_rule value formatted as '<bundle_id>=<mute|pack|remove>'";
                return false;
            }
            const std::string bundle = s->substr(0, eq);
            const std::string target = s->substr(eq + 1);
            if (target.empty() || target == "remove" || target == "none") {
                next_cfg.app_rules.erase(bundle);
            } else {
                next_cfg.app_rules[bundle] = target;
            }
        } else {
            err = "unknown config key: " + key;
            return false;
        }

        typewriter::clamp_config(next_cfg);
        if (next_cfg.normalize_packs != cfg_.normalize_packs) {
            auto next_bank = load_bank_for_config(next_cfg, next_cfg.pack_name, err);
            if (!next_bank) {
                return false;
            }
            router_.update_slot_counts(*next_bank);
            mixer_.swap_sound_bank(std::move(next_bank), audio_.is_running());
            set_effective_pack_locked(next_cfg.pack_name);
        }

        cfg_ = std::move(next_cfg);
        enabled_.store(cfg_.enabled, std::memory_order_release);
        mixer_.set_room_resonance(cfg_.room_resonance);
        mixer_.set_tone_tilt(cfg_.tone_tilt);
        mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
        update_mixer_media_boost_locked();
        sync_current_device_profile_locked();
        audio_.set_idle_timeout_ms(cfg_.idle_timeout_ms);
        apply_hotkeys_locked();
        router_.update_config(cfg_);
        recompute_context_and_mute_locked();
        persist_config_locked();
        return true;
    }

    typewriter::JsonValue build_session_stats_json(const typewriter::SessionStatsSnapshot& ss) {
        typewriter::JsonValue::Object pk_obj;
        for (const auto& [pname, cnt] : ss.pack_counts) {
            pk_obj.emplace(pname, cnt);
        }
        typewriter::JsonValue::Object out;
        out.emplace("total_keystrokes", ss.total_keystrokes);
        out.emplace("current_wpm", ss.current_wpm);
        out.emplace("peak_wpm", ss.peak_wpm);
        out.emplace("pack_counts", typewriter::JsonValue(std::move(pk_obj)));
        return typewriter::JsonValue(std::move(out));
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
            const auto packs = collect_available_packs_locked();
            typewriter::JsonValue::Array packs_arr;
            packs_arr.reserve(packs.size());
            for (const auto& p : packs) {
                packs_arr.emplace_back(p);
            }

            typewriter::JsonValue::Object dev_obj;
            dev_obj.emplace("name", dev.name);
            dev_obj.emplace("uid", dev.uid);
            dev_obj.emplace("sample_rate", dev.sample_rate);
            dev_obj.emplace("buffer_frames", dev.buffer_frames);
            dev_obj.emplace("active", dev.active);
            dev_obj.emplace("is_builtin_speaker", dev.is_builtin_speaker);
            dev_obj.emplace("hogged", dev.hogged);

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

            const auto ss = session_stats_.snapshot(steady_now_ns());

            typewriter::JsonValue::Object out;
            out.emplace("ok", true);
            out.emplace("version", std::string(TYPEWRITERD_VERSION));
            out.emplace("enabled", enabled_.load(std::memory_order_relaxed));
            out.emplace("paused", paused_.load(std::memory_order_relaxed));
            out.emplace("effective_muted", effective_muted_.load(std::memory_order_relaxed));
            out.emplace("auto_mute_reason",
                        std::string(typewriter::to_string(
                            auto_mute_reason_.load(std::memory_order_relaxed))));
            out.emplace("input_active", input_started_);
            out.emplace("volume", static_cast<int>(std::lround(cfg_.volume * 100.0f)));
            out.emplace("pack", cfg_.pack_name);
            out.emplace("effective_pack", effective_pack_);
            out.emplace("available_packs", typewriter::JsonValue(std::move(packs_arr)));
            out.emplace("active_app", active_app_);
            out.emplace("builtin_speaker", audio_is_builtin_speaker_);
            out.emplace("mic_active", mic_active_);
            out.emplace("media_active", media_active_);
            out.emplace("media_boost_enabled", cfg_.media_boost_enabled);
            out.emplace("media_boost_db", static_cast<double>(cfg_.media_boost_db));
            out.emplace("media_boost_active",
                        media_active_ && cfg_.media_boost_enabled && (cfg_.media_boost_db > 0.05f));
            out.emplace("mute_on_builtin_speaker", cfg_.mute_on_builtin_speaker);
            out.emplace("mute_on_mic_active", cfg_.mute_on_mic_active);
            out.emplace("toggle_hotkey_enabled", cfg_.toggle_hotkey_enabled);
            out.emplace("toggle_hotkey", cfg_.toggle_hotkey);
            out.emplace("next_pack_hotkey", cfg_.next_pack_hotkey);
            out.emplace("low_cut_enabled", cfg_.low_cut_enabled);
            out.emplace("remember_device_profiles", cfg_.remember_device_profiles);
            out.emplace("show_session_stats", cfg_.show_session_stats);
            out.emplace("velocity_dynamics", static_cast<double>(cfg_.velocity_dynamics));
            out.emplace("room_resonance", static_cast<double>(cfg_.room_resonance));
            out.emplace("pitch_semitones", static_cast<double>(cfg_.pitch_semitones));
            out.emplace("tone_tilt", static_cast<double>(cfg_.tone_tilt));
            out.emplace("normalize_packs", cfg_.normalize_packs);
            typewriter::JsonValue::Array favs_arr;
            for (const auto& f : cfg_.favorite_packs) {
                favs_arr.emplace_back(f);
            }
            out.emplace("favorite_packs", typewriter::JsonValue(std::move(favs_arr)));
            out.emplace("audio_running", audio_.is_running());
            out.emplace("secure_input", input_started_ ? input_.is_secure_input_active()
                                                       : perms.secure_input_active);
            out.emplace("audio_device", typewriter::JsonValue(std::move(dev_obj)));
            out.emplace("permissions", typewriter::JsonValue(std::move(perm_obj)));
            out.emplace("stats", typewriter::JsonValue(std::move(stats_obj)));
            out.emplace("session_stats", build_session_stats_json(ss));
            return typewriter::JsonValue(std::move(out));
        }

        if (cmd == "stats") {
            bool do_reset = false;
            (void)parse_json_bool(req.find("reset"), do_reset);
            if (do_reset) {
                session_stats_.reset();
                status_bar_.refresh();
            }
            const auto ss = session_stats_.snapshot(steady_now_ns());
            typewriter::JsonValue::Object out;
            out.emplace("ok", true);
            out.emplace("reset", do_reset);
            out.emplace("total_keystrokes", ss.total_keystrokes);
            out.emplace("current_wpm", ss.current_wpm);
            out.emplace("peak_wpm", ss.peak_wpm);
            typewriter::JsonValue::Object pk_obj;
            for (const auto& [pname, cnt] : ss.pack_counts) {
                pk_obj.emplace(pname, cnt);
            }
            out.emplace("pack_counts", typewriter::JsonValue(std::move(pk_obj)));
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

        if (cmd == "set") {
            const auto* key_val = req.find("key");
            const auto* val = req.find("value");
            if (!key_val || !key_val->as_string() || key_val->as_string()->empty() || !val) {
                return make_error_response("set command requires 'key' and 'value'");
            }
            std::string set_err;
            bool ok = false;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                ok = handle_set_ipc_locked(*key_val->as_string(), val, set_err);
            }
            if (!ok) {
                return make_error_response(set_err);
            }
            status_bar_.refresh();
            return make_ok_message(*key_val->as_string() + " updated");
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
    std::string effective_pack_{"buckling"};
    std::string active_app_;
    std::string current_device_name_;
    std::string current_device_uid_;
    bool audio_is_builtin_speaker_ = false;
    bool mic_active_ = false;
    bool media_active_ = false;
    bool audio_hogged_ = false;
    typewriter::SessionStats session_stats_;
    std::atomic<uint16_t> active_pack_id_{0};
    typewriter::PolyphonicMixer mixer_;
    typewriter::KeyRouter router_;
    typewriter::macos::MacOSAudioBackend audio_;
    typewriter::macos::MacOSInputBackend input_;
    typewriter::macos::MacOSContextMonitor context_;
    typewriter::macos::MacOSConfigWatcher config_watcher_;
    typewriter::macos::MacOSPowerMonitor power_;
    typewriter::macos::MacOSPreferencesWindow prefs_window_;
    typewriter::macos::MacOSStatusBar status_bar_;
    typewriter::ipc::ControlServer ipc_;

    bool input_started_ = false;
    std::atomic<bool> enabled_{true};
    std::atomic<bool> paused_{false};
    std::atomic<bool> effective_muted_{false};
    std::atomic<typewriter::AutoMuteReason> auto_mute_reason_{typewriter::AutoMuteReason::None};
    std::atomic<bool> shutdown_requested_{false};
    std::shared_ptr<std::atomic<bool>> alive_flag_ = std::make_shared<std::atomic<bool>>(true);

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
