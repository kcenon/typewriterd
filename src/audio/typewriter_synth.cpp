#include "typewriter/audio/typewriter_synth.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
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
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    void set_bandpass(double sr, double freq_hz, double q) noexcept {
        const double safe_freq = std::clamp(freq_hz, 20.0, sr * 0.45);
        const double w0 = 2.0 * std::numbers::pi * safe_freq / sr;
        const double alpha = std::sin(w0) / (2.0 * std::max(0.5, q));
        const double a0 = 1.0 + alpha;
        b0 = alpha / a0;
        b1 = 0.0;
        b2 = -alpha / a0;
        a1 = (-2.0 * std::cos(w0)) / a0;
        a2 = (1.0 - alpha) / a0;
        z1 = z2 = 0.0;
    }

    float process(double x) noexcept {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return static_cast<float>(y);
    }
};

struct ResonatorMode {
    double freq_hz;
    double q;
    float weight;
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

    const size_t fade_in = std::min<size_t>(buf.size() / 4, static_cast<size_t>(sr * 0.0003));
    for (size_t i = 0; i < fade_in; ++i) {
        buf[i] *= static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, fade_in));
    }

    const size_t fade_out = std::min<size_t>(buf.size() / 2, static_cast<size_t>(sr * 0.005));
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

template <size_t N>
void add_resonator_impact(std::vector<float>& out,
                          double sr,
                          size_t offset_frames,
                          double duration_s,
                          double excitation_ms,
                          double decay_ms,
                          const std::array<ResonatorMode, N>& modes,
                          float amp,
                          Prng& rng) {
    const size_t n = static_cast<size_t>(sr * duration_s);
    const size_t exc_frames = std::max<size_t>(
        2, static_cast<size_t>(sr * (excitation_ms * 0.001)));
    const double decay_s = std::max(0.001, decay_ms * 0.001);

    std::array<Biquad, N> filters{};
    for (size_t m = 0; m < N; ++m) {
        filters[m].set_bandpass(sr, modes[m].freq_hz, modes[m].q);
    }

    for (size_t i = 0; i < n && (offset_frames + i) < out.size(); ++i) {
        double exc = 0.0;
        if (i < exc_frames) {
            const double u = static_cast<double>(i) / static_cast<double>(exc_frames);
            const double window = std::sin(std::numbers::pi * u);
            exc = window * (0.45 + 0.55 * static_cast<double>(rng.next_bipolar()));
        }

        const double env = std::exp(-(static_cast<double>(i) / sr) / decay_s);
        float sum = 0.0f;
        for (size_t m = 0; m < N; ++m) {
            sum += filters[m].process(exc) * modes[m].weight;
        }
        out[offset_frames + i] += amp * sum * static_cast<float>(env);
    }
}

// ---------------------------------------------------------------------------
// IBM Model M Buckling Spring DSP Synthesizer
// ---------------------------------------------------------------------------

SampleBuffer synth_buckling_normal(double sr, uint32_t variant) {
    Prng rng{0x4D4F444Du ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.065), 0.0f);

    const double v = 0.93 + 0.14 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // 1. Buckling spring snap (sharp, dry, ultra-short excitation)
    const std::array<ResonatorMode, 3> snap_modes{{
        {2450.0 * v * jitter, 2.2, 1.0f},
        {4250.0 * v, 2.4, 0.95f},
        {6800.0 * jitter, 1.8, 0.65f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.024, 0.45, 5.5, snap_modes, 0.90f, rng);

    // 2. PBT keycap + steel backplate bottom-out clack (+2.2 ms)
    const std::array<ResonatorMode, 5> body_modes{{
        {195.0 * (1.03 - 0.06 * variant / 7.0), 1.5, 0.85f},
        {435.0 * v, 1.8, 0.90f},
        {940.0 * jitter, 2.1, 0.78f},
        {1880.0 * v, 2.6, 0.92f},
        {3220.0 * jitter, 2.2, 0.70f},
    }};
    const size_t body_off = static_cast<size_t>(sr * (0.0020 + 0.0005 * rng.next_unit()));
    add_resonator_impact(buf.samples, sr, body_off, 0.055, 0.95, 10.5, body_modes, 1.10f, rng);

    // 3. Subtle coil-spring ping (-19 dB, tightly damped)
    const std::array<ResonatorMode, 3> spring_modes{{
        {2960.0 * v, 15.0, 0.55f},
        {3680.0 * jitter, 17.0, 0.45f},
        {5140.0 * v, 14.0, 0.30f},
    }};
    const size_t ping_off = static_cast<size_t>(sr * 0.0025);
    add_resonator_impact(buf.samples, sr, ping_off, 0.045, 0.40, 11.0, spring_modes, 0.11f, rng);

    finalize_buffer(buf.samples, sr, 0.88f);
    return buf;
}

SampleBuffer synth_buckling_key_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x55AA1234u ^ (variant * 0x85EBCA6Bu) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    const double dur = heavy_modifier ? 0.048 : 0.040;
    buf.samples.assign(static_cast<size_t>(sr * dur), 0.0f);

    const double scale = heavy_modifier ? 0.86 : 1.0 + 0.08 * rng.next_unit();
    const std::array<ResonatorMode, 4> up_modes{{
        {340.0 * scale, 1.6, 0.70f},
        {780.0 * scale, 1.9, 0.80f},
        {2650.0 * scale, 2.5, 0.85f},
        {4900.0 * scale, 2.0, 0.55f},
    }};
    add_resonator_impact(buf.samples, sr, 0, dur - 0.004, 0.65, 7.0, up_modes, 0.85f, rng);

    // Light unbuckle micro-tick
    const std::array<ResonatorMode, 2> unbuckle{{
        {3550.0 * scale, 3.0, 0.60f},
        {5900.0, 2.2, 0.40f},
    }};
    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0020), 0.018, 0.35, 4.0, unbuckle, 0.42f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.55f : 0.48f);
    return buf;
}

SampleBuffer synth_buckling_space(double sr, uint32_t variant) {
    Prng rng{0x53504143u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.095), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ResonatorMode, 5> bar_modes{{
        {125.0 * jitter, 1.4, 0.95f},
        {245.0 * jitter, 1.7, 1.00f},
        {540.0 * jitter, 2.0, 0.85f},
        {1220.0 * jitter, 2.3, 0.72f},
        {2480.0 * jitter, 2.4, 0.58f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.085, 1.35, 14.0, bar_modes, 1.15f, rng);

    // Center spring snap
    const std::array<ResonatorMode, 2> snap{{
        {2250.0 * jitter, 2.4, 0.85f},
        {3950.0 * jitter, 2.2, 0.65f},
    }};
    add_resonator_impact(buf.samples, sr, static_cast<size_t>(sr * 0.0012), 0.025, 0.45, 5.5, snap, 0.75f, rng);

    // Subtle stabilizer wire tick (+6 ms, -12 dB)
    const std::array<ResonatorMode, 2> stab{{
        {2800.0, 3.2, 0.65f},
        {4600.0, 2.5, 0.45f},
    }};
    add_resonator_impact(buf.samples, sr, static_cast<size_t>(sr * 0.0060), 0.022, 0.40, 4.5, stab, 0.25f, rng);

    finalize_buffer(buf.samples, sr, 0.92f);
    return buf;
}

SampleBuffer synth_buckling_stabilized(double sr, uint32_t variant, double pitch_mul, double dur_s) {
    Prng rng{0x4D4F4432u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * dur_s), 0.0f);

    const double jitter = (0.97 + 0.06 * rng.next_unit()) * pitch_mul;
    const std::array<ResonatorMode, 5> stab_modes{{
        {165.0 * jitter, 1.5, 0.90f},
        {360.0 * jitter, 1.8, 0.95f},
        {840.0 * jitter, 2.1, 0.78f},
        {1920.0 * jitter, 2.6, 0.88f},
        {3550.0 * jitter, 2.3, 0.65f},
    }};
    add_resonator_impact(buf.samples, sr, 0, dur_s - 0.006, 1.10, 12.0, stab_modes, 1.05f, rng);

    const std::array<ResonatorMode, 3> ping{{
        {2750.0 * jitter, 14.0, 0.50f},
        {3520.0 * jitter, 16.0, 0.40f},
        {4980.0 * jitter, 14.0, 0.25f},
    }};
    add_resonator_impact(buf.samples, sr, static_cast<size_t>(sr * 0.0020), 0.042, 0.40, 10.5, ping, 0.11f, rng);

    finalize_buffer(buf.samples, sr, 0.88f);
    return buf;
}

SampleBuffer synth_buckling_aux(double sr, uint32_t variant, double pitch_mul) {
    Prng rng{0x4D4F4433u ^ (variant * 0x2545F491u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.058), 0.0f);

    const double jitter = (0.97 + 0.06 * rng.next_unit()) * pitch_mul;
    const std::array<ResonatorMode, 4> aux_modes{{
        {250.0 * jitter, 1.6, 0.72f},
        {640.0 * jitter, 2.0, 0.75f},
        {2380.0 * jitter, 2.5, 0.92f},
        {4650.0 * jitter, 2.1, 0.68f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.050, 0.55, 7.5, aux_modes, 0.95f, rng);

    finalize_buffer(buf.samples, sr, 0.78f);
    return buf;
}

// ---------------------------------------------------------------------------
// Vintage Mechanical Typewriter Preset (non-beepy impulse-resonator DSP)
// ---------------------------------------------------------------------------

SampleBuffer synth_typewriter_normal(double sr, uint32_t variant) {
    Prng rng{0xA341316Cu ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.072), 0.0f);

    const double v = 0.92 + 0.16 * (static_cast<double>(variant) / 7.0);
    const std::array<ResonatorMode, 4> platen_modes{{
        {210.0 * v, 1.8, 0.90f},
        {520.0 * v, 2.0, 0.75f},
        {2250.0 * v, 3.2, 0.95f},
        {5400.0 * v, 2.4, 0.65f},
    }};
    // Pre-click + platen strike
    add_resonator_impact(buf.samples, sr, 0, 0.016, 0.35, 3.5, platen_modes, 0.35f, rng);
    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0020), 0.064, 0.85, 11.0, platen_modes, 1.0f, rng);

    finalize_buffer(buf.samples, sr, 0.85f);
    return buf;
}

SampleBuffer synth_typewriter_return(double sr, uint32_t variant) {
    Prng rng{0x7719B0D3u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.230), 0.0f);

    const std::array<ResonatorMode, 4> lever_modes{{
        {155.0, 1.6, 0.95f},
        {420.0, 1.9, 0.80f},
        {1450.0, 2.8, 0.85f},
        {3400.0, 2.2, 0.55f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.075, 1.2, 12.0, lever_modes, 1.0f, rng);

    for (int i = 0; i < 5; ++i) {
        const double off_s = 0.025 + static_cast<double>(i) * 0.024 + 0.002 * rng.next_unit();
        const std::array<ResonatorMode, 3> tooth_modes{{
            {340.0, 1.8, 0.60f},
            {2300.0 + 140.0 * i, 3.2, 0.85f},
            {4800.0, 2.4, 0.50f},
        }};
        add_resonator_impact(
            buf.samples, sr, static_cast<size_t>(sr * off_s), 0.028, 0.40, 4.5,
            tooth_modes, 0.36f * (1.0f - 0.08f * static_cast<float>(i)), rng);
    }

    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.155), 0.065, 1.1, 11.0, lever_modes, 0.78f, rng);

    finalize_buffer(buf.samples, sr, 0.90f);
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

// ---------------------------------------------------------------------------
// Topre Electro-Capacitive, Linear Creamy, and MX Blue Clicky Presets
// ---------------------------------------------------------------------------

SampleBuffer synth_topre_normal(double sr, uint32_t variant) {
    Prng rng{0x544F5052u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.056), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    // Silicone dome thock + muted steel plate bottoming
    const std::array<ResonatorMode, 4> dome{{
        {175.0 * v, 1.4, 1.05f},
        {410.0 * v, 1.7, 0.95f},
        {980.0 * v, 2.0, 0.58f},
        {1850.0 * v, 1.9, 0.25f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.050, 1.5, 11.5, dome, 1.15f, rng);

    finalize_buffer(buf.samples, sr, 0.86f);
    return buf;
}

SampleBuffer synth_topre_up(double sr, uint32_t variant) {
    Prng rng{0x544F5055u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.042), 0.0f);

    const double v = 0.95 + 0.10 * rng.next_unit();
    const std::array<ResonatorMode, 3> top{{
        {240.0 * v, 1.6, 0.95f},
        {610.0 * v, 1.9, 0.85f},
        {1420.0 * v, 2.1, 0.45f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.036, 1.1, 8.5, top, 1.0f, rng);

    finalize_buffer(buf.samples, sr, 0.62f);
    return buf;
}

SampleBuffer synth_linear_normal(double sr, uint32_t variant) {
    Prng rng{0x4C494E45u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.052), 0.0f);

    const double v = 0.95 + 0.10 * (static_cast<double>(variant) / 7.0);
    // Creamy POM stem bottom-out with dampened housing bounce
    const std::array<ResonatorMode, 4> creamm{{
        {225.0 * v, 1.7, 1.0f},
        {540.0 * v, 2.1, 0.90f},
        {1220.0 * v, 2.3, 0.55f},
        {2350.0 * v, 2.0, 0.22f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.046, 0.95, 9.5, creamm, 1.10f, rng);

    finalize_buffer(buf.samples, sr, 0.82f);
    return buf;
}

SampleBuffer synth_linear_up(double sr, uint32_t variant) {
    Prng rng{0x4C494E55u ^ (variant * 0x2545F491u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.038), 0.0f);

    const double v = 0.96 + 0.08 * rng.next_unit();
    const std::array<ResonatorMode, 3> up{{
        {320.0 * v, 1.7, 0.80f},
        {780.0 * v, 2.0, 0.72f},
        {1650.0 * v, 2.1, 0.40f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.032, 0.80, 7.0, up, 0.90f, rng);

    finalize_buffer(buf.samples, sr, 0.52f);
    return buf;
}

SampleBuffer synth_mx_blue_normal(double sr, uint32_t variant) {
    Prng rng{0x4D58424Cu ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.062), 0.0f);

    const double v = 0.93 + 0.14 * (static_cast<double>(variant) / 7.0);
    // Stage 1: sharp click-jacket snap (0 ms)
    const std::array<ResonatorMode, 3> jacket{{
        {3350.0 * v, 2.6, 1.0f},
        {5850.0 * v, 2.5, 0.92f},
        {8600.0 * v, 2.0, 0.60f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.020, 0.35, 4.2, jacket, 0.95f, rng);

    // Stage 2: housing bottom-out (+1.6 ms)
    const std::array<ResonatorMode, 3> bottom{{
        {240.0 * v, 1.6, 0.78f},
        {740.0 * v, 2.0, 0.72f},
        {2150.0 * v, 2.3, 0.62f},
    }};
    add_resonator_impact(buf.samples, sr, static_cast<size_t>(sr * 0.0016), 0.052, 0.85, 8.5, bottom, 0.88f, rng);

    finalize_buffer(buf.samples, sr, 0.90f);
    return buf;
}

SampleBuffer synth_mx_blue_up(double sr, uint32_t variant) {
    Prng rng{0x4D584255u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.044), 0.0f);

    const double v = 0.95 + 0.10 * rng.next_unit();
    const std::array<ResonatorMode, 3> reset{{
        {360.0 * v, 1.7, 0.65f},
        {2650.0 * v, 2.5, 0.95f},
        {5200.0 * v, 2.3, 0.70f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.036, 0.45, 5.8, reset, 0.92f, rng);

    finalize_buffer(buf.samples, sr, 0.65f);
    return buf;
}

// Helper unifying slot population across synthesized switch presets.
void populate_common_slots(SoundBank& bank,
                           double sample_rate,
                           double aux_pitch,
                           double stab_pitch,
                           const std::function<SampleBuffer(double, uint32_t, bool)>& key_up_fn) {
    for (uint32_t v = 0; v < 4; ++v) {
        bank.add_sample(kSlotKeyUp, key_up_fn(sample_rate, v, false));
        bank.add_sample(kSlotModifierUp, key_up_fn(sample_rate, v, true));
    }
    for (uint32_t v = 0; v < 3; ++v) {
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Space),
                        synth_buckling_space(sample_rate, v));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Backspace),
                        synth_buckling_stabilized(sample_rate, v, 1.03 * stab_pitch, 0.075));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ForwardDelete),
                        synth_buckling_stabilized(sample_rate, v, 1.08 * stab_pitch, 0.070));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Tab),
                        synth_buckling_stabilized(sample_rate, v, 0.98 * stab_pitch, 0.078));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ModifierShift),
                        synth_buckling_stabilized(sample_rate, v, 0.95 * stab_pitch, 0.082));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ModifierControl),
                        synth_buckling_stabilized(sample_rate, v, 0.90 * stab_pitch, 0.084));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ModifierOption),
                        synth_buckling_stabilized(sample_rate, v, 1.00 * stab_pitch, 0.076));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ModifierCommand),
                        synth_buckling_stabilized(sample_rate, v, 0.93 * stab_pitch, 0.080));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::CapsLock),
                        synth_buckling_stabilized(sample_rate, v, 1.04 * stab_pitch, 0.078));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::FnGlobe),
                        synth_buckling_aux(sample_rate, v, 1.06 * aux_pitch));
    }
    bank.add_sample(kSlotMarginBell, synth_margin_bell(sample_rate));

    for (uint32_t v = 0; v < 3; ++v) {
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Escape),
                        synth_buckling_aux(sample_rate, v, 1.08 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Arrow),
                        synth_buckling_aux(sample_rate, v, 0.98 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Navigation),
                        synth_buckling_aux(sample_rate, v, 0.95 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::FunctionKey),
                        synth_buckling_aux(sample_rate, v, 1.04 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::MediaVolume),
                        synth_buckling_aux(sample_rate, v, 1.12 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::MediaBrightness),
                        synth_buckling_aux(sample_rate, v, 1.15 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::MediaPlayback),
                        synth_buckling_aux(sample_rate, v, 1.10 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::SystemAux),
                        synth_buckling_aux(sample_rate, v, 1.05 * aux_pitch));
    }
}

}  // namespace

std::unique_ptr<SoundBank> synthesize_builtin_buckling_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("buckling-dsp", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_buckling_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_buckling_stabilized(sample_rate, v, 0.94, 0.088));
    }
    populate_common_slots(*bank, sample_rate, 1.0, 1.0, synth_buckling_key_up);
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_typewriter_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("typewriter", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_typewriter_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_typewriter_return(sample_rate, v));
    }
    populate_common_slots(*bank, sample_rate, 1.02, 1.0, synth_buckling_key_up);
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_topre_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("topre", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_topre_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_buckling_stabilized(sample_rate, v, 0.78, 0.075));
    }
    populate_common_slots(*bank, sample_rate, 0.78, 0.82,
                          [](double sr, uint32_t v, bool) { return synth_topre_up(sr, v); });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_linear_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("linear", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_linear_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_buckling_stabilized(sample_rate, v, 0.85, 0.070));
    }
    populate_common_slots(*bank, sample_rate, 0.85, 0.88,
                          [](double sr, uint32_t v, bool) { return synth_linear_up(sr, v); });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_mx_blue_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("mx-blue", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_mx_blue_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_buckling_stabilized(sample_rate, v, 1.04, 0.082));
    }
    populate_common_slots(*bank, sample_rate, 1.12, 1.05,
                          [](double sr, uint32_t v, bool) { return synth_mx_blue_up(sr, v); });
    return bank;
}

}  // namespace typewriter
