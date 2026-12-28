#pragma once

#include "typewriter/platform/ui_types.hpp"

#include <memory>

namespace typewriter::macos {

using typewriter::StatusBarActions;
using typewriter::StatusBarSnapshot;

class MacOSStatusBar final : public ITrayController {
public:
    MacOSStatusBar();
    ~MacOSStatusBar() override;

    MacOSStatusBar(const MacOSStatusBar&) = delete;
    MacOSStatusBar& operator=(const MacOSStatusBar&) = delete;

    void start(StatusBarActions actions) override;
    void refresh() override;
    void stop() override;

    struct Impl;

private:
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::macos
