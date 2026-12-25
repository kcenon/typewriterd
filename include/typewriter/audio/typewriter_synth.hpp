#pragma once

#include "typewriter/audio/sound_bank.hpp"

#include <memory>

namespace typewriter {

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

}  // namespace typewriter
