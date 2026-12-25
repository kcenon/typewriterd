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

TEST_CASE("PolyphonicMixer media boost and presence shelf amplify cleanly and respect zero volume") {
    auto bank_a = typewriter::synthesize_builtin_buckling_bank();
    auto bank_b = typewriter::synthesize_builtin_buckling_bank();
    typewriter::PolyphonicMixer unboosted(std::move(bank_a), 0.10f);
    typewriter::PolyphonicMixer boosted(std::move(bank_b), 0.10f);
    boosted.set_media_boost_gain(4.0f);  // ~+12 dB
    boosted.set_presence_boost(0.55f);
    REQUIRE(std::abs(boosted.media_boost_gain() - 4.0f) < 1e-6f);
    REQUIRE(std::abs(boosted.presence_boost() - 0.55f) < 1e-6f);

    const typewriter::SoundTrigger trig{
        static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0, 1.0f, 1.0f, 0.0f};
    REQUIRE(unboosted.enqueue(trig));
    REQUIRE(boosted.enqueue(trig));

    std::vector<float> ul(256, 0.0f), ur(256, 0.0f);
    std::vector<float> bl(256, 0.0f), br(256, 0.0f);
    double e_unboosted = 0.0;
    double e_boosted = 0.0;
    for (int b = 0; b < 45; ++b) {
        unboosted.render(ul.data(), ur.data(), 256);
        boosted.render(bl.data(), br.data(), 256);
        for (size_t i = 0; i < 256; ++i) {
            REQUIRE(std::isfinite(bl[i]));
            REQUIRE(std::isfinite(br[i]));
            REQUIRE(std::abs(bl[i]) <= 1.0f);
            REQUIRE(std::abs(br[i]) <= 1.0f);
            e_unboosted += static_cast<double>(ul[i]) * ul[i] + static_cast<double>(ur[i]) * ur[i];
            e_boosted += static_cast<double>(bl[i]) * bl[i] + static_cast<double>(br[i]) * br[i];
        }
    }
    REQUIRE(e_boosted > e_unboosted * 4.0);
    REQUIRE(boosted.silent_frames() > 500);

    // Master volume at 0% must remain strictly silent even when boost is armed.
    typewriter::PolyphonicMixer zero_vol(typewriter::synthesize_builtin_buckling_bank(), 0.0f);
    zero_vol.set_media_boost_gain(8.0f);
    zero_vol.set_presence_boost(0.7f);
    REQUIRE(zero_vol.enqueue(trig));
    zero_vol.render(bl.data(), br.data(), 256);
    for (size_t i = 0; i < 256; ++i) {
        REQUIRE(bl[i] == 0.0f);
        REQUIRE(br[i] == 0.0f);
    }
}

TEST_CASE("PolyphonicMixer tone tilt shapes spectral brightness smoothly") {
    auto measure_tilt = [](float tilt) -> double {
        auto bank = typewriter::synthesize_builtin_mx_red_bank();
        typewriter::PolyphonicMixer mixer(std::move(bank), 0.75f);
        mixer.set_tone_tilt(tilt);
        REQUIRE(std::abs(mixer.tone_tilt() - tilt) < 1e-6f);

        REQUIRE(mixer.enqueue(typewriter::SoundTrigger{
            static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0, 1.0f, 1.0f, 0.0f}));

        std::vector<float> l(256, 0.0f), r(256, 0.0f);
        double energy = 0.0;
        double diff_energy = 0.0;
        float prev = 0.0f;
        for (int b = 0; b < 40; ++b) {
            mixer.render(l.data(), r.data(), 256);
            for (size_t i = 0; i < 256; ++i) {
                REQUIRE(std::isfinite(l[i]));
                REQUIRE(std::isfinite(r[i]));
                REQUIRE(std::abs(l[i]) <= 1.0f);
                REQUIRE(std::abs(r[i]) <= 1.0f);
                energy += static_cast<double>(l[i]) * l[i];
                const double d = static_cast<double>(l[i] - prev);
                diff_energy += d * d;
                prev = l[i];
            }
        }
        REQUIRE(mixer.silent_frames() > 500);
        return std::sqrt(diff_energy / std::max(1e-12, energy));
    };

    const double warm_br = measure_tilt(-0.8f);
    const double neutral_br = measure_tilt(0.0f);
    const double bright_br = measure_tilt(0.8f);
    REQUIRE(warm_br < neutral_br);
    REQUIRE(neutral_br < bright_br);
}
