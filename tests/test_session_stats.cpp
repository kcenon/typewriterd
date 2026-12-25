#include "test_framework.hpp"
#include "typewriter/core/session_stats.hpp"

#include <cmath>

TEST_CASE("SessionStats tracks lock-free bursts, rolling WPM, peak WPM, and reset") {
    typewriter::SessionStats stats;
    const uint16_t pack_buckling = stats.register_pack_name("buckling");
    const uint16_t pack_topre = stats.register_pack_name("topre");
    REQUIRE(stats.register_pack_name("buckling") == pack_buckling);

    uint64_t base_ns = 100'000'000'000ULL;
    for (int i = 0; i < 50; ++i) {
        stats.record_keydown_lockfree(
            base_ns + static_cast<uint64_t>(i) * 100'000'000ULL,
            (i < 35) ? pack_buckling : pack_topre);
    }

    // At t = base + 10s, all 50 strokes fall within the trailing 60s window => 50/5 = 10.0 WPM
    auto snap1 = stats.snapshot(base_ns + 10'000'000'000ULL);
    REQUIRE(snap1.total_keystrokes == 50);
    REQUIRE(std::abs(snap1.current_wpm - 10.0) < 1e-6);
    REQUIRE(std::abs(snap1.peak_wpm - 10.0) < 1e-6);
    REQUIRE(snap1.pack_counts["buckling"] == 35);
    REQUIRE(snap1.pack_counts["topre"] == 15);

    // At t = base + 90s, trailing 60s window is empty (current=0) while peak_wpm stays 10.0
    auto snap2 = stats.snapshot(base_ns + 90'000'000'000ULL);
    REQUIRE(snap2.total_keystrokes == 50);
    REQUIRE(std::abs(snap2.current_wpm - 0.0) < 1e-6);
    REQUIRE(std::abs(snap2.peak_wpm - 10.0) < 1e-6);

    stats.reset();
    auto snap3 = stats.snapshot(base_ns + 95'000'000'000ULL);
    REQUIRE(snap3.total_keystrokes == 0);
    REQUIRE(snap3.current_wpm == 0.0);
    REQUIRE(snap3.peak_wpm == 0.0);
    REQUIRE(snap3.pack_counts.empty());
}
