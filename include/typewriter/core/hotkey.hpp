#pragma once

#include <string>
#include <string_view>

namespace typewriter {

struct HotkeySpec {
    bool ctrl = false;
    bool opt = false;
    bool cmd = false;
    bool shift = false;
    std::string key;

    [[nodiscard]] bool empty() const noexcept {
        return !ctrl && !opt && !cmd && !shift && key.empty();
    }

    [[nodiscard]] bool valid() const noexcept {
        return !key.empty() && (ctrl || opt || cmd);
    }

    bool operator==(const HotkeySpec&) const noexcept = default;
};

// Empty/whitespace input returns true with an empty spec (cleared binding).
[[nodiscard]] bool parse_hotkey(std::string_view text, HotkeySpec& out);

// Returns canonical lowercase representation, e.g. "ctrl+opt+cmd+m", or "" if empty.
[[nodiscard]] std::string format_hotkey(const HotkeySpec& spec);

// Returns compact UI label representation, e.g. "Ctrl+Opt+Cmd+M", or "None".
[[nodiscard]] std::string format_hotkey_display(const HotkeySpec& spec);

// Returns platform-native UI label ("Ctrl+Alt+Win+M" on Windows, "Ctrl+Opt+Cmd+M" on macOS).
[[nodiscard]] std::string format_hotkey_platform_display(const HotkeySpec& spec);

}  // namespace typewriter
