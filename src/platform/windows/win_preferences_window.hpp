#pragma once

#include "typewriter/platform/ui_types.hpp"

#include <memory>

namespace typewriter::win {

class WindowsPreferencesWindow final : public IPreferencesWindow {
public:
    WindowsPreferencesWindow();
    ~WindowsPreferencesWindow() override;

    WindowsPreferencesWindow(const WindowsPreferencesWindow&) = delete;
    WindowsPreferencesWindow& operator=(const WindowsPreferencesWindow&) = delete;

    void show(const PreferencesSnapshot& snapshot, PreferencesCallbacks callbacks) override;
    void close() override;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace typewriter::win
