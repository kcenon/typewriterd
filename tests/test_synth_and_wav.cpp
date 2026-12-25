#include "test_framework.hpp"
#include "typewriter/audio/polyphonic_mixer.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/audio/wav_loader.hpp"
#include "typewriter/core/key_router.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

void write_custom_wav_24bit(const std::filesystem::path& p, uint32_t sr, size_t frames) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    auto u16 = [&](uint16_t v) {
        uint8_t b[2] = {static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF)};
        out.write(reinterpret_cast<const char*>(b), 2);
    };
    auto u32 = [&](uint32_t v) {
        uint8_t b[4] = {
            static_cast<uint8_t>(v & 0xFF),
            static_cast<uint8_t>((v >> 8) & 0xFF),
            static_cast<uint8_t>((v >> 16) & 0xFF),
            static_cast<uint8_t>((v >> 24) & 0xFF),
        };
        out.write(reinterpret_cast<const char*>(b), 4);
    };
    const uint32_t data_bytes = static_cast<uint32_t>(frames * 3);
    out.write("RIFF", 4);
    u32(36u + data_bytes);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    u32(16u);
    u16(1u);
    u16(1u);
    u32(sr);
    u32(sr * 3);
    u16(3u);
    u16(24u);
    out.write("data", 4);
    u32(data_bytes);
    for (size_t i = 0; i < frames; ++i) {
        const float val = std::sin(2.0f * 3.1415926f * 440.0f * static_cast<float>(i) / static_cast<float>(sr)) * 0.5f;
        const int32_t s24 = static_cast<int32_t>(val * 8388607.0f);
        uint8_t b[3] = {
            static_cast<uint8_t>(s24 & 0xFF),
            static_cast<uint8_t>((s24 >> 8) & 0xFF),
            static_cast<uint8_t>((s24 >> 16) & 0xFF),
        };
        out.write(reinterpret_cast<const char*>(b), 3);
    }
}

}  // namespace

TEST_CASE("All built-in DSP synths and registry aliases cover all slots cleanly") {
    const auto& packs = typewriter::builtin_dsp_packs();
    REQUIRE(packs.size() == 15);

    for (const auto& desc : packs) {
        REQUIRE(!desc.id.empty());
        REQUIRE(!desc.display_name.empty());
        REQUIRE(!desc.category.empty());
        auto bank = typewriter::synthesize_builtin_pack_by_name(desc.id, 48000.0);
        REQUIRE(bank != nullptr);
        for (uint16_t s = 0; s < typewriter::kTotalSoundSlots; ++s) {
            REQUIRE(bank->raw_variant_count(s) >= 1);
            const auto* buf = bank->get(s, 0);
            REQUIRE(buf != nullptr);
            REQUIRE(!buf->samples.empty());
            float peak = 0.0f;
            for (float v : buf->samples) {
                REQUIRE(std::isfinite(v));
                peak = std::max(peak, std::abs(v));
            }
            REQUIRE(peak > 0.05f);
            REQUIRE(peak <= 1.0f);
        }
    }

    REQUIRE(typewriter::synthesize_builtin_pack_by_name("typewriter-dsp", 48000.0) != nullptr);
    REQUIRE(typewriter::synthesize_builtin_pack_by_name("nonexistent-pack", 48000.0) == nullptr);

    auto silent = typewriter::synthesize_builtin_silent_tactile_bank(48000.0);
    auto alps = typewriter::synthesize_builtin_alps_white_bank(48000.0);
    const auto* silent_n = silent->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0);
    const auto* alps_n = alps->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0);
    REQUIRE(silent_n != nullptr);
    REQUIRE(alps_n != nullptr);
    float silent_pk = 0.0f;
    float alps_pk = 0.0f;
    for (float v : silent_n->samples) silent_pk = std::max(silent_pk, std::abs(v));
    for (float v : alps_n->samples) alps_pk = std::max(alps_pk, std::abs(v));
    REQUIRE(silent_pk < alps_pk);

    auto selectric = typewriter::synthesize_builtin_selectric_bank(48000.0);
    const auto* sel_n = selectric->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0);
    const auto* sel_r = selectric->get(static_cast<uint16_t>(typewriter::KeyCategory::Return), 0);
    REQUIRE(sel_n != nullptr);
    REQUIRE(sel_r != nullptr);
    REQUIRE(sel_r->samples.size() > sel_n->samples.size());
    REQUIRE(static_cast<double>(sel_r->samples.size()) / 48000.0 > 0.12);

    // Spectral brightness metric: sqrt(mean(diff^2) / mean(val^2)) differentiates crisp vs thocky packs.
    auto brightness_metric = [](const typewriter::SampleBuffer* b) -> double {
        double e = 0.0;
        double de = 0.0;
        for (size_t i = 0; i < b->samples.size(); ++i) {
            const double v = b->samples[i];
            e += v * v;
            if (i > 0) {
                const double dv = v - b->samples[i - 1];
                de += dv * dv;
            }
        }
        return std::sqrt(de / std::max(1e-12, e));
    };
    auto crystal = typewriter::synthesize_builtin_eg_crystal_purple_bank(48000.0);
    auto topre_pbt = typewriter::synthesize_builtin_topre_pbt_bank(48000.0);
    auto black_pbt = typewriter::synthesize_builtin_mx_black_pbt_bank(48000.0);
    auto oreo = typewriter::synthesize_builtin_eg_oreo_bank(48000.0);
    const double br_crystal =
        brightness_metric(crystal->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0));
    const double br_topre =
        brightness_metric(topre_pbt->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0));
    const double br_black =
        brightness_metric(black_pbt->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0));
    const double br_oreo =
        brightness_metric(oreo->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0));
    REQUIRE(br_crystal > br_topre * 1.35);
    REQUIRE(br_black > br_crystal);
    REQUIRE(br_black > br_topre * 2.0);
    REQUIRE(br_black > br_oreo * 2.0);
}

TEST_CASE("WavLoader peak normalization scales quiet packs cleanly") {
    const std::filesystem::path dir =
        std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_norm_tmp";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    std::vector<float> quiet_stereo(480 * 2, 0.0f);
    for (size_t i = 0; i < 480; ++i) {
        const float s = 0.10f * std::sin(static_cast<float>(i) * 0.25f);
        quiet_stereo[i * 2] = s;
        quiet_stereo[i * 2 + 1] = s;
    }
    REQUIRE(typewriter::write_wav_file(dir / "quiet.wav", quiet_stereo.data(), 480, 48000.0));
    {
        std::ofstream manifest(dir / "pack.json", std::ios::trunc);
        manifest << R"({"name":"norm_test","normal":["quiet.wav"]})";
    }

    std::string err;
    auto bank_norm = typewriter::load_sound_pack(dir, 48000.0, nullptr, err, true);
    REQUIRE(bank_norm != nullptr);
    const auto* buf = bank_norm->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0);
    REQUIRE(buf != nullptr);
    float peak = 0.0f;
    for (float v : buf->samples) {
        peak = std::max(peak, std::abs(v));
    }
    // 0.10f * 4.0f (clamped max gain) = 0.40f
    REQUIRE(peak > 0.35f);

    // Outlier key_up at 1.0 must not pull down moderate normal keydown samples.
    const std::filesystem::path outlier_dir =
        std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_norm_outlier_tmp";
    std::filesystem::remove_all(outlier_dir, ec);
    std::filesystem::create_directories(outlier_dir, ec);
    std::vector<float> normal_stereo(480 * 2, 0.0f);
    std::vector<float> outlier_stereo(480 * 2, 0.0f);
    for (size_t i = 0; i < 480; ++i) {
        const float sn = 0.40f * std::sin(static_cast<float>(i) * 0.25f);
        const float so = 1.00f * std::sin(static_cast<float>(i) * 0.25f);
        normal_stereo[i * 2] = sn;
        normal_stereo[i * 2 + 1] = sn;
        outlier_stereo[i * 2] = so;
        outlier_stereo[i * 2 + 1] = so;
    }
    REQUIRE(typewriter::write_wav_file(outlier_dir / "normal.wav", normal_stereo.data(), 480, 48000.0));
    REQUIRE(typewriter::write_wav_file(outlier_dir / "loud_up.wav", outlier_stereo.data(), 480, 48000.0));
    {
        std::ofstream manifest(outlier_dir / "pack.json", std::ios::trunc);
        manifest << R"({"name":"outlier_test","normal":["normal.wav"],"key_up":["loud_up.wav"]})";
    }
    auto outlier_bank = typewriter::load_sound_pack(outlier_dir, 48000.0, nullptr, err, true);
    REQUIRE(outlier_bank != nullptr);
    const auto* norm_buf =
        outlier_bank->get(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey), 0);
    REQUIRE(norm_buf != nullptr);
    float norm_pk = 0.0f;
    for (float v : norm_buf->samples) {
        norm_pk = std::max(norm_pk, std::abs(v));
    }
    REQUIRE(norm_pk > 0.70f);
    std::filesystem::remove_all(outlier_dir, ec);

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("WavLoader loads 16-bit, 24-bit resampled, and partial sound pack") {
    const std::filesystem::path dir =
        std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_pack_tmp";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    // 16-bit stereo 48kHz wav round-trip
    std::vector<float> stereo(480 * 2, 0.0f);
    for (size_t i = 0; i < 480; ++i) {
        const float s = 0.4f * std::sin(static_cast<float>(i) * 0.1f);
        stereo[i * 2] = s;
        stereo[i * 2 + 1] = s;
    }
    const auto wav16 = dir / "click16.wav";
    REQUIRE(typewriter::write_wav_file(wav16, stereo.data(), 480, 48000.0));

    typewriter::SampleBuffer loaded16;
    std::string err;
    REQUIRE(typewriter::load_wav_file(wav16, 48000.0, loaded16, err));
    REQUIRE(loaded16.samples.size() == 480);

    // 24-bit mono 44.1kHz -> resampled to 48kHz
    const auto wav24 = dir / "space24.wav";
    write_custom_wav_24bit(wav24, 44100, 441);
    typewriter::SampleBuffer loaded24;
    REQUIRE(typewriter::load_wav_file(wav24, 48000.0, loaded24, err));
    REQUIRE(loaded24.samples.size() == 480);

    // Partial pack.json (only normal and space overridden, others fall back to builtin)
    {
        std::ofstream manifest(dir / "pack.json", std::ios::trunc);
        manifest << R"({"name":"custom_test","normal":["click16.wav"],"space":["space24.wav"]})";
    }
    auto pack = typewriter::load_sound_pack(dir, 48000.0, nullptr, err);
    REQUIRE(pack != nullptr);
    REQUIRE(pack->name() == "custom_test");
    REQUIRE(pack->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey)) == 1);
    REQUIRE(pack->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::Return)) >= 1);

    // Path traversal rejection
    {
        std::ofstream bad_manifest(dir / "pack.json", std::ios::trunc);
        bad_manifest << R"({"normal":["../outside.wav"]})";
    }
    auto rejected = typewriter::load_sound_pack(dir, 48000.0, nullptr, err);
    REQUIRE(rejected == nullptr);

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Simulated 180-WPM typing burst renders clean audio") {
    auto bank = typewriter::synthesize_builtin_typewriter_bank(48000.0);
    typewriter::Config cfg;
    cfg.margin_bell_mode = typewriter::MarginBellMode::AtColumn;
    cfg.margin_bell_column = 18;
    typewriter::KeyRouter router(cfg);
    typewriter::PolyphonicMixer mixer(std::move(bank), 0.85f);

    const typewriter::SoundBank* bank_ptr = mixer.active_bank_unsafe();
    REQUIRE(bank_ptr != nullptr);

    constexpr size_t kBlockFrames = 128;
    constexpr size_t kTotalSeconds = 2;
    constexpr size_t kTotalFrames = 48000 * kTotalSeconds;
    std::vector<float> interleaved(kTotalFrames * 2, 0.0f);
    std::vector<float> block_l(kBlockFrames, 0.0f);
    std::vector<float> block_r(kBlockFrames, 0.0f);

    // 180 WPM ~= 15 chars/sec (~every 3200 frames = 25 blocks)
    size_t key_seq = 0;
    double sum_sq = 0.0;
    float peak = 0.0f;

    for (size_t offset = 0; offset + kBlockFrames <= kTotalFrames; offset += kBlockFrames) {
        if ((offset / kBlockFrames) % 25 == 0 && key_seq < 22) {
            const uint64_t ts = (offset * 1'000'000'000ULL) / 48000ULL;
            const auto cat = (key_seq == 20) ? typewriter::KeyCategory::Return
                             : (key_seq % 5 == 4) ? typewriter::KeyCategory::Space
                             : typewriter::KeyCategory::NormalKey;
            const typewriter::KeyEvent ev{
                static_cast<uint32_t>(key_seq),
                cat,
                typewriter::KeyAction::Down,
                typewriter::InputSource::CGEventTap,
                ts,
                static_cast<float>(key_seq % 7) * 0.1f - 0.3f};
            std::array<typewriter::SoundTrigger, 4> trigs{};
            const size_t n = router.route(ev, *bank_ptr, trigs.data(), trigs.size());
            for (size_t i = 0; i < n; ++i) {
                REQUIRE(mixer.enqueue(trigs[i]));
            }
            ++key_seq;
        }
        mixer.render(block_l.data(), block_r.data(), kBlockFrames);
        for (size_t i = 0; i < kBlockFrames; ++i) {
            interleaved[(offset + i) * 2] = block_l[i];
            interleaved[(offset + i) * 2 + 1] = block_r[i];
            sum_sq += static_cast<double>(block_l[i]) * block_l[i];
            peak = std::max(peak, std::max(std::abs(block_l[i]), std::abs(block_r[i])));
        }
    }

    const double rms = std::sqrt(sum_sq / static_cast<double>(kTotalFrames));
    REQUIRE(rms > 0.01);
    REQUIRE(peak > 0.2f);
    REQUIRE(peak <= 1.0f);

    const auto burst_wav = std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_burst.wav";
    REQUIRE(typewriter::write_wav_file(burst_wav, interleaved.data(), kTotalFrames, 48000.0));
}
