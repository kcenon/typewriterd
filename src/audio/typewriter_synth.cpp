#include "typewriter/audio/typewriter_synth.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace typewriter {
namespace {

struct Prng {
    uint32_t state = 0x12345678u;

    uint32_t next_u32() noexcept {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x ? x : 0x9E3779B9u;
        return state;
    }

    float next_bipolar() noexcept {
        const uint32_t u = next_u32() >> 8;
        return (static_cast<float>(u) / 8388608.0f) - 1.0f;
    }

    float next_unit() noexcept {
        const uint32_t u = next_u32() >> 8;
        return static_cast<float>(u) / 16777216.0f;
    }
};

struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void set_bandpass(double sr, double freq_hz, double q) noexcept {
        const double w0 = 2.0 * std::numbers::pi * freq_hz / sr;
        const double alpha = std::sin(w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = static_cast<float>(alpha / a0);
        b1 = 0.0f;
        b2 = static_cast<float>(-alpha / a0);
        a1 = static_cast<float>((-2.0 * std::cos(w0)) / a0);
        a2 = static_cast<float>((1.0 - alpha) / a0);
        z1 = z2 = 0.0f;
    }

    void set_lowpass(double sr, double freq_hz, double q) noexcept {
        const double w0 = 2.0 * std::numbers::pi * freq_hz / sr;
        const double cos_w0 = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = static_cast<float>(((1.0 - cos_w0) * 0.5) / a0);
        b1 = static_cast<float>((1.0 - cos_w0) / a0);
        b2 = b0;
        a1 = static_cast<float>((-2.0 * cos_w0) / a0);
        a2 = static_cast<float>((1.0 - alpha) / a0);
        z1 = z2 = 0.0f;
    }

    float process(float x) noexcept {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

void finalize_buffer(std::vector<float>& buf, double sr, float target_peak) {
    if (buf.empty()) {
        return;
    }
    double sum = 0.0;
    for (float s : buf) {
        sum += static_cast<double>(s);
    }
    const float mean = static_cast<float>(sum / static_cast<double>(buf.size()));
    for (float& s : buf) {
        s -= mean;
    }

    const size_t fade_in = std::min<size_t>(buf.size() / 4, static_cast<size_t>(sr * 0.0005));
    for (size_t i = 0; i < fade_in; ++i) {
        buf[i] *= static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, fade_in));
    }

    const size_t fade_out = std::min<size_t>(buf.size() / 2, static_cast<size_t>(sr * 0.006));
    for (size_t i = 0; i < fade_out; ++i) {
        const size_t idx = buf.size() - 1 - i;
        buf[idx] *= static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, fade_out));
    }

    float peak = 0.0f;
    for (float s : buf) {
        peak = std::max(peak, std::abs(s));
    }
    if (peak > 1e-6f) {
        const float scale = target_peak / peak;
        for (float& s : buf) {
            s *= scale;
        }
    }
}

void add_impact_pulse(std::vector<float>& out,
                      double sr,
                      size_t offset_frames,
                      double duration_s,
                      double metallic_hz,
                      double platen_hz,
                      double click_hz,
                      float amp,
                      Prng& rng) {
    const size_t n = static_cast<size_t>(sr * duration_s);
    Biquad metal_bp;
    metal_bp.set_bandpass(sr, metallic_hz, 3.8);
    Biquad platen_bp;
    platen_bp.set_bandpass(sr, platen_hz, 2.2);
    Biquad click_bp;
    click_bp.set_bandpass(sr, click_hz, 2.5);

    for (size_t i = 0; i < n && (offset_frames + i) < out.size(); ++i) {
        const double t = static_cast<double>(i) / sr;
        const float noise = rng.next_bipolar();

        const double env_click = std::exp(-t / 0.0022);
        const double env_metal = std::exp(-t / 0.0085);
        const double env_platen = std::exp(-t / 0.0160);

        const double impulse = (i < 6) ? (1.0 - static_cast<double>(i) / 6.0) : 0.0;
        const float modal_metal = static_cast<float>(
            std::sin(2.0 * std::numbers::pi * metallic_hz * t) * env_metal * 0.45);
        const float modal_platen = static_cast<float>(
            std::sin(2.0 * std::numbers::pi * platen_hz * t) * env_platen * 0.65);

        const float s_click = click_bp.process(noise) * static_cast<float>(env_click) * 1.6f;
        const float s_metal = metal_bp.process(noise + static_cast<float>(impulse)) *
                              static_cast<float>(env_metal) * 1.3f;
        const float s_platen = platen_bp.process(noise + static_cast<float>(impulse * 0.8)) *
                               static_cast<float>(env_platen) * 1.1f;

        out[offset_frames + i] += amp * (s_click + s_metal + s_platen + modal_metal + modal_platen);
    }
}

SampleBuffer synth_normal_key(double sr, uint32_t variant) {
    Prng rng{0xA341316Cu ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.075), 0.0f);

    const double v_ratio = 0.90 + 0.22 * (static_cast<double>(variant) / 7.0);
    const double metal_hz = (2250.0 + 420.0 * rng.next_unit()) * v_ratio;
    const double platen_hz = (220.0 + 75.0 * rng.next_unit()) * (1.05 - 0.1 * variant / 7.0);
    const double click_hz = 6400.0 + 1600.0 * rng.next_unit();

    // Linkage pre-click
    add_impact_pulse(buf.samples, sr, 0, 0.015, metal_hz * 1.35, platen_hz * 1.5, click_hz, 0.30f, rng);
    // Main typebar strike against platen
    const size_t strike_off = static_cast<size_t>(sr * (0.0018 + 0.0005 * rng.next_unit()));
    add_impact_pulse(buf.samples, sr, strike_off, 0.068, metal_hz, platen_hz, click_hz * 0.9, 1.0f, rng);

    finalize_buffer(buf.samples, sr, 0.85f);
    return buf;
}

SampleBuffer synth_key_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x5512AA71u ^ (variant * 0x85EBCA6Bu) ^ (heavy_modifier ? 0x1234u : 0u)};
    SampleBuffer buf;
    const double dur = heavy_modifier ? 0.055 : 0.038;
    buf.samples.assign(static_cast<size_t>(sr * dur), 0.0f);

    const double base_metal = heavy_modifier ? 1500.0 : 3200.0;
    const double base_platen = heavy_modifier ? 175.0 : 420.0;
    add_impact_pulse(buf.samples, sr, 0, dur - 0.004,
                     base_metal + 500.0 * rng.next_unit(),
                     base_platen + 80.0 * rng.next_unit(),
                     heavy_modifier ? 4100.0 : 7200.0,
                     0.8f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.65f : 0.55f);
    return buf;
}

SampleBuffer synth_space(double sr, uint32_t variant) {
    Prng rng{0xC8F12345u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.115), 0.0f);

    add_impact_pulse(buf.samples, sr, 0, 0.095,
                     1150.0 + 180.0 * rng.next_unit(),
                     145.0 + 35.0 * rng.next_unit(),
                     3900.0 + 600.0 * rng.next_unit(),
                     1.0f, rng);
    // Stabilizer bar subtle bounce
    add_impact_pulse(buf.samples, sr, static_cast<size_t>(sr * 0.012), 0.045,
                     1650.0, 210.0, 4800.0, 0.35f, rng);

    finalize_buffer(buf.samples, sr, 0.90f);
    return buf;
}

SampleBuffer synth_return(double sr, uint32_t variant) {
    Prng rng{0x7719B0D3u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.250), 0.0f);

    // Heavy carriage lever engagement
    add_impact_pulse(buf.samples, sr, 0, 0.085, 1350.0, 155.0, 3600.0, 1.0f, rng);
    // Escapement ratchet teeth zip
    for (int i = 0; i < 6; ++i) {
        const double off_s = 0.022 + static_cast<double>(i) * 0.023 + 0.003 * rng.next_unit();
        const float amp = 0.42f * (1.0f - 0.08f * static_cast<float>(i));
        add_impact_pulse(buf.samples, sr, static_cast<size_t>(sr * off_s), 0.035,
                         2600.0 + 140.0 * i, 310.0, 5800.0, amp, rng);
    }
    // Carriage stop thud
    add_impact_pulse(buf.samples, sr, static_cast<size_t>(sr * 0.165), 0.070,
                     980.0, 135.0, 2900.0, 0.78f, rng);

    finalize_buffer(buf.samples, sr, 0.92f);
    return buf;
}

SampleBuffer synth_margin_bell(double sr) {
    SampleBuffer buf;
    const size_t n = static_cast<size_t>(sr * 0.460);
    buf.samples.assign(n, 0.0f);

    constexpr double kF1 = 2620.0;
    constexpr double kF2 = 5190.0;
    constexpr double kF3 = 7410.0;

    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / sr;
        const double env1 = std::exp(-t / 0.145);
        const double env2 = std::exp(-t / 0.075);
        const double env3 = std::exp(-t / 0.042);
        const double strike = std::exp(-t / 0.003) * 0.35;
        const double val =
            0.70 * std::sin(2.0 * std::numbers::pi * kF1 * t) * env1 +
            0.28 * std::sin(2.0 * std::numbers::pi * kF2 * t) * env2 +
            0.14 * std::sin(2.0 * std::numbers::pi * kF3 * t) * env3 +
            strike * std::sin(2.0 * std::numbers::pi * 4100.0 * t);
        buf.samples[i] = static_cast<float>(val);
    }

    finalize_buffer(buf.samples, sr, 0.78f);
    return buf;
}

SampleBuffer synth_backspace(double sr, uint32_t variant, bool forward) {
    Prng rng{0x91827364u ^ (variant * 0x517CC1B7u) ^ (forward ? 0xF0F0u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.072), 0.0f);

    add_impact_pulse(buf.samples, sr, 0, 0.040,
                     forward ? 3100.0 : 2850.0,
                     280.0,
                     6200.0,
                     0.85f, rng);
    add_impact_pulse(buf.samples, sr, static_cast<size_t>(sr * 0.011), 0.048,
                     1950.0, 210.0, 5100.0, 0.65f, rng);

    finalize_buffer(buf.samples, sr, 0.82f);
    return buf;
}

SampleBuffer synth_tab(double sr, uint32_t variant) {
    Prng rng{0x3F2E1D0Cu ^ (variant * 0x1B873593u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.130), 0.0f);

    add_impact_pulse(buf.samples, sr, 0, 0.045, 2400.0, 240.0, 5400.0, 0.75f, rng);
    add_impact_pulse(buf.samples, sr, static_cast<size_t>(sr * 0.022), 0.035, 3100.0, 320.0, 6100.0, 0.40f, rng);
    add_impact_pulse(buf.samples, sr, static_cast<size_t>(sr * 0.048), 0.070, 1750.0, 185.0, 4400.0, 0.88f, rng);

    finalize_buffer(buf.samples, sr, 0.85f);
    return buf;
}

SampleBuffer synth_modifier(double sr, uint32_t variant, double pitch_mul) {
    Prng rng{0x44882211u ^ (variant * 0x6C078965u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.088), 0.0f);

    add_impact_pulse(buf.samples, sr, 0, 0.075,
                     1480.0 * pitch_mul,
                     165.0 * pitch_mul,
                     4200.0 * pitch_mul,
                     0.92f, rng);
    add_impact_pulse(buf.samples, sr, static_cast<size_t>(sr * 0.008), 0.040,
                     2150.0 * pitch_mul, 240.0, 5200.0, 0.45f, rng);

    finalize_buffer(buf.samples, sr, 0.80f);
    return buf;
}

SampleBuffer synth_aux(double sr, uint32_t variant, double pitch_mul) {
    Prng rng{0x88446622u ^ (variant * 0x2545F491u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.060), 0.0f);

    add_impact_pulse(buf.samples, sr, 0, 0.052,
                     2950.0 * pitch_mul + 200.0 * rng.next_unit(),
                     320.0 * pitch_mul,
                     6900.0,
                     0.85f, rng);

    finalize_buffer(buf.samples, sr, 0.72f);
    return buf;
}

}  // namespace

std::unique_ptr<SoundBank> synthesize_builtin_typewriter_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("builtin", sample_rate);

    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_normal_key(sample_rate, v));
    }
    for (uint32_t v = 0; v < 4; ++v) {
        bank->add_sample(kSlotKeyUp, synth_key_up(sample_rate, v, false));
        bank->add_sample(kSlotModifierUp, synth_key_up(sample_rate, v, true));
    }
    for (uint32_t v = 0; v < 3; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Space),
                         synth_space(sample_rate, v));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Backspace),
                         synth_backspace(sample_rate, v, false));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::ForwardDelete),
                         synth_backspace(sample_rate, v, true));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_return(sample_rate, v));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Tab),
                         synth_tab(sample_rate, v));
    }
    bank->add_sample(kSlotMarginBell, synth_margin_bell(sample_rate));

    // Modifiers (Shift/Control/Option/Command/CapsLock/FnGlobe)
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::ModifierShift),
                         synth_modifier(sample_rate, v, 0.96));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::ModifierControl),
                         synth_modifier(sample_rate, v, 0.90));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::ModifierOption),
                         synth_modifier(sample_rate, v, 1.02));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::ModifierCommand),
                         synth_modifier(sample_rate, v, 0.93));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::CapsLock),
                         synth_modifier(sample_rate, v, 1.10));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::FnGlobe),
                         synth_modifier(sample_rate, v, 1.15));
    }

    // Auxiliary, navigation, function, and media keys
    for (uint32_t v = 0; v < 3; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Escape),
                         synth_aux(sample_rate, v, 1.12));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Arrow),
                         synth_aux(sample_rate, v, 0.98));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Navigation),
                         synth_aux(sample_rate, v, 0.94));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::FunctionKey),
                         synth_aux(sample_rate, v, 1.06));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::MediaVolume),
                         synth_aux(sample_rate, v, 1.20));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::MediaBrightness),
                         synth_aux(sample_rate, v, 1.25));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::MediaPlayback),
                         synth_aux(sample_rate, v, 1.16));
        bank->add_sample(static_cast<uint16_t>(KeyCategory::SystemAux),
                         synth_aux(sample_rate, v, 1.08));
    }

    return bank;
}

}  // namespace typewriter
