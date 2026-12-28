#pragma once

#include "typewriter/platform/ui_types.hpp"

#include <memory>

namespace typewriter::win {

class WindowsTrayController final : public ITrayController {
public:
    WindowsTrayController();
    ~WindowsTrayController() override;

    WindowsTrayController(const WindowsTrayController&) = delete;
    WindowsTrayController& operator=(const WindowsTrayController&) = delete;

    void start(StatusBarActions actions) override;
    void refresh() override;
    void stop() override;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::win
