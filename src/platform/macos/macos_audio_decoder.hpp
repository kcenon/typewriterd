#pragma once

#include "typewriter/audio/sound_bank.hpp"

#include <filesystem>
#include <string>

namespace typewriter::macos {

[[nodiscard]] bool decode_audio_file_macos(const std::filesystem::path& path,
                                           double target_sr,
                                           SampleBuffer& out,
                                           std::string& err);

}  // namespace typewriter::macos
