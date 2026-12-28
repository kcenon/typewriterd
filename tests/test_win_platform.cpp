#include "test_framework.hpp"
#include "platform/windows/win_config_watcher.hpp"
#include "platform/windows/win_login_item.hpp"
#include "typewriter/audio/wav_loader.hpp"
#include "typewriter/core/path_utils.hpp"
#include "typewriter/platform/i_audio_decoder.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

TEST_CASE("WindowsConfigWatcher detects external updates and suppresses self writes") {
    const std::filesystem::path dir =
        typewriter::path_from_utf8(TYPEWRITERD_TEST_BUILD_DIR) / "win_watcher_test_tmp";
    const std::filesystem::path cfg_path = dir / "config.json";

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    {
        std::ofstream out(cfg_path, std::ios::trunc);
        out << "{\"volume\":0.5}\n";
    }

    std::atomic<int> changes{0};
    typewriter::win::WindowsConfigWatcher watcher;
    watcher.start(cfg_path, [&changes]() {
        changes.fetch_add(1, std::memory_order_relaxed);
    });

    // Give the background ReadDirectoryChangesW call a brief moment to arm.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // Suppressed self-write should not fire the callback.
    watcher.suppress_next_change();
    {
        std::ofstream out(cfg_path, std::ios::trunc);
        out << "{\"volume\":0.6}\n";
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(450));
    REQUIRE(changes.load(std::memory_order_relaxed) == 0);

    // Wait past the 1000ms suppression window, then write externally.
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    {
        std::ofstream out(cfg_path, std::ios::trunc);
        out << "{\"volume\":0.75,\"pack_name\":\"topre\"}\n";
    }

    bool observed = false;
    for (int i = 0; i < 30; ++i) {
        if (changes.load(std::memory_order_relaxed) >= 1) {
            observed = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    watcher.stop();
    std::filesystem::remove_all(dir, ec);
    REQUIRE(observed);
}

TEST_CASE("WindowsLoginItem toggles isolated registry key cleanly") {
    const std::wstring test_subkey = L"Software\\kcenon\\TypewriterDaemonUnitTest\\Run";
    const std::filesystem::path fake_exe = L"C:\\Program Files\\TypewriterDaemon\\typewriterd.exe";

    REQUIRE(typewriter::win::set_login_item_enabled(false, fake_exe, test_subkey));
    REQUIRE(!typewriter::win::is_login_item_enabled(test_subkey));

    REQUIRE(typewriter::win::set_login_item_enabled(true, fake_exe, test_subkey));
    REQUIRE(typewriter::win::is_login_item_enabled(test_subkey));

    REQUIRE(typewriter::win::set_login_item_enabled(false, fake_exe, test_subkey));
    REQUIRE(!typewriter::win::is_login_item_enabled(test_subkey));

    (void)RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\kcenon\\TypewriterDaemonUnitTest");
}

TEST_CASE("Windows platform audio decoder decodes WAV and rejects missing files cleanly") {
    const std::filesystem::path dir =
        typewriter::path_from_utf8(TYPEWRITERD_TEST_BUILD_DIR) / "win_decoder_test_tmp";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const std::filesystem::path wav_path = dir / "sample.wav";
    std::vector<float> stereo(4800 * 2, 0.0f);
    for (size_t i = 0; i < 4800; ++i) {
        const float v = 0.4f * std::sin(static_cast<float>(i) * 0.1f);
        stereo[i * 2] = v;
        stereo[i * 2 + 1] = v;
    }
    REQUIRE(typewriter::write_wav_file(wav_path, stereo.data(), 4800, 48000.0));

    typewriter::SampleBuffer decoded;
    std::string err;
    REQUIRE(typewriter::decode_platform_audio_file(wav_path, 48000.0, decoded, err));
    REQUIRE(decoded.samples.size() == 4800u);

    REQUIRE(!typewriter::decode_platform_audio_file(dir / "nonexistent.mp3", 48000.0, decoded, err));
    REQUIRE(!err.empty());

    std::filesystem::remove_all(dir, ec);
}
