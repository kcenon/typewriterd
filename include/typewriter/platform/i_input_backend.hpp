#pragma once

#include "typewriter/core/hotkey.hpp"
#include "typewriter/core/types.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace typewriter {

class IInputBackend {
public:
    using KeyCallback = std::function<void(const KeyEvent&)>;
    using HotkeyCallback = std::function<void()>;
    using PermissionsChangedCallback = std::function<void(const PermissionStatus&)>;

    virtual ~IInputBackend() = default;

    [[nodiscard]] virtual bool start(KeyCallback callback, std::string& err) = 0;
    virtual void stop() = 0;
    virtual void inject_synthetic(const KeyEvent& ev) = 0;
    virtual void recover_after_wake() = 0;

    virtual void set_toggle_hotkey_enabled(bool enabled) noexcept = 0;
    virtual void set_toggle_hotkey_spec(bool enabled, const HotkeySpec& spec) noexcept = 0;
    virtual void set_toggle_hotkey_callback(HotkeyCallback cb) = 0;

    virtual void set_next_pack_hotkey_spec(const HotkeySpec& spec) noexcept = 0;
    virtual void set_next_pack_hotkey_callback(HotkeyCallback cb) = 0;

    virtual void set_permissions_changed_callback(PermissionsChangedCallback cb) = 0;

    [[nodiscard]] virtual PermissionStatus check_permissions() const = 0;
    [[nodiscard]] virtual bool is_secure_input_active() const noexcept = 0;
    [[nodiscard]] virtual uint64_t tap_timeout_count() const noexcept = 0;
};

}  // namespace typewriter
