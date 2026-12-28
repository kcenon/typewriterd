#pragma once

#include "typewriter/audio/polyphonic_mixer.hpp"
#include "typewriter/core/config.hpp"
#include "typewriter/core/json.hpp"
#include "typewriter/core/key_router.hpp"
#include "typewriter/core/session_stats.hpp"
#include "typewriter/core/spsc_ring_buffer.hpp"
#include "typewriter/ipc/control_protocol.hpp"
#include "typewriter/platform/i_audio_backend.hpp"
#include "typewriter/platform/i_config_watcher.hpp"
#include "typewriter/platform/i_context_monitor.hpp"
#include "typewriter/platform/i_input_backend.hpp"
#include "typewriter/platform/i_power_monitor.hpp"
#include "typewriter/platform/ui_types.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace typewriter {

struct DaemonOptions {
    bool check_permissions = false;
    bool self_test_audio = false;
    bool debug_events = false;
    bool foreground = false;
    bool no_input = false;
    bool no_menubar = false;
    bool has_custom_config = false;
    std::filesystem::path config_path = default_config_path();
    std::filesystem::path socket_path = ipc::default_socket_path();
};

struct DaemonPlatformHooks {
    std::string version;
    std::function<void(std::function<void()>)> post_main;
    std::function<void(uint32_t delay_ms, std::function<void()>)> post_delayed;
    std::function<void()> request_loop_stop;
    std::function<std::filesystem::path()> bundled_packs_dir;
    std::function<std::vector<std::pair<std::string, std::string>>()> enumerate_running_apps;
    std::function<void(const std::filesystem::path&)> open_folder;
    std::function<void(const std::string& current_version)> check_updates;
    std::function<void()> request_initial_input_permission;
};

struct DaemonBackends {
    IAudioBackend* audio = nullptr;
    IInputBackend* input = nullptr;
    IContextMonitor* context = nullptr;
    IConfigWatcher* config_watcher = nullptr;
    IPowerMonitor* power = nullptr;
    ITrayController* tray = nullptr;
    IPreferencesWindow* preferences = nullptr;
};

[[nodiscard]] int run_self_test_audio(IAudioBackend& audio,
                                      const std::filesystem::path& bundled_packs_root);

class DaemonRuntime {
public:
    DaemonRuntime(DaemonOptions opts,
                  DaemonBackends backends,
                  DaemonPlatformHooks hooks);
    ~DaemonRuntime();

    DaemonRuntime(const DaemonRuntime&) = delete;
    DaemonRuntime& operator=(const DaemonRuntime&) = delete;

    [[nodiscard]] bool start(std::string& err);
    void start_status_bar();
    void request_shutdown();
    void shutdown();

private:
    struct DebugEventRecord {
        KeyCategory category;
        KeyAction action;
        InputSource source;
        float pan;
    };

    std::filesystem::path resolve_pack_dir(const std::filesystem::path& user_packs_root,
                                           const std::string& pack_name) const;
    std::unique_ptr<SoundBank> load_bank_for_config(const Config& cfg,
                                                    const std::string& requested_pack,
                                                    std::string& err) const;
    void set_effective_pack_locked(const std::string& pack);
    void sync_current_device_profile_locked();
    void apply_hotkeys_locked();
    void persist_config_locked();
    void recompute_context_and_mute_locked();
    void handle_device_changed(const std::string& dev_name,
                               const std::string& dev_uid,
                               bool is_builtin_speaker,
                               bool hogged);
    void toggle_favorite_current_pack();
    void toggle_mute_active_app();
    void bind_pack_active_app();
    void cycle_next_pack();
    void handle_app_changed(const std::string& app_id);
    void handle_mic_changed(bool mic_active);
    void handle_elevated_changed(bool elevated_blocked);
    void update_mixer_media_boost_locked();
    void handle_media_changed(bool media_active);
    std::vector<std::string> collect_available_packs_locked() const;
    void open_preferences_window();
    bool apply_updated_config(Config next_cfg, bool save_disk, std::string& err);
    StatusBarSnapshot build_status_bar_snapshot();
    void set_paused_state(bool paused);
    bool toggle_pause();
    int set_volume_pct(int raw_pct);
    bool select_pack(const std::string& name, std::string& err);
    bool reload_all(std::string& err);
    bool trigger_test(const std::string& cat_str, std::string& err);
    void on_key_event(const KeyEvent& ev) noexcept;
    void debug_log_loop();
    bool handle_set_ipc_locked(const std::string& key,
                               const JsonValue* val,
                               std::string& err);
    JsonValue build_session_stats_json(const SessionStatsSnapshot& ss);
    JsonValue handle_ipc(const JsonValue& req);
    void refresh_tray();

    DaemonOptions opts_;
    DaemonBackends backends_;
    DaemonPlatformHooks platform_;

    std::mutex state_mutex_;
    std::mutex synthetic_noinput_mutex_;
    Config cfg_{};
    std::string effective_pack_{"buckling"};
    std::string active_app_;
    std::string current_device_name_;
    std::string current_device_uid_;
    bool audio_is_builtin_speaker_ = false;
    bool mic_active_ = false;
    bool media_active_ = false;
    bool elevated_blocked_ = false;
    bool audio_hogged_ = false;
    SessionStats session_stats_;
    std::atomic<uint16_t> active_pack_id_{0};
    PolyphonicMixer mixer_;
    KeyRouter router_;
    ipc::ControlServer ipc_;

    bool input_started_ = false;
    std::atomic<bool> enabled_{true};
    std::atomic<bool> paused_{false};
    std::atomic<bool> effective_muted_{false};
    std::atomic<AutoMuteReason> auto_mute_reason_{AutoMuteReason::None};
    std::atomic<bool> shutdown_requested_{false};
    std::shared_ptr<std::atomic<bool>> alive_flag_ = std::make_shared<std::atomic<bool>>(true);

    std::atomic<uint64_t> events_received_{0};
    std::atomic<uint64_t> triggers_emitted_{0};

    SpscRingBuffer<DebugEventRecord, 256> debug_ring_{};
    std::atomic<bool> debug_stop_{true};
    std::thread debug_thread_;
};

}  // namespace typewriter
