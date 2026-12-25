#pragma once

#include "typewriter/core/types.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace typewriter {

class IInputBackend {
public:
    using KeyCallback = std::function<void(const KeyEvent&)>;

    virtual ~IInputBackend() = default;

    [[nodiscard]] virtual bool start(KeyCallback callback, std::string& err) = 0;
    virtual void stop() = 0;
    virtual void inject_synthetic(const KeyEvent& ev) = 0;
    virtual void recover_after_wake() = 0;

    [[nodiscard]] virtual PermissionStatus check_permissions() const = 0;
    [[nodiscard]] virtual bool is_secure_input_active() const noexcept = 0;
    [[nodiscard]] virtual uint64_t tap_timeout_count() const noexcept = 0;
};

}  // namespace typewriter
