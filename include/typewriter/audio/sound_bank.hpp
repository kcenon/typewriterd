#pragma once

#include "typewriter/core/types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace typewriter {

inline constexpr double kCanonicalSampleRate = 48000.0;

struct SampleBuffer {
    std::vector<float> samples;
};

class SoundBank {
public:
    explicit SoundBank(std::string name = "builtin",
                       double sample_rate = kCanonicalSampleRate);

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] double sample_rate() const noexcept { return sample_rate_; }

    void set_slot(uint16_t slot, std::vector<SampleBuffer> buffers);
    void add_sample(uint16_t slot, SampleBuffer buffer);

    [[nodiscard]] uint16_t resolve_slot(uint16_t slot) const noexcept;
    [[nodiscard]] uint16_t raw_variant_count(uint16_t slot) const noexcept;
    [[nodiscard]] uint16_t variant_count(uint16_t slot) const noexcept;
    [[nodiscard]] const SampleBuffer* get(uint16_t slot, uint16_t index) const noexcept;

private:
    std::string name_;
    double sample_rate_ = kCanonicalSampleRate;
    std::array<std::vector<SampleBuffer>, kTotalSoundSlots> slots_{};
};

}  // namespace typewriter
