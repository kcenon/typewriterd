#include "test_framework.hpp"
#include "platform/macos/macos_keycode_map.hpp"

#include <Carbon/Carbon.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#include <IOKit/hidsystem/ev_keymap.h>

TEST_CASE("MacOS keycode map covers special keys and modifiers") {
    using namespace typewriter;
    using namespace typewriter::macos;

    REQUIRE(category_from_vk(kVK_ANSI_A) == KeyCategory::NormalKey);
    REQUIRE(category_from_vk(kVK_Space) == KeyCategory::Space);
    REQUIRE(category_from_vk(kVK_Return) == KeyCategory::Return);
    REQUIRE(category_from_vk(kVK_ANSI_KeypadEnter) == KeyCategory::Return);
    REQUIRE(category_from_vk(kVK_Delete) == KeyCategory::Backspace);
    REQUIRE(category_from_vk(kVK_ForwardDelete) == KeyCategory::ForwardDelete);
    REQUIRE(category_from_vk(kVK_Tab) == KeyCategory::Tab);
    REQUIRE(category_from_vk(kVK_Escape) == KeyCategory::Escape);
    REQUIRE(category_from_vk(kVK_LeftArrow) == KeyCategory::Arrow);
    REQUIRE(category_from_vk(kVK_Home) == KeyCategory::Navigation);
    REQUIRE(category_from_vk(kVK_F12) == KeyCategory::FunctionKey);
    REQUIRE(category_from_vk(kVK_Shift) == KeyCategory::ModifierShift);
    REQUIRE(category_from_vk(kVK_RightShift) == KeyCategory::ModifierShift);
    REQUIRE(category_from_vk(kVK_Control) == KeyCategory::ModifierControl);
    REQUIRE(category_from_vk(kVK_RightControl) == KeyCategory::ModifierControl);
    REQUIRE(category_from_vk(kVK_Option) == KeyCategory::ModifierOption);
    REQUIRE(category_from_vk(kVK_RightOption) == KeyCategory::ModifierOption);
    REQUIRE(category_from_vk(kVK_Command) == KeyCategory::ModifierCommand);
    REQUIRE(category_from_vk(kVK_RightCommand) == KeyCategory::ModifierCommand);
    REQUIRE(category_from_vk(kVK_CapsLock) == KeyCategory::CapsLock);
    REQUIRE(category_from_vk(kVK_Function) == KeyCategory::FnGlobe);
    REQUIRE(category_from_vk(kVK_JIS_Eisu) == KeyCategory::SystemAux);
    REQUIRE(category_from_vk(kVK_JIS_Kana) == KeyCategory::SystemAux);

    REQUIRE(pan_from_vk(kVK_ANSI_Q) < 0.0f);
    REQUIRE(pan_from_vk(kVK_ANSI_P) > 0.0f);
    REQUIRE(pan_from_vk(kVK_Space) == 0.0f);

    REQUIRE(category_from_nx_keytype(NX_KEYTYPE_SOUND_UP) == KeyCategory::MediaVolume);
    REQUIRE(category_from_nx_keytype(NX_KEYTYPE_BRIGHTNESS_UP) == KeyCategory::MediaBrightness);
    REQUIRE(category_from_nx_keytype(NX_KEYTYPE_PLAY) == KeyCategory::MediaPlayback);
}

TEST_CASE("MacOS HID usage mapping aligns physical IDs for deduplication") {
    using namespace typewriter;
    using namespace typewriter::macos;

    uint32_t phys = 0;
    KeyCategory cat = KeyCategory::NormalKey;
    float pan = 0.0f;

    // Caps Lock HID matches kVK_CapsLock
    REQUIRE(map_hid_usage(kHIDPage_KeyboardOrKeypad, kHIDUsage_KeyboardCapsLock, phys, cat, pan));
    REQUIRE(cat == KeyCategory::CapsLock);
    REQUIRE(phys == physical_id_from_vk(kVK_CapsLock));

    // Ordinary key on 0x07 must NOT be emitted by supplementary HID path
    REQUIRE(!map_hid_usage(kHIDPage_KeyboardOrKeypad, kHIDUsage_KeyboardA, phys, cat, pan));

    // AppleVendorTopCase Fn (0xFF/0x03) and Consumer Globe (0x0C/0x029D) both map to kVK_Function
    REQUIRE(map_hid_usage(0xFFu, 0x03u, phys, cat, pan));
    REQUIRE(cat == KeyCategory::FnGlobe);
    REQUIRE(phys == physical_id_from_vk(kVK_Function));

    REQUIRE(map_hid_usage(kHIDPage_Consumer, 0x029Du, phys, cat, pan));
    REQUIRE(cat == KeyCategory::FnGlobe);
    REQUIRE(phys == physical_id_from_vk(kVK_Function));

    // Consumer Volume Up aligns with NX_KEYTYPE_SOUND_UP
    REQUIRE(map_hid_usage(kHIDPage_Consumer, kHIDUsage_Csmr_VolumeIncrement, phys, cat, pan));
    REQUIRE(cat == KeyCategory::MediaVolume);
    REQUIRE(phys == physical_id_from_nx(NX_KEYTYPE_SOUND_UP));

    // Hotkey VK round-trip
    uint16_t vk = 0;
    REQUIRE(vk_from_hotkey_key("m", vk) && vk == kVK_ANSI_M);
    REQUIRE(hotkey_key_from_vk(kVK_ANSI_M) == "m");
    REQUIRE(vk_from_hotkey_key("space", vk) && vk == kVK_Space);
    REQUIRE(hotkey_key_from_vk(kVK_Space) == "space");
    REQUIRE(vk_from_hotkey_key("f12", vk) && vk == kVK_F12);
    REQUIRE(hotkey_key_from_vk(kVK_F12) == "f12");
    REQUIRE(!vk_from_hotkey_key("unknown_key", vk));
    REQUIRE(hotkey_key_from_vk(0xFFFFu).empty());
}
