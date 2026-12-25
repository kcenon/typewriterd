#pragma once

#include "typewriter/audio/sound_bank.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace typewriter {

using FallbackDecoderFn = std::function<bool(
    const std::filesystem::path& path,
    double target_sr,
    SampleBuffer& out,
    std::string& err)>;

[[nodiscard]] std::vector<float> resample_linear_mono(
    const float* input,
    size_t input_frames,
    double src_sr,
    double dst_sr);

[[nodiscard]] bool load_wav_file(const std::filesystem::path& path,
                                   double target_sr,
                                   SampleBuffer& out,
                                   std::string& err);

[[nodiscard]] bool write_wav_file(const std::filesystem::path& path,
                                    const float* interleaved_stereo,
                                    size_t frames,
                                    double sample_rate);

[[nodiscard]] std::unique_ptr<SoundBank> load_sound_pack(
    const std::filesystem::path& pack_dir,
    double target_sr,
    const FallbackDecoderFn& fallback_decoder,
    std::string& err,
    bool normalize = true);

}  // namespace typewriter
