#pragma once

#include "typewriter/platform/ui_types.hpp"

#include <memory>
#include <string>

namespace typewriter::macos {

using typewriter::PreferencesCallbacks;
using typewriter::PreferencesSnapshot;

class MacOSPreferencesWindow final : public IPreferencesWindow {
public:
    MacOSPreferencesWindow();
    ~MacOSPreferencesWindow() override;

    MacOSPreferencesWindow(const MacOSPreferencesWindow&) = delete;
    MacOSPreferencesWindow& operator=(const MacOSPreferencesWindow&) = delete;

    void show(const PreferencesSnapshot& snapshot, PreferencesCallbacks callbacks) override;
    void close() override;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

void check_for_updates_async(const std::string& current_version);

}  // namespace typewriter::macos
