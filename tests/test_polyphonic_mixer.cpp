#include "test_framework.hpp"
#include "typewriter/audio/polyphonic_mixer.hpp"
#include "typewriter/audio/typewriter_synth.hpp"

#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

TEST_CASE("PolyphonicMixer voice stealing and bounded soft limiting") {
    auto bank = typewriter::synthesize_builtin_typewriter_bank();
    typewriter::PolyphonicMixer mixer(std::move(bank), 1.0f);

    // Push 80 simultaneous triggers (> 64 voices) to trigger voice stealing.
    for (int i = 0; i < 80; ++i) {
        const typewriter::SoundTrigger trig{
            static_cast<uint16_t>(typewriter::KeyCategory::NormalKey),
            static_cast<uint16_t>(i % 8),
            1.2f,
            1.0f,
            (i % 2 == 0) ? -0.4f : 0.4f};
        REQUIRE(mixer.enqueue(trig));
    }

    std::vector<float> left(256, 0.0f);
    std::vector<float> right(256, 0.0f);
    mixer.render(left.data(), right.data(), 256);

    REQUIRE(mixer.voices_stolen() >= 16);
    REQUIRE(mixer.silent_frames() == 0);

    float max_abs = 0.0f;
    for (size_t i = 0; i < 256; ++i) {
        REQUIRE(std::isfinite(left[i]));
        REQUIRE(std::isfinite(right[i]));
        max_abs = std::max(max_abs, std::max(std::abs(left[i]), std::abs(right[i])));
        REQUIRE(std::abs(left[i]) <= 1.0f);
        REQUIRE(std::abs(right[i]) <= 1.0f);
    }
    REQUIRE(max_abs > 0.1f);

    // Render enough blocks for all voices to finish; silent_frames must advance.
    for (int b = 0; b < 40; ++b) {
        mixer.render(left.data(), right.data(), 256);
    }
    REQUIRE(mixer.silent_frames() > 1000);
    mixer.reset_silent_frames();
    REQUIRE(mixer.silent_frames() == 0);
}

TEST_CASE("PolyphonicMixer concurrent render and epoch bank swap") {
    typewriter::PolyphonicMixer mixer(
        typewriter::synthesize_builtin_typewriter_bank(), 0.75f);

    std::atomic<bool> stop{false};
    std::thread render_thread([&]() {
        std::vector<float> l(128, 0.0f);
        std::vector<float> r(128, 0.0f);
        while (!stop.load(std::memory_order_relaxed)) {
            mixer.render(l.data(), r.data(), 128);
            for (size_t i = 0; i < 128; ++i) {
                if (!std::isfinite(l[i]) || !std::isfinite(r[i])) {
                    std::abort();
                }
            }
            std::this_thread::yield();
        }
    });

    for (int round = 0; round < 5; ++round) {
        for (int k = 0; k < 10; ++k) {
            (void)mixer.enqueue(typewriter::SoundTrigger{
                static_cast<uint16_t>(typewriter::KeyCategory::NormalKey),
                static_cast<uint16_t>(k % 8),
                0.9f, 1.0f, 0.0f});
        }
        auto next = typewriter::synthesize_builtin_typewriter_bank();
        mixer.swap_sound_bank(std::move(next), true);
    }

    stop.store(true, std::memory_order_relaxed);
    render_thread.join();
    REQUIRE(mixer.render_epoch() >= 10);
}

TEST_CASE("PolyphonicMixer early reflection room resonance decays cleanly") {
    auto bank = typewriter::synthesize_builtin_topre_bank();
    typewriter::PolyphonicMixer mixer(std::move(bank), 0.90f);
    mixer.set_room_resonance(0.55f);
    REQUIRE(std::abs(mixer.room_resonance() - 0.55f) < 1e-6f);

    REQUIRE(mixer.enqueue(typewriter::SoundTrigger{
        static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0, 1.0f, 1.0f, -0.2f}));

    std::vector<float> l(256, 0.0f);
    std::vector<float> r(256, 0.0f);
    double total_energy = 0.0;
    for (int b = 0; b < 50; ++b) {
        mixer.render(l.data(), r.data(), 256);
        for (size_t i = 0; i < 256; ++i) {
            REQUIRE(std::isfinite(l[i]));
            REQUIRE(std::isfinite(r[i]));
            REQUIRE(std::abs(l[i]) <= 1.0f);
            REQUIRE(std::abs(r[i]) <= 1.0f);
            total_energy += static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i];
        }
    }
    REQUIRE(total_energy > 0.5);
    REQUIRE(mixer.silent_frames() > 500);
}

TEST_CASE("PolyphonicMixer low-cut HPF remains bounded and decays to silent frames") {
    auto bank = typewriter::synthesize_builtin_linear_bank();
    typewriter::PolyphonicMixer mixer(std::move(bank), 0.90f);
    mixer.set_low_cut_enabled(true);
    REQUIRE(mixer.low_cut_enabled());

    REQUIRE(mixer.enqueue(typewriter::SoundTrigger{
        static_cast<uint16_t>(typewriter::KeyCategory::Space), 0, 1.0f, 1.0f, 0.0f}));

    std::vector<float> l(256, 0.0f);
    std::vector<float> r(256, 0.0f);
    double energy = 0.0;
    for (int b = 0; b < 40; ++b) {
        mixer.render(l.data(), r.data(), 256);
        for (size_t i = 0; i < 256; ++i) {
            REQUIRE(std::isfinite(l[i]));
            REQUIRE(std::isfinite(r[i]));
            REQUIRE(std::abs(l[i]) <= 1.0f);
            energy += static_cast<double>(l[i]) * l[i];
        }
    }
    REQUIRE(energy > 0.05);
    REQUIRE(mixer.silent_frames() > 1000);
}
