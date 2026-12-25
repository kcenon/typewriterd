#include "typewriter/audio/polyphonic_mixer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <thread>

namespace typewriter {
namespace {

constexpr float kGainSmoothAlpha = 0.005f;
constexpr float kResidualDecay = 0.975f;  // ~4ms exponential decay at 48kHz
constexpr float kMaxVoicePitch = 4.0f;
constexpr float kMinVoicePitch = 0.25f;

float read_interpolated(const std::vector<float>& samples, double pos) noexcept {
    if (samples.empty() || pos < 0.0) {
        return 0.0f;
    }
    const size_t idx0 = static_cast<size_t>(pos);
    if (idx0 >= samples.size()) {
        return 0.0f;
    }
    const float s0 = samples[idx0];
    const size_t idx1 = idx0 + 1;
    if (idx1 >= samples.size()) {
        const float frac = static_cast<float>(pos - static_cast<double>(idx0));
        return s0 * (1.0f - frac);
    }
    const float frac = static_cast<float>(pos - static_cast<double>(idx0));
    return s0 + frac * (samples[idx1] - s0);
}

}  // namespace

PolyphonicMixer::PolyphonicMixer(std::unique_ptr<SoundBank> initial_bank,
                                 float master_gain)
    : owned_bank_(std::move(initial_bank)),
      active_bank_(owned_bank_.get()),
      last_rendered_bank_(owned_bank_.get()) {
    const float clamped = std::clamp(master_gain, 0.0f, 1.0f);
    target_gain_.store(clamped, std::memory_order_relaxed);
    current_gain_ = clamped;
}

bool PolyphonicMixer::enqueue(const SoundTrigger& trigger) noexcept {
    if (queue_.try_push(trigger)) {
        return true;
    }
    triggers_dropped_.fetch_add(1, std::memory_order_relaxed);
    return false;
}

void PolyphonicMixer::clear_voices_with_residual() noexcept {
    for (auto& v : voices_) {
        if (v.active && v.buffer) {
            const float s = read_interpolated(v.buffer->samples, v.position);
            residual_l_ += s * v.gain_l;
            residual_r_ += s * v.gain_r;
        }
        v.active = false;
        v.buffer = nullptr;
    }
}

void PolyphonicMixer::spawn_voice(const SoundTrigger& trigger,
                                  const SoundBank& bank,
                                  double sr_ratio) noexcept {
    const SampleBuffer* buf = bank.get(trigger.slot, trigger.sample_index);
    if (!buf || buf->samples.empty()) {
        return;
    }

    size_t target_idx = kMaxVoices;
    size_t oldest_idx = 0;
    uint64_t oldest_age = UINT64_MAX;

    for (size_t i = 0; i < kMaxVoices; ++i) {
        if (!voices_[i].active) {
            target_idx = i;
            break;
        }
        if (voices_[i].age < oldest_age) {
            oldest_age = voices_[i].age;
            oldest_idx = i;
        }
    }

    if (target_idx == kMaxVoices) {
        target_idx = oldest_idx;
        Voice& stolen = voices_[target_idx];
        if (stolen.active && stolen.buffer) {
            const float s = read_interpolated(stolen.buffer->samples, stolen.position);
            residual_l_ += s * stolen.gain_l;
            residual_r_ += s * stolen.gain_r;
        }
        voices_stolen_.fetch_add(1, std::memory_order_relaxed);
    }

    const float pan = std::clamp(trigger.pan, -1.0f, 1.0f);
    const float theta = (pan + 1.0f) * 0.25f * std::numbers::pi_v<float>;
    const float gain = std::clamp(trigger.gain, 0.0f, 2.0f);
    const float pitch = std::clamp(trigger.pitch_ratio, kMinVoicePitch, kMaxVoicePitch);

    Voice& v = voices_[target_idx];
    v.buffer = buf;
    v.position = 0.0;
    v.step = static_cast<double>(pitch) * sr_ratio;
    v.gain_l = gain * std::cos(theta) * 1.41421356f;
    v.gain_r = gain * std::sin(theta) * 1.41421356f;
    v.age = next_age_++;
    v.active = true;
}

void PolyphonicMixer::render(float* out_l, float* out_r, uint32_t frames) noexcept {
    if (!out_l || !out_r || frames == 0) {
        render_epoch_.fetch_add(1, std::memory_order_release);
        return;
    }

    const SoundBank* bank = active_bank_.load(std::memory_order_acquire);
    if (bank != last_rendered_bank_) {
        clear_voices_with_residual();
        last_rendered_bank_ = bank;
    }

    const double out_sr = std::max(8000.0, output_sample_rate_.load(std::memory_order_relaxed));
    const double sr_ratio = bank ? (bank->sample_rate() / out_sr) : 1.0;

    SoundTrigger trig{};
    while (queue_.try_pop(trig)) {
        if (bank) {
            spawn_voice(trig, *bank, sr_ratio);
        }
    }

    const float target_g = target_gain_.load(std::memory_order_relaxed);
    const float boost_g = media_boost_gain_.load(std::memory_order_relaxed);
    const float effective_target_g =
        (target_g > 0.0f) ? std::min(target_g * boost_g, 1.45f) : 0.0f;
    const float target_pres = presence_boost_.load(std::memory_order_relaxed);
    const float target_tilt = tone_tilt_.load(std::memory_order_relaxed);
    const float res = std::clamp(room_resonance_.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const bool use_reflection = (res > 0.001f);
    const bool use_hpf = low_cut_enabled_.load(std::memory_order_relaxed);
    constexpr double kHpfCutoffHz = 140.0;
    const float hpf_a = static_cast<float>(out_sr / (out_sr + 2.0 * std::numbers::pi * kHpfCutoffHz));
    constexpr double kTiltCutoffHz = 1400.0;
    const float tilt_a = static_cast<float>(std::exp(-2.0 * std::numbers::pi * kTiltCutoffHz / out_sr));
    constexpr double kPresCutoffHz = 2800.0;
    const float pres_a = static_cast<float>(out_sr / (out_sr + 2.0 * std::numbers::pi * kPresCutoffHz));
    constexpr size_t kMask = kReflDelaySize - 1;
    const size_t d1 = std::clamp<size_t>(static_cast<size_t>(out_sr * 0.0031), 1, kMask);
    const size_t d2 = std::clamp<size_t>(static_cast<size_t>(out_sr * 0.0067), 1, kMask);
    const size_t d3 = std::clamp<size_t>(static_cast<size_t>(out_sr * 0.0113), 1, kMask);
    bool any_active = (std::abs(residual_l_) > 1e-6f || std::abs(residual_r_) > 1e-6f);

    for (uint32_t f = 0; f < frames; ++f) {
        current_gain_ += kGainSmoothAlpha * (effective_target_g - current_gain_);
        current_presence_ += kGainSmoothAlpha * (target_pres - current_presence_);
        current_tilt_ += kGainSmoothAlpha * (target_tilt - current_tilt_);

        float mix_l = residual_l_;
        float mix_r = residual_r_;
        residual_l_ *= kResidualDecay;
        residual_r_ *= kResidualDecay;

        for (auto& v : voices_) {
            if (!v.active) {
                continue;
            }
            const auto& samples = v.buffer->samples;
            const size_t idx0 = static_cast<size_t>(v.position);
            if (idx0 >= samples.size()) {
                v.active = false;
                v.buffer = nullptr;
                continue;
            }
            any_active = true;
            const float s0 = samples[idx0];
            const size_t idx1 = idx0 + 1;
            const float frac = static_cast<float>(v.position - static_cast<double>(idx0));
            const float sample = (idx1 < samples.size())
                                     ? (s0 + frac * (samples[idx1] - s0))
                                     : (s0 * (1.0f - frac));
            mix_l += sample * v.gain_l;
            mix_r += sample * v.gain_r;

            v.position += v.step;
            if (v.position >= static_cast<double>(samples.size())) {
                v.active = false;
                v.buffer = nullptr;
            }
        }

        if (use_reflection) {
            const float t1_l = refl_buf_l_[(refl_write_ - d1) & kMask];
            const float t1_r = refl_buf_r_[(refl_write_ - d1) & kMask];
            const float t2_l = refl_buf_l_[(refl_write_ - d2) & kMask];
            const float t2_r = refl_buf_r_[(refl_write_ - d2) & kMask];
            const float t3_l = refl_buf_l_[(refl_write_ - d3) & kMask];
            const float t3_r = refl_buf_r_[(refl_write_ - d3) & kMask];

            const float raw_wet_l = 0.44f * t1_l + 0.30f * t2_r + 0.20f * t3_l;
            const float raw_wet_r = 0.44f * t1_r + 0.30f * t2_l + 0.20f * t3_r;
            refl_lp_l_ += 0.35f * (raw_wet_l - refl_lp_l_);
            refl_lp_r_ += 0.35f * (raw_wet_r - refl_lp_r_);
            if (std::abs(refl_lp_l_) < 1e-8f) refl_lp_l_ = 0.0f;
            if (std::abs(refl_lp_r_) < 1e-8f) refl_lp_r_ = 0.0f;

            refl_buf_l_[refl_write_] = mix_l;
            refl_buf_r_[refl_write_] = mix_r;
            refl_write_ = (refl_write_ + 1) & kMask;

            const float wet_scale = res * 0.40f;
            mix_l += refl_lp_l_ * wet_scale;
            mix_r += refl_lp_r_ * wet_scale;
            if (std::abs(refl_lp_l_) > 1e-5f || std::abs(refl_lp_r_) > 1e-5f) {
                any_active = true;
            }
        }

        const float scaled_l = mix_l * current_gain_;
        const float scaled_r = mix_r * current_gain_;

        float shaped_l = scaled_l;
        float shaped_r = scaled_r;
        if (use_hpf) {
            const float y_l = hpf_a * (hpf_prev_out_l_ + shaped_l - hpf_prev_in_l_);
            const float y_r = hpf_a * (hpf_prev_out_r_ + shaped_r - hpf_prev_in_r_);
            hpf_prev_in_l_ = shaped_l;
            hpf_prev_in_r_ = shaped_r;
            hpf_prev_out_l_ = (std::abs(y_l) < 1e-8f) ? 0.0f : y_l;
            hpf_prev_out_r_ = (std::abs(y_r) < 1e-8f) ? 0.0f : y_r;
            shaped_l = hpf_prev_out_l_;
            shaped_r = hpf_prev_out_r_;
        }

        if (std::abs(current_tilt_) > 0.001f || std::abs(target_tilt) > 0.001f) {
            tilt_lp_l_ = (1.0f - tilt_a) * shaped_l + tilt_a * tilt_lp_l_;
            tilt_lp_r_ = (1.0f - tilt_a) * shaped_r + tilt_a * tilt_lp_r_;
            if (std::abs(tilt_lp_l_) < 1e-8f) tilt_lp_l_ = 0.0f;
            if (std::abs(tilt_lp_r_) < 1e-8f) tilt_lp_r_ = 0.0f;
            const float hp_l = shaped_l - tilt_lp_l_;
            const float hp_r = shaped_r - tilt_lp_r_;
            const float low_g = 1.0f - 0.45f * current_tilt_;
            const float high_g = 1.0f + 0.65f * current_tilt_;
            shaped_l = tilt_lp_l_ * low_g + hp_l * high_g;
            shaped_r = tilt_lp_r_ * low_g + hp_r * high_g;
        } else {
            tilt_lp_l_ = 0.0f;
            tilt_lp_r_ = 0.0f;
        }

        if (current_presence_ > 0.001f || target_pres > 0.001f) {
            const float hi_l = pres_a * (pres_prev_out_l_ + shaped_l - pres_prev_in_l_);
            const float hi_r = pres_a * (pres_prev_out_r_ + shaped_r - pres_prev_in_r_);
            pres_prev_in_l_ = shaped_l;
            pres_prev_in_r_ = shaped_r;
            pres_prev_out_l_ = (std::abs(hi_l) < 1e-8f) ? 0.0f : hi_l;
            pres_prev_out_r_ = (std::abs(hi_r) < 1e-8f) ? 0.0f : hi_r;
            const float pres_scale = current_presence_ * 0.85f;
            shaped_l += pres_prev_out_l_ * pres_scale;
            shaped_r += pres_prev_out_r_ * pres_scale;
        } else {
            pres_prev_in_l_ = 0.0f;
            pres_prev_out_l_ = 0.0f;
            pres_prev_in_r_ = 0.0f;
            pres_prev_out_r_ = 0.0f;
        }

        out_l[f] = std::tanh(shaped_l * 0.9f);
        out_r[f] = std::tanh(shaped_r * 0.9f);
    }

    if (any_active) {
        silent_frames_.store(0, std::memory_order_relaxed);
    } else {
        residual_l_ = 0.0f;
        residual_r_ = 0.0f;
        refl_lp_l_ = 0.0f;
        refl_lp_r_ = 0.0f;
        hpf_prev_in_l_ = 0.0f;
        hpf_prev_out_l_ = 0.0f;
        hpf_prev_in_r_ = 0.0f;
        hpf_prev_out_r_ = 0.0f;
        tilt_lp_l_ = 0.0f;
        tilt_lp_r_ = 0.0f;
        pres_prev_in_l_ = 0.0f;
        pres_prev_out_l_ = 0.0f;
        pres_prev_in_r_ = 0.0f;
        pres_prev_out_r_ = 0.0f;
        silent_frames_.fetch_add(frames, std::memory_order_relaxed);
    }

    render_epoch_.fetch_add(1, std::memory_order_release);
}

void PolyphonicMixer::swap_sound_bank(std::unique_ptr<SoundBank> next_bank,
                                      bool audio_running) {
    const SoundBank* next_ptr = next_bank.get();
    const uint64_t start_epoch = render_epoch_.load(std::memory_order_acquire);
    active_bank_.store(next_ptr, std::memory_order_release);

    if (audio_running) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
        while (render_epoch_.load(std::memory_order_acquire) < start_epoch + 2) {
            if (std::chrono::steady_clock::now() >= deadline) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    owned_bank_ = std::move(next_bank);
}

void PolyphonicMixer::set_master_gain(float gain) noexcept {
    target_gain_.store(std::clamp(gain, 0.0f, 1.0f), std::memory_order_relaxed);
}

float PolyphonicMixer::master_gain() const noexcept {
    return target_gain_.load(std::memory_order_relaxed);
}

void PolyphonicMixer::set_room_resonance(float amount) noexcept {
    room_resonance_.store(std::clamp(amount, 0.0f, 1.0f), std::memory_order_relaxed);
}

float PolyphonicMixer::room_resonance() const noexcept {
    return room_resonance_.load(std::memory_order_relaxed);
}

void PolyphonicMixer::set_low_cut_enabled(bool enabled) noexcept {
    low_cut_enabled_.store(enabled, std::memory_order_relaxed);
}

bool PolyphonicMixer::low_cut_enabled() const noexcept {
    return low_cut_enabled_.load(std::memory_order_relaxed);
}

void PolyphonicMixer::set_tone_tilt(float tilt) noexcept {
    tone_tilt_.store(std::clamp(tilt, -1.0f, 1.0f), std::memory_order_relaxed);
}

float PolyphonicMixer::tone_tilt() const noexcept {
    return tone_tilt_.load(std::memory_order_relaxed);
}

void PolyphonicMixer::set_media_boost_gain(float gain_mult) noexcept {
    media_boost_gain_.store(std::clamp(gain_mult, 1.0f, 16.0f), std::memory_order_relaxed);
}

float PolyphonicMixer::media_boost_gain() const noexcept {
    return media_boost_gain_.load(std::memory_order_relaxed);
}

void PolyphonicMixer::set_presence_boost(float amount) noexcept {
    presence_boost_.store(std::clamp(amount, 0.0f, 1.0f), std::memory_order_relaxed);
}

float PolyphonicMixer::presence_boost() const noexcept {
    return presence_boost_.load(std::memory_order_relaxed);
}

void PolyphonicMixer::set_output_sample_rate(double sample_rate) noexcept {
    if (sample_rate > 0.0) {
        output_sample_rate_.store(sample_rate, std::memory_order_relaxed);
    }
}

double PolyphonicMixer::output_sample_rate() const noexcept {
    return output_sample_rate_.load(std::memory_order_relaxed);
}

void PolyphonicMixer::reset_silent_frames() noexcept {
    silent_frames_.store(0, std::memory_order_relaxed);
}

uint64_t PolyphonicMixer::silent_frames() const noexcept {
    return silent_frames_.load(std::memory_order_relaxed);
}

uint64_t PolyphonicMixer::voices_stolen() const noexcept {
    return voices_stolen_.load(std::memory_order_relaxed);
}

uint64_t PolyphonicMixer::triggers_dropped() const noexcept {
    return triggers_dropped_.load(std::memory_order_relaxed);
}

uint64_t PolyphonicMixer::render_epoch() const noexcept {
    return render_epoch_.load(std::memory_order_acquire);
}

const SoundBank* PolyphonicMixer::active_bank_unsafe() const noexcept {
    return active_bank_.load(std::memory_order_acquire);
}

}  // namespace typewriter
