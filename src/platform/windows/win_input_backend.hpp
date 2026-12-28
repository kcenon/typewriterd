#pragma once

#include "typewriter/platform/i_input_backend.hpp"

#include <memory>

namespace typewriter::win {

[[nodiscard]] bool query_secure_desktop_active() noexcept;

class WindowsInputBackend final : public IInputBackend {
public:
    WindowsInputBackend();
    ~WindowsInputBackend() override;

    WindowsInputBackend(const WindowsInputBackend&) = delete;
    WindowsInputBackend& operator=(const WindowsInputBackend&) = delete;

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

}  // namespace typewriter::win
