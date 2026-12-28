#include "test_framework.hpp"
#include "platform/windows/win_keycode_map.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

TEST_CASE("Windows keycode map covers special keys, modifiers, and Korean IME keys") {
    using namespace typewriter;
    using namespace typewriter::win;

    uint32_t phys = 0;
    KeyCategory cat = KeyCategory::NormalKey;
    float pan = 0.0f;

    // Standard typing key (A = scancode 0x1E)
    REQUIRE(map_raw_keyboard_event(0x1Eu, 0, 'A', phys, cat, pan));
    REQUIRE(cat == KeyCategory::NormalKey);
    REQUIRE(pan < 0.0f);

    // Space (scancode 0x39)
    REQUIRE(map_raw_keyboard_event(0x39u, 0, VK_SPACE, phys, cat, pan));
    REQUIRE(cat == KeyCategory::Space);
    REQUIRE(pan == 0.0f);

    // Main Enter vs Numpad Enter (same make code 0x1C, separated by RI_KEY_E0)
    uint32_t enter_phys = 0;
    uint32_t num_enter_phys = 0;
    REQUIRE(map_raw_keyboard_event(0x1Cu, 0, VK_RETURN, enter_phys, cat, pan));
    REQUIRE(cat == KeyCategory::Return);
    REQUIRE(pan > 0.0f);

    REQUIRE(map_raw_keyboard_event(0x1Cu, kRawKeyE0, VK_RETURN, num_enter_phys, cat, pan));
    REQUIRE(cat == KeyCategory::Return);
    REQUIRE(enter_phys != num_enter_phys);

    // Left Alt vs Right Alt (separated by RI_KEY_E0)
    uint32_t lalt_phys = 0;
    uint32_t ralt_phys = 0;
    REQUIRE(map_raw_keyboard_event(0x38u, 0, VK_MENU, lalt_phys, cat, pan));
    REQUIRE(cat == KeyCategory::ModifierOption);
    REQUIRE(pan < 0.0f);

    REQUIRE(map_raw_keyboard_event(0x38u, kRawKeyE0, VK_MENU, ralt_phys, cat, pan));
    REQUIRE(cat == KeyCategory::ModifierOption);
    REQUIRE(pan > 0.0f);
    REQUIRE(lalt_phys != ralt_phys);

    // Left Ctrl vs Right Ctrl
    uint32_t lctrl_phys = 0;
    uint32_t rctrl_phys = 0;
    REQUIRE(map_raw_keyboard_event(0x1Du, 0, VK_CONTROL, lctrl_phys, cat, pan));
    REQUIRE(cat == KeyCategory::ModifierControl);
    REQUIRE(map_raw_keyboard_event(0x1Du, kRawKeyE0, VK_CONTROL, rctrl_phys, cat, pan));
    REQUIRE(cat == KeyCategory::ModifierControl);
    REQUIRE(lctrl_phys != rctrl_phys);

    // Special keys
    REQUIRE(map_raw_keyboard_event(0x0Eu, 0, VK_BACK, phys, cat, pan) && cat == KeyCategory::Backspace);
    REQUIRE(map_raw_keyboard_event(0x53u, kRawKeyE0, VK_DELETE, phys, cat, pan) && cat == KeyCategory::ForwardDelete);
    REQUIRE(map_raw_keyboard_event(0x0Fu, 0, VK_TAB, phys, cat, pan) && cat == KeyCategory::Tab);
    REQUIRE(map_raw_keyboard_event(0x01u, 0, VK_ESCAPE, phys, cat, pan) && cat == KeyCategory::Escape);
    REQUIRE(map_raw_keyboard_event(0x4Bu, kRawKeyE0, VK_LEFT, phys, cat, pan) && cat == KeyCategory::Arrow);
    REQUIRE(map_raw_keyboard_event(0x47u, kRawKeyE0, VK_HOME, phys, cat, pan) && cat == KeyCategory::Navigation);
    REQUIRE(map_raw_keyboard_event(0x58u, 0, VK_F12, phys, cat, pan) && cat == KeyCategory::FunctionKey);
    REQUIRE(map_raw_keyboard_event(0x2Au, 0, VK_SHIFT, phys, cat, pan) && cat == KeyCategory::ModifierShift);
    REQUIRE(map_raw_keyboard_event(0x36u, 0, VK_SHIFT, phys, cat, pan) && cat == KeyCategory::ModifierShift);
    REQUIRE(map_raw_keyboard_event(0x5Bu, kRawKeyE0, VK_LWIN, phys, cat, pan) && cat == KeyCategory::ModifierCommand);
    REQUIRE(map_raw_keyboard_event(0x5Cu, kRawKeyE0, VK_RWIN, phys, cat, pan) && cat == KeyCategory::ModifierCommand);
    REQUIRE(map_raw_keyboard_event(0x3Au, 0, VK_CAPITAL, phys, cat, pan) && cat == KeyCategory::CapsLock);

    // Media and Korean IME keys
    REQUIRE(map_raw_keyboard_event(0, 0, VK_VOLUME_UP, phys, cat, pan) && cat == KeyCategory::MediaVolume);
    REQUIRE(map_raw_keyboard_event(0, 0, VK_MEDIA_PLAY_PAUSE, phys, cat, pan) && cat == KeyCategory::MediaPlayback);
    REQUIRE(map_raw_keyboard_event(0x72u, 0, VK_HANGUL, phys, cat, pan) && cat == KeyCategory::SystemAux);
    REQUIRE(map_raw_keyboard_event(0x71u, 0, VK_HANJA, phys, cat, pan) && cat == KeyCategory::SystemAux);

    // PS/2 synthetic fake-Shift / overrun vkey 0xFF must be discarded
    REQUIRE(!map_raw_keyboard_event(0x2Au, kRawKeyE0, 0xFFu, phys, cat, pan));

    // Stereo pan left vs right check
    REQUIRE(pan_from_scan_and_vk(0x10u, 0, 'Q') < 0.0f);
    REQUIRE(pan_from_scan_and_vk(0x19u, 0, 'P') > 0.0f);
    REQUIRE(pan_from_scan_and_vk(0x39u, 0, VK_SPACE) == 0.0f);

    // Hotkey VK round-trip
    uint32_t vk = 0;
    REQUIRE(vk_from_hotkey_key("m", vk) && vk == 'M');
    REQUIRE(hotkey_key_from_vk('M') == "m");
    REQUIRE(vk_from_hotkey_key("space", vk) && vk == VK_SPACE);
    REQUIRE(hotkey_key_from_vk(VK_SPACE) == "space");
    REQUIRE(vk_from_hotkey_key("f12", vk) && vk == VK_F12);
    REQUIRE(hotkey_key_from_vk(VK_F12) == "f12");
    REQUIRE(!vk_from_hotkey_key("unknown_key", vk));
    REQUIRE(hotkey_key_from_vk(0xFFFFu).empty());
}
