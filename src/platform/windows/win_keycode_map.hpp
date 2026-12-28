#pragma once

#include "typewriter/core/types.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace typewriter::win {

// Mirrors Win32 RI_KEY_* flags so keycode mapping can be unit-tested cleanly.
inline constexpr uint16_t kRawKeyBreak = 0x0001u;
inline constexpr uint16_t kRawKeyE0 = 0x0002u;
inline constexpr uint16_t kRawKeyE1 = 0x0004u;

// Maps a Windows RAWKEYBOARD event to normalized physical_id, KeyCategory, and stereo pan hint.
// Returns false for overrun / synthetic fake-shift wrappers (vkey == 0xFF) that must be ignored.
[[nodiscard]] bool map_raw_keyboard_event(uint16_t make_code,
                                          uint16_t flags,
                                          uint16_t vkey,
                                          uint32_t& out_physical_id,
                                          KeyCategory& out_category,
                                          float& out_pan) noexcept;

[[nodiscard]] KeyCategory category_from_vk_and_scan(uint16_t vkey,
                                                    uint16_t make_code,
                                                    uint16_t flags) noexcept;

[[nodiscard]] float pan_from_scan_and_vk(uint16_t make_code,
                                         uint16_t flags,
                                         uint16_t vkey) noexcept;

[[nodiscard]] bool vk_from_hotkey_key(std::string_view key, uint32_t& out_vk) noexcept;
[[nodiscard]] std::string hotkey_key_from_vk(uint32_t vk);

}  // namespace typewriter::win
