#include "platform/macos/macos_keycode_map.hpp"

#include <Carbon/Carbon.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#include <IOKit/hidsystem/ev_keymap.h>

namespace typewriter::macos {
namespace {

constexpr uint32_t kHidPageAppleVendorTopCase = 0x00FFu;
constexpr uint32_t kHidUsageAppleVendorTopCaseFn = 0x0003u;
constexpr uint32_t kHidPageAppleVendorKeyboard = 0xFF01u;
constexpr uint32_t kHidUsageCsmrAcNextKeyboardLayout = 0x029Du;
constexpr uint32_t kHidUsageCsmrVoiceCommand = 0x00CFu;
constexpr uint32_t kHidUsageCsmrDoNotDisturb = 0x009Bu;

constexpr uint32_t physical_id_from_hid(uint32_t usage_page, uint32_t usage) noexcept {
    const uint32_t compact_page = (usage_page == kHidPageAppleVendorKeyboard)
                                      ? 0x0F01u
                                      : (usage_page & 0x0FFFu);
    return 0x20000000u | (compact_page << 16) | (usage & 0xFFFFu);
}

}  // namespace

KeyCategory category_from_vk(uint16_t vk) noexcept {
    switch (vk) {
        case kVK_Space:
            return KeyCategory::Space;
        case kVK_Return:
        case kVK_ANSI_KeypadEnter:
            return KeyCategory::Return;
        case kVK_Delete:
            return KeyCategory::Backspace;
        case kVK_ForwardDelete:
            return KeyCategory::ForwardDelete;
        case kVK_Tab:
            return KeyCategory::Tab;
        case kVK_Escape:
            return KeyCategory::Escape;
        case kVK_LeftArrow:
        case kVK_RightArrow:
        case kVK_DownArrow:
        case kVK_UpArrow:
            return KeyCategory::Arrow;
        case kVK_Home:
        case kVK_End:
        case kVK_PageUp:
        case kVK_PageDown:
        case kVK_Help:
        case kVK_ContextualMenu:
            return KeyCategory::Navigation;
        case kVK_F1:
        case kVK_F2:
        case kVK_F3:
        case kVK_F4:
        case kVK_F5:
        case kVK_F6:
        case kVK_F7:
        case kVK_F8:
        case kVK_F9:
        case kVK_F10:
        case kVK_F11:
        case kVK_F12:
        case kVK_F13:
        case kVK_F14:
        case kVK_F15:
        case kVK_F16:
        case kVK_F17:
        case kVK_F18:
        case kVK_F19:
        case kVK_F20:
            return KeyCategory::FunctionKey;
        case kVK_Shift:
        case kVK_RightShift:
            return KeyCategory::ModifierShift;
        case kVK_Control:
        case kVK_RightControl:
            return KeyCategory::ModifierControl;
        case kVK_Option:
        case kVK_RightOption:
            return KeyCategory::ModifierOption;
        case kVK_Command:
        case kVK_RightCommand:
            return KeyCategory::ModifierCommand;
        case kVK_CapsLock:
            return KeyCategory::CapsLock;
        case kVK_Function:
            return KeyCategory::FnGlobe;
        case kVK_VolumeUp:
        case kVK_VolumeDown:
        case kVK_Mute:
            return KeyCategory::MediaVolume;
        case kVK_JIS_Eisu:
        case kVK_JIS_Kana:
            return KeyCategory::SystemAux;
        default:
            return KeyCategory::NormalKey;
    }
}

float pan_from_vk(uint16_t vk) noexcept {
    switch (vk) {
        // Far left column
        case kVK_Escape:
        case kVK_ANSI_Grave:
        case kVK_Tab:
        case kVK_CapsLock:
        case kVK_Shift:
        case kVK_Function:
        case kVK_Control:
        case kVK_ANSI_1:
        case kVK_ANSI_Q:
        case kVK_ANSI_A:
        case kVK_ANSI_Z:
        case kVK_ISO_Section:
        case kVK_F1:
        case kVK_F2:
            return -0.35f;

        // Mid-left column
        case kVK_ANSI_2:
        case kVK_ANSI_3:
        case kVK_ANSI_W:
        case kVK_ANSI_E:
        case kVK_ANSI_S:
        case kVK_ANSI_D:
        case kVK_ANSI_X:
        case kVK_ANSI_C:
        case kVK_Option:
        case kVK_Command:
        case kVK_F3:
        case kVK_F4:
            return -0.22f;

        // Center-left
        case kVK_ANSI_4:
        case kVK_ANSI_5:
        case kVK_ANSI_R:
        case kVK_ANSI_T:
        case kVK_ANSI_F:
        case kVK_ANSI_G:
        case kVK_ANSI_V:
        case kVK_ANSI_B:
        case kVK_F5:
        case kVK_F6:
            return -0.08f;

        // Center
        case kVK_ANSI_6:
        case kVK_ANSI_Y:
        case kVK_ANSI_H:
        case kVK_ANSI_N:
        case kVK_Space:
        case kVK_F7:
            return 0.0f;

        // Center-right
        case kVK_ANSI_7:
        case kVK_ANSI_8:
        case kVK_ANSI_U:
        case kVK_ANSI_I:
        case kVK_ANSI_J:
        case kVK_ANSI_K:
        case kVK_ANSI_M:
        case kVK_ANSI_Comma:
        case kVK_F8:
        case kVK_F9:
            return 0.12f;

        // Mid-right
        case kVK_ANSI_9:
        case kVK_ANSI_0:
        case kVK_ANSI_O:
        case kVK_ANSI_P:
        case kVK_ANSI_L:
        case kVK_ANSI_Semicolon:
        case kVK_ANSI_Period:
        case kVK_ANSI_Slash:
        case kVK_RightCommand:
        case kVK_RightOption:
        case kVK_F10:
        case kVK_F11:
            return 0.24f;

        // Far right / navigation / keypad
        case kVK_ANSI_Minus:
        case kVK_ANSI_Equal:
        case kVK_ANSI_LeftBracket:
        case kVK_ANSI_RightBracket:
        case kVK_ANSI_Quote:
        case kVK_ANSI_Backslash:
        case kVK_Delete:
        case kVK_Return:
        case kVK_RightShift:
        case kVK_RightControl:
        case kVK_LeftArrow:
        case kVK_RightArrow:
        case kVK_UpArrow:
        case kVK_DownArrow:
        case kVK_ForwardDelete:
        case kVK_Home:
        case kVK_End:
        case kVK_PageUp:
        case kVK_PageDown:
        case kVK_F12:
        case kVK_ANSI_Keypad0:
        case kVK_ANSI_Keypad1:
        case kVK_ANSI_Keypad2:
        case kVK_ANSI_Keypad3:
        case kVK_ANSI_Keypad4:
        case kVK_ANSI_Keypad5:
        case kVK_ANSI_Keypad6:
        case kVK_ANSI_Keypad7:
        case kVK_ANSI_Keypad8:
        case kVK_ANSI_Keypad9:
        case kVK_ANSI_KeypadEnter:
        case kVK_ANSI_KeypadPlus:
        case kVK_ANSI_KeypadMinus:
        case kVK_ANSI_KeypadMultiply:
        case kVK_ANSI_KeypadDivide:
        case kVK_ANSI_KeypadDecimal:
        case kVK_ANSI_KeypadEquals:
        case kVK_ANSI_KeypadClear:
            return 0.35f;

        default:
            return 0.0f;
    }
}

KeyCategory category_from_nx_keytype(uint32_t nx_keytype) noexcept {
    switch (nx_keytype) {
        case NX_KEYTYPE_SOUND_UP:
        case NX_KEYTYPE_SOUND_DOWN:
        case NX_KEYTYPE_MUTE:
            return KeyCategory::MediaVolume;
        case NX_KEYTYPE_BRIGHTNESS_UP:
        case NX_KEYTYPE_BRIGHTNESS_DOWN:
        case NX_KEYTYPE_ILLUMINATION_UP:
        case NX_KEYTYPE_ILLUMINATION_DOWN:
        case NX_KEYTYPE_ILLUMINATION_TOGGLE:
        case NX_KEYTYPE_CONTRAST_UP:
        case NX_KEYTYPE_CONTRAST_DOWN:
            return KeyCategory::MediaBrightness;
        case NX_KEYTYPE_PLAY:
        case NX_KEYTYPE_NEXT:
        case NX_KEYTYPE_PREVIOUS:
        case NX_KEYTYPE_FAST:
        case NX_KEYTYPE_REWIND:
            return KeyCategory::MediaPlayback;
        default:
            return KeyCategory::SystemAux;
    }
}

bool map_hid_usage(uint32_t usage_page,
                   uint32_t usage,
                   uint32_t& out_physical_id,
                   KeyCategory& out_category,
                   float& out_pan) noexcept {
    if (usage_page == kHIDPage_KeyboardOrKeypad) {
        if (usage == kHIDUsage_KeyboardCapsLock) {
            out_physical_id = physical_id_from_vk(kVK_CapsLock);
            out_category = KeyCategory::CapsLock;
            out_pan = -0.35f;
            return true;
        }
        return false;
    }

    if (usage_page == kHidPageAppleVendorTopCase) {
        if (usage == kHidUsageAppleVendorTopCaseFn) {
            out_physical_id = physical_id_from_vk(kVK_Function);
            out_category = KeyCategory::FnGlobe;
            out_pan = -0.35f;
            return true;
        }
        if (usage != 0 && usage <= 0xFFu) {
            out_physical_id = physical_id_from_hid(usage_page, usage);
            out_category = KeyCategory::SystemAux;
            out_pan = 0.0f;
            return true;
        }
        return false;
    }

    if (usage_page == kHidPageAppleVendorKeyboard) {
        if (usage != 0 && usage <= 0xFFu) {
            out_physical_id = physical_id_from_hid(usage_page, usage);
            out_category = KeyCategory::SystemAux;
            out_pan = 0.0f;
            return true;
        }
        return false;
    }

    if (usage_page == kHIDPage_Consumer) {
        switch (usage) {
            case kHidUsageCsmrAcNextKeyboardLayout:
                out_physical_id = physical_id_from_vk(kVK_Function);
                out_category = KeyCategory::FnGlobe;
                out_pan = -0.35f;
                return true;
            case kHIDUsage_Csmr_VolumeIncrement:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_SOUND_UP);
                out_category = KeyCategory::MediaVolume;
                out_pan = 0.30f;
                return true;
            case kHIDUsage_Csmr_VolumeDecrement:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_SOUND_DOWN);
                out_category = KeyCategory::MediaVolume;
                out_pan = 0.25f;
                return true;
            case kHIDUsage_Csmr_Mute:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_MUTE);
                out_category = KeyCategory::MediaVolume;
                out_pan = 0.20f;
                return true;
            case kHIDUsage_Csmr_DisplayBrightnessIncrement:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_BRIGHTNESS_UP);
                out_category = KeyCategory::MediaBrightness;
                out_pan = -0.25f;
                return true;
            case kHIDUsage_Csmr_DisplayBrightnessDecrement:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_BRIGHTNESS_DOWN);
                out_category = KeyCategory::MediaBrightness;
                out_pan = -0.30f;
                return true;
            case kHIDUsage_Csmr_Play:
            case kHIDUsage_Csmr_PlayOrPause:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_PLAY);
                out_category = KeyCategory::MediaPlayback;
                out_pan = 0.10f;
                return true;
            case kHIDUsage_Csmr_ScanNextTrack:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_NEXT);
                out_category = KeyCategory::MediaPlayback;
                out_pan = 0.15f;
                return true;
            case kHIDUsage_Csmr_ScanPreviousTrack:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_PREVIOUS);
                out_category = KeyCategory::MediaPlayback;
                out_pan = 0.05f;
                return true;
            case kHIDUsage_Csmr_FastForward:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_FAST);
                out_category = KeyCategory::MediaPlayback;
                out_pan = 0.15f;
                return true;
            case kHIDUsage_Csmr_Rewind:
                out_physical_id = physical_id_from_nx(NX_KEYTYPE_REWIND);
                out_category = KeyCategory::MediaPlayback;
                out_pan = 0.05f;
                return true;
            case kHIDUsage_Csmr_ACSearch:
            case kHidUsageCsmrVoiceCommand:
            case kHidUsageCsmrDoNotDisturb:
                out_physical_id = physical_id_from_hid(usage_page, usage);
                out_category = KeyCategory::SystemAux;
                out_pan = -0.10f;
                return true;
            default:
                return false;
        }
    }

    return false;
}

namespace {

struct HotkeyVkEntry {
    const char* name;
    uint16_t vk;
};

constexpr HotkeyVkEntry kHotkeyVkTable[] = {
    {"a", kVK_ANSI_A}, {"b", kVK_ANSI_B}, {"c", kVK_ANSI_C}, {"d", kVK_ANSI_D},
    {"e", kVK_ANSI_E}, {"f", kVK_ANSI_F}, {"g", kVK_ANSI_G}, {"h", kVK_ANSI_H},
    {"i", kVK_ANSI_I}, {"j", kVK_ANSI_J}, {"k", kVK_ANSI_K}, {"l", kVK_ANSI_L},
    {"m", kVK_ANSI_M}, {"n", kVK_ANSI_N}, {"o", kVK_ANSI_O}, {"p", kVK_ANSI_P},
    {"q", kVK_ANSI_Q}, {"r", kVK_ANSI_R}, {"s", kVK_ANSI_S}, {"t", kVK_ANSI_T},
    {"u", kVK_ANSI_U}, {"v", kVK_ANSI_V}, {"w", kVK_ANSI_W}, {"x", kVK_ANSI_X},
    {"y", kVK_ANSI_Y}, {"z", kVK_ANSI_Z},
    {"0", kVK_ANSI_0}, {"1", kVK_ANSI_1}, {"2", kVK_ANSI_2}, {"3", kVK_ANSI_3},
    {"4", kVK_ANSI_4}, {"5", kVK_ANSI_5}, {"6", kVK_ANSI_6}, {"7", kVK_ANSI_7},
    {"8", kVK_ANSI_8}, {"9", kVK_ANSI_9},
    {"f1", kVK_F1}, {"f2", kVK_F2}, {"f3", kVK_F3}, {"f4", kVK_F4},
    {"f5", kVK_F5}, {"f6", kVK_F6}, {"f7", kVK_F7}, {"f8", kVK_F8},
    {"f9", kVK_F9}, {"f10", kVK_F10}, {"f11", kVK_F11}, {"f12", kVK_F12},
    {"space", kVK_Space},
    {"return", kVK_Return},
    {"tab", kVK_Tab},
    {"escape", kVK_Escape},
    {"minus", kVK_ANSI_Minus},
    {"equal", kVK_ANSI_Equal},
    {"slash", kVK_ANSI_Slash},
    {"semicolon", kVK_ANSI_Semicolon},
    {"quote", kVK_ANSI_Quote},
    {"comma", kVK_ANSI_Comma},
    {"period", kVK_ANSI_Period},
    {"bracket_left", kVK_ANSI_LeftBracket},
    {"bracket_right", kVK_ANSI_RightBracket},
};

}  // namespace

bool vk_from_hotkey_key(std::string_view key, uint16_t& out_vk) noexcept {
    for (const auto& e : kHotkeyVkTable) {
        if (key == e.name) {
            out_vk = e.vk;
            return true;
        }
    }
    return false;
}

std::string hotkey_key_from_vk(uint16_t vk) {
    for (const auto& e : kHotkeyVkTable) {
        if (e.vk == vk) {
            return std::string(e.name);
        }
    }
    return {};
}

}  // namespace typewriter::macos
