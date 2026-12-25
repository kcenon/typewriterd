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

struct ModalMode {
    double freq_hz;
    double q;
    float weight;
    double decay_ms;
};

void finalize_buffer(std::vector<float>& buf, double sr, float target_peak) {
    if (buf.empty()) {
        return;
    }

    const size_t fade_in = std::min<size_t>(buf.size() / 4, static_cast<size_t>(sr * 0.0002));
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

template <size_t N>
void add_multidecay_resonator_impact(std::vector<float>& out,
                                     double sr,
                                     size_t offset_frames,
                                     double duration_s,
                                     double excitation_ms,
                                     const std::array<ModalMode, N>& modes,
                                     float amp,
                                     Prng& rng) {
    const size_t n = static_cast<size_t>(sr * duration_s);
    const size_t exc_frames = std::max<size_t>(
        2, static_cast<size_t>(sr * (excitation_ms * 0.001)));

    std::array<Biquad, N> filters{};
    std::array<double, N> decay_s{};
    for (size_t m = 0; m < N; ++m) {
        filters[m].set_bandpass(sr, modes[m].freq_hz, modes[m].q);
        decay_s[m] = std::max(0.001, modes[m].decay_ms * 0.001);
    }

    const size_t smooth_exc = std::max<size_t>(6, exc_frames);
    for (size_t i = 0; i < n && (offset_frames + i) < out.size(); ++i) {
        double exc = 0.0;
        if (i < smooth_exc) {
            const double u = static_cast<double>(i) / static_cast<double>(smooth_exc);
            const double hann = 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * u));
            exc = hann * (0.65 + 0.35 * static_cast<double>(rng.next_bipolar()));
        }

        const double t = static_cast<double>(i) / sr;
        float sum = 0.0f;
        for (size_t m = 0; m < N; ++m) {
            const double env = std::exp(-t / decay_s[m]);
            sum += filters[m].process(exc) * modes[m].weight * static_cast<float>(env);
        }
        out[offset_frames + i] += amp * sum;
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

// ---------------------------------------------------------------------------
// Extended Tactile, Clicky, Electromechanical, and Office DSP Presets
// ---------------------------------------------------------------------------

SampleBuffer synth_holy_panda_normal(double sr, uint32_t variant) {
    Prng rng{0x484F4C59u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.062), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // 1. Pre-actuation rounded tactile leaf bump
    const std::array<ResonatorMode, 2> bump{{
        {1650.0 * v * jitter, 2.0, 0.95f},
        {3100.0 * v, 2.2, 0.72f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.016, 0.55, 3.2, bump, 0.52f, rng);

    // 2. Deep long-pole POM/nylon marbly bottom-out (+1.8 ms)
    const std::array<ResonatorMode, 4> bottom{{
        {190.0 * v, 1.6, 1.05f},
        {460.0 * v, 2.0, 1.00f},
        {1080.0 * jitter, 2.5, 0.78f},
        {2180.0 * v, 2.2, 0.45f},
    }};
    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0018), 0.056, 1.05, 10.5, bottom, 1.15f, rng);

    finalize_buffer(buf.samples, sr, 0.88f);
    return buf;
}

SampleBuffer synth_holy_panda_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x48505550u ^ (variant * 0x85EBCA6Bu) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.044), 0.0f);

    const double scale = (heavy_modifier ? 0.88 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ResonatorMode, 3> up{{
        {520.0 * scale, 1.8, 0.90f},
        {1350.0 * scale, 2.4, 0.95f},
        {2850.0 * scale, 2.2, 0.55f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.038, 0.70, 7.5, up, 0.95f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.62f : 0.56f);
    return buf;
}

SampleBuffer synth_holy_panda_space(double sr, uint32_t variant) {
    Prng rng{0x48505350u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.085), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ResonatorMode, 4> bar{{
        {130.0 * jitter, 1.5, 1.05f},
        {275.0 * jitter, 1.9, 1.00f},
        {620.0 * jitter, 2.2, 0.82f},
        {1450.0 * jitter, 2.4, 0.52f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.078, 1.30, 12.5, bar, 1.15f, rng);

    finalize_buffer(buf.samples, sr, 0.90f);
    return buf;
}

SampleBuffer synth_cherry_brown_normal(double sr, uint32_t variant) {
    Prng rng{0x42524E4Du ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.052), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // Light subtle tactile tick at 0 ms
    const std::array<ResonatorMode, 2> bump{{
        {2100.0 * v * jitter, 2.1, 0.85f},
        {3800.0 * v, 2.0, 0.65f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.015, 0.40, 3.0, bump, 0.42f, rng);

    // Crisp ABS housing bottom-out (+1.5 ms)
    const std::array<ResonatorMode, 4> bottom{{
        {260.0 * v, 1.6, 0.85f},
        {680.0 * v, 2.0, 0.92f},
        {1650.0 * jitter, 2.2, 0.72f},
        {3100.0 * v, 2.0, 0.42f},
    }};
    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0015), 0.046, 0.80, 8.0, bottom, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.82f);
    return buf;
}

SampleBuffer synth_cherry_brown_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x42525550u ^ (variant * 0x2545F491u) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.038), 0.0f);

    const double scale = (heavy_modifier ? 0.88 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ResonatorMode, 3> up{{
        {380.0 * scale, 1.6, 0.82f},
        {1100.0 * scale, 2.0, 0.88f},
        {2450.0 * scale, 2.1, 0.48f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.033, 0.65, 6.5, up, 0.90f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.55f : 0.50f);
    return buf;
}

SampleBuffer synth_cherry_brown_space(double sr, uint32_t variant) {
    Prng rng{0x42525350u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.078), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ResonatorMode, 4> bar{{
        {155.0 * jitter, 1.5, 0.92f},
        {390.0 * jitter, 1.8, 0.96f},
        {980.0 * jitter, 2.1, 0.72f},
        {2050.0 * jitter, 2.2, 0.45f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.070, 1.15, 10.5, bar, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.85f);
    return buf;
}

SampleBuffer synth_alps_white_normal(double sr, uint32_t variant) {
    Prng rng{0x414C5053u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.068), 0.0f);

    const double v = 0.93 + 0.14 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // Bold vintage Alps click leaf snap at 0 ms
    const std::array<ResonatorMode, 3> leaf{{
        {1950.0 * v * jitter, 2.4, 0.95f},
        {3450.0 * v, 2.6, 1.05f},
        {5600.0 * jitter, 2.0, 0.65f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.025, 0.42, 5.2, leaf, 1.05f, rng);

    // Heavy thick ABS + steel chassis bottom-out (+1.4 ms)
    const std::array<ResonatorMode, 4> chassis{{
        {180.0 * v, 1.5, 0.90f},
        {490.0 * v, 1.9, 0.95f},
        {1250.0 * jitter, 2.2, 0.82f},
        {2650.0 * v, 2.4, 0.68f},
    }};
    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0014), 0.058, 0.95, 11.0, chassis, 1.08f, rng);

    finalize_buffer(buf.samples, sr, 0.92f);
    return buf;
}

SampleBuffer synth_alps_white_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x414C5550u ^ (variant * 0x27D4EB2Fu) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.046), 0.0f);

    const double scale = (heavy_modifier ? 0.86 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ResonatorMode, 3> reset{{
        {420.0 * scale, 1.7, 0.72f},
        {1950.0 * scale, 2.5, 0.95f},
        {3950.0 * scale, 2.3, 0.68f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.038, 0.48, 6.2, reset, 0.95f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.68f : 0.62f);
    return buf;
}

SampleBuffer synth_alps_white_space(double sr, uint32_t variant) {
    Prng rng{0x414C5350u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.092), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ResonatorMode, 4> bar{{
        {135.0 * jitter, 1.5, 1.00f},
        {310.0 * jitter, 1.8, 0.95f},
        {1420.0 * jitter, 2.4, 0.82f},
        {3150.0 * jitter, 2.5, 0.75f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.084, 1.15, 13.0, bar, 1.12f, rng);

    const std::array<ResonatorMode, 2> click{{
        {2150.0 * jitter, 2.5, 0.85f},
        {4150.0 * jitter, 2.2, 0.65f},
    }};
    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0014), 0.024, 0.45, 5.2, click, 0.88f, rng);

    finalize_buffer(buf.samples, sr, 0.95f);
    return buf;
}

SampleBuffer synth_selectric_normal(double sr, uint32_t variant) {
    Prng rng{0x53454C45u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.072), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // 1. Electromechanical typeball tilt latch trigger
    const std::array<ResonatorMode, 2> latch{{
        {1400.0 * v * jitter, 2.2, 0.85f},
        {3600.0 * v, 2.4, 0.80f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.018, 0.45, 3.5, latch, 0.55f, rng);

    // 2. Motorized ball-to-platen ribbon strike (+2.6 ms)
    const std::array<ResonatorMode, 5> strike{{
        {165.0 * v, 1.7, 0.95f},
        {390.0 * v, 2.0, 0.92f},
        {1150.0 * jitter, 2.5, 0.85f},
        {2750.0 * v, 2.8, 0.90f},
        {5100.0 * jitter, 2.2, 0.58f},
    }};
    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0026), 0.064, 0.95, 12.5, strike, 1.05f, rng);

    // 3. Subtle damped electric chassis resonance
    const std::array<ResonatorMode, 2> hum{{
        {280.0 * jitter, 4.5, 0.70f},
        {560.0 * jitter, 4.0, 0.45f},
    }};
    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0030), 0.065, 1.2, 22.0, hum, 0.18f, rng);

    finalize_buffer(buf.samples, sr, 0.89f);
    return buf;
}

SampleBuffer synth_selectric_return(double sr, uint32_t variant) {
    Prng rng{0x53455254u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.180), 0.0f);

    const std::array<ResonatorMode, 4> clutch{{
        {150.0, 1.7, 1.00f},
        {380.0, 2.0, 0.88f},
        {1320.0, 2.6, 0.82f},
        {3100.0, 2.3, 0.55f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.060, 1.1, 10.5, clutch, 1.0f, rng);

    for (int i = 0; i < 4; ++i) {
        const double off_s = 0.022 + static_cast<double>(i) * 0.018 + 0.0015 * rng.next_unit();
        const std::array<ResonatorMode, 3> escapement{{
            {320.0, 1.9, 0.65f},
            {1950.0 + 180.0 * i, 3.0, 0.88f},
            {4400.0, 2.2, 0.50f},
        }};
        add_resonator_impact(
            buf.samples, sr, static_cast<size_t>(sr * off_s), 0.024, 0.38, 4.2,
            escapement, 0.40f * (1.0f - 0.08f * static_cast<float>(i)), rng);
    }

    add_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.115), 0.060, 1.0, 10.5, clutch, 0.82f, rng);

    finalize_buffer(buf.samples, sr, 0.90f);
    return buf;
}

SampleBuffer synth_selectric_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x53455550u ^ (variant * 0x2545F491u) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.042), 0.0f);

    const double scale = (heavy_modifier ? 0.86 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ResonatorMode, 3> up{{
        {300.0 * scale, 1.8, 0.80f},
        {1180.0 * scale, 2.3, 0.82f},
        {2950.0 * scale, 2.1, 0.48f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.036, 0.60, 7.2, up, 0.88f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.56f : 0.48f);
    return buf;
}

SampleBuffer synth_selectric_space(double sr, uint32_t variant) {
    Prng rng{0x53455350u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.088), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ResonatorMode, 4> bar{{
        {140.0 * jitter, 1.6, 1.00f},
        {330.0 * jitter, 1.9, 0.95f},
        {980.0 * jitter, 2.2, 0.80f},
        {2450.0 * jitter, 2.4, 0.65f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.078, 1.25, 13.0, bar, 1.12f, rng);

    finalize_buffer(buf.samples, sr, 0.91f);
    return buf;
}

SampleBuffer synth_silent_tactile_normal(double sr, uint32_t variant) {
    Prng rng{0x53494C54u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.046), 0.0f);

    const double v = 0.95 + 0.10 * (static_cast<double>(variant) / 7.0);
    // Silicone-dampened soft thump with rolled-off high frequencies
    const std::array<ResonatorMode, 4> pad{{
        {160.0 * v, 1.4, 1.05f},
        {360.0 * v, 1.6, 0.95f},
        {780.0 * v, 1.8, 0.55f},
        {1350.0 * v, 1.7, 0.22f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.040, 2.2, 7.5, pad, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.62f);
    return buf;
}

SampleBuffer synth_silent_tactile_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x53495550u ^ (variant * 0x2545F491u) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.036), 0.0f);

    const double scale = (heavy_modifier ? 0.90 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ResonatorMode, 3> up{{
        {220.0 * scale, 1.5, 0.95f},
        {520.0 * scale, 1.7, 0.78f},
        {1050.0 * scale, 1.8, 0.35f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.030, 1.6, 6.0, up, 0.85f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.42f : 0.36f);
    return buf;
}

SampleBuffer synth_silent_tactile_space(double sr, uint32_t variant) {
    Prng rng{0x53495350u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.068), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ResonatorMode, 4> bar{{
        {120.0 * jitter, 1.4, 1.05f},
        {250.0 * jitter, 1.6, 0.95f},
        {580.0 * jitter, 1.8, 0.60f},
        {1120.0 * jitter, 1.7, 0.25f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.060, 2.4, 9.0, bar, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.66f);
    return buf;
}

SampleBuffer synth_custom_stabilized(double sr,
                                     uint32_t variant,
                                     double pitch_mul,
                                     double dur_s,
                                     float target_peak,
                                     double top_freq_scale) {
    Prng rng{0x43535442u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * dur_s), 0.0f);

    const double jitter = (0.97 + 0.06 * rng.next_unit()) * pitch_mul;
    const std::array<ResonatorMode, 4> modes{{
        {160.0 * jitter, 1.5, 0.95f},
        {370.0 * jitter, 1.8, 0.92f},
        {920.0 * jitter * top_freq_scale, 2.1, 0.72f},
        {1950.0 * jitter * top_freq_scale, 2.1, 0.40f},
    }};
    add_resonator_impact(buf.samples, sr, 0, dur_s - 0.006, 1.35, 10.5, modes, 1.05f, rng);

    finalize_buffer(buf.samples, sr, target_peak);
    return buf;
}

// ---------------------------------------------------------------------------
SampleBuffer synth_custom_aux(double sr,
                              uint32_t variant,
                              double pitch_mul,
                              float target_peak,
                              double top_freq_scale) {
    Prng rng{0x43415558u ^ (variant * 0x2545F491u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.050), 0.0f);

    const double jitter = (0.97 + 0.06 * rng.next_unit()) * pitch_mul;
    const std::array<ResonatorMode, 4> modes{{
        {230.0 * jitter, 1.6, 0.80f},
        {590.0 * jitter, 1.9, 0.82f},
        {1650.0 * jitter * top_freq_scale, 2.2, 0.68f},
        {3100.0 * jitter * top_freq_scale, 2.0, 0.35f},
    }};
    add_resonator_impact(buf.samples, sr, 0, 0.044, 0.90, 7.5, modes, 0.95f, rng);

    finalize_buffer(buf.samples, sr, target_peak);
    return buf;
}

// ---------------------------------------------------------------------------
// Reference-Modeled Clean-Room Per-Mode Decay DSP Presets
// ---------------------------------------------------------------------------

SampleBuffer synth_mx_red_normal(double sr, uint32_t variant) {
    Prng rng{0x4D585244u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.068), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // Attack window (~0 ms): thin ABS top-out / stem contact (1k-3k dominant ~75%)
    const std::array<ModalMode, 4> attack{{
        {990.0 * v, 3.0, 0.42f, 7.5},
        {1230.0 * v * jitter, 6.2, 1.05f, 8.5},
        {1810.0 * v, 5.2, 0.95f, 7.5},
        {3295.0 * jitter, 6.0, 0.42f, 5.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.042, 0.25, attack, 0.90f, rng);

    // Body resonance (+3.5 ms): thin ABS cavity & crisp mid ring
    const std::array<ModalMode, 5> body{{
        {172.0 * v, 2.2, 0.30f, 12.0},
        {990.0 * jitter, 9.5, 0.95f, 9.5},
        {1290.0 * v, 10.5, 0.90f, 9.5},
        {1745.0 * jitter, 10.0, 1.10f, 8.5},
        {2350.0 * v, 9.5, 0.45f, 7.0},
    }};
    add_multidecay_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0035), 0.060, 0.30, body, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.82f);
    return buf;
}

SampleBuffer synth_mx_red_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x4D585255u ^ (variant * 0x2545F491u) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.048), 0.0f);

    const double scale = (heavy_modifier ? 0.88 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ModalMode, 4> up{{
        {950.0 * scale, 5.5, 0.38f, 11.0},
        {1680.0 * scale, 8.5, 1.05f, 8.8},
        {2220.0 * scale, 8.0, 0.65f, 8.2},
        {3360.0 * scale, 9.0, 0.40f, 7.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.042, 0.25, up, 0.95f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.46f : 0.38f);
    return buf;
}

SampleBuffer synth_mx_red_space(double sr, uint32_t variant) {
    Prng rng{0x4D585253u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.095), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 5> bar{{
        {215.0 * jitter, 2.2, 0.72f, 13.0},
        {800.0 * jitter, 5.5, 0.50f, 15.0},
        {1165.0 * jitter, 8.5, 1.15f, 16.0},
        {1575.0 * jitter, 8.0, 0.85f, 14.0},
        {2150.0 * jitter, 9.5, 0.85f, 11.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.088, 0.32, bar, 1.10f, rng);

    finalize_buffer(buf.samples, sr, 0.86f);
    return buf;
}

SampleBuffer synth_mx_red_return(double sr, uint32_t variant) {
    Prng rng{0x4D585254u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.080), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 5> ret{{
        {365.0 * jitter, 3.0, 0.32f, 18.0},
        {775.0 * jitter, 6.5, 0.52f, 15.0},
        {1227.0 * jitter, 8.5, 1.25f, 12.2},
        {1830.0 * jitter, 9.5, 0.85f, 11.0},
        {2390.0 * jitter, 10.0, 0.50f, 9.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.072, 0.30, ret, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.84f);
    return buf;
}

SampleBuffer synth_mx_black_pbt_normal(double sr, uint32_t variant) {
    Prng rng{0x4D584250u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.072), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // Attack: crisp upper-mid/high PBT clack (centroid ~2.8 kHz)
    const std::array<ModalMode, 4> attack{{
        {2150.0 * v, 6.0, 0.55f, 10.0},
        {3315.0 * v * jitter, 8.0, 1.15f, 13.0},
        {4350.0 * v, 9.0, 0.65f, 10.5},
        {7320.0 * jitter, 10.0, 0.55f, 8.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.052, 0.22, attack, 0.95f, rng);

    // Body (+1.5 ms): thick PBT housing ring
    const std::array<ModalMode, 5> body{{
        {210.0 * v, 2.2, 0.18f, 20.0},
        {1140.0 * jitter, 5.5, 0.35f, 18.0},
        {2025.0 * v, 5.0, 1.00f, 17.0},
        {2650.0 * jitter, 8.5, 0.95f, 16.0},
        {3400.0 * v, 8.0, 1.15f, 15.0},
    }};
    add_multidecay_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0015), 0.066, 0.25, body, 1.00f, rng);

    finalize_buffer(buf.samples, sr, 0.86f);
    return buf;
}

SampleBuffer synth_mx_black_pbt_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x4D584255u ^ (variant * 0x2545F491u) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.048), 0.0f);

    const double scale = (heavy_modifier ? 0.90 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ModalMode, 4> up{{
        {1100.0 * scale, 5.5, 0.42f, 10.0},
        {2370.0 * scale, 5.5, 0.72f, 9.5},
        {3470.0 * scale, 8.5, 0.95f, 9.0},
        {5555.0 * scale, 9.5, 1.25f, 8.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.042, 0.20, up, 0.95f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.45f : 0.36f);
    return buf;
}

SampleBuffer synth_mx_black_pbt_space(double sr, uint32_t variant) {
    Prng rng{0x4D584253u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.082), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 5> bar{{
        {345.0 * jitter, 2.2, 0.30f, 8.5},
        {880.0 * jitter, 7.0, 0.72f, 8.0},
        {1960.0 * jitter, 8.5, 1.25f, 7.2},
        {2435.0 * jitter, 8.0, 0.90f, 6.5},
        {3680.0 * jitter, 8.5, 0.65f, 5.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.072, 0.26, bar, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.88f);
    return buf;
}

SampleBuffer synth_mx_black_pbt_return(double sr, uint32_t variant) {
    Prng rng{0x4D584252u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.074), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 5> ret{{
        {710.0 * jitter, 5.5, 0.80f, 7.0},
        {885.0 * jitter, 6.5, 1.10f, 7.0},
        {1875.0 * jitter, 8.0, 0.92f, 8.5},
        {2715.0 * jitter, 9.0, 0.65f, 7.5},
        {4070.0 * jitter, 10.0, 0.40f, 5.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.066, 0.28, ret, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.86f);
    return buf;
}

SampleBuffer synth_eg_oreo_normal(double sr, uint32_t variant) {
    Prng rng{0x45474F52u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.078), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // Attack window: brief popping tactile click at 1.6-3.9 kHz (fast 4 ms decay)
    const std::array<ModalMode, 4> pop{{
        {890.0 * v, 4.2, 0.25f, 5.0},
        {1665.0 * v * jitter, 6.5, 0.55f, 4.0},
        {2975.0 * v, 7.5, 0.42f, 3.6},
        {3865.0 * jitter, 8.5, 0.55f, 3.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.028, 0.22, pop, 0.42f, rng);

    // Body (+2.2 ms): dominant deep sub-300 Hz thocky PBT bottom-out (~20 ms decay)
    const std::array<ModalMode, 4> thock{{
        {122.0 * v, 1.3, 2.20f, 21.0},
        {172.0 * jitter, 1.8, 1.90f, 19.0},
        {422.0 * v, 5.0, 0.25f, 9.5},
        {1685.0 * jitter, 9.5, 0.16f, 5.0},
    }};
    add_multidecay_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0022), 0.072, 1.40, thock, 1.85f, rng);

    finalize_buffer(buf.samples, sr, 0.89f);
    return buf;
}

SampleBuffer synth_eg_oreo_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x45474F55u ^ (variant * 0x2545F491u) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.052), 0.0f);

    const double scale = (heavy_modifier ? 0.86 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ModalMode, 4> up{{
        {655.0 * scale, 6.0, 0.42f, 7.0},
        {890.0 * scale, 6.5, 0.72f, 6.8},
        {1640.0 * scale, 9.5, 1.10f, 5.5},
        {3235.0 * scale, 9.0, 0.60f, 5.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.045, 0.25, up, 0.95f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.62f : 0.56f);
    return buf;
}

SampleBuffer synth_eg_oreo_space(double sr, uint32_t variant) {
    Prng rng{0x45474F53u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.086), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 4> bar{{
        {164.0 * jitter, 2.2, 0.45f, 12.2},
        {340.0 * jitter, 4.2, 0.82f, 10.0},
        {470.0 * jitter, 3.6, 1.45f, 9.2},
        {1195.0 * jitter, 7.5, 0.24f, 6.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.078, 0.40, bar, 1.15f, rng);

    finalize_buffer(buf.samples, sr, 0.90f);
    return buf;
}

SampleBuffer synth_eg_oreo_return(double sr, uint32_t variant) {
    Prng rng{0x45474F52u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.082), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 4> ret{{
        {115.0 * jitter, 1.4, 1.50f, 13.0},
        {235.0 * jitter, 2.5, 0.80f, 10.5},
        {422.0 * jitter, 3.6, 0.60f, 10.0},
        {1080.0 * jitter, 6.5, 0.14f, 7.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.075, 1.0, ret, 1.25f, rng);

    finalize_buffer(buf.samples, sr, 0.90f);
    return buf;
}

SampleBuffer synth_eg_crystal_purple_normal(double sr, uint32_t variant) {
    Prng rng{0x45474350u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.068), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // Pre-bump crystal leaf + crisp polycarbonate shell attack
    const std::array<ModalMode, 4> bump{{
        {422.0 * v, 3.2, 0.68f, 5.5},
        {820.0 * v * jitter, 4.8, 0.62f, 5.2},
        {2155.0 * v, 7.5, 0.88f, 4.5},
        {3705.0 * jitter, 8.5, 0.92f, 3.8},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.036, 0.22, bump, 0.85f, rng);

    // Snappy housing bottom-out (+4.0 ms)
    const std::array<ModalMode, 5> body{{
        {680.0 * v, 6.5, 0.52f, 6.0},
        {938.0 * jitter, 4.2, 0.95f, 5.8},
        {1664.0 * v, 8.5, 1.05f, 5.5},
        {2086.0 * jitter, 9.5, 0.95f, 5.0},
        {3094.0 * v, 9.5, 0.78f, 4.2},
    }};
    add_multidecay_resonator_impact(
        buf.samples, sr, static_cast<size_t>(sr * 0.0040), 0.058, 0.24, body, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.87f);
    return buf;
}

SampleBuffer synth_eg_crystal_purple_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x45474355u ^ (variant * 0x2545F491u) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.050), 0.0f);

    const double scale = (heavy_modifier ? 0.88 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    const std::array<ModalMode, 4> up{{
        {422.0 * scale, 3.2, 0.55f, 12.0},
        {775.0 * scale, 6.5, 1.05f, 11.0},
        {1078.0 * scale, 6.2, 0.90f, 9.5},
        {3750.0 * scale, 9.0, 0.82f, 7.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.044, 0.22, up, 0.95f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.64f : 0.58f);
    return buf;
}

SampleBuffer synth_eg_crystal_purple_space(double sr, uint32_t variant) {
    Prng rng{0x45474353u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.072), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 5> bar{{
        {258.0 * jitter, 4.2, 0.40f, 8.5},
        {422.0 * jitter, 4.8, 0.62f, 7.5},
        {940.0 * jitter, 7.5, 0.65f, 6.5},
        {1477.0 * jitter, 9.5, 1.25f, 5.5},
        {2203.0 * jitter, 8.5, 0.82f, 5.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.064, 0.26, bar, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.89f);
    return buf;
}

SampleBuffer synth_eg_crystal_purple_return(double sr, uint32_t variant) {
    Prng rng{0x45474352u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.072), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 5> ret{{
        {240.0 * jitter, 3.2, 0.42f, 11.0},
        {445.0 * jitter, 5.0, 0.90f, 7.5},
        {844.0 * jitter, 6.5, 0.82f, 6.0},
        {1055.0 * jitter, 8.0, 1.05f, 6.8},
        {6516.0 * jitter, 11.0, 0.62f, 8.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.064, 0.24, ret, 1.05f, rng);

    finalize_buffer(buf.samples, sr, 0.86f);
    return buf;
}

SampleBuffer synth_topre_pbt_normal(double sr, uint32_t variant) {
    Prng rng{0x54505042u ^ (variant * 0x9E3779B9u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.076), 0.0f);

    const double v = 0.94 + 0.12 * (static_cast<double>(variant) / 7.0);
    const double jitter = 0.97 + 0.06 * rng.next_unit();

    // Silenced purple-ring rubberized attack + warm dome PBT thock (300-1k dominant ~48%)
    const std::array<ModalMode, 5> dome{{
        {195.0 * v, 2.0, 0.52f, 10.5},
        {474.0 * v, 4.8, 1.10f, 9.5},
        {732.0 * jitter, 5.2, 1.35f, 8.8},
        {904.0 * v, 7.5, 0.92f, 7.8},
        {1357.0 * jitter, 7.0, 0.80f, 6.8},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.068, 0.26, dome, 1.15f, rng);

    finalize_buffer(buf.samples, sr, 0.84f);
    return buf;
}

SampleBuffer synth_topre_pbt_up(double sr, uint32_t variant, bool heavy_modifier) {
    Prng rng{0x54505055u ^ (variant * 0x2545F491u) ^ (heavy_modifier ? 0x1111u : 0u)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.062), 0.0f);

    const double scale = (heavy_modifier ? 0.90 : 1.0) * (0.96 + 0.08 * rng.next_unit());
    // Characteristic prominent Topre upstroke return thock
    const std::array<ModalMode, 4> up{{
        {495.0 * scale, 5.2, 1.05f, 12.2},
        {732.0 * scale, 5.5, 0.95f, 11.0},
        {947.0 * scale, 6.0, 0.82f, 9.5},
        {1445.0 * scale, 7.5, 0.45f, 8.0},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.055, 0.38, up, 1.10f, rng);

    finalize_buffer(buf.samples, sr, heavy_modifier ? 0.82f : 0.78f);
    return buf;
}

SampleBuffer synth_topre_pbt_space(double sr, uint32_t variant) {
    Prng rng{0x54505053u ^ (variant * 0x45D9F3Bu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.092), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 4> bar{{
        {172.0 * jitter, 1.5, 1.25f, 17.5},
        {388.0 * jitter, 5.5, 0.55f, 14.5},
        {538.0 * jitter, 6.5, 0.82f, 13.5},
        {904.0 * jitter, 9.5, 0.45f, 11.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.084, 0.85, bar, 1.25f, rng);

    finalize_buffer(buf.samples, sr, 0.88f);
    return buf;
}

SampleBuffer synth_topre_pbt_return(double sr, uint32_t variant) {
    Prng rng{0x54505052u ^ (variant * 0x27D4EB2Fu)};
    SampleBuffer buf;
    buf.samples.assign(static_cast<size_t>(sr * 0.082), 0.0f);

    const double jitter = 0.96 + 0.08 * rng.next_unit();
    const std::array<ModalMode, 4> ret{{
        {165.0 * jitter, 1.5, 1.25f, 11.5},
        {420.0 * jitter, 4.5, 0.45f, 9.0},
        {711.0 * jitter, 6.5, 0.80f, 7.5},
        {1120.0 * jitter, 9.0, 0.45f, 8.5},
    }};
    add_multidecay_resonator_impact(buf.samples, sr, 0, 0.074, 0.90, ret, 1.20f, rng);

    finalize_buffer(buf.samples, sr, 0.86f);
    return buf;
}

// Helper unifying slot population across synthesized switch presets.
void populate_common_slots(
    SoundBank& bank,
    double sample_rate,
    double aux_pitch,
    double stab_pitch,
    const std::function<SampleBuffer(double, uint32_t, bool)>& key_up_fn,
    const std::function<SampleBuffer(double, uint32_t)>& space_fn = {},
    const std::function<SampleBuffer(double, uint32_t, double, double)>& stab_fn = {},
    const std::function<SampleBuffer(double, uint32_t, double)>& aux_fn = {}) {
    const auto make_space = [&](uint32_t v) {
        return space_fn ? space_fn(sample_rate, v) : synth_buckling_space(sample_rate, v);
    };
    const auto make_stab = [&](uint32_t v, double pm, double dur) {
        return stab_fn ? stab_fn(sample_rate, v, pm, dur)
                       : synth_buckling_stabilized(sample_rate, v, pm, dur);
    };
    const auto make_aux = [&](uint32_t v, double pm) {
        return aux_fn ? aux_fn(sample_rate, v, pm) : synth_buckling_aux(sample_rate, v, pm);
    };

    for (uint32_t v = 0; v < 4; ++v) {
        bank.add_sample(kSlotKeyUp, key_up_fn(sample_rate, v, false));
        bank.add_sample(kSlotModifierUp, key_up_fn(sample_rate, v, true));
    }
    for (uint32_t v = 0; v < 3; ++v) {
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Space), make_space(v));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Backspace),
                        make_stab(v, 1.03 * stab_pitch, 0.075));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ForwardDelete),
                        make_stab(v, 1.08 * stab_pitch, 0.070));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Tab),
                        make_stab(v, 0.98 * stab_pitch, 0.078));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ModifierShift),
                        make_stab(v, 0.95 * stab_pitch, 0.082));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ModifierControl),
                        make_stab(v, 0.90 * stab_pitch, 0.084));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ModifierOption),
                        make_stab(v, 1.00 * stab_pitch, 0.076));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::ModifierCommand),
                        make_stab(v, 0.93 * stab_pitch, 0.080));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::CapsLock),
                        make_stab(v, 1.04 * stab_pitch, 0.078));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::FnGlobe),
                        make_aux(v, 1.06 * aux_pitch));
    }
    bank.add_sample(kSlotMarginBell, synth_margin_bell(sample_rate));

    for (uint32_t v = 0; v < 3; ++v) {
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Escape),
                        make_aux(v, 1.08 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Arrow),
                        make_aux(v, 0.98 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::Navigation),
                        make_aux(v, 0.95 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::FunctionKey),
                        make_aux(v, 1.04 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::MediaVolume),
                        make_aux(v, 1.12 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::MediaBrightness),
                        make_aux(v, 1.15 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::MediaPlayback),
                        make_aux(v, 1.10 * aux_pitch));
        bank.add_sample(static_cast<uint16_t>(KeyCategory::SystemAux),
                        make_aux(v, 1.05 * aux_pitch));
    }
}

}  // namespace

const std::vector<BuiltinPackDescriptor>& builtin_dsp_packs() {
    static const std::vector<BuiltinPackDescriptor> kPacks = {
        {"buckling-dsp", "Buckling Spring (Built-in DSP)", "Buckling & Clicky"},
        {"typewriter", "Typewriter (Built-in DSP)", "Typewriter"},
        {"selectric", "IBM Selectric Electric (DSP)", "Typewriter"},
        {"topre", "Topre Electro-Capacitive (DSP)", "Topre"},
        {"topre-pbt", "Topre Hybrid PBT (DSP)", "Topre"},
        {"holy-panda", "Holy Panda Tactile (DSP)", "Tactile"},
        {"eg-oreo", "EG Oreo Tactile (DSP)", "Tactile"},
        {"eg-crystal-purple", "EG Crystal Purple Tactile (DSP)", "Tactile"},
        {"cherry-brown", "Cherry MX Brown Tactile (DSP)", "Tactile"},
        {"linear", "Creamy Linear (DSP)", "Linear"},
        {"mx-red", "Cherry MX Red ABS (DSP)", "Linear"},
        {"mx-black-pbt", "Cherry MX Black PBT (DSP)", "Linear"},
        {"mx-blue", "MX Blue Clicky (DSP)", "Buckling & Clicky"},
        {"alps-white", "Alps SKCM White Clicky (DSP)", "Buckling & Clicky"},
        {"silent-tactile", "Silent Tactile Office (DSP)", "Tactile"},
    };
    return kPacks;
}

std::unique_ptr<SoundBank> synthesize_builtin_pack_by_name(std::string_view pack_name,
                                                           double sample_rate) {
    if (pack_name == "buckling-dsp") return synthesize_builtin_buckling_bank(sample_rate);
    if (pack_name == "typewriter" || pack_name == "typewriter-dsp") {
        return synthesize_builtin_typewriter_bank(sample_rate);
    }
    if (pack_name == "selectric") return synthesize_builtin_selectric_bank(sample_rate);
    if (pack_name == "topre") return synthesize_builtin_topre_bank(sample_rate);
    if (pack_name == "topre-pbt") return synthesize_builtin_topre_pbt_bank(sample_rate);
    if (pack_name == "holy-panda") return synthesize_builtin_holy_panda_bank(sample_rate);
    if (pack_name == "eg-oreo") return synthesize_builtin_eg_oreo_bank(sample_rate);
    if (pack_name == "eg-crystal-purple") {
        return synthesize_builtin_eg_crystal_purple_bank(sample_rate);
    }
    if (pack_name == "cherry-brown") return synthesize_builtin_cherry_brown_bank(sample_rate);
    if (pack_name == "linear") return synthesize_builtin_linear_bank(sample_rate);
    if (pack_name == "mx-red") return synthesize_builtin_mx_red_bank(sample_rate);
    if (pack_name == "mx-black-pbt") return synthesize_builtin_mx_black_pbt_bank(sample_rate);
    if (pack_name == "mx-blue") return synthesize_builtin_mx_blue_bank(sample_rate);
    if (pack_name == "alps-white") return synthesize_builtin_alps_white_bank(sample_rate);
    if (pack_name == "silent-tactile") return synthesize_builtin_silent_tactile_bank(sample_rate);
    return nullptr;
}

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

std::unique_ptr<SoundBank> synthesize_builtin_holy_panda_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("holy-panda", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_holy_panda_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_custom_stabilized(sample_rate, v, 0.90, 0.080, 0.88f, 0.90));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        0.92,
        0.92,
        synth_holy_panda_up,
        synth_holy_panda_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, dur, 0.86f, 0.92);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.78f, 0.90);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_cherry_brown_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("cherry-brown", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_cherry_brown_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_custom_stabilized(sample_rate, v, 0.98, 0.072, 0.82f, 1.05));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        1.00,
        0.98,
        synth_cherry_brown_up,
        synth_cherry_brown_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, dur, 0.80f, 1.04);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.74f, 1.02);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_alps_white_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("alps-white", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_alps_white_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_buckling_stabilized(sample_rate, v, 1.02, 0.086));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        1.06,
        1.02,
        synth_alps_white_up,
        synth_alps_white_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_buckling_stabilized(sr, v, pm, dur);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_buckling_aux(sr, v, pm);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_selectric_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("selectric", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_selectric_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_selectric_return(sample_rate, v));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        1.02,
        0.96,
        synth_selectric_up,
        synth_selectric_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, dur, 0.86f, 1.10);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.80f, 1.12);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_silent_tactile_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("silent-tactile", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_silent_tactile_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_custom_stabilized(sample_rate, v, 0.82, 0.064, 0.62f, 0.55));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        0.78,
        0.82,
        synth_silent_tactile_up,
        synth_silent_tactile_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, std::min(dur, 0.068), 0.60f, 0.55);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.52f, 0.55);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_mx_red_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("mx-red", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_mx_red_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_mx_red_return(sample_rate, v));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        0.98,
        0.96,
        synth_mx_red_up,
        synth_mx_red_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, dur, 0.80f, 1.00);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.74f, 1.02);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_mx_black_pbt_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("mx-black-pbt", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_mx_black_pbt_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_mx_black_pbt_return(sample_rate, v));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        1.06,
        1.04,
        synth_mx_black_pbt_up,
        synth_mx_black_pbt_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, dur, 0.84f, 1.22);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.78f, 1.25);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_eg_oreo_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("eg-oreo", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_eg_oreo_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_eg_oreo_return(sample_rate, v));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        0.84,
        0.82,
        synth_eg_oreo_up,
        synth_eg_oreo_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, dur, 0.88f, 0.65);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.78f, 0.75);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_eg_crystal_purple_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("eg-crystal-purple", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_eg_crystal_purple_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_eg_crystal_purple_return(sample_rate, v));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        1.08,
        1.04,
        synth_eg_crystal_purple_up,
        synth_eg_crystal_purple_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, dur, 0.84f, 1.20);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.80f, 1.22);
        });
    return bank;
}

std::unique_ptr<SoundBank> synthesize_builtin_topre_pbt_bank(double sample_rate) {
    auto bank = std::make_unique<SoundBank>("topre-pbt", sample_rate);
    for (uint32_t v = 0; v < 8; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::NormalKey),
                         synth_topre_pbt_normal(sample_rate, v));
    }
    for (uint32_t v = 0; v < 2; ++v) {
        bank->add_sample(static_cast<uint16_t>(KeyCategory::Return),
                         synth_topre_pbt_return(sample_rate, v));
    }
    populate_common_slots(
        *bank,
        sample_rate,
        0.82,
        0.80,
        synth_topre_pbt_up,
        synth_topre_pbt_space,
        [](double sr, uint32_t v, double pm, double dur) {
            return synth_custom_stabilized(sr, v, pm, dur, 0.84f, 0.62);
        },
        [](double sr, uint32_t v, double pm) {
            return synth_custom_aux(sr, v, pm, 0.74f, 0.65);
        });
    return bank;
}

}  // namespace typewriter
