#pragma once

#include "typewriter/core/types.hpp"

#include <cstdint>

namespace typewriter::macos {

[[nodiscard]] constexpr uint32_t physical_id_from_vk(uint16_t vk) noexcept {
    return static_cast<uint32_t>(vk & 0xFFu);
}

[[nodiscard]] constexpr uint32_t physical_id_from_nx(uint32_t nx_keytype) noexcept {
    return 0x10000000u | (nx_keytype & 0xFFFFu);
}

[[nodiscard]] KeyCategory category_from_vk(uint16_t vk) noexcept;
[[nodiscard]] float pan_from_vk(uint16_t vk) noexcept;
[[nodiscard]] KeyCategory category_from_nx_keytype(uint32_t nx_keytype) noexcept;

[[nodiscard]] bool map_hid_usage(uint32_t usage_page,
                                 uint32_t usage,
                                 uint32_t& out_physical_id,
                                 KeyCategory& out_category,
                                 float& out_pan) noexcept;

}  // namespace typewriter::macos
