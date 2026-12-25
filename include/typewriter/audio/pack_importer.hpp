#pragma once

#include "typewriter/audio/wav_loader.hpp"

#include <cstddef>
#include <filesystem>
#include <string>

namespace typewriter {

struct ImportedPackSummary {
    std::string pack_name;
    std::string format;  // "mechvibes-single", "mechvibes-multi", "mechvibes-v2", or "bucklespring"
    size_t samples_written = 0;
};

[[nodiscard]] bool import_external_pack(
    const std::filesystem::path& source_dir,
    const std::filesystem::path& dest_packs_dir,
    const std::string& target_pack_name,
    const FallbackDecoderFn& fallback_decoder,
    ImportedPackSummary& summary,
    std::string& err);

}  // namespace typewriter
