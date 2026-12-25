#include "typewriter/core/session_stats.hpp"

#include <algorithm>

namespace typewriter {
namespace {

constexpr uint64_t kSixtySecondsNs = 60'000'000'000ULL;

}  // namespace

uint16_t SessionStats::register_pack_name(std::string_view name) {
    if (name.empty()) {
        name = "buckling";
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (size_t i = 0; i < pack_names_.size(); ++i) {
        if (pack_names_[i] == name) {
            return static_cast<uint16_t>(i);
        }
    }
    const size_t idx = pack_names_.size();
    pack_names_.emplace_back(name);
    slot_counts_.push_back(0);
    return static_cast<uint16_t>(idx);
}

void SessionStats::record_keydown_lockfree(uint64_t timestamp_ns,
                                           uint16_t pack_slot_id) noexcept {
    (void)ring_.try_push(Stamp{timestamp_ns, pack_slot_id});
}

void SessionStats::drain_locked() {
    const uint64_t cur_epoch = reset_epoch_.load(std::memory_order_acquire);
    if (cur_epoch != last_reset_seen_) {
        last_reset_seen_ = cur_epoch;
    }

    Stamp st{};
    while (ring_.try_pop(st)) {
        ++total_keystrokes_;
        if (st.pack_slot_id < slot_counts_.size()) {
            ++slot_counts_[st.pack_slot_id];
        }
        window_ts_[window_head_] = st.timestamp_ns;
        window_head_ = (window_head_ + 1) % kWindowCap;
        if (window_count_ < kWindowCap) {
            ++window_count_;
        }
    }
}

SessionStatsSnapshot SessionStats::snapshot(uint64_t now_ns) {
    std::lock_guard<std::mutex> lock(mutex_);
    drain_locked();

    const uint64_t cutoff = (now_ns > kSixtySecondsNs) ? (now_ns - kSixtySecondsNs) : 0ULL;
    size_t recent_count = 0;
    for (size_t i = 0; i < window_count_; ++i) {
        const size_t idx = (window_head_ + kWindowCap - 1 - i) % kWindowCap;
        const uint64_t ts = window_ts_[idx];
        if (ts >= cutoff && ts <= now_ns) {
            ++recent_count;
        }
    }

    const double wpm = static_cast<double>(recent_count) / 5.0;
    peak_wpm_ = std::max(peak_wpm_, wpm);

    SessionStatsSnapshot snap;
    snap.total_keystrokes = total_keystrokes_;
    snap.current_wpm = wpm;
    snap.peak_wpm = peak_wpm_;
    for (size_t i = 0; i < pack_names_.size(); ++i) {
        if (slot_counts_[i] > 0) {
            snap.pack_counts[pack_names_[i]] = slot_counts_[i];
        }
    }
    return snap;
}

void SessionStats::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    Stamp st{};
    while (ring_.try_pop(st)) {
    }
    total_keystrokes_ = 0;
    peak_wpm_ = 0.0;
    window_head_ = 0;
    window_count_ = 0;
    window_ts_.fill(0);
    std::fill(slot_counts_.begin(), slot_counts_.end(), 0ULL);
    reset_epoch_.fetch_add(1, std::memory_order_release);
}

}  // namespace typewriter
