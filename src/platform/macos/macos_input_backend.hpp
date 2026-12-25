#pragma once

#include "typewriter/platform/i_input_backend.hpp"

#include <memory>

namespace typewriter::macos {

class MacOSInputBackend final : public IInputBackend {
public:
    MacOSInputBackend();
    ~MacOSInputBackend() override;

    MacOSInputBackend(const MacOSInputBackend&) = delete;
    MacOSInputBackend& operator=(const MacOSInputBackend&) = delete;

    [[nodiscard]] bool start(KeyCallback callback, std::string& err) override;
    void stop() override;
    void inject_synthetic(const KeyEvent& ev) override;
    void recover_after_wake() override;

    [[nodiscard]] PermissionStatus check_permissions() const override;
    [[nodiscard]] bool is_secure_input_active() const noexcept override;
    [[nodiscard]] uint64_t tap_timeout_count() const noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
