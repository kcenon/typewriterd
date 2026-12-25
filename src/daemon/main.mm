#import <Carbon/Carbon.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <IOKit/hidsystem/IOHIDLib.h>

#include "platform/macos/macos_audio_backend.hpp"
#include "typewriter/audio/polyphonic_mixer.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/core/key_router.hpp"

#include <array>
#include <chrono>
#include <iostream>
#include <string_view>
#include <thread>

namespace {

const char* hid_access_to_string(IOHIDAccessType access) noexcept {
    switch (access) {
        case kIOHIDAccessTypeGranted:
            return "granted";
        case kIOHIDAccessTypeDenied:
            return "denied";
        case kIOHIDAccessTypeUnknown:
            return "unknown";
    }
    return "unknown";
}

void print_permissions() {
    const bool cg_listen = CGPreflightListenEventAccess();
    const IOHIDAccessType hid_listen = IOHIDCheckAccess(kIOHIDRequestTypeListenEvent);
    const bool secure_input = IsSecureEventInputEnabled();

    std::cout << "input_monitoring_cg=" << (cg_listen ? "granted" : "not_granted") << '\n'
              << "input_monitoring_hid=" << hid_access_to_string(hid_listen) << '\n'
              << "secure_event_input=" << (secure_input ? "active" : "inactive") << '\n';
}

int run_self_test_audio() {
    typewriter::Config cfg;
    cfg.volume = 0.70f;
    cfg.idle_timeout_ms = 1000;
    cfg.margin_bell_mode = typewriter::MarginBellMode::AtColumn;
    cfg.margin_bell_column = 28;

    auto bank = typewriter::synthesize_builtin_typewriter_bank();
    const auto* bank_ptr = bank.get();
    typewriter::PolyphonicMixer mixer(std::move(bank), cfg.volume);
    typewriter::KeyRouter router(cfg);

    typewriter::AudioRenderHooks hooks{};
    hooks.context = &mixer;
    hooks.render = [](void* ctx, float* out_l, float* out_r, uint32_t frames) noexcept {
        static_cast<typewriter::PolyphonicMixer*>(ctx)->render(out_l, out_r, frames);
    };
    hooks.silent_frames = [](void* ctx) noexcept -> uint64_t {
        return static_cast<typewriter::PolyphonicMixer*>(ctx)->silent_frames();
    };
    hooks.on_sample_rate = [](void* ctx, double sr) noexcept {
        static_cast<typewriter::PolyphonicMixer*>(ctx)->set_output_sample_rate(sr);
    };

    typewriter::macos::MacOSAudioBackend audio;
    std::string err;
    if (!audio.initialize(hooks, cfg.preferred_buffer_frames, cfg.idle_timeout_ms, err)) {
        std::cerr << "Audio init failed: " << err << '\n';
        return 1;
    }

    const auto dev = audio.current_device();
    std::cout << "device=" << dev.name
              << " sample_rate=" << dev.sample_rate
              << " buffer_frames=" << dev.buffer_frames << '\n';

    uint64_t ts = 1'000'000'000ULL;
    for (int i = 0; i < 30; ++i) {
        const auto cat = (i == 29) ? typewriter::KeyCategory::Return
                         : (i % 6 == 5) ? typewriter::KeyCategory::Space
                         : typewriter::KeyCategory::NormalKey;
        const typewriter::KeyEvent ev{
            static_cast<uint32_t>(i),
            cat,
            typewriter::KeyAction::Down,
            typewriter::InputSource::Synthetic,
            ts,
            static_cast<float>((i % 9) - 4) * 0.08f};
        std::array<typewriter::SoundTrigger, 4> trigs{};
        const size_t n = router.route(ev, *bank_ptr, trigs.data(), trigs.size());
        for (size_t k = 0; k < n; ++k) {
            (void)mixer.enqueue(trigs[k]);
        }
        audio.request_wake();
        ts += 33'000'000ULL;  // ~30Hz rapid burst
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }

    bool woke_up = false;
    for (int i = 0; i < 10; ++i) {
        if (audio.is_running()) {
            woke_up = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::cout << "audio_woke=" << (woke_up ? "true" : "false") << '\n';

    // Wait up to 2.5s for 1000ms auto-idle stop
    bool auto_slept = false;
    for (int i = 0; i < 25; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!audio.is_running()) {
            auto_slept = true;
            break;
        }
    }
    std::cout << "auto_idle_stopped=" << (auto_slept ? "true" : "false")
              << " voices_stolen=" << mixer.voices_stolen()
              << " dropped=" << mixer.triggers_dropped() << '\n';

    audio.shutdown();
    if (!woke_up || !auto_slept) {
        std::cerr << "Audio self-test did not wake or auto-idle as expected\n";
        return 1;
    }
    return 0;
}

void print_help() {
    std::cout << "typewriterd " << TYPEWRITERD_VERSION << "\n"
              << "Usage: typewriterd [options]\n"
              << "  --check-permissions  Print macOS Input Monitoring and Secure Input status\n"
              << "  --self-test-audio    Run CoreAudio burst playback and auto-idle test\n"
              << "  --version            Print version\n"
              << "  --help               Show help\n";
}

}  // namespace

int main(int argc, char* argv[]) {
    @autoreleasepool {
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            if (arg == "--check-permissions") {
                print_permissions();
                return 0;
            }
            if (arg == "--self-test-audio") {
                return run_self_test_audio();
            }
            if (arg == "--version") {
                std::cout << "typewriterd " << TYPEWRITERD_VERSION << '\n';
                return 0;
            }
            if (arg == "--help" || arg == "-h") {
                print_help();
                return 0;
            }
        }

        print_help();
        return 0;
    }
}
