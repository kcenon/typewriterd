#pragma once

#include <string>

namespace typewriter::win {

// Explicitly queries GitHub Releases API in the background and displays a localized dialog.
void check_for_updates_windows_async(const std::string& current_version);

}  // namespace typewriter::win
