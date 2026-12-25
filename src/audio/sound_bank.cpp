#include "typewriter/audio/sound_bank.hpp"

#include <utility>

namespace typewriter {

SoundBank::SoundBank(std::string name, double sample_rate)
    : name_(std::move(name)), sample_rate_(sample_rate) {}

void SoundBank::set_slot(uint16_t slot, std::vector<SampleBuffer> buffers) {
    if (slot >= kTotalSoundSlots) {
        return;
    }
    slots_[slot] = std::move(buffers);
}

void SoundBank::add_sample(uint16_t slot, SampleBuffer buffer) {
    if (slot >= kTotalSoundSlots || buffer.samples.empty()) {
        return;
    }
    slots_[slot].push_back(std::move(buffer));
}

uint16_t SoundBank::resolve_slot(uint16_t slot) const noexcept {
    if (slot < kTotalSoundSlots && !slots_[slot].empty()) {
        return slot;
    }
    if (slot == kSlotModifierUp && !slots_[kSlotKeyUp].empty()) {
        return kSlotKeyUp;
    }
    if (slot == kSlotMarginBell) {
        return slot;
    }
    if (!slots_[0].empty()) {
        return 0;
    }
    return slot;
}

uint16_t SoundBank::raw_variant_count(uint16_t slot) const noexcept {
    if (slot >= kTotalSoundSlots) {
        return 0;
    }
    return static_cast<uint16_t>(slots_[slot].size());
}

uint16_t SoundBank::variant_count(uint16_t slot) const noexcept {
    const uint16_t resolved = resolve_slot(slot);
    if (resolved >= kTotalSoundSlots) {
        return 0;
    }
    return static_cast<uint16_t>(slots_[resolved].size());
}

const SampleBuffer* SoundBank::get(uint16_t slot, uint16_t index) const noexcept {
    const uint16_t resolved = resolve_slot(slot);
    if (resolved >= kTotalSoundSlots) {
        return nullptr;
    }
    const auto& vec = slots_[resolved];
    if (vec.empty()) {
        return nullptr;
    }
    return &vec[index % vec.size()];
}

}  // namespace typewriter
