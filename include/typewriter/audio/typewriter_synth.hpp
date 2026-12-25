#pragma once

#include "typewriter/audio/sound_bank.hpp"

#include <memory>
#include <string_view>
#include <vector>

namespace typewriter {

struct BuiltinPackDescriptor {
    std::string_view id;
    std::string_view display_name;
    std::string_view category;
};

[[nodiscard]] const std::vector<BuiltinPackDescriptor>& builtin_dsp_packs();

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_pack_by_name(
    std::string_view pack_name,
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_buckling_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_typewriter_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_topre_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_linear_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_mx_blue_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_holy_panda_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_cherry_brown_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_alps_white_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_selectric_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_silent_tactile_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_mx_red_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_mx_black_pbt_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_eg_oreo_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_eg_crystal_purple_bank(
    double sample_rate = kCanonicalSampleRate);

[[nodiscard]] std::unique_ptr<SoundBank> synthesize_builtin_topre_pbt_bank(
    double sample_rate = kCanonicalSampleRate);

}  // namespace typewriter
