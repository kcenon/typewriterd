#pragma once

#include "typewriter/audio/sound_bank.hpp"

#include <filesystem>
#include <string>

namespace typewriter {

// Platform-native decoder for non-WAV audio files (ExtAudioFile on macOS, Media Foundation on Windows).
[[nodiscard]] bool decode_platform_audio_file(const std::filesystem::path& path,
                                              double target_sr,
                                              SampleBuffer& out,
                                              std::string& err);

}  // namespace typewriter
