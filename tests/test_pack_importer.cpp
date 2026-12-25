#include "test_framework.hpp"
#include "typewriter/audio/pack_importer.hpp"
#include "typewriter/audio/wav_loader.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

TEST_CASE("PackImporter converts Mechvibes single-sprite and Bucklespring directories") {
    const std::filesystem::path root =
        std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_importer_tmp";
    const std::filesystem::path mv_src = root / "mv_src";
    const std::filesystem::path bs_src = root / "bs_src";
    const std::filesystem::path dst_packs = root / "packs";

    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(mv_src, ec);
    std::filesystem::create_directories(bs_src, ec);
    std::filesystem::create_directories(dst_packs, ec);

    // 1. Build a 500ms sprite WAV (24000 frames @ 48kHz) for Mechvibes single mode
    constexpr size_t kSpriteFrames = 24000;
    std::vector<float> sprite(kSpriteFrames * 2, 0.0f);
    for (size_t i = 0; i < kSpriteFrames; ++i) {
        const float env = ((i % 4800) < 1200) ? 0.6f : 0.05f;
        const float v = env * std::sin(static_cast<float>(i) * 0.2f);
        sprite[i * 2] = v;
        sprite[i * 2 + 1] = v;
    }
    REQUIRE(typewriter::write_wav_file(mv_src / "sound.wav", sprite.data(), kSpriteFrames, 48000.0));
    {
        std::ofstream cfg(mv_src / "config.json", std::ios::trunc);
        cfg << R"({"id":"mv-test","name":"MV Test","key_define_type":"single","sound":"sound.wav","defines":{"30":[0,80],"57":[100,90],"28":[200,90]}})";
    }

    typewriter::ImportedPackSummary mv_sum{};
    std::string err;
    REQUIRE(typewriter::import_external_pack(mv_src, dst_packs, "mv_imported", nullptr, mv_sum, err));
    REQUIRE(mv_sum.pack_name == "mv_imported");
    REQUIRE(mv_sum.format == "mechvibes-single");
    REQUIRE(mv_sum.samples_written == 3);

    auto loaded_mv = typewriter::load_sound_pack(dst_packs / "mv_imported", 48000.0, nullptr, err);
    REQUIRE(loaded_mv != nullptr);
    REQUIRE(loaded_mv->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::Space)) == 1);
    REQUIRE(loaded_mv->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::Return)) == 1);

    // 2. Build Bucklespring-style WAV directory
    std::vector<float> click(960 * 2, 0.35f);
    REQUIRE(typewriter::write_wav_file(bs_src / "10-1.wav", click.data(), 960, 48000.0));
    REQUIRE(typewriter::write_wav_file(bs_src / "10-0.wav", click.data(), 960, 48000.0));
    REQUIRE(typewriter::write_wav_file(bs_src / "39-1.wav", click.data(), 960, 48000.0));

    typewriter::ImportedPackSummary bs_sum{};
    REQUIRE(typewriter::import_external_pack(bs_src, dst_packs, "bs_imported", nullptr, bs_sum, err));
    REQUIRE(bs_sum.format == "bucklespring");
    REQUIRE(bs_sum.samples_written == 3);

    auto loaded_bs = typewriter::load_sound_pack(dst_packs / "bs_imported", 48000.0, nullptr, err);
    REQUIRE(loaded_bs != nullptr);
    REQUIRE(loaded_bs->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey)) == 1);
    REQUIRE(loaded_bs->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::Space)) == 1);
    REQUIRE(loaded_bs->raw_variant_count(typewriter::kSlotKeyUp) == 1);

    std::filesystem::remove_all(root, ec);
}

TEST_CASE("PackImporter converts Mechvibes v2 sprite packs with down and up timings") {
    const std::filesystem::path root =
        std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_importer_v2_tmp";
    const std::filesystem::path mv2_src = root / "mv2_src";
    const std::filesystem::path dst_packs = root / "packs";

    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(mv2_src, ec);
    std::filesystem::create_directories(dst_packs, ec);

    constexpr size_t kSpriteFrames = 48000;
    std::vector<float> sprite(kSpriteFrames * 2, 0.0f);
    for (size_t i = 0; i < kSpriteFrames; ++i) {
        const float v = 0.55f * std::sin(static_cast<float>(i) * 0.18f);
        sprite[i * 2] = v;
        sprite[i * 2 + 1] = v;
    }
    REQUIRE(typewriter::write_wav_file(mv2_src / "sound.wav", sprite.data(), kSpriteFrames, 48000.0));
    {
        std::ofstream cfg(mv2_src / "config.json", std::ios::trunc);
        cfg << R"({"config_version":"2","name":"MV2 Test","audio_file":"sound.wav","definitions":{)"
            << R"("KeyA":{"timing":[[0,60],[80,120]]},)"
            << R"("Space":{"timing":[[140,220],[240,280]]},)"
            << R"("Enter":{"timing":[[300,380]]},)"
            << R"("ShiftLeft":{"timing":[[400,450],[470,510]]}}})";
    }

    typewriter::ImportedPackSummary sum{};
    std::string err;
    REQUIRE(typewriter::import_external_pack(mv2_src, dst_packs, "mv2_imported", nullptr, sum, err));
    REQUIRE(sum.pack_name == "mv2_imported");
    REQUIRE(sum.format == "mechvibes-v2");
    REQUIRE(sum.samples_written == 7);

    auto loaded = typewriter::load_sound_pack(dst_packs / "mv2_imported", 48000.0, nullptr, err);
    REQUIRE(loaded != nullptr);
    REQUIRE(loaded->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::NormalKey)) == 1);
    REQUIRE(loaded->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::Space)) == 1);
    REQUIRE(loaded->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::Return)) == 1);
    REQUIRE(loaded->raw_variant_count(static_cast<uint16_t>(typewriter::KeyCategory::ModifierShift)) == 1);
    REQUIRE(loaded->raw_variant_count(typewriter::kSlotKeyUp) == 2);
    REQUIRE(loaded->raw_variant_count(typewriter::kSlotModifierUp) == 1);

    std::filesystem::remove_all(root, ec);
}
