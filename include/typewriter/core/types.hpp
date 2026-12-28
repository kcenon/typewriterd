#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace typewriter {

enum class KeyCategory : uint8_t {
    NormalKey = 0,
    Space,
    Return,
    Backspace,
    ForwardDelete,
    Tab,
    Escape,
    Arrow,
    Navigation,
    FunctionKey,
    ModifierShift,
    ModifierControl,
    ModifierOption,
    ModifierCommand,
    CapsLock,
    FnGlobe,
    MediaVolume,
    MediaBrightness,
    MediaPlayback,
    SystemAux,
    Count
};

inline constexpr uint16_t kKeyCategoryCount = static_cast<uint16_t>(KeyCategory::Count);
inline constexpr uint16_t kSlotKeyUp = kKeyCategoryCount;
inline constexpr uint16_t kSlotModifierUp = kKeyCategoryCount + 1;
inline constexpr uint16_t kSlotMarginBell = kKeyCategoryCount + 2;
inline constexpr size_t kTotalSoundSlots = static_cast<size_t>(kKeyCategoryCount) + 3;

enum class KeyAction : uint8_t {
    Down = 0,
    Up,
    Repeat
};

enum class InputSource : uint8_t {
    CGEventTap = 0,
    IOHIDManager,
    RawInput,
    Synthetic
};

enum class MarginBellMode : uint8_t {
    Off = 0,
    OnReturn,
    AtColumn
};

enum class AutoMuteReason : uint8_t {
    None = 0,
    SecureInput,
    ElevatedWindow,
    BuiltinSpeaker,
    MicActive,
    AppRule
};

struct KeyEvent {
    uint32_t physical_id = 0;
    KeyCategory category = KeyCategory::NormalKey;
    KeyAction action = KeyAction::Down;
    InputSource source = InputSource::CGEventTap;
    uint64_t timestamp_ns = 0;
    float pan_hint = 0.0f;
};

struct SoundTrigger {
    uint16_t slot = 0;
    uint16_t sample_index = 0;
    float gain = 1.0f;
    float pitch_ratio = 1.0f;
    float pan = 0.0f;
};

static_assert(std::is_trivially_copyable_v<SoundTrigger>,
              "SoundTrigger must be trivially copyable for lock-free SPSC transfer");

struct PermissionStatus {
    bool cg_listen_access = false;
    bool hid_listen_access = false;
    bool secure_input_active = false;
};

struct AudioDeviceInfo {
    std::string name;
    std::string uid;
    double sample_rate = 0.0;
    uint32_t buffer_frames = 0;
    bool active = false;
    bool is_builtin_speaker = false;
    bool hogged = false;
};

struct DaemonStats {
    uint64_t events_received = 0;
    uint64_t events_deduped = 0;
    uint64_t triggers_emitted = 0;
    uint64_t triggers_dropped = 0;
    uint64_t tap_timeouts = 0;
    uint64_t voices_stolen = 0;
};

[[nodiscard]] constexpr bool is_modifier_category(KeyCategory cat) noexcept {
    switch (cat) {
        case KeyCategory::ModifierShift:
        case KeyCategory::ModifierControl:
        case KeyCategory::ModifierOption:
        case KeyCategory::ModifierCommand:
        case KeyCategory::CapsLock:
        case KeyCategory::FnGlobe:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr std::string_view to_string(KeyCategory cat) noexcept {
    switch (cat) {
        case KeyCategory::NormalKey: return "normal";
        case KeyCategory::Space: return "space";
        case KeyCategory::Return: return "return";
        case KeyCategory::Backspace: return "backspace";
        case KeyCategory::ForwardDelete: return "forward_delete";
        case KeyCategory::Tab: return "tab";
        case KeyCategory::Escape: return "escape";
        case KeyCategory::Arrow: return "arrow";
        case KeyCategory::Navigation: return "navigation";
        case KeyCategory::FunctionKey: return "function_key";
        case KeyCategory::ModifierShift: return "modifier_shift";
        case KeyCategory::ModifierControl: return "modifier_control";
        case KeyCategory::ModifierOption: return "modifier_option";
        case KeyCategory::ModifierCommand: return "modifier_command";
        case KeyCategory::CapsLock: return "caps_lock";
        case KeyCategory::FnGlobe: return "fn_globe";
        case KeyCategory::MediaVolume: return "media_volume";
        case KeyCategory::MediaBrightness: return "media_brightness";
        case KeyCategory::MediaPlayback: return "media_playback";
        case KeyCategory::SystemAux: return "system_aux";
        case KeyCategory::Count: break;
    }
    return "unknown";
}

[[nodiscard]] constexpr bool parse_key_category(std::string_view text,
                                                KeyCategory& out) noexcept {
    if (text == "normal" || text == "normal_key") { out = KeyCategory::NormalKey; return true; }
    if (text == "space") { out = KeyCategory::Space; return true; }
    if (text == "return" || text == "enter") { out = KeyCategory::Return; return true; }
    if (text == "backspace") { out = KeyCategory::Backspace; return true; }
    if (text == "forward_delete" || text == "delete") { out = KeyCategory::ForwardDelete; return true; }
    if (text == "tab") { out = KeyCategory::Tab; return true; }
    if (text == "escape" || text == "esc") { out = KeyCategory::Escape; return true; }
    if (text == "arrow") { out = KeyCategory::Arrow; return true; }
    if (text == "navigation" || text == "nav") { out = KeyCategory::Navigation; return true; }
    if (text == "function_key" || text == "fn_key") { out = KeyCategory::FunctionKey; return true; }
    if (text == "modifier_shift" || text == "shift") { out = KeyCategory::ModifierShift; return true; }
    if (text == "modifier_control" || text == "control" || text == "ctrl") { out = KeyCategory::ModifierControl; return true; }
    if (text == "modifier_option" || text == "option" || text == "alt") { out = KeyCategory::ModifierOption; return true; }
    if (text == "modifier_command" || text == "command" || text == "cmd") { out = KeyCategory::ModifierCommand; return true; }
    if (text == "caps_lock" || text == "capslock") { out = KeyCategory::CapsLock; return true; }
    if (text == "fn_globe" || text == "fn" || text == "globe") { out = KeyCategory::FnGlobe; return true; }
    if (text == "media_volume" || text == "volume") { out = KeyCategory::MediaVolume; return true; }
    if (text == "media_brightness" || text == "brightness") { out = KeyCategory::MediaBrightness; return true; }
    if (text == "media_playback" || text == "playback") { out = KeyCategory::MediaPlayback; return true; }
    if (text == "system_aux" || text == "aux") { out = KeyCategory::SystemAux; return true; }
    return false;
}

[[nodiscard]] constexpr std::string_view to_string(KeyAction action) noexcept {
    switch (action) {
        case KeyAction::Down: return "down";
        case KeyAction::Up: return "up";
        case KeyAction::Repeat: return "repeat";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::string_view to_string(InputSource source) noexcept {
    switch (source) {
        case InputSource::CGEventTap: return "cg_event_tap";
        case InputSource::IOHIDManager: return "iohid_manager";
        case InputSource::RawInput: return "raw_input";
        case InputSource::Synthetic: return "synthetic";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::string_view to_string(MarginBellMode mode) noexcept {
    switch (mode) {
        case MarginBellMode::Off: return "off";
        case MarginBellMode::OnReturn: return "on_return";
        case MarginBellMode::AtColumn: return "at_column";
    }
    return "off";
}

[[nodiscard]] constexpr std::string_view to_string(AutoMuteReason reason) noexcept {
    switch (reason) {
        case AutoMuteReason::None: return "none";
        case AutoMuteReason::SecureInput: return "secure_input";
        case AutoMuteReason::ElevatedWindow: return "elevated_window";
        case AutoMuteReason::BuiltinSpeaker: return "builtin_speaker";
        case AutoMuteReason::MicActive: return "mic_active";
        case AutoMuteReason::AppRule: return "app_rule";
    }
    return "none";
}

[[nodiscard]] constexpr bool parse_margin_bell_mode(std::string_view text,
                                                    MarginBellMode& out) noexcept {
    if (text == "off") { out = MarginBellMode::Off; return true; }
    if (text == "on_return") { out = MarginBellMode::OnReturn; return true; }
    if (text == "at_column") { out = MarginBellMode::AtColumn; return true; }
    return false;
}

}  // namespace typewriter
