#pragma once

#include "typewriter/core/hotkey.hpp"
#include "typewriter/platform/i_input_backend.hpp"

#include <functional>
#include <memory>

namespace typewriter::macos {

class MacOSInputBackend final : public IInputBackend {
public:
    using HotkeyCallback = std::function<void()>;
    using PermissionsChangedCallback = std::function<void(const PermissionStatus&)>;

    MacOSInputBackend();
    ~MacOSInputBackend() override;

    MacOSInputBackend(const MacOSInputBackend&) = delete;
    MacOSInputBackend& operator=(const MacOSInputBackend&) = delete;

    [[nodiscard]] bool start(KeyCallback callback, std::string& err) override;
    void stop() override;
    void inject_synthetic(const KeyEvent& ev) override;
    void recover_after_wake() override;

    void set_toggle_hotkey_enabled(bool enabled) noexcept override;
    void set_toggle_hotkey_spec(bool enabled, const HotkeySpec& spec) noexcept override;
    void set_toggle_hotkey_callback(HotkeyCallback cb) override;

    void set_next_pack_hotkey_spec(const HotkeySpec& spec) noexcept override;
    void set_next_pack_hotkey_callback(HotkeyCallback cb) override;

    void set_permissions_changed_callback(PermissionsChangedCallback cb) override;

    [[nodiscard]] PermissionStatus check_permissions() const override;
    [[nodiscard]] bool is_secure_input_active() const noexcept override;
    [[nodiscard]] uint64_t tap_timeout_count() const noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
