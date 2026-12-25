#pragma once

#include "typewriter/audio/sound_bank.hpp"
#include "typewriter/core/config.hpp"
#include "typewriter/core/types.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace typewriter {

class KeyRouter {
public:
    static constexpr uint64_t kDedupWindowNs = 15'000'000ULL;  // 15ms

    explicit KeyRouter(const Config& cfg = Config{});

    // Thread-safe staged config update applied lock-free on next route().
    void update_config(const Config& cfg);
    void update_slot_counts(const SoundBank& bank) noexcept;

    [[nodiscard]] size_t route(const KeyEvent& ev,
                               const SoundBank& bank,
                               SoundTrigger* out_triggers,
                               size_t max_out) noexcept;

    [[nodiscard]] size_t route(const KeyEvent& ev,
                               SoundTrigger* out_triggers,
                               size_t max_out) noexcept;

    void reset_state() noexcept;
    void request_reset() noexcept;

    [[nodiscard]] uint32_t current_column() const noexcept { return column_; }
    [[nodiscard]] uint64_t deduped_count() const noexcept {
        return deduped_count_.load(std::memory_order_relaxed);
    }

private:
    struct DedupEntry {
        uint32_t physical_id = 0;
        KeyAction action = KeyAction::Down;
        InputSource source = InputSource::CGEventTap;
        uint64_t timestamp_ns = 0;
        bool valid = false;
    };

    struct RepeatEntry {
        uint32_t physical_id = 0;
        uint64_t last_ns = 0;
        bool valid = false;
    };

    void sync_pending_config() noexcept;
    [[nodiscard]] bool is_duplicate(const KeyEvent& ev) noexcept;
    [[nodiscard]] bool allow_repeat(uint32_t physical_id, uint64_t ts_ns) noexcept;
    [[nodiscard]] uint16_t pick_variant(uint16_t slot, uint16_t variants) noexcept;
    [[nodiscard]] uint32_t next_u32() noexcept;
    [[nodiscard]] float next_unit_float() noexcept;

    template <typename VariantLookupFn>
    size_t route_impl(const KeyEvent& ev,
                      VariantLookupFn&& variants_for_slot,
                      SoundTrigger* out_triggers,
                      size_t max_out) noexcept;

    Config cfg_{};
    std::mutex pending_mutex_;
    Config pending_cfg_{};
    std::atomic<bool> config_dirty_{false};
    std::atomic<bool> reset_requested_{false};

    std::array<std::atomic<uint16_t>, kTotalSoundSlots> slot_counts_{};
    std::array<DedupEntry, 32> recent_{};
    size_t recent_cursor_ = 0;

    std::array<RepeatEntry, 16> repeat_times_{};
    size_t repeat_cursor_ = 0;

    std::array<uint16_t, kTotalSoundSlots> last_variant_{};
    uint32_t rng_state_ = 0x9E3779B9u;
    uint32_t column_ = 0;
    uint64_t last_keydown_ns_ = 0;
    std::atomic<uint64_t> deduped_count_{0};
};

}  // namespace typewriter
