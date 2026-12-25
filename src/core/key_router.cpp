#include "typewriter/core/key_router.hpp"

#include <algorithm>
#include <cmath>

namespace typewriter {

KeyRouter::KeyRouter(const Config& cfg) : cfg_(cfg), pending_cfg_(cfg) {
    clamp_config(cfg_);
    clamp_config(pending_cfg_);
    last_variant_.fill(0xFFFFu);
    for (auto& c : slot_counts_) {
        c.store(0, std::memory_order_relaxed);
    }
}

void KeyRouter::update_config(const Config& cfg) {
    Config normalized = cfg;
    clamp_config(normalized);
    std::lock_guard<std::mutex> lock(pending_mutex_);
    pending_cfg_ = std::move(normalized);
    config_dirty_.store(true, std::memory_order_release);
}

void KeyRouter::update_slot_counts(const SoundBank& bank) noexcept {
    for (uint16_t s = 0; s < kTotalSoundSlots; ++s) {
        slot_counts_[s].store(bank.variant_count(s), std::memory_order_relaxed);
    }
}

void KeyRouter::sync_pending_config() noexcept {
    if (reset_requested_.exchange(false, std::memory_order_acq_rel)) {
        reset_state();
    }
    if (config_dirty_.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lock(pending_mutex_);
        if (config_dirty_.load(std::memory_order_relaxed)) {
            cfg_ = pending_cfg_;
            config_dirty_.store(false, std::memory_order_release);
        }
    }
}

void KeyRouter::request_reset() noexcept {
    reset_requested_.store(true, std::memory_order_release);
}

void KeyRouter::reset_state() noexcept {
    recent_.fill(DedupEntry{});
    repeat_times_.fill(RepeatEntry{});
    last_variant_.fill(0xFFFFu);
    column_ = 0;
    last_keydown_ns_ = 0;
}

uint32_t KeyRouter::next_u32() noexcept {
    uint32_t x = rng_state_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state_ = x ? x : 0xA341316Cu;
    return rng_state_;
}

float KeyRouter::next_unit_float() noexcept {
    return static_cast<float>(next_u32() >> 8) / 16777216.0f;
}

uint16_t KeyRouter::pick_variant(uint16_t slot, uint16_t variants) noexcept {
    if (variants <= 1 || slot >= kTotalSoundSlots) {
        return 0;
    }
    const uint16_t prev = last_variant_[slot];
    if (prev >= variants) {
        const uint16_t idx = static_cast<uint16_t>(next_u32() % variants);
        last_variant_[slot] = idx;
        return idx;
    }
    const uint16_t step = static_cast<uint16_t>(1u + (next_u32() % (variants - 1u)));
    const uint16_t idx = static_cast<uint16_t>((prev + step) % variants);
    last_variant_[slot] = idx;
    return idx;
}

bool KeyRouter::is_duplicate(const KeyEvent& ev) noexcept {
    if (ev.source == InputSource::Synthetic || ev.action == KeyAction::Repeat) {
        return false;
    }
    for (const auto& entry : recent_) {
        if (!entry.valid) {
            continue;
        }
        if (entry.physical_id == ev.physical_id &&
            entry.action == ev.action &&
            entry.source != ev.source &&
            ev.timestamp_ns >= entry.timestamp_ns &&
            (ev.timestamp_ns - entry.timestamp_ns) <= kDedupWindowNs) {
            deduped_count_.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
    }
    recent_[recent_cursor_] = DedupEntry{
        ev.physical_id, ev.action, ev.source, ev.timestamp_ns, true};
    recent_cursor_ = (recent_cursor_ + 1) % recent_.size();
    return false;
}

bool KeyRouter::allow_repeat(uint32_t physical_id, uint64_t ts_ns) noexcept {
    const double min_interval_d = 1'000'000'000.0 / static_cast<double>(cfg_.max_repeat_hz);
    const uint64_t min_interval_ns = static_cast<uint64_t>(min_interval_d);

    for (auto& entry : repeat_times_) {
        if (entry.valid && entry.physical_id == physical_id) {
            if (ts_ns >= entry.last_ns && (ts_ns - entry.last_ns) < min_interval_ns) {
                return false;
            }
            entry.last_ns = ts_ns;
            return true;
        }
    }
    repeat_times_[repeat_cursor_] = RepeatEntry{physical_id, ts_ns, true};
    repeat_cursor_ = (repeat_cursor_ + 1) % repeat_times_.size();
    return true;
}

template <typename VariantLookupFn>
size_t KeyRouter::route_impl(const KeyEvent& ev,
                             VariantLookupFn&& variants_for_slot,
                             SoundTrigger* out_triggers,
                             size_t max_out) noexcept {
    sync_pending_config();
    if (!out_triggers || max_out == 0 || !cfg_.enabled) {
        return 0;
    }

    if (is_duplicate(ev)) {
        return 0;
    }

    const float pan = std::clamp(ev.pan_hint, -1.0f, 1.0f) * cfg_.stereo_pan_strength;
    const float global_pitch =
        (std::abs(cfg_.pitch_semitones) > 0.001f)
            ? std::pow(2.0f, cfg_.pitch_semitones / 12.0f)
            : 1.0f;
    const float pitch_jitter = 0.975f + 0.050f * next_unit_float();
    const float gain_jitter = 0.960f + 0.080f * next_unit_float();

    if (ev.action == KeyAction::Up) {
        if (!cfg_.key_up_enabled) {
            return 0;
        }
        uint16_t up_slot = is_modifier_category(ev.category) ? kSlotModifierUp : kSlotKeyUp;
        uint16_t count = variants_for_slot(up_slot);
        if (count == 0 && up_slot != kSlotKeyUp) {
            up_slot = kSlotKeyUp;
            count = variants_for_slot(up_slot);
        }
        if (count == 0) {
            return 0;
        }
        out_triggers[0] = SoundTrigger{
            up_slot,
            pick_variant(up_slot, count),
            cfg_.key_up_gain * gain_jitter,
            pitch_jitter * global_pitch,
            pan,
        };
        return 1;
    }

    float base_gain = 1.0f;
    float dynamic_pitch = 1.0f;
    if (ev.action == KeyAction::Repeat) {
        if (!cfg_.auto_repeat_enabled || !allow_repeat(ev.physical_id, ev.timestamp_ns)) {
            return 0;
        }
        base_gain = cfg_.auto_repeat_gain;
    } else if (ev.action == KeyAction::Down &&
               ev.source != InputSource::Synthetic &&
               cfg_.velocity_dynamics > 0.0f) {
        if (last_keydown_ns_ > 0 && ev.timestamp_ns > last_keydown_ns_) {
            const double dt_ms =
                static_cast<double>(ev.timestamp_ns - last_keydown_ns_) * 1e-6;
            // Faster keystroke cadence boosts snap presence within natural mechanical bounds.
            const double tempo = std::clamp((180.0 - dt_ms) / 135.0, 0.0, 1.0);
            const float centered = static_cast<float>(tempo - 0.35);
            base_gain *= (1.0f + cfg_.velocity_dynamics * centered * 0.14f);
            dynamic_pitch = 1.0f + cfg_.velocity_dynamics * centered * 0.025f;
        }
        last_keydown_ns_ = ev.timestamp_ns;
    }

    size_t emitted = 0;
    const uint16_t slot = static_cast<uint16_t>(ev.category);
    const uint16_t variants = variants_for_slot(slot);
    if (variants > 0) {
        out_triggers[emitted++] = SoundTrigger{
            slot,
            pick_variant(slot, variants),
            base_gain * gain_jitter,
            pitch_jitter * dynamic_pitch * global_pitch,
            pan,
        };
    }

    bool trigger_bell = false;
    if (ev.category == KeyCategory::Return) {
        column_ = 0;
        if (cfg_.margin_bell_mode == MarginBellMode::OnReturn) {
            trigger_bell = true;
        }
    } else if (ev.category == KeyCategory::Backspace) {
        if (column_ > 0) {
            --column_;
        }
    } else if (ev.category == KeyCategory::NormalKey || ev.category == KeyCategory::Space) {
        ++column_;
        if (cfg_.margin_bell_mode == MarginBellMode::AtColumn &&
            cfg_.margin_bell_column > 0 &&
            column_ == cfg_.margin_bell_column) {
            trigger_bell = true;
        }
    }

    if (trigger_bell && emitted < max_out && variants_for_slot(kSlotMarginBell) > 0) {
        out_triggers[emitted++] = SoundTrigger{
            kSlotMarginBell,
            0,
            0.85f,
            1.0f,
            0.25f * cfg_.stereo_pan_strength,
        };
    }

    return emitted;
}

size_t KeyRouter::route(const KeyEvent& ev,
                        const SoundBank& bank,
                        SoundTrigger* out_triggers,
                        size_t max_out) noexcept {
    return route_impl(
        ev,
        [&bank](uint16_t slot) noexcept { return bank.variant_count(slot); },
        out_triggers,
        max_out);
}

size_t KeyRouter::route(const KeyEvent& ev,
                        SoundTrigger* out_triggers,
                        size_t max_out) noexcept {
    return route_impl(
        ev,
        [this](uint16_t slot) noexcept -> uint16_t {
            if (slot >= kTotalSoundSlots) return 0;
            return slot_counts_[slot].load(std::memory_order_relaxed);
        },
        out_triggers,
        max_out);
}

}  // namespace typewriter
