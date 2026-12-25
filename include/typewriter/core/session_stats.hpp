#pragma once

#include "typewriter/core/spsc_ring_buffer.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace typewriter {

struct SessionStatsSnapshot {
    uint64_t total_keystrokes = 0;
    double current_wpm = 0.0;
    double peak_wpm = 0.0;
    std::map<std::string, uint64_t> pack_counts;
};

// Privacy-preserving in-memory-only keystroke cadence & usage tracker.
// Never records characters or physical keycodes and never writes stats to disk.
class SessionStats {
public:
    SessionStats() = default;

    // Thread-safe registration for control thread; returns a compact slot ID for the lock-free path.
    [[nodiscard]] uint16_t register_pack_name(std::string_view name);

    // Strictly lock-free hot-path producer (single-producer input thread).
    void record_keydown_lockfree(uint64_t timestamp_ns, uint16_t pack_slot_id) noexcept;

    [[nodiscard]] SessionStatsSnapshot snapshot(uint64_t now_ns);
    void reset();

private:
    struct Stamp {
        uint64_t timestamp_ns = 0;
        uint16_t pack_slot_id = 0;
    };

    static constexpr size_t kWindowCap = 2048;

    void drain_locked();

    SpscRingBuffer<Stamp, 1024> ring_{};
    std::mutex mutex_;
    std::vector<std::string> pack_names_;
    std::vector<uint64_t> slot_counts_;
    std::array<uint64_t, kWindowCap> window_ts_{};
    size_t window_head_ = 0;
    size_t window_count_ = 0;
    uint64_t total_keystrokes_ = 0;
    double peak_wpm_ = 0.0;
    std::atomic<uint64_t> reset_epoch_{0};
    uint64_t last_reset_seen_ = 0;
};

}  // namespace typewriter
