#pragma once

#include "typewriter/audio/sound_bank.hpp"
#include "typewriter/core/spsc_ring_buffer.hpp"
#include "typewriter/core/types.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace typewriter {

class PolyphonicMixer {
public:
    static constexpr size_t kMaxVoices = 64;
    static constexpr size_t kQueueCapacity = 512;
    static constexpr size_t kReflDelaySize = 4096;

    explicit PolyphonicMixer(std::unique_ptr<SoundBank> initial_bank = nullptr,
                             float master_gain = 0.80f);
    ~PolyphonicMixer() = default;

    PolyphonicMixer(const PolyphonicMixer&) = delete;
    PolyphonicMixer& operator=(const PolyphonicMixer&) = delete;

    [[nodiscard]] bool enqueue(const SoundTrigger& trigger) noexcept;

    // Strictly real-time safe: no allocations, no locks, no syscalls, no exceptions.
    void render(float* out_l, float* out_r, uint32_t frames) noexcept;

    // Control-thread safe bank replacement using epoch reclamation.
    void swap_sound_bank(std::unique_ptr<SoundBank> next_bank, bool audio_running);

    void set_master_gain(float gain) noexcept;
    [[nodiscard]] float master_gain() const noexcept;

    void set_room_resonance(float amount) noexcept;
    [[nodiscard]] float room_resonance() const noexcept;

    void set_low_cut_enabled(bool enabled) noexcept;
    [[nodiscard]] bool low_cut_enabled() const noexcept;

    void set_tone_tilt(float tilt) noexcept;
    [[nodiscard]] float tone_tilt() const noexcept;

    void set_media_boost_gain(float gain_mult) noexcept;
    [[nodiscard]] float media_boost_gain() const noexcept;

    void set_presence_boost(float amount) noexcept;
    [[nodiscard]] float presence_boost() const noexcept;

    void set_output_sample_rate(double sample_rate) noexcept;
    [[nodiscard]] double output_sample_rate() const noexcept;

    void reset_silent_frames() noexcept;
    [[nodiscard]] uint64_t silent_frames() const noexcept;
    [[nodiscard]] uint64_t voices_stolen() const noexcept;
    [[nodiscard]] uint64_t triggers_dropped() const noexcept;
    [[nodiscard]] uint64_t render_epoch() const noexcept;
    [[nodiscard]] const SoundBank* active_bank_unsafe() const noexcept;

private:
    struct Voice {
        const SampleBuffer* buffer = nullptr;
        double position = 0.0;
        double step = 1.0;
        float gain_l = 0.0f;
        float gain_r = 0.0f;
        uint64_t age = 0;
        bool active = false;
    };

    void spawn_voice(const SoundTrigger& trigger,
                     const SoundBank& bank,
                     double sr_ratio) noexcept;
    void clear_voices_with_residual() noexcept;

    SpscRingBuffer<SoundTrigger, kQueueCapacity> queue_{};
    std::array<Voice, kMaxVoices> voices_{};
    std::array<float, kReflDelaySize> refl_buf_l_{};
    std::array<float, kReflDelaySize> refl_buf_r_{};

    std::unique_ptr<SoundBank> owned_bank_;
    std::atomic<const SoundBank*> active_bank_{nullptr};
    const SoundBank* last_rendered_bank_ = nullptr;

    std::atomic<float> target_gain_{0.80f};
    std::atomic<float> media_boost_gain_{1.0f};
    std::atomic<float> presence_boost_{0.0f};
    std::atomic<float> room_resonance_{0.0f};
    std::atomic<float> tone_tilt_{0.0f};
    std::atomic<bool> low_cut_enabled_{false};
    std::atomic<double> output_sample_rate_{kCanonicalSampleRate};
    float current_gain_ = 0.80f;
    float current_presence_ = 0.0f;
    float current_tilt_ = 0.0f;
    float residual_l_ = 0.0f;
    float residual_r_ = 0.0f;
    float refl_lp_l_ = 0.0f;
    float refl_lp_r_ = 0.0f;
    float hpf_prev_in_l_ = 0.0f;
    float hpf_prev_out_l_ = 0.0f;
    float hpf_prev_in_r_ = 0.0f;
    float hpf_prev_out_r_ = 0.0f;
    float tilt_lp_l_ = 0.0f;
    float tilt_lp_r_ = 0.0f;
    float pres_prev_in_l_ = 0.0f;
    float pres_prev_out_l_ = 0.0f;
    float pres_prev_in_r_ = 0.0f;
    float pres_prev_out_r_ = 0.0f;
    size_t refl_write_ = 0;
    uint64_t next_age_ = 1;

    std::atomic<uint64_t> silent_frames_{0};
    std::atomic<uint64_t> voices_stolen_{0};
    std::atomic<uint64_t> triggers_dropped_{0};
    std::atomic<uint64_t> render_epoch_{0};
};

}  // namespace typewriter
