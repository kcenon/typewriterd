#include "test_framework.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/core/key_router.hpp"

#include <array>

TEST_CASE("KeyRouter cross-source 15ms deduplication") {
    auto bank = typewriter::synthesize_builtin_typewriter_bank();
    typewriter::Config cfg;
    cfg.margin_bell_mode = typewriter::MarginBellMode::Off;
    typewriter::KeyRouter router(cfg);

    std::array<typewriter::SoundTrigger, 4> out{};

    const typewriter::KeyEvent ev_cg{
        0x39, typewriter::KeyCategory::CapsLock, typewriter::KeyAction::Down,
        typewriter::InputSource::CGEventTap, 1'000'000'000ULL, -0.3f};
    REQUIRE(router.route(ev_cg, *bank, out.data(), out.size()) == 1);

    // Same physical key & action from IOHIDManager 5ms later must be deduped.
    const typewriter::KeyEvent ev_hid_dup{
        0x39, typewriter::KeyCategory::CapsLock, typewriter::KeyAction::Down,
        typewriter::InputSource::IOHIDManager, 1'005'000'000ULL, -0.3f};
    REQUIRE(router.route(ev_hid_dup, *bank, out.data(), out.size()) == 0);
    REQUIRE(router.deduped_count() == 1);

    // Same physical key Up event must NOT be deduped.
    const typewriter::KeyEvent ev_up{
        0x39, typewriter::KeyCategory::CapsLock, typewriter::KeyAction::Up,
        typewriter::InputSource::IOHIDManager, 1'006'000'000ULL, -0.3f};
    REQUIRE(router.route(ev_up, *bank, out.data(), out.size()) == 1);

    // Different source > 15ms later is NOT deduped.
    const typewriter::KeyEvent ev_late{
        0x39, typewriter::KeyCategory::CapsLock, typewriter::KeyAction::Down,
        typewriter::InputSource::IOHIDManager, 1'025'000'000ULL, -0.3f};
    REQUIRE(router.route(ev_late, *bank, out.data(), out.size()) == 1);
}

TEST_CASE("KeyRouter auto-repeat policy and rate limiting") {
    auto bank = typewriter::synthesize_builtin_typewriter_bank();
    typewriter::Config cfg;
    cfg.auto_repeat_enabled = true;
    cfg.auto_repeat_gain = 0.5f;
    cfg.max_repeat_hz = 20.0f;  // min interval = 50ms
    cfg.margin_bell_mode = typewriter::MarginBellMode::Off;
    typewriter::KeyRouter router(cfg);

    std::array<typewriter::SoundTrigger, 4> out{};
    const typewriter::KeyEvent r1{
        0x33, typewriter::KeyCategory::Backspace, typewriter::KeyAction::Repeat,
        typewriter::InputSource::CGEventTap, 100'000'000ULL, 0.2f};
    const typewriter::KeyEvent r2{
        0x33, typewriter::KeyCategory::Backspace, typewriter::KeyAction::Repeat,
        typewriter::InputSource::CGEventTap, 120'000'000ULL, 0.2f};  // +20ms -> throttled
    const typewriter::KeyEvent r3{
        0x33, typewriter::KeyCategory::Backspace, typewriter::KeyAction::Repeat,
        typewriter::InputSource::CGEventTap, 155'000'000ULL, 0.2f};  // +55ms -> allowed

    REQUIRE(router.route(r1, *bank, out.data(), out.size()) == 1);
    REQUIRE(out[0].gain <= 0.6f);
    REQUIRE(router.route(r2, *bank, out.data(), out.size()) == 0);
    REQUIRE(router.route(r3, *bank, out.data(), out.size()) == 1);

    cfg.auto_repeat_enabled = false;
    router.update_config(cfg);
    const typewriter::KeyEvent r4{
        0x33, typewriter::KeyCategory::Backspace, typewriter::KeyAction::Repeat,
        typewriter::InputSource::CGEventTap, 300'000'000ULL, 0.2f};
    REQUIRE(router.route(r4, *bank, out.data(), out.size()) == 0);
}

TEST_CASE("KeyRouter round-robin anti-machine-gun and margin bell") {
    auto bank = typewriter::synthesize_builtin_typewriter_bank();
    typewriter::Config cfg;
    cfg.margin_bell_mode = typewriter::MarginBellMode::AtColumn;
    cfg.margin_bell_column = 5;
    cfg.key_up_enabled = false;
    typewriter::KeyRouter router(cfg);

    std::array<typewriter::SoundTrigger, 4> out{};
    uint16_t prev_idx = 0xFFFFu;
    for (int i = 0; i < 4; ++i) {
        const typewriter::KeyEvent ev{
            static_cast<uint32_t>(i), typewriter::KeyCategory::NormalKey,
            typewriter::KeyAction::Down, typewriter::InputSource::CGEventTap,
            static_cast<uint64_t>(i + 1) * 50'000'000ULL, 0.0f};
        REQUIRE(router.route(ev, *bank, out.data(), out.size()) == 1);
        REQUIRE(out[0].sample_index != prev_idx);
        prev_idx = out[0].sample_index;
    }
    REQUIRE(router.current_column() == 4);

    // Backspace decrements column
    const typewriter::KeyEvent bs{
        0x33, typewriter::KeyCategory::Backspace, typewriter::KeyAction::Down,
        typewriter::InputSource::CGEventTap, 300'000'000ULL, 0.0f};
    REQUIRE(router.route(bs, *bank, out.data(), out.size()) == 1);
    REQUIRE(router.current_column() == 3);

    // Two more strokes reach column 5 -> NormalKey + MarginBell
    const typewriter::KeyEvent k4{
        4, typewriter::KeyCategory::NormalKey, typewriter::KeyAction::Down,
        typewriter::InputSource::CGEventTap, 350'000'000ULL, 0.0f};
    REQUIRE(router.route(k4, *bank, out.data(), out.size()) == 1);
    const typewriter::KeyEvent k5{
        5, typewriter::KeyCategory::Space, typewriter::KeyAction::Down,
        typewriter::InputSource::CGEventTap, 400'000'000ULL, 0.0f};
    REQUIRE(router.route(k5, *bank, out.data(), out.size()) == 2);
    REQUIRE(out[1].slot == typewriter::kSlotMarginBell);

    // Return resets column
    const typewriter::KeyEvent ret{
        0x24, typewriter::KeyCategory::Return, typewriter::KeyAction::Down,
        typewriter::InputSource::CGEventTap, 450'000'000ULL, 0.0f};
    REQUIRE(router.route(ret, *bank, out.data(), out.size()) == 1);
    REQUIRE(router.current_column() == 0);
}

TEST_CASE("KeyRouter velocity dynamics stays within bounded range") {
    auto bank = typewriter::synthesize_builtin_buckling_bank();
    typewriter::Config cfg;
    cfg.velocity_dynamics = 1.0f;
    cfg.key_up_enabled = false;
    cfg.margin_bell_mode = typewriter::MarginBellMode::Off;
    typewriter::KeyRouter router(cfg);

    std::array<typewriter::SoundTrigger, 4> out{};
    const typewriter::KeyEvent k1{
        1, typewriter::KeyCategory::NormalKey, typewriter::KeyAction::Down,
        typewriter::InputSource::CGEventTap, 100'000'000ULL, 0.0f};
    const typewriter::KeyEvent k2{
        2, typewriter::KeyCategory::NormalKey, typewriter::KeyAction::Down,
        typewriter::InputSource::CGEventTap, 145'000'000ULL, 0.0f};
    REQUIRE(router.route(k1, *bank, out.data(), out.size()) == 1);
    REQUIRE(router.route(k2, *bank, out.data(), out.size()) == 1);
    REQUIRE(out[0].gain >= 0.85f);
    REQUIRE(out[0].gain <= 1.25f);
    REQUIRE(out[0].pitch_ratio >= 0.94f);
    REQUIRE(out[0].pitch_ratio <= 1.07f);
}

TEST_CASE("KeyRouter applies global pitch shift and non-repeating shuffle") {
    auto bank = typewriter::synthesize_builtin_typewriter_bank();
    typewriter::Config cfg;
    cfg.velocity_dynamics = 0.0f;
    cfg.key_up_enabled = false;
    cfg.margin_bell_mode = typewriter::MarginBellMode::Off;
    cfg.pitch_semitones = 6.0f;
    typewriter::KeyRouter router(cfg);

    std::array<typewriter::SoundTrigger, 4> out{};
    std::array<bool, 8> seen{};
    uint16_t prev = 0xFFFFu;
    bool sequential_only = true;
    for (int i = 0; i < 100; ++i) {
        const typewriter::KeyEvent ev{
            static_cast<uint32_t>(i), typewriter::KeyCategory::NormalKey,
            typewriter::KeyAction::Down, typewriter::InputSource::CGEventTap,
            static_cast<uint64_t>(i + 1) * 50'000'000ULL, 0.0f};
        REQUIRE(router.route(ev, *bank, out.data(), out.size()) == 1);
        REQUIRE(out[0].pitch_ratio > 1.34f);
        REQUIRE(out[0].pitch_ratio < 1.49f);
        REQUIRE(out[0].sample_index < 8u);
        REQUIRE(out[0].sample_index != prev);
        if (i > 0 && out[0].sample_index != static_cast<uint16_t>((prev + 1) % 8)) {
            sequential_only = false;
        }
        seen[out[0].sample_index] = true;
        prev = out[0].sample_index;
    }
    REQUIRE(!sequential_only);
    for (bool s : seen) {
        REQUIRE(s);
    }

    cfg.pitch_semitones = -6.0f;
    router.update_config(cfg);
    const typewriter::KeyEvent low_ev{
        200, typewriter::KeyCategory::NormalKey,
        typewriter::KeyAction::Down, typewriter::InputSource::CGEventTap,
        6'000'000'000ULL, 0.0f};
    REQUIRE(router.route(low_ev, *bank, out.data(), out.size()) == 1);
    REQUIRE(out[0].pitch_ratio > 0.67f);
    REQUIRE(out[0].pitch_ratio < 0.75f);
}
