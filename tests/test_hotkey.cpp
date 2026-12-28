#include "test_framework.hpp"
#include "typewriter/core/hotkey.hpp"

TEST_CASE("HotkeySpec parse, normalize, display, and reject invalid strings") {
    typewriter::HotkeySpec spec;

    // Default canonical format
    REQUIRE(typewriter::parse_hotkey("  CMD + Opt + ctrl + M ", spec));
    REQUIRE(spec.valid());
    REQUIRE(spec.ctrl && spec.opt && spec.cmd && !spec.shift);
    REQUIRE(spec.key == "m");
    REQUIRE(typewriter::format_hotkey(spec) == "ctrl+opt+cmd+m");
    REQUIRE(typewriter::format_hotkey_display(spec) == "Ctrl+Opt+Cmd+M");

    // Function & special keys with shift
    REQUIRE(typewriter::parse_hotkey("Control+Shift+F10", spec));
    REQUIRE(spec.valid());
    REQUIRE(spec.ctrl && spec.shift && !spec.opt && !spec.cmd);
    REQUIRE(spec.key == "f10");
    REQUIRE(typewriter::format_hotkey(spec) == "ctrl+shift+f10");
    REQUIRE(typewriter::format_hotkey_display(spec) == "Ctrl+Shift+F10");

    // Empty / cleared binding
    REQUIRE(typewriter::parse_hotkey("", spec));
    REQUIRE(spec.empty());
    REQUIRE(!spec.valid());
    REQUIRE(typewriter::format_hotkey(spec).empty());
    REQUIRE(typewriter::format_hotkey_display(spec) == "None");

    // Windows 'win' alias maps to canonical 'cmd' modifier
    REQUIRE(typewriter::parse_hotkey("Ctrl+Alt+Win+M", spec));
    REQUIRE(spec.valid());
    REQUIRE(spec.ctrl && spec.opt && spec.cmd && !spec.shift);
    REQUIRE(typewriter::format_hotkey(spec) == "ctrl+opt+cmd+m");
#ifdef _WIN32
    REQUIRE(typewriter::format_hotkey_platform_display(spec) == "Ctrl+Alt+Win+M");
#else
    REQUIRE(typewriter::format_hotkey_platform_display(spec) == "Ctrl+Opt+Cmd+M");
#endif

    // Missing main modifier or duplicate keys rejected
    REQUIRE(!typewriter::parse_hotkey("m", spec));
    REQUIRE(!typewriter::parse_hotkey("shift+a", spec));
    REQUIRE(!typewriter::parse_hotkey("ctrl+a+b", spec));
    REQUIRE(!typewriter::parse_hotkey("ctrl+unknown_key", spec));
    REQUIRE(!typewriter::parse_hotkey("ctrl+", spec));
}
