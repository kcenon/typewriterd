#include "typewriter/daemon/daemon_runtime.hpp"

#include "typewriter/audio/pack_importer.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/audio/wav_loader.hpp"
#include "typewriter/core/hotkey.hpp"
#include "typewriter/core/path_utils.hpp"
#include "typewriter/platform/i_audio_decoder.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <iostream>
#include <sstream>

namespace typewriter {
namespace {

constexpr uint32_t kSyntheticBellId = 0xFFFFFFFFu;

uint64_t steady_now_ns() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool parse_json_bool(const JsonValue* val, bool& out) noexcept {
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

bool parse_json_double(const JsonValue* val, double& out) noexcept {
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

JsonValue make_error_response(const std::string& msg) {
    JsonValue::Object obj;
    obj.emplace("ok", false);
    obj.emplace("error", msg);
    return JsonValue(std::move(obj));
}

JsonValue make_ok_message(const std::string& msg) {
    JsonValue::Object obj;
    obj.emplace("ok", true);
    obj.emplace("message", msg);
    return JsonValue(std::move(obj));
}

std::filesystem::path resolve_pack_dir_impl(const std::filesystem::path& user_packs_root,
                                            const std::filesystem::path& bundled_root,
                                            const std::string& pack_name) {
    std::error_code ec;
    const std::filesystem::path rel = path_from_utf8(pack_name);
    if (!user_packs_root.empty()) {
        const auto user_dir = user_packs_root / rel;
        if (std::filesystem::exists(user_dir / "pack.json", ec)) {
            return user_dir;
        }
    }
    if (!bundled_root.empty()) {
        const auto bundled_dir = bundled_root / rel;
        if (std::filesystem::exists(bundled_dir / "pack.json", ec)) {
            return bundled_dir;
        }
    }
    return user_packs_root / rel;
}

std::unique_ptr<SoundBank> load_bank_impl(const Config& cfg,
                                          const std::filesystem::path& bundled_root,
                                          const std::string& requested_pack,
                                          std::string& err) {
    const std::string& pack = requested_pack.empty() ? cfg.pack_name : requested_pack;
    if (auto builtin = synthesize_builtin_pack_by_name(pack, kCanonicalSampleRate)) {
        return builtin;
    }

    const std::filesystem::path packs_root =
        cfg.packs_dir.empty() ? default_packs_dir() : path_from_utf8(cfg.packs_dir);

    auto decoder = [](const std::filesystem::path& p,
                      double sr,
                      SampleBuffer& out,
                      std::string& dec_err) {
        return decode_platform_audio_file(p, sr, out, dec_err);
    };

    if (pack.empty() || pack == "buckling" || pack == "builtin") {
        const std::filesystem::path buckling_dir =
            resolve_pack_dir_impl(packs_root, bundled_root, "buckling");
        std::error_code ec;
        if (std::filesystem::exists(buckling_dir / "pack.json", ec)) {
            auto loaded = load_sound_pack(
                buckling_dir,
                kCanonicalSampleRate,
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
        return synthesize_builtin_buckling_bank(kCanonicalSampleRate);
    }

    const std::filesystem::path pack_dir = resolve_pack_dir_impl(packs_root, bundled_root, pack);
    return load_sound_pack(
        pack_dir,
        kCanonicalSampleRate,
        decoder,
        err,
        cfg.normalize_packs);
}

}  // namespace

int run_self_test_audio(IAudioBackend& audio,
                        const std::filesystem::path& bundled_packs_root) {
    Config cfg;
    clamp_config(cfg);
    cfg.volume = 0.70f;
    cfg.idle_timeout_ms = 600;
    cfg.margin_bell_mode = MarginBellMode::Off;

    std::string bank_err;
    auto bank = load_bank_impl(cfg, bundled_packs_root, cfg.pack_name, bank_err);
    if (!bank) {
        bank = synthesize_builtin_buckling_bank();
    }
    const auto* bank_ptr = bank.get();
    PolyphonicMixer mixer(std::move(bank), cfg.volume);
    KeyRouter router(cfg);

    AudioRenderHooks hooks{};
    hooks.context = &mixer;
    hooks.render = [](void* ctx, float* out_l, float* out_r, uint32_t frames) noexcept {
        static_cast<PolyphonicMixer*>(ctx)->render(out_l, out_r, frames);
    };
    hooks.silent_frames = [](void* ctx) noexcept -> uint64_t {
        return static_cast<PolyphonicMixer*>(ctx)->silent_frames();
    };
    hooks.reset_silent_frames = [](void* ctx) noexcept {
        static_cast<PolyphonicMixer*>(ctx)->reset_silent_frames();
    };
    hooks.on_sample_rate = [](void* ctx, double sr) noexcept {
        static_cast<PolyphonicMixer*>(ctx)->set_output_sample_rate(sr);
    };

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
            const auto cat = (i == 9) ? KeyCategory::Return
                             : (i % 5 == 4) ? KeyCategory::Space
                             : KeyCategory::NormalKey;
            const KeyEvent ev{
                static_cast<uint32_t>(cycle_num * 100 + i),
                cat,
                KeyAction::Down,
                InputSource::Synthetic,
                ts,
                static_cast<float>((i % 9) - 4) * 0.08f};
            std::array<SoundTrigger, 4> trigs{};
            const size_t n = router.route(ev, *bank_ptr, trigs.data(), trigs.size());
            for (size_t k = 0; k < n; ++k) {
                (void)mixer.enqueue(trigs[k]);
            }
            audio.request_wake();
            ts += 35'000'000ULL;
            std::this_thread::sleep_for(std::chrono::milliseconds(35));
        }

        bool woke = false;
        for (int i = 0; i < 20; ++i) {
            if (audio.is_running() && mixer.render_epoch() > epoch_before + 3) {
                woke = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        bool auto_slept = false;
        for (int i = 0; i < 30; ++i) {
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

DaemonRuntime::DaemonRuntime(DaemonOptions opts,
                             DaemonBackends backends,
                             DaemonPlatformHooks hooks)
    : opts_(std::move(opts)),
      backends_(backends),
      platform_(std::move(hooks)),
      mixer_(nullptr, 0.80f),
      router_(cfg_) {}

DaemonRuntime::~DaemonRuntime() {
    shutdown();
}

std::filesystem::path DaemonRuntime::resolve_pack_dir(
    const std::filesystem::path& user_packs_root,
    const std::string& pack_name) const {
    const std::filesystem::path bundled =
        platform_.bundled_packs_dir ? platform_.bundled_packs_dir() : std::filesystem::path{};
    return resolve_pack_dir_impl(user_packs_root, bundled, pack_name);
}

std::unique_ptr<SoundBank> DaemonRuntime::load_bank_for_config(
    const Config& cfg,
    const std::string& requested_pack,
    std::string& err) const {
    const std::filesystem::path bundled =
        platform_.bundled_packs_dir ? platform_.bundled_packs_dir() : std::filesystem::path{};
    return load_bank_impl(cfg, bundled, requested_pack, err);
}

void DaemonRuntime::refresh_tray() {
    if (backends_.tray) {
        backends_.tray->refresh();
    }
}

bool DaemonRuntime::start(std::string& err) {
    if (!backends_.audio) {
        err = "audio backend is null";
        return false;
    }

    if (opts_.has_custom_config || std::filesystem::exists(opts_.config_path)) {
        if (!load_config_file(opts_.config_path, cfg_, err)) {
            return false;
        }
    } else {
        clamp_config(cfg_);
    }

    auto bank = load_bank_for_config(cfg_, cfg_.pack_name, err);
    if (!bank) {
        std::cerr << "Warning: failed loading pack '" << cfg_.pack_name
                  << "' (" << err << "); falling back to buckling\n";
        cfg_.pack_name = "buckling";
        err.clear();
        bank = load_bank_for_config(cfg_, cfg_.pack_name, err);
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

    AudioRenderHooks hooks{};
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
    hooks.on_device_changed = [](void* ctx, const AudioDeviceInfo& info) {
        auto* self = static_cast<DaemonRuntime*>(ctx);
        if (!self || self->shutdown_requested_.load(std::memory_order_acquire)) {
            return;
        }
        const std::string name = info.name;
        const std::string uid = info.uid;
        const bool is_spk = info.is_builtin_speaker;
        const bool hogged = info.hogged;
        auto alive = self->alive_flag_;
        if (self->platform_.post_main) {
            self->platform_.post_main([self, alive, name, uid, is_spk, hogged]() {
                if (alive->load(std::memory_order_acquire)) {
                    self->handle_device_changed(name, uid, is_spk, hogged);
                }
            });
        }
    };

    if (!backends_.audio->initialize(hooks, cfg_.preferred_buffer_frames, cfg_.idle_timeout_ms, err)) {
        return false;
    }
    {
        const auto dev = backends_.audio->current_device();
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
                cfg_.device_profiles[current_device_uid_] = DeviceAudioProfile{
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

    if (!opts_.no_input && backends_.input) {
        if (platform_.request_initial_input_permission) {
            platform_.request_initial_input_permission();
        }
        apply_hotkeys_locked();
        auto alive = alive_flag_;
        backends_.input->set_toggle_hotkey_callback([this, alive]() {
            if (alive->load(std::memory_order_acquire) &&
                !shutdown_requested_.load(std::memory_order_acquire)) {
                (void)toggle_pause();
            }
        });
        backends_.input->set_next_pack_hotkey_callback([this, alive]() {
            if (alive->load(std::memory_order_acquire) &&
                !shutdown_requested_.load(std::memory_order_acquire)) {
                cycle_next_pack();
            }
        });
        backends_.input->set_permissions_changed_callback(
            [this, alive](const PermissionStatus&) {
                if (alive->load(std::memory_order_acquire) &&
                    !shutdown_requested_.load(std::memory_order_acquire)) {
                    refresh_tray();
                }
            });
        if (!backends_.input->start([this](const KeyEvent& ev) { on_key_event(ev); }, err)) {
            shutdown();
            return false;
        }
        input_started_ = true;

        if (backends_.context) {
            backends_.context->start(
                [this, alive](const std::string& app_id) {
                    if (platform_.post_main) {
                        platform_.post_main([this, alive, app_id]() {
                            if (alive->load(std::memory_order_acquire)) {
                                handle_app_changed(app_id);
                            }
                        });
                    }
                },
                [this, alive](bool mic_active) {
                    if (platform_.post_main) {
                        platform_.post_main([this, alive, mic_active]() {
                            if (alive->load(std::memory_order_acquire)) {
                                handle_mic_changed(mic_active);
                            }
                        });
                    }
                },
                [this, alive](bool media_active) {
                    if (platform_.post_main) {
                        platform_.post_main([this, alive, media_active]() {
                            if (alive->load(std::memory_order_acquire)) {
                                handle_media_changed(media_active);
                            }
                        });
                    }
                },
                [this, alive](bool elevated_blocked) {
                    if (platform_.post_main) {
                        platform_.post_main([this, alive, elevated_blocked]() {
                            if (alive->load(std::memory_order_acquire)) {
                                handle_elevated_changed(elevated_blocked);
                            }
                        });
                    }
                });
            active_app_ = backends_.context->active_app_id();
            mic_active_ = backends_.context->is_mic_active();
            media_active_ = backends_.context->is_media_active();
            elevated_blocked_ = backends_.context->is_elevated_window_blocked();
        }
    }

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        update_mixer_media_boost_locked();
        recompute_context_and_mute_locked();
    }

    if (backends_.config_watcher) {
        auto alive = alive_flag_;
        backends_.config_watcher->start(opts_.config_path, [this, alive]() {
            if (platform_.post_main) {
                platform_.post_main([this, alive]() {
                    if (alive->load(std::memory_order_acquire) &&
                        !shutdown_requested_.load(std::memory_order_acquire)) {
                        std::string reload_err;
                        (void)reload_all(reload_err);
                    }
                });
            }
        });
    }

    if (backends_.power) {
        backends_.power->start(
            [this]() {
                router_.request_reset();
                if (backends_.audio) {
                    backends_.audio->sleep_now();
                }
            },
            [this]() {
                if (input_started_ && backends_.input) {
                    backends_.input->recover_after_wake();
                }
            });
    }

    if (!ipc_.start(
            opts_.socket_path,
            [this](const JsonValue& req) { return handle_ipc(req); },
            err)) {
        shutdown();
        return false;
    }

    return true;
}

void DaemonRuntime::start_status_bar() {
    if (!backends_.tray) {
        return;
    }
    StatusBarActions actions{};
    actions.get_snapshot = [this]() { return build_status_bar_snapshot(); };
    actions.toggle_pause = [this]() { (void)toggle_pause(); };
    actions.set_volume_pct = [this](int pct) { (void)set_volume_pct(pct); };
    actions.select_pack = [this](const std::string& name) {
        std::string err;
        (void)select_pack(name, err);
    };
    actions.toggle_favorite_current_pack = [this]() { toggle_favorite_current_pack(); };
    actions.toggle_mute_active_app = [this]() { toggle_mute_active_app(); };
    actions.bind_pack_active_app = [this]() { bind_pack_active_app(); };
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
        refresh_tray();
    };
    actions.toggle_mute_on_mic = [this]() {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cfg_.mute_on_mic_active = !cfg_.mute_on_mic_active;
            persist_config_locked();
            recompute_context_and_mute_locked();
        }
        refresh_tray();
    };
    actions.toggle_hotkey = [this]() {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cfg_.toggle_hotkey_enabled = !cfg_.toggle_hotkey_enabled;
            apply_hotkeys_locked();
            persist_config_locked();
        }
        refresh_tray();
    };
    actions.toggle_low_cut = [this]() {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cfg_.low_cut_enabled = !cfg_.low_cut_enabled;
            mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
            sync_current_device_profile_locked();
            persist_config_locked();
        }
        refresh_tray();
    };
    actions.toggle_media_boost = [this]() {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cfg_.media_boost_enabled = !cfg_.media_boost_enabled;
            update_mixer_media_boost_locked();
            persist_config_locked();
        }
        refresh_tray();
    };
    actions.open_preferences = [this]() { open_preferences_window(); };
    actions.reload_config = [this]() {
        std::string err;
        (void)reload_all(err);
    };
    actions.check_updates = [this]() {
        if (platform_.check_updates) {
            platform_.check_updates(platform_.version);
        }
    };
    actions.quit_app = [this]() { request_shutdown(); };
    backends_.tray->start(std::move(actions));
}

void DaemonRuntime::request_shutdown() {
    alive_flag_->store(false, std::memory_order_release);
    if (shutdown_requested_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    if (platform_.request_loop_stop) {
        platform_.request_loop_stop();
    }
}

void DaemonRuntime::shutdown() {
    alive_flag_->store(false, std::memory_order_release);
    if (backends_.preferences) {
        backends_.preferences->close();
    }
    if (backends_.config_watcher) {
        backends_.config_watcher->stop();
    }
    if (backends_.context) {
        backends_.context->stop();
    }
    if (backends_.tray) {
        backends_.tray->stop();
    }
    ipc_.stop();
    if (backends_.power) {
        backends_.power->stop();
    }
    if (input_started_ && backends_.input) {
        backends_.input->stop();
        input_started_ = false;
    }
    if (backends_.audio) {
        backends_.audio->shutdown();
    }
    if (debug_thread_.joinable()) {
        debug_stop_.store(true, std::memory_order_release);
        debug_thread_.join();
    }
}

void DaemonRuntime::set_effective_pack_locked(const std::string& pack) {
    effective_pack_ = pack;
    active_pack_id_.store(session_stats_.register_pack_name(pack), std::memory_order_relaxed);
}

void DaemonRuntime::sync_current_device_profile_locked() {
    if (cfg_.remember_device_profiles && !current_device_uid_.empty()) {
        cfg_.device_profiles[current_device_uid_] = DeviceAudioProfile{
            cfg_.volume,
            cfg_.room_resonance,
            cfg_.low_cut_enabled,
            cfg_.pack_name,
            cfg_.pitch_semitones,
            cfg_.tone_tilt};
    }
}

void DaemonRuntime::apply_hotkeys_locked() {
    if (!backends_.input) {
        return;
    }
    HotkeySpec t_spec{};
    if (parse_hotkey(cfg_.toggle_hotkey, t_spec)) {
        backends_.input->set_toggle_hotkey_spec(cfg_.toggle_hotkey_enabled, t_spec);
    } else {
        backends_.input->set_toggle_hotkey_enabled(cfg_.toggle_hotkey_enabled);
    }
    HotkeySpec n_spec{};
    if (!parse_hotkey(cfg_.next_pack_hotkey, n_spec)) {
        n_spec = HotkeySpec{};
    }
    backends_.input->set_next_pack_hotkey_spec(n_spec);
}

void DaemonRuntime::persist_config_locked() {
    if (backends_.config_watcher) {
        backends_.config_watcher->suppress_next_change();
    }
    std::string save_err;
    (void)save_config_file(opts_.config_path, cfg_, save_err);
}

void DaemonRuntime::recompute_context_and_mute_locked() {
    std::string matched_val;
    const bool has_rule = evaluate_app_rule(cfg_.app_rules, active_app_, matched_val);

    const bool sec = input_started_ && backends_.input && backends_.input->is_secure_input_active();
    const bool elev = input_started_ && elevated_blocked_;
    const bool spk = cfg_.mute_on_builtin_speaker && audio_is_builtin_speaker_;
    const bool mic = cfg_.mute_on_mic_active && mic_active_;
    const bool rule_mute = has_rule && (matched_val == "mute");

    AutoMuteReason reason = AutoMuteReason::None;
    if (sec) {
        reason = AutoMuteReason::SecureInput;
    } else if (elev) {
        reason = AutoMuteReason::ElevatedWindow;
    } else if (spk) {
        reason = AutoMuteReason::BuiltinSpeaker;
    } else if (mic) {
        reason = AutoMuteReason::MicActive;
    } else if (rule_mute) {
        reason = AutoMuteReason::AppRule;
    }

    const bool manual = paused_.load(std::memory_order_acquire);
    const bool muted = !cfg_.enabled || manual || reason != AutoMuteReason::None;
    auto_mute_reason_.store(reason, std::memory_order_release);
    effective_muted_.store(muted, std::memory_order_release);
    if (muted && backends_.audio && backends_.audio->is_running()) {
        backends_.audio->sleep_now();
    }

    const std::string target_pack = (has_rule && !rule_mute) ? matched_val : cfg_.pack_name;
    if (target_pack != effective_pack_) {
        std::string pack_err;
        auto next_bank = load_bank_for_config(cfg_, target_pack, pack_err);
        if (next_bank) {
            router_.update_slot_counts(*next_bank);
            mixer_.swap_sound_bank(
                std::move(next_bank), backends_.audio && backends_.audio->is_running());
            set_effective_pack_locked(target_pack);
        }
    }
}

void DaemonRuntime::handle_device_changed(const std::string& dev_name,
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
    refresh_tray();
}

void DaemonRuntime::toggle_favorite_current_pack() {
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
    refresh_tray();
}

void DaemonRuntime::toggle_mute_active_app() {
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
    refresh_tray();
}

void DaemonRuntime::bind_pack_active_app() {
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
    refresh_tray();
}

void DaemonRuntime::cycle_next_pack() {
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

void DaemonRuntime::handle_app_changed(const std::string& app_id) {
    if (shutdown_requested_.load(std::memory_order_acquire)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        active_app_ = app_id;
        recompute_context_and_mute_locked();
    }
    refresh_tray();
}

void DaemonRuntime::handle_mic_changed(bool mic_active) {
    if (shutdown_requested_.load(std::memory_order_acquire)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        mic_active_ = mic_active;
        recompute_context_and_mute_locked();
    }
    refresh_tray();
}

void DaemonRuntime::handle_elevated_changed(bool elevated_blocked) {
    if (shutdown_requested_.load(std::memory_order_acquire)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        elevated_blocked_ = elevated_blocked;
        recompute_context_and_mute_locked();
    }
    refresh_tray();
}

void DaemonRuntime::update_mixer_media_boost_locked() {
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

void DaemonRuntime::handle_media_changed(bool media_active) {
    if (shutdown_requested_.load(std::memory_order_acquire)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        media_active_ = media_active;
        update_mixer_media_boost_locked();
    }
    refresh_tray();
}

std::vector<std::string> DaemonRuntime::collect_available_packs_locked() const {
    std::vector<std::string> packs = {"buckling"};
    for (const auto& desc : builtin_dsp_packs()) {
        packs.emplace_back(desc.id);
    }
    const std::filesystem::path packs_root =
        cfg_.packs_dir.empty() ? default_packs_dir() : path_from_utf8(cfg_.packs_dir);
    auto scan_packs = [&](const std::filesystem::path& dir) {
        std::error_code ec;
        if (dir.empty() || !std::filesystem::exists(dir, ec)) {
            return;
        }
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (entry.is_directory(ec) &&
                std::filesystem::exists(entry.path() / "pack.json", ec)) {
                const std::string name = path_to_utf8(entry.path().filename());
                if (std::find(packs.begin(), packs.end(), name) == packs.end()) {
                    packs.push_back(name);
                }
            }
        }
    };
    scan_packs(packs_root);
    if (platform_.bundled_packs_dir) {
        scan_packs(platform_.bundled_packs_dir());
    }
    return packs;
}

void DaemonRuntime::open_preferences_window() {
    if (!backends_.preferences) {
        return;
    }
    PreferencesSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        snap.version = platform_.version;
        snap.cfg = cfg_;
        snap.available_packs = collect_available_packs_locked();
        snap.active_app = active_app_;
        snap.current_device_name = current_device_name_;
        snap.current_device_uid = current_device_uid_;
        snap.stats = session_stats_.snapshot(steady_now_ns());
    }

    if (platform_.enumerate_running_apps) {
        snap.running_apps = platform_.enumerate_running_apps();
        std::sort(snap.running_apps.begin(), snap.running_apps.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
    }

    PreferencesCallbacks cbs;
    cbs.apply_config = [this](const Config& next, bool save_disk) {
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
            dest_packs = cfg_.packs_dir.empty() ? default_packs_dir()
                                                : path_from_utf8(cfg_.packs_dir);
        }
        ImportedPackSummary sum{};
        auto decoder = [](const std::filesystem::path& p,
                          double sr,
                          SampleBuffer& out,
                          std::string& dec_err) {
            return decode_platform_audio_file(p, sr, out, dec_err);
        };
        if (!import_external_pack(src_dir, dest_packs, "", decoder, sum, err)) {
            return false;
        }
        out_pack = sum.pack_name;
        return select_pack(out_pack, err);
    };
    cbs.open_packs_folder = [this]() {
        std::filesystem::path packs_dir;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            packs_dir = cfg_.packs_dir.empty() ? default_packs_dir()
                                               : path_from_utf8(cfg_.packs_dir);
        }
        std::error_code ec;
        std::filesystem::create_directories(packs_dir, ec);
        if (platform_.open_folder) {
            platform_.open_folder(packs_dir);
        }
    };
    cbs.check_updates = [this]() {
        if (platform_.check_updates) {
            platform_.check_updates(platform_.version);
        }
    };
    cbs.reload_config = [this]() {
        std::string err;
        (void)reload_all(err);
    };
    cbs.get_stats = [this]() { return session_stats_.snapshot(steady_now_ns()); };
    cbs.reset_stats = [this]() {
        session_stats_.reset();
        refresh_tray();
    };
    backends_.preferences->show(snap, std::move(cbs));
}

bool DaemonRuntime::apply_updated_config(Config next_cfg, bool save_disk, std::string& err) {
    clamp_config(next_cfg);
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
            mixer_.swap_sound_bank(
                std::move(next_bank), backends_.audio && backends_.audio->is_running());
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
        if (backends_.audio) {
            backends_.audio->set_idle_timeout_ms(cfg_.idle_timeout_ms);
            backends_.audio->set_preferred_buffer_frames(cfg_.preferred_buffer_frames);
        }
        apply_hotkeys_locked();
        router_.update_config(cfg_);
        recompute_context_and_mute_locked();
        if (save_disk) {
            persist_config_locked();
        }
    }
    refresh_tray();
    return true;
}

StatusBarSnapshot DaemonRuntime::build_status_bar_snapshot() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    const PermissionStatus perms =
        backends_.input ? backends_.input->check_permissions() : PermissionStatus{true, true, false};
    StatusBarSnapshot snap;
    snap.version = platform_.version;
    snap.enabled = enabled_.load(std::memory_order_relaxed);
    snap.paused = paused_.load(std::memory_order_relaxed);
    snap.volume_pct = static_cast<int>(std::lround(cfg_.volume * 100.0f));
    snap.active_pack = cfg_.pack_name;
    snap.effective_pack = effective_pack_;
    snap.available_packs = collect_available_packs_locked();
    snap.favorite_packs = cfg_.favorite_packs;
    if (!active_app_.empty()) {
        std::string matched;
        if (evaluate_app_rule(cfg_.app_rules, active_app_, matched)) {
            snap.active_app_rule = matched;
        }
        snap.active_app_has_exact_rule =
            (cfg_.app_rules.find(active_app_) != cfg_.app_rules.end());
    }
    snap.cg_granted = perms.cg_listen_access;
    snap.hid_granted = perms.hid_listen_access;
    snap.secure_input =
        (input_started_ && backends_.input) ? backends_.input->is_secure_input_active()
                                            : perms.secure_input_active;
    snap.elevated_blocked = elevated_blocked_;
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

void DaemonRuntime::set_paused_state(bool paused) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        paused_.store(paused, std::memory_order_release);
        recompute_context_and_mute_locked();
    }
    refresh_tray();
}

bool DaemonRuntime::toggle_pause() {
    bool now_paused = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        now_paused = !paused_.load(std::memory_order_acquire);
        paused_.store(now_paused, std::memory_order_release);
        recompute_context_and_mute_locked();
    }
    refresh_tray();
    return now_paused;
}

int DaemonRuntime::set_volume_pct(int raw_pct) {
    const int pct = std::clamp(raw_pct, 0, 100);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cfg_.volume = static_cast<float>(pct) / 100.0f;
        mixer_.set_master_gain(cfg_.volume);
        sync_current_device_profile_locked();
    }
    refresh_tray();
    return pct;
}

bool DaemonRuntime::select_pack(const std::string& name, std::string& err) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        Config next_cfg = cfg_;
        next_cfg.pack_name = name;
        auto next_bank = load_bank_for_config(next_cfg, next_cfg.pack_name, err);
        if (!next_bank) {
            return false;
        }
        router_.update_slot_counts(*next_bank);
        mixer_.swap_sound_bank(
            std::move(next_bank), backends_.audio && backends_.audio->is_running());
        cfg_.pack_name = next_cfg.pack_name;
        set_effective_pack_locked(cfg_.pack_name);
        sync_current_device_profile_locked();
        recompute_context_and_mute_locked();
        persist_config_locked();
    }
    refresh_tray();
    return true;
}

bool DaemonRuntime::reload_all(std::string& err) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        Config next_cfg;
        if (opts_.has_custom_config || std::filesystem::exists(opts_.config_path)) {
            if (!load_config_file(opts_.config_path, next_cfg, err)) {
                return false;
            }
        } else {
            next_cfg = cfg_;
            clamp_config(next_cfg);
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
        if (backends_.audio) {
            backends_.audio->set_idle_timeout_ms(cfg_.idle_timeout_ms);
            backends_.audio->set_preferred_buffer_frames(cfg_.preferred_buffer_frames);
        }
        apply_hotkeys_locked();
        router_.update_config(cfg_);
        router_.update_slot_counts(*next_bank);
        mixer_.swap_sound_bank(
            std::move(next_bank), backends_.audio && backends_.audio->is_running());
        recompute_context_and_mute_locked();
    }
    refresh_tray();
    return true;
}

bool DaemonRuntime::trigger_test(const std::string& cat_str, std::string& err) {
    if (cat_str == "preview" || cat_str == "rhythm") {
        struct PreviewStep {
            uint32_t delay_ms;
            KeyCategory cat;
            float pan;
            uint32_t id;
        };
        static constexpr PreviewStep kSteps[] = {
            {0, KeyCategory::NormalKey, -0.35f, 0x31000001u},
            {95, KeyCategory::NormalKey, -0.12f, 0x31000002u},
            {185, KeyCategory::NormalKey, 0.15f, 0x31000003u},
            {280, KeyCategory::NormalKey, 0.32f, 0x31000004u},
            {385, KeyCategory::Space, 0.0f, 0x31000005u},
            {525, KeyCategory::Return, 0.25f, 0x31000006u},
        };
        auto alive = alive_flag_;
        for (const auto& st : kSteps) {
            auto fire = [this, alive, st]() {
                if (!alive->load(std::memory_order_acquire) ||
                    shutdown_requested_.load(std::memory_order_acquire)) {
                    return;
                }
                KeyEvent step_ev{};
                step_ev.physical_id = st.id;
                step_ev.category = st.cat;
                step_ev.action = KeyAction::Down;
                step_ev.source = InputSource::Synthetic;
                step_ev.timestamp_ns = steady_now_ns();
                step_ev.pan_hint = st.pan;
                if (input_started_ && backends_.input) {
                    backends_.input->inject_synthetic(step_ev);
                } else {
                    std::lock_guard<std::mutex> lock(synthetic_noinput_mutex_);
                    on_key_event(step_ev);
                }
            };
            if (platform_.post_delayed) {
                platform_.post_delayed(st.delay_ms, std::move(fire));
            } else if (st.delay_ms == 0) {
                fire();
            }
        }
        return true;
    }

    KeyEvent ev{};
    ev.action = KeyAction::Down;
    ev.source = InputSource::Synthetic;
    ev.timestamp_ns = steady_now_ns();
    ev.pan_hint = 0.0f;

    if (cat_str == "bell" || cat_str == "margin_bell") {
        ev.physical_id = kSyntheticBellId;
        ev.category = KeyCategory::Return;
    } else {
        KeyCategory cat = KeyCategory::NormalKey;
        if (!parse_key_category(cat_str, cat)) {
            err = "unknown key category: " + cat_str;
            return false;
        }
        ev.physical_id = 0x30000000u | static_cast<uint32_t>(cat);
        ev.category = cat;
    }

    if (input_started_ && backends_.input) {
        backends_.input->inject_synthetic(ev);
    } else {
        std::lock_guard<std::mutex> lock(synthetic_noinput_mutex_);
        on_key_event(ev);
    }
    return true;
}

void DaemonRuntime::on_key_event(const KeyEvent& ev) noexcept {
    events_received_.fetch_add(1, std::memory_order_relaxed);
    if (opts_.debug_events) {
        (void)debug_ring_.try_push(DebugEventRecord{
            ev.category, ev.action, ev.source, ev.pan_hint});
    }
    if (effective_muted_.load(std::memory_order_relaxed) ||
        (input_started_ && backends_.input && backends_.input->is_secure_input_active())) {
        return;
    }

    if (ev.source == InputSource::Synthetic &&
        ev.physical_id == kSyntheticBellId) {
        const SoundTrigger bell{kSlotMarginBell, 0, 0.85f, 1.0f, 0.12f};
        if (mixer_.enqueue(bell)) {
            triggers_emitted_.fetch_add(1, std::memory_order_relaxed);
            if (backends_.audio) {
                backends_.audio->request_wake();
            }
        }
        return;
    }

    if (ev.action == KeyAction::Down && ev.source != InputSource::Synthetic) {
        session_stats_.record_keydown_lockfree(
            ev.timestamp_ns, active_pack_id_.load(std::memory_order_relaxed));
    }

    std::array<SoundTrigger, 4> trigs{};
    const size_t n = router_.route(ev, trigs.data(), trigs.size());
    for (size_t i = 0; i < n; ++i) {
        if (mixer_.enqueue(trigs[i])) {
            triggers_emitted_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    if (n > 0 && backends_.audio) {
        backends_.audio->request_wake();
    }
}

void DaemonRuntime::debug_log_loop() {
    while (!debug_stop_.load(std::memory_order_acquire)) {
        DebugEventRecord rec{};
        bool printed = false;
        while (debug_ring_.try_pop(rec)) {
            std::cout << "[event] category=" << to_string(rec.category)
                      << " action=" << to_string(rec.action)
                      << " source=" << to_string(rec.source)
                      << " pan=" << rec.pan << '\n';
            printed = true;
        }
        if (printed) {
            std::cout.flush();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
}

bool DaemonRuntime::handle_set_ipc_locked(const std::string& key,
                                          const JsonValue* val,
                                          std::string& err) {
    Config next_cfg = cfg_;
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
        HotkeySpec spec{};
        if (!s || !parse_hotkey(*s, spec)) {
            err = "invalid hotkey format (e.g. ctrl+opt+cmd+m or ctrl+alt+shift+m)";
            return false;
        }
        next_cfg.toggle_hotkey = spec.empty() ? std::string() : format_hotkey(spec);
        next_cfg.toggle_hotkey_enabled = !next_cfg.toggle_hotkey.empty();
    } else if (key == "next_pack_hotkey") {
        const auto* s = val ? val->as_string() : nullptr;
        HotkeySpec spec{};
        if (!s || !parse_hotkey(*s, spec)) {
            err = "invalid hotkey format (e.g. ctrl+opt+cmd+p or none)";
            return false;
        }
        next_cfg.next_pack_hotkey = spec.empty() ? std::string() : format_hotkey(spec);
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
        MarginBellMode mode = next_cfg.margin_bell_mode;
        if (!s || !parse_margin_bell_mode(*s, mode)) {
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
            err = "expected app_rule value formatted as '<app_id>=<mute|pack|remove>'";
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

    clamp_config(next_cfg);
    if (next_cfg.normalize_packs != cfg_.normalize_packs) {
        auto next_bank = load_bank_for_config(next_cfg, next_cfg.pack_name, err);
        if (!next_bank) {
            return false;
        }
        router_.update_slot_counts(*next_bank);
        mixer_.swap_sound_bank(
            std::move(next_bank), backends_.audio && backends_.audio->is_running());
        set_effective_pack_locked(next_cfg.pack_name);
    }

    cfg_ = std::move(next_cfg);
    enabled_.store(cfg_.enabled, std::memory_order_release);
    mixer_.set_room_resonance(cfg_.room_resonance);
    mixer_.set_tone_tilt(cfg_.tone_tilt);
    mixer_.set_low_cut_enabled(cfg_.low_cut_enabled);
    update_mixer_media_boost_locked();
    sync_current_device_profile_locked();
    if (backends_.audio) {
        backends_.audio->set_idle_timeout_ms(cfg_.idle_timeout_ms);
    }
    apply_hotkeys_locked();
    router_.update_config(cfg_);
    recompute_context_and_mute_locked();
    persist_config_locked();
    return true;
}

JsonValue DaemonRuntime::build_session_stats_json(const SessionStatsSnapshot& ss) {
    JsonValue::Object pk_obj;
    for (const auto& [pname, cnt] : ss.pack_counts) {
        pk_obj.emplace(pname, cnt);
    }
    JsonValue::Object out;
    out.emplace("total_keystrokes", ss.total_keystrokes);
    out.emplace("current_wpm", ss.current_wpm);
    out.emplace("peak_wpm", ss.peak_wpm);
    out.emplace("pack_counts", JsonValue(std::move(pk_obj)));
    return JsonValue(std::move(out));
}

JsonValue DaemonRuntime::handle_ipc(const JsonValue& req) {
    const auto* cmd_val = req.find("cmd");
    if (!cmd_val || !cmd_val->as_string()) {
        return make_error_response("missing string field 'cmd'");
    }
    const std::string& cmd = *cmd_val->as_string();

    if (cmd == "status") {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const auto dev = backends_.audio ? backends_.audio->current_device() : AudioDeviceInfo{};
        const auto perms =
            backends_.input ? backends_.input->check_permissions() : PermissionStatus{};
        const auto packs = collect_available_packs_locked();
        JsonValue::Array packs_arr;
        packs_arr.reserve(packs.size());
        for (const auto& p : packs) {
            packs_arr.emplace_back(p);
        }

        JsonValue::Object dev_obj;
        dev_obj.emplace("name", dev.name);
        dev_obj.emplace("uid", dev.uid);
        dev_obj.emplace("sample_rate", dev.sample_rate);
        dev_obj.emplace("buffer_frames", dev.buffer_frames);
        dev_obj.emplace("active", dev.active);
        dev_obj.emplace("is_builtin_speaker", dev.is_builtin_speaker);
        dev_obj.emplace("hogged", dev.hogged);

        JsonValue::Object perm_obj;
        perm_obj.emplace("cg_listen_access", perms.cg_listen_access);
        perm_obj.emplace("hid_listen_access", perms.hid_listen_access);
        perm_obj.emplace("secure_input_active", perms.secure_input_active);

        JsonValue::Object stats_obj;
        stats_obj.emplace("events_received", events_received_.load(std::memory_order_relaxed));
        stats_obj.emplace("events_deduped", router_.deduped_count());
        stats_obj.emplace("triggers_emitted", triggers_emitted_.load(std::memory_order_relaxed));
        stats_obj.emplace("triggers_dropped", mixer_.triggers_dropped());
        stats_obj.emplace("tap_timeouts",
                          backends_.input ? backends_.input->tap_timeout_count() : 0ULL);
        stats_obj.emplace("voices_stolen", mixer_.voices_stolen());

        const auto ss = session_stats_.snapshot(steady_now_ns());

        JsonValue::Object out;
        out.emplace("ok", true);
        out.emplace("version", platform_.version);
        out.emplace("enabled", enabled_.load(std::memory_order_relaxed));
        out.emplace("paused", paused_.load(std::memory_order_relaxed));
        out.emplace("effective_muted", effective_muted_.load(std::memory_order_relaxed));
        out.emplace("auto_mute_reason",
                    std::string(to_string(auto_mute_reason_.load(std::memory_order_relaxed))));
        out.emplace("input_active", input_started_);
        out.emplace("volume", static_cast<int>(std::lround(cfg_.volume * 100.0f)));
        out.emplace("pack", cfg_.pack_name);
        out.emplace("effective_pack", effective_pack_);
        out.emplace("available_packs", JsonValue(std::move(packs_arr)));
        out.emplace("active_app", active_app_);
        out.emplace("builtin_speaker", audio_is_builtin_speaker_);
        out.emplace("mic_active", mic_active_);
        out.emplace("media_active", media_active_);
        out.emplace("elevated_window", elevated_blocked_);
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
        JsonValue::Array favs_arr;
        for (const auto& f : cfg_.favorite_packs) {
            favs_arr.emplace_back(f);
        }
        out.emplace("favorite_packs", JsonValue(std::move(favs_arr)));
        out.emplace("audio_running", backends_.audio && backends_.audio->is_running());
        out.emplace("secure_input",
                    (input_started_ && backends_.input) ? backends_.input->is_secure_input_active()
                                                        : perms.secure_input_active);
        out.emplace("audio_device", JsonValue(std::move(dev_obj)));
        out.emplace("permissions", JsonValue(std::move(perm_obj)));
        out.emplace("stats", JsonValue(std::move(stats_obj)));
        out.emplace("session_stats", build_session_stats_json(ss));
        return JsonValue(std::move(out));
    }

    if (cmd == "stats") {
        bool do_reset = false;
        (void)parse_json_bool(req.find("reset"), do_reset);
        if (do_reset) {
            session_stats_.reset();
            refresh_tray();
        }
        const auto ss = session_stats_.snapshot(steady_now_ns());
        JsonValue::Object out;
        out.emplace("ok", true);
        out.emplace("reset", do_reset);
        out.emplace("total_keystrokes", ss.total_keystrokes);
        out.emplace("current_wpm", ss.current_wpm);
        out.emplace("peak_wpm", ss.peak_wpm);
        JsonValue::Object pk_obj;
        for (const auto& [pname, cnt] : ss.pack_counts) {
            pk_obj.emplace(pname, cnt);
        }
        out.emplace("pack_counts", JsonValue(std::move(pk_obj)));
        return JsonValue(std::move(out));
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
        refresh_tray();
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

}  // namespace typewriter
