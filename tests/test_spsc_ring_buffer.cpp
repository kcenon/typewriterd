#include "test_framework.hpp"
#include "typewriter/core/spsc_ring_buffer.hpp"

#include <cstdint>
#include <thread>

TEST_CASE("SpscRingBuffer basic fill drain and wrap") {
    typewriter::SpscRingBuffer<uint32_t, 8> rb;
    REQUIRE(rb.empty());
    REQUIRE(rb.capacity() == 7);

    for (uint32_t i = 0; i < 7; ++i) {
        REQUIRE(rb.try_push(i + 10));
    }
    REQUIRE(!rb.try_push(999));
    REQUIRE(rb.size_approx() == 7);

    for (uint32_t i = 0; i < 4; ++i) {
        uint32_t v = 0;
        REQUIRE(rb.try_pop(v));
        REQUIRE(v == i + 10);
    }
    for (uint32_t i = 0; i < 4; ++i) {
        REQUIRE(rb.try_push(100 + i));
    }
    for (uint32_t expected : {14u, 15u, 16u, 100u, 101u, 102u, 103u}) {
        uint32_t v = 0;
        REQUIRE(rb.try_pop(v));
        REQUIRE(v == expected);
    }
    REQUIRE(rb.empty());
}

TEST_CASE("SpscRingBuffer 1M concurrent producer-consumer integrity") {
    constexpr uint64_t kCount = 1'000'000ULL;
    typewriter::SpscRingBuffer<uint64_t, 1024> rb;

    std::thread producer([&]() {
        for (uint64_t i = 1; i <= kCount; ++i) {
            while (!rb.try_push(i)) {
                std::this_thread::yield();
            }
        }
    });

    uint64_t expected = 1;
    while (expected <= kCount) {
        uint64_t val = 0;
        if (rb.try_pop(val)) {
            REQUIRE(val == expected);
            ++expected;
        } else {
            std::this_thread::yield();
        }
    }

    producer.join();
    REQUIRE(rb.empty());
}
