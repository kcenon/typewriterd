#include "platform/windows/win_keycode_map.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace typewriter::win {

KeyCategory category_from_vk_and_scan(uint16_t vkey,
                                      uint16_t make_code,
                                      uint16_t flags) noexcept {
    const bool is_e0 = (flags & kRawKeyE0) != 0;

    switch (vkey) {
        case VK_SPACE:
            return KeyCategory::Space;
        case VK_RETURN:
            return KeyCategory::Return;
        case VK_BACK:
            return KeyCategory::Backspace;
        case VK_DELETE:
            return KeyCategory::ForwardDelete;
        case VK_TAB:
            return KeyCategory::Tab;
        case VK_ESCAPE:
            return KeyCategory::Escape;
        case VK_LEFT:
        case VK_RIGHT:
        case VK_UP:
        case VK_DOWN:
            return KeyCategory::Arrow;
        case VK_HOME:
        case VK_END:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_INSERT:
        case VK_HELP:
        case VK_APPS:
            return KeyCategory::Navigation;
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT:
            return KeyCategory::ModifierShift;
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL:
            return KeyCategory::ModifierControl;
        case VK_MENU:
        case VK_LMENU:
        case VK_RMENU:
            return KeyCategory::ModifierOption;
        case VK_LWIN:
        case VK_RWIN:
            return KeyCategory::ModifierCommand;
        case VK_CAPITAL:
            return KeyCategory::CapsLock;
        case VK_VOLUME_UP:
        case VK_VOLUME_DOWN:
        case VK_VOLUME_MUTE:
            return KeyCategory::MediaVolume;
        case VK_MEDIA_NEXT_TRACK:
        case VK_MEDIA_PREV_TRACK:
        case VK_MEDIA_STOP:
        case VK_MEDIA_PLAY_PAUSE:
            return KeyCategory::MediaPlayback;
        case VK_HANGUL:
        case VK_JUNJA:
        case VK_FINAL:
        case VK_HANJA:
        case VK_CONVERT:
        case VK_NONCONVERT:
        case VK_ACCEPT:
        case VK_MODECHANGE:
        case VK_SNAPSHOT:
        case VK_SCROLL:
        case VK_NUMLOCK:
        case VK_PAUSE:
            return KeyCategory::SystemAux;
        default:
            break;
    }

    if (vkey >= VK_F1 && vkey <= VK_F24) {
        return KeyCategory::FunctionKey;
    }

    // Fallback on PS/2 Set 1 make codes when vkey is generic or zeroed.
    if (!is_e0) {
        switch (make_code & 0xFFu) {
            case 0x39u: return KeyCategory::Space;
            case 0x1Cu: return KeyCategory::Return;
            case 0x0Eu: return KeyCategory::Backspace;
            case 0x0Fu: return KeyCategory::Tab;
            case 0x01u: return KeyCategory::Escape;
            case 0x2Au:
            case 0x36u: return KeyCategory::ModifierShift;
            case 0x1Du: return KeyCategory::ModifierControl;
            case 0x38u: return KeyCategory::ModifierOption;
            case 0x3Au: return KeyCategory::CapsLock;
            default: break;
        }
    } else {
        switch (make_code & 0xFFu) {
            case 0x1Cu: return KeyCategory::Return;         // Numpad Enter
            case 0x53u: return KeyCategory::ForwardDelete;  // Delete
            case 0x48u:
            case 0x4Bu:
            case 0x4Du:
            case 0x50u: return KeyCategory::Arrow;
            case 0x47u:
            case 0x49u:
            case 0x4Fu:
            case 0x51u:
            case 0x52u:
            case 0x5Du: return KeyCategory::Navigation;
            case 0x1Du: return KeyCategory::ModifierControl;
            case 0x38u: return KeyCategory::ModifierOption;
            case 0x5Bu:
            case 0x5Cu: return KeyCategory::ModifierCommand;
            default: break;
        }
    }

    return KeyCategory::NormalKey;
}

float pan_from_scan_and_vk(uint16_t make_code,
                           uint16_t flags,
                           uint16_t vkey) noexcept {
    const bool is_e0 = (flags & kRawKeyE0) != 0;
    const uint16_t sc = make_code & 0xFFu;

    if (vkey == VK_VOLUME_UP || vkey == VK_VOLUME_DOWN || vkey == VK_VOLUME_MUTE) {
        return 0.25f;
    }
    if (vkey == VK_MEDIA_PLAY_PAUSE || vkey == VK_MEDIA_NEXT_TRACK ||
        vkey == VK_MEDIA_PREV_TRACK || vkey == VK_MEDIA_STOP) {
        return 0.10f;
    }

    if (is_e0) {
        switch (sc) {
            case 0x5Bu:  // Left Win
                return -0.22f;
            case 0x38u:  // Right Alt
            case 0x5Cu:  // Right Win
                return 0.24f;
            case 0x1Cu:  // Numpad Enter
            case 0x1Du:  // Right Ctrl
            case 0x35u:  // Numpad /
            case 0x47u:  // Home
            case 0x48u:  // Up
            case 0x49u:  // PgUp
            case 0x4Bu:  // Left
            case 0x4Du:  // Right
            case 0x4Fu:  // End
            case 0x50u:  // Down
            case 0x51u:  // PgDn
            case 0x52u:  // Ins
            case 0x53u:  // Del
            case 0x5Du:  // Menu
                return 0.35f;
            default:
                break;
        }
    }

    // Standard PS/2 Set 1 scancode physical columns (-0.35 left .. +0.35 right)
    switch (sc) {
        // Far left: Esc, `, 1, Tab, Q, Caps, A, LShift, Z, LCtrl, F1, F2
        case 0x01u:
        case 0x29u:
        case 0x02u:
        case 0x0Fu:
        case 0x10u:
        case 0x3Au:
        case 0x1Eu:
        case 0x2Au:
        case 0x56u:  // ISO backslash
        case 0x2Cu:
        case 0x1Du:
        case 0x3Bu:  // F1
        case 0x3Cu:  // F2
            return -0.35f;

        // Mid-left: 2, 3, W, E, S, D, X, C, LAlt, F3, F4
        case 0x03u:
        case 0x04u:
        case 0x11u:
        case 0x12u:
        case 0x1Fu:
        case 0x20u:
        case 0x2Du:
        case 0x2Eu:
        case 0x38u:
        case 0x3Du:  // F3
        case 0x3Eu:  // F4
            return -0.22f;

        // Center-left: 4, 5, R, T, F, G, V, B, F5, F6
        case 0x05u:
        case 0x06u:
        case 0x13u:
        case 0x14u:
        case 0x21u:
        case 0x22u:
        case 0x2Fu:
        case 0x30u:
        case 0x3Fu:  // F5
        case 0x40u:  // F6
            return -0.08f;

        // Center: 6, Y, H, N, Space, F7
        case 0x07u:
        case 0x15u:
        case 0x23u:
        case 0x31u:
        case 0x39u:
        case 0x41u:  // F7
            return 0.0f;

        // Center-right: 7, 8, U, I, J, K, M, ',', F8, F9
        case 0x08u:
        case 0x09u:
        case 0x16u:
        case 0x17u:
        case 0x24u:
        case 0x25u:
        case 0x32u:
        case 0x33u:
        case 0x42u:  // F8
        case 0x43u:  // F9
            return 0.12f;

        // Mid-right: 9, 0, O, P, L, ';', '.', '/', F10, F11, Hangul/Hanja
        case 0x0Au:
        case 0x0Bu:
        case 0x18u:
        case 0x19u:
        case 0x26u:
        case 0x27u:
        case 0x34u:
        case 0x35u:
        case 0x44u:  // F10
        case 0x57u:  // F11
        case 0x72u:  // Korean Hangul
        case 0x71u:  // Korean Hanja
            return 0.24f;

        // Far right: -, =, Backspace, [, ], \, ', Enter, RShift, F12, Numpad
        case 0x0Cu:
        case 0x0Du:
        case 0x0Eu:
        case 0x1Au:
        case 0x1Bu:
        case 0x2Bu:
        case 0x28u:
        case 0x1Cu:
        case 0x36u:
        case 0x58u:  // F12
        case 0x37u:  // Numpad *
        case 0x45u:  // NumLock
        case 0x47u:
        case 0x48u:
        case 0x49u:
        case 0x4Au:
        case 0x4Bu:
        case 0x4Cu:
        case 0x4Du:
        case 0x4Eu:
        case 0x4Fu:
        case 0x50u:
        case 0x51u:
        case 0x52u:
        case 0x53u:
            return 0.35f;

        default:
            break;
    }

    if (vkey == VK_SPACE) return 0.0f;
    if (vkey == VK_LWIN) return -0.22f;
    if (vkey == VK_RWIN || vkey == VK_HANGUL || vkey == VK_HANJA) return 0.24f;
    if (vkey == VK_RETURN || vkey == VK_BACK || vkey == VK_DELETE) return 0.35f;
    return 0.0f;
}

bool map_raw_keyboard_event(uint16_t make_code,
                            uint16_t flags,
                            uint16_t vkey,
                            uint32_t& out_physical_id,
                            KeyCategory& out_category,
                            float& out_pan) noexcept {
    // Discard keyboard overrun / synthetic E0 fake-Shift wrappers emitted by PS/2 HID translation.
    if (vkey == 0xFFu) {
        return false;
    }

    // Pause/Break emits E1 1D 45; collapse onto a single stable physical ID.
    if ((flags & kRawKeyE1) != 0 || vkey == VK_PAUSE) {
        if (vkey == VK_PAUSE || (make_code & 0xFFu) == 0x1Du) {
            out_physical_id = 0x021Du;
            out_category = KeyCategory::SystemAux;
            out_pan = 0.35f;
            return true;
        }
    }

    const uint32_t ext_bits =
        ((flags & kRawKeyE0) ? 0x0100u : 0u) |
        ((flags & kRawKeyE1) ? 0x0200u : 0u);
    const uint32_t sc = static_cast<uint32_t>(make_code & 0xFFu);

    if (sc != 0) {
        out_physical_id = ext_bits | sc;
    } else if (vkey != 0) {
        out_physical_id = 0x10000u | static_cast<uint32_t>(vkey & 0xFFu);
    } else {
        return false;
    }

    out_category = category_from_vk_and_scan(vkey, make_code, flags);
    out_pan = pan_from_scan_and_vk(make_code, flags, vkey);
    return true;
}

namespace {

struct HotkeyVkEntry {
    const char* name;
    uint32_t vk;
};

constexpr HotkeyVkEntry kHotkeyVkTable[] = {
    {"a", 'A'}, {"b", 'B'}, {"c", 'C'}, {"d", 'D'}, {"e", 'E'}, {"f", 'F'},
    {"g", 'G'}, {"h", 'H'}, {"i", 'I'}, {"j", 'J'}, {"k", 'K'}, {"l", 'L'},
    {"m", 'M'}, {"n", 'N'}, {"o", 'O'}, {"p", 'P'}, {"q", 'Q'}, {"r", 'R'},
    {"s", 'S'}, {"t", 'T'}, {"u", 'U'}, {"v", 'V'}, {"w", 'W'}, {"x", 'X'},
    {"y", 'Y'}, {"z", 'Z'},
    {"0", '0'}, {"1", '1'}, {"2", '2'}, {"3", '3'}, {"4", '4'},
    {"5", '5'}, {"6", '6'}, {"7", '7'}, {"8", '8'}, {"9", '9'},
    {"f1", VK_F1}, {"f2", VK_F2}, {"f3", VK_F3}, {"f4", VK_F4},
    {"f5", VK_F5}, {"f6", VK_F6}, {"f7", VK_F7}, {"f8", VK_F8},
    {"f9", VK_F9}, {"f10", VK_F10}, {"f11", VK_F11}, {"f12", VK_F12},
    {"space", VK_SPACE},
    {"return", VK_RETURN},
    {"tab", VK_TAB},
    {"escape", VK_ESCAPE},
    {"minus", VK_OEM_MINUS},
    {"equal", VK_OEM_PLUS},
    {"slash", VK_OEM_2},
    {"semicolon", VK_OEM_1},
    {"quote", VK_OEM_7},
    {"comma", VK_OEM_COMMA},
    {"period", VK_OEM_PERIOD},
    {"bracket_left", VK_OEM_4},
    {"bracket_right", VK_OEM_6},
};

}  // namespace

bool vk_from_hotkey_key(std::string_view key, uint32_t& out_vk) noexcept {
    for (const auto& e : kHotkeyVkTable) {
        if (key == e.name) {
            out_vk = e.vk;
            return true;
        }
    }
    return false;
}

std::string hotkey_key_from_vk(uint32_t vk) {
    for (const auto& e : kHotkeyVkTable) {
        if (e.vk == vk) {
            return std::string(e.name);
        }
    }
    return {};
}

}  // namespace typewriter::win
